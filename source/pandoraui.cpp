/****************************************************************************
 * WiiMC (Tim's build)
 * pandoraui.cpp - see pandoraui.h
 ***************************************************************************/

#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pandoraui.h"
#include "filebrowser.h"
#include "menu.h"
#include "settings.h"
#include "wiimc.h"
#include "utils/mem2_manager.h"
#include "utils/wiitls.h"
#include "utils/http.h"
#include "networkop.h"
#include "streamlog.h"
#include "netwatch.h"

extern "C" void CheckMplayerNetwork(); // networkop.cpp: starts the network again when the Wii has no address
#include <ogc/lwp_watchdog.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>
#include <math.h>
#include <time.h>

// netLock: one Pandora request at a time (GUI and MPlayer threads both make them).
// infoLock: the current song; held only for a copy, so the screen never waits on the network.
static mutex_t netLock = LWP_MUTEX_NULL;
static mutex_t infoLock = LWP_MUTEX_NULL;

static PandoraSong *queue = NULL;
static int queueCount = 0, queuePos = 0;
// tim62: queueLock guards the three above, and is only held for a moment. They are changed with
// netLock and queueLock held, so holding either is enough for reading. The player only takes
// queueLock: netLock is held while Pandora is asked for songs, and on Dec 29 a skip during that
// found "no songs" and played the same one again, with 11 others on the card.
// Order: netLock, then queueLock, then infoLock.
static mutex_t queueLock = LWP_MUTEX_NULL;
static void SetQueue(PandoraSong *q, int n) // call with netLock held
{
	LWP_MutexLock(queueLock);
	PandoraSong *old = queue;
	queue = q;
	queueCount = n;
	queuePos = 0;
	LWP_MutexUnlock(queueLock);
	free(old);
}
static char stationToken[64];
static char stationName[128];

static PandoraSong current;
static bool haveCurrent = false;
static PandoraSong previous;          // tim46: the song before it (guarded by infoLock, as the next three)
static char curCover[1100];           // the current song's cover on the card, once it is there
static char prevCover[1100];
static char playingToken[64];         // the station of the current song

/****************************************************************************
 * tim59: the songs already played on this station, still on the card. When the
 * connection is so bad that nothing new is ready, they are played again.
 * Until tim58 such a song was streamed from the internet instead, over the
 * same bad connection: on Dec 23 and Dec 28 the player went into that and
 * never came back (no sound, and no other song or station would load).
 ***************************************************************************/
#define PLAYED_MAX 12
typedef struct
{
	PandoraSong song;
	char file[1100], cover[1100];
	u64 at;       // when it was last started; 0 = entry free
	bool skipped; // it was not listened to: only played again when there is nothing else
} PlayedSong;
static PlayedSong *played = NULL;     // guarded by infoLock
static char playedStation[64] = "";
static int owedSteps = 0;             // guarded by infoLock: songs the player has moved on that the queue has not (Settle)
static volatile bool holdPlace = false;        // player only: an old song is playing; the due song is still due
static char startProblem[160] = "";   // why the last station start failed, when it isn't Pandora's own message

static void PutStations(const PandoraStation *list, int n); // (tim46, below)
static void NotePlayed(const char *token);
static void NoteSongCovers(const char *token, const PandoraSong *songs, int n);
static void ReadWebDates();
static void StartArt();

static PandoraStation *warmList = NULL;   // guarded by netLock
static int warmCount = -1;
static u64 warmTime = 0;
static volatile int listState = PANDORA_LIST_NONE; // tim46
static char listError[256];
static volatile int listTry = 0; // tim66: which round of signing in this is

static void Init()
{
	if(queueLock == LWP_MUTEX_NULL) LWP_MutexInit(&queueLock, false);
	if(netLock == LWP_MUTEX_NULL) LWP_MutexInit(&netLock, false);
	if(infoLock == LWP_MUTEX_NULL) LWP_MutexInit(&infoLock, false);
	PandoraSetTransportError(http_last_error);

	if(appPath[0])
	{
		char path[1100];
		snprintf(path, sizeof(path), "%s/pandora_stations.txt", appPath);
		PandoraSetStationDump(path);
	}
}

// Waits for the Wii's network like the radio stations do ("Initializing network...",
// with Cancel). GUI thread only. False if cancelled.
static bool WaitForNetwork()
{
	return InitializeNetwork(NOTSILENT);
}

static bool SignIn() // call with netLock held
{
	if(PandoraLoggedIn())
		return true;
	wiitls_clear_error();
	return PandoraLogin(WiiSettings.pandoraEmail, WiiSettings.pandoraPassword) == 0;
}

void PandoraSignOut()
{
	Init();
	LWP_MutexLock(netLock);
	PandoraLogout();
	PandoraWebForget();
	free(warmList);
	warmList = NULL;
	warmCount = -1;
	LWP_MutexUnlock(netLock);
	if(listState != PANDORA_LIST_WORKING)
		listState = PANDORA_LIST_NONE;
}

/****************************************************************************
 * Online browser
 ***************************************************************************/

bool PandoraIsFolder(const char *dir)
{
	return dir && strcmp(dir, PANDORA_FOLDER "/") == 0;
}

void PandoraAddRootFolder()
{
	BROWSERENTRY *e = AddEntryFiles();
	if(!e)
		return;
	e->file = mem2_strdup(PANDORA_FOLDER, MEM2_BROWSER);
	e->display = mem2_strdup(PANDORA_FOLDER, MEM2_BROWSER);
	if(!e->file || !e->display)
	{
		DeleteEntryFiles(e);
		return;
	}
	e->length = 0;
	e->type = TYPE_FOLDER;
	e->icon = ICON_FOLDER;
}

/****************************************************************************
 * Warm-up at launch (tim40)
 * When Pandora's email and password are saved, a thread signs in and reads
 * the station list as soon as WiiMC starts (once the Wii's network is up), so
 * that opening Pandora shows the stations at once. The list is used once: a
 * later visit to the Pandora folder reads it again, as before.
 ***************************************************************************/
static lwp_t warmThread = LWP_THREAD_NULL;
static volatile int netWanted = 0; // (tim40) Pandora needs the network now: signing in at launch, or starting a station
static u8 warmStack[48*1024] ATTRIBUTE_ALIGN(32);
static volatile bool warmBusy = false;
static volatile bool haveStations = false; // tim46: PutStations has a list
static void RememberNames(const PandoraStation *list, int n);

static void *WarmUpThread(void *arg)
{
	u64 t0 = gettime();
	bool nudged = false;
	while(!NetworkIsReady() && !ExitRequested && diff_sec(t0, gettime()) < 120)
	{
		if(!nudged && diff_sec(t0, gettime()) >= 60)
		{
			nudged = true;
			CheckMplayerNetwork(); // starts the network again if the Wii still has no address
		}
		usleep(250000);
	}
	if(ExitRequested || !NetworkIsReady())
	{
		if(!ExitRequested)
			StreamLogNote("Pandora warm-up: the Wii's network did not start in 2 minutes");
		snprintf(listError, sizeof(listError), "The Wii's network did not start.");
		listState = PANDORA_LIST_FAILED;
		warmBusy = false;
		return NULL;
	}
	int netSecs = (int)diff_sec(t0, gettime());
	u64 t1 = gettime();
	netWanted++; // the link watch looks after the connection meanwhile
	NetWatchStart();
	PandoraStation *list = NULL;
	int n = -1;
	LWP_MutexLock(netLock);
	for(listTry = 1; ; listTry++)
	{
		if(SignIn())
			n = PandoraGetStations(&list);
		// tim66: when the connection breaks, up to 4 rounds, for 3 minutes at the most (each has its
		// own three tries). On Dec 31 the first round ended in "Secure connection dropped" and the
		// next one, by hand, worked. Not after an answer from Pandora (a wrong password).
		if(n >= 0 || PandoraErrorCode() >= 0 || listTry >= 4 || ExitRequested || diff_sec(t1, gettime()) >= 180)
			break;
		StreamLogNote("Pandora: sign-in or station list failed after %d s (%s); trying again", (int)diff_sec(t1, gettime()), PandoraError());
		free(list);
		list = NULL;
		LWP_MutexUnlock(netLock);
		for(int i = 0; i < 30 && !ExitRequested; i++) // 3 s
			usleep(100000);
		LWP_MutexLock(netLock);
	}
	if(n > 0)
	{
		free(warmList);
		warmList = list;
		warmCount = n;
		warmTime = gettime();
		PutStations(list, n);
		RememberNames(list, n);
	}
	else
		free(list);
	char err[256];
	snprintf(err, sizeof(err), "%s", n == 0 ? "This Pandora account has no stations." : PandoraError());
	LWP_MutexUnlock(netLock);
	netWanted--;
	if(n > 0)
		StreamLogNote("Pandora: network ready after %d s; signed in and got %d stations in %d s more",
			netSecs, n, (int)diff_sec(t1, gettime()));
	else
		StreamLogNote("Pandora: network ready after %d s; sign-in or station list failed after %d s (%s)",
			netSecs, (int)diff_sec(t1, gettime()), err);
	if(n > 0)
	{
		listState = PANDORA_LIST_READY;
		StartArt();
		ReadWebDates(); // when each station was last played on any device
	}
	else if(!haveStations) // (a list from before stays in use)
	{
		snprintf(listError, sizeof(listError), "%s", err);
		listState = PANDORA_LIST_FAILED;
	}
	else
		listState = PANDORA_LIST_READY;
	warmBusy = false;
	return NULL;
}

// for the link watch (netwatch.cpp): Pandora needs the network although no song is loaded
bool PandoraNetWanted()
{
	return netWanted > 0;
}

void PandoraWarmUp()
{
	if(warmThread == LWP_THREAD_NULL)
		PandoraListStart(false);
}

// tim46: the same thread serves the Pandora page: sign in and read the stations in the
// background. again: also when there is a list already (it stays in use meanwhile).
static void LocksInit(); // (below)
void PandoraListStart(bool again)
{
	Init();
	LocksInit();
	if(!WiiSettings.pandoraEmail[0] || !WiiSettings.pandoraPassword[0] || warmBusy || ExitRequested)
		return;
	if(listState == PANDORA_LIST_READY && !again)
		return;
	if(warmThread != LWP_THREAD_NULL)
		LWP_JoinThread(warmThread, NULL); // it has finished (warmBusy is off)
	warmBusy = true;
	listTry = 0;
	if(listState != PANDORA_LIST_READY)
		listState = PANDORA_LIST_WORKING;
	if(LWP_CreateThread(&warmThread, WarmUpThread, NULL, warmStack, sizeof(warmStack), 40) < 0)
	{
		warmThread = LWP_THREAD_NULL;
		warmBusy = false;
		if(listState == PANDORA_LIST_WORKING)
		{
			snprintf(listError, sizeof(listError), "Out of memory");
			listState = PANDORA_LIST_FAILED;
		}
	}
}

int PandoraListTry()
{
	return listState == PANDORA_LIST_WORKING ? listTry : 0;
}

int PandoraListState(char *err, int size)
{
	if(err)
		snprintf(err, size, "%s", listError);
	return listState;
}

// tim44: station names by token, from the last station list read (for streamlog.txt only)
static char nameTok[120][64];
static char nameStr[120][64];
static int nameCount = 0;

static void RememberNames(const PandoraStation *list, int n)
{
	nameCount = 0;
	for(int i = 0; i < n && nameCount < 120; i++, nameCount++)
	{
		snprintf(nameTok[nameCount], 64, "%s", list[i].token);
		snprintf(nameStr[nameCount], 64, "%s", list[i].name);
	}
}

static const char *NameOf(const char *token)
{
	for(int i = 0; i < nameCount; i++)
		if(strcmp(nameTok[i], token) == 0)
			return nameStr[i];
	return token;
}

int PandoraAddStations()
{
	Init();

	if(!WiiSettings.pandoraEmail[0] || !WiiSettings.pandoraPassword[0])
	{
		ErrorPrompt("Enter your Pandora email and password in Settings > Online Media first.");
		return -1;
	}

	// notes in streamlog.txt: how long each step of opening Pandora took (tim32)
	bool netWasUp = NetworkIsReady();
	u64 t0 = gettime();
	if(!WaitForNetwork())
	{
		StreamLogNote("Pandora: the Wii's network did not start in %d s (cancelled or failed)", (int)diff_sec(t0, gettime()));
		return -1;
	}
	if(!netWasUp)
		StreamLogNote("Pandora: the Wii's network took %d s to start", (int)diff_sec(t0, gettime()));

	ShowAction("Signing in to Pandora...");
	PandoraStation *list = NULL;
	int n = -1;
	t0 = gettime();

	LWP_MutexLock(netLock); // (waits here if the warm-up is still signing in)
	bool warm = false;
	if(warmCount > 0 && warmList && diff_sec(warmTime, gettime()) < 30*60)
	{
		list = warmList; // from the warm-up at launch: used once
		n = warmCount;
		warm = true;
	}
	else
		free(warmList);
	warmList = NULL;
	warmCount = -1;
	if(!warm && SignIn())
		n = PandoraGetStations(&list);
	char err[256];
	snprintf(err, sizeof(err), "%s", PandoraError());
	LWP_MutexUnlock(netLock);
	CancelAction();

	if(n < 0)
	{
		StreamLogNote("Pandora: sign-in or station list failed after %d s: %s", (int)diff_sec(t0, gettime()), err);
		ErrorPrompt(err);
		return -1;
	}
	if(warm)
		StreamLogNote("Pandora: station list from the warm-up at launch (waited %d s)", (int)diff_sec(t0, gettime()));
	else if(diff_sec(t0, gettime()) >= 10)
		StreamLogNote("Pandora: sign-in and station list took %d s", (int)diff_sec(t0, gettime()));

	// most recently played first, like the Pandora app
	PandoraOrderStations(list, n, WiiSettings.pandoraRecent);
	RememberNames(list, n);

	for(int i = 0; i < n; i++)
	{
		BROWSERENTRY *e = AddEntryFiles();
		if(!e)
			break;
		char file[128];
		snprintf(file, sizeof(file), PANDORA_PREFIX "%s", list[i].token);
		e->file = mem2_strdup(file, MEM2_BROWSER);
		e->display = mem2_strdup(list[i].name, MEM2_BROWSER);
		if(!e->file || !e->display)
		{
			DeleteEntryFiles(e);
			break;
		}
		e->length = 0;
		e->type = TYPE_FILE;
		e->isStream = true;
		e->icon = ICON_NONE;
	}
	free(list);
	return n;
}

/****************************************************************************
 * Playback
 ***************************************************************************/

static char curPath[1100];                // loadedFile for the current song: its address, or its file
static u64 curStart = 0;                  // when the current song was set

// sets loadedFile too: to file (the song downloaded to the card) or, when file is NULL, the song's address
static void KeepCover(); // (below)

static void NoteCurrentPlayed(const PandoraSong *s, const char *file) // call with infoLock held
{
	if(!played)
		played = (PlayedSong *)mem2_calloc(PLAYED_MAX, sizeof(PlayedSong), MEM2_OTHER);
	if(!played)
		return;
	u64 now = gettime();
	int slot = -1, oldest = 0;
	for(int i = 0; i < PLAYED_MAX; i++)
	{
		// the song before: its cover, and was it listened to?
		if(played[i].at && haveCurrent && strcmp(played[i].song.trackToken, current.trackToken) == 0
			&& strcmp(current.trackToken, s->trackToken) != 0)
		{
			if(curCover[0])
				snprintf(played[i].cover, sizeof(played[i].cover), "%s", curCover);
			int half = current.length > 0 && current.length < 120 ? current.length / 2 : 60;
			played[i].skipped = (int)diff_sec(curStart, now) < half;
		}
		if(played[i].at && strcmp(played[i].song.trackToken, s->trackToken) == 0)
			slot = i;
		if(played[i].at < played[oldest].at)
			oldest = i; // (a free entry has 0)
	}
	if(!file || !file[0] || !s->trackToken[0])
		return;
	if(slot < 0)
	{
		slot = oldest;
		memset(&played[slot], 0, sizeof(PlayedSong));
		played[slot].song = *s;
		snprintf(played[slot].file, sizeof(played[slot].file), "%s", file);
	}
	played[slot].at = now;
}

static void ForgetPlayed(const char *station)
{
	LWP_MutexLock(infoLock);
	if(played && strcmp(playedStation, station) != 0)
		memset(played, 0, sizeof(PlayedSong) * PLAYED_MAX);
	snprintf(playedStation, sizeof(playedStation), "%s", station);
	owedSteps = 0;
	LWP_MutexUnlock(infoLock);
}

// the cover of a song that was played before, "" if none is known
static void PlayedCover(const char *token, char *out, int size)
{
	out[0] = 0;
	LWP_MutexLock(infoLock);
	for(int i = 0; played && token[0] && i < PLAYED_MAX; i++)
		if(played[i].at && strcmp(played[i].song.trackToken, token) == 0)
			snprintf(out, size, "%s", played[i].cover);
	LWP_MutexUnlock(infoLock);
}

// a song to play again: the one heard longest ago; skipped ones, and the one that has just
// ended, only when there is no other
static bool PlayAgain(PandoraSong *s, char *file, int size, int *minutes)
{
	bool found = false;
	while(!found)
	{
		LWP_MutexLock(infoLock);
		int best = -1, bestRank = 0;
		for(int i = 0; played && i < PLAYED_MAX; i++)
		{
			if(!played[i].at)
				continue;
			int rank = strcmp(played[i].song.trackToken, current.trackToken) == 0 ? 2 : played[i].skipped ? 1 : 0;
			if(best < 0 || rank < bestRank || (rank == bestRank && played[i].at < played[best].at))
			{
				best = i;
				bestRank = rank;
			}
		}
		if(best < 0)
		{
			LWP_MutexUnlock(infoLock);
			return false;
		}
		*s = played[best].song;
		snprintf(file, size, "%s", played[best].file);
		*minutes = (int)(diff_sec(played[best].at, gettime()) / 60);
		LWP_MutexUnlock(infoLock);
		struct stat st;
		found = stat(file, &st) == 0 && st.st_size > 0;
		if(!found)
		{
			LWP_MutexLock(infoLock);
			if(strcmp(played[best].file, file) == 0)
				played[best].at = 0;
			LWP_MutexUnlock(infoLock);
		}
	}
	return true;
}

static void SetCurrent(const PandoraSong *s, const char *file)
{
	KeepCover();
	LWP_MutexLock(infoLock);
	NoteCurrentPlayed(s, file);
	if(current.trackToken[0] && strcmp(current.trackToken, s->trackToken) != 0)
	{
		previous = current; // tim46: "Just played" on the Pandora page
		snprintf(prevCover, sizeof(prevCover), "%s", curCover);
		curCover[0] = 0;
	}
	snprintf(playingToken, sizeof(playingToken), "%s", stationToken);
	current = *s;
	haveCurrent = true;
	snprintf(curPath, sizeof(curPath), "%s", file ? file : s->audioUrl);
	curStart = gettime();
	snprintf(loadedFile, 1024, "%s", curPath);
	snprintf(loadedFileDisplay, 128, "%.60s - %.60s", s->artist, s->title);
	LWP_MutexUnlock(infoLock);
	NotePlayed(stationToken);
}

// next block of songs for the station; call with netLock held
// tim38: every request for more songs goes through here, and each one is noted in
// streamlog.txt with how many songs came back, or Pandora's exact refusal (code and message),
// and how many requests were made in the hour before. Pandora is known to refuse with code
// 1039 ("too many requests for a new playlist") at some rate it does not publish.
static bool HopSoon(); // (tim64, below)
static volatile bool pandoraOut = false; // tim64: Pandora did not answer the last time it was asked for songs
static u64 listTimes[64];
static int listCount = 0;
static int GetSongListFor(const char *token, PandoraSong **songs, const char *forName)
{
	*songs = NULL;
	u64 now = gettime();
	int lastHour = 1;
	for(int i = 0; i < listCount && i < 64; i++)
		if(diff_sec(listTimes[i], now) < 3600)
			lastHour++;
	listTimes[listCount++ % 64] = now;
	if(!SignIn())
	{
		StreamLogNote("Pandora song list: not signed in (%s)", PandoraError());
		pandoraOut = PandoraErrorCode() < 0;
		return -1;
	}
	int n = PandoraGetPlaylist(token, songs);
	pandoraOut = n < 0 && PandoraErrorCode() < 0;
	char forWhom[100] = "";
	if(forName)
		snprintf(forWhom, sizeof(forWhom), " for \"%.60s\" (getting it ready)", forName);
	if(n > 0)
		NoteSongCovers(token, *songs, n);
	if(n > 0)
		StreamLogNote("Pandora song list%s: %d songs (request %d in the last hour)", forWhom, n, lastHour);
	else if(PandoraErrorCode() >= 0)
		StreamLogNote("Pandora song list%s REFUSED: code %d, \"%s\" (request %d in the last hour)",
			forWhom, PandoraErrorCode(), PandoraError(), lastHour);
	else
		StreamLogNote("Pandora song list%s: no answer (%s) (request %d in the last hour)", forWhom, PandoraError(), lastHour);
	return n;
}

static int GetSongList(PandoraSong **songs)
{
	return GetSongListFor(stationToken, songs, NULL);
}

// tim57: the station that is starting, for the box that shows its progress (PandoraStartStatus)
static volatile int startPhase = PANDORA_START_NONE, startCancel = 0, startKept = 0, startListSecs = -1, startTries = 0;
static volatile u32 startHave = 0, startTotal = 0; // the first song's download
static u64 startPhaseAt = 0;
static char startName[96] = "", startTok[512] = ""; // startTok: its first song
static void StartPhase(int phase)
{
	startPhaseAt = gettime();
	startPhase = phase;
}

// tim59: moves the queue on by the songs the player has moved on. The player does not wait for
// netLock, which the download thread holds while it asks Pandora for songs (over a bad
// connection that takes a minute and more). Call with netLock held.
static void Settle()
{
	LWP_MutexLock(queueLock);
	LWP_MutexLock(infoLock);
	int n = owedSteps;
	owedSteps = 0;
	LWP_MutexUnlock(infoLock);
	queuePos += n;
	if(queuePos > queueCount)
		queuePos = queueCount;
	LWP_MutexUnlock(queueLock);
}

// tim62: the song due and those after it, whatever the network is doing; returns how many there are
// (out may be NULL). Call without queueLock and infoLock held.
static int LookAhead(PandoraSong *out, int max)
{
	int n = 0;
	LWP_MutexLock(queueLock);
	LWP_MutexLock(infoLock);
	int at = queuePos + owedSteps;
	LWP_MutexUnlock(infoLock);
	for(; queue && at < queueCount && n < max; at++, n++)
		if(out)
			out[n] = queue[at];
	LWP_MutexUnlock(queueLock);
	return n;
}

static bool FetchSongs()
{
	PandoraSong *songs = NULL;
	int n = -1;
	for(int attempt = 0; attempt < 3 && n < 0 && !startCancel; attempt++)
	{
		n = GetSongList(&songs);
		if(n < 0 && PandoraErrorCode() == 1039)
			break; // asking again at once would only make it worse
	}
	if(n <= 0)
		return false;
	SetQueue(songs, n);
	return true;
}

/****************************************************************************
 * Songs fetched ahead (tim33; several songs, and their covers, since tim35;
 * the first song too since tim36). While Pandora
 * plays, a download thread keeps the next PF_AHEAD songs and their covers
 * ready in <app folder>/pandora_cache, and each is then played from the card,
 * so gaps in the connection are not heard. The thread also fetches the cover
 * of the song that is playing: the screensaver only reads covers from the
 * card and never waits on the network.
 * Files are named p<n>.mp3 (.aac for AAC songs) and p<n>.jpg. Only files this
 * code made are ever removed, and nothing outside that folder is touched.
 ***************************************************************************/

#define PF_AHEAD 12 // songs kept ready beyond the one that is playing (about an hour; was 3)
#define PF_SLOTS 16 // must be at least PF_AHEAD + 2

enum { PF_NONE, PF_BUSY, PF_DONE, PF_FAILED };

typedef struct
{
	char token[512];   // the song's trackToken; "" = slot free
	char song[1100];   // its file on the card
	char cover[1100];  // its cover on the card
	int songState, coverState;
	int coverRounds;   // tim73: rounds of trying to get the cover that failed
	u64 coverAgain;    // and when the next one may start
	int songRounds;    // rounds of trying to download the song that failed
	u32 partial;       // (tim59) how much of it those rounds brought: the next one goes on from there
	float seconds;     // how long the song's download took
} PfSlot;

static lwp_t pfThread = LWP_THREAD_NULL;
static u8 pfStack[64*1024] ATTRIBUTE_ALIGN(32);
static mutex_t pfLock = LWP_MUTEX_NULL;   // guards pfSlots and pfGen
static PfSlot pfSlots[PF_SLOTS];
static int pfGen = 0;                     // goes up when a station starts: work begun before that is dropped
static volatile int pfAbort = 0;
// tim71: shuffle goes on to another channel while a song of the old one is coming in: that song is finished
// and kept for its channel, if that takes no longer than this; otherwise it is thrown away as before (on Jan 1
// 24 songs were, 51 MB, one of them at 4846 of 4873 kB)
#define FINISH_SECS 90
#define COVER_ROUNDS 8 // tim73: a cover that did not arrive is asked for again, every 20 s at first, up to this often
static volatile int pfInSong = 0;         // FetchSong is running
static volatile u32 pfFinishBy = 0;       // the second by which that song has to be there; 0 = nothing of the kind
void PandoraFinishCheck() // (link watch, every few seconds; FetchSong between two tries)
{
	u32 by = pfFinishBy;
	if(by && pfInSong && (int)((u32)ticks_to_secs(gettime()) - by) >= 0)
		pfAbort = 1;
}
static volatile int pfStarting = 0;      // a station is starting: its first song is wanted on the card
static int pfCounter = 0;
static void SaveKept(); // (tim40, below; download thread only)
static volatile int stationGen = -1; // (tim44) pfGen when the playing station was set; SaveKept waits for it
static mutex_t saveLock = LWP_MUTEX_NULL; // (tim40) the station files

static mutex_t readyLock = LWP_MUTEX_NULL; // (tim57) the table of stations with songs on the card
static volatile int readyDirty = 1;        // the table is to be read again
// (GUI thread, when the station list is first asked for: before any thread that uses them)
static void LocksInit()
{
	if(saveLock == LWP_MUTEX_NULL) LWP_MutexInit(&saveLock, false);
	if(readyLock == LWP_MUTEX_NULL) LWP_MutexInit(&readyLock, false);
}
static void StationFile(const char *dir, const char *token, char *out, size_t size);
static void MigrateLegacy(const char *dir);
static bool PrepareStation(int gen, const char *dir); // (tim44, below)
// (tim44) songs are kept for this many of the stations played most recently. tim63: 48, was 10: channel
// shuffle goes round all of them, and a station has up to 13 songs of about 4 MB, so 2.5 GB at the most.
#define KEEP_STATIONS 48
static bool PrepareNext(int gen, const char *dir); // (tim63, below) channel shuffle

// tim66: the station the user has picked while something is playing: the download thread gets its
// first song on the card, and only then is the music changed (PandoraFetchFirst)
enum { WANT_NONE, WANT_ASKED, WANT_BUSY, WANT_DONE, WANT_FAILED };
static volatile int wantState = WANT_NONE, wantId = 0;
static char wantTok[64] = "", wantName[96] = "";
static PandoraSong *wantMore = NULL; // the other songs Pandora sent with it
static int wantMoreN = 0;
static void FetchWanted(const char *dir);
static void KeepForChannel(const char *dir, const char *token, const PandoraSong *s, const char *song); // (tim71)
static volatile int saveWanted = 0; // other threads: ask the download thread to rewrite saved.txt

static bool CacheDir(char *dir, size_t size)
{
	if(!appPath[0])
		return false;
	snprintf(dir, size, "%s/pandora_cache", appPath);
	mkdir(dir, 0777);
	return true;
}

static PfSlot *FindSlot(const char *token) // call with pfLock held
{
	if(!token[0])
		return NULL;
	for(int i = 0; i < PF_SLOTS; i++)
		if(strcmp(pfSlots[i].token, token) == 0)
			return &pfSlots[i];
	return NULL;
}

// the number n of a file p<n>.<ext> of ours, or -1
static int FileNum(const char *path)
{
	const char *b = strrchr(path, '/');
	b = b ? b + 1 : path;
	int num; char tail[8];
	if(sscanf(b, "p%d.%7s", &num, tail) != 2)
		return -1;
	return num;
}

// Removes the files in our folder that nothing refers to any more (only p<number>.mp3/.aac/.jpg).
// tim44: kept are the files of the slots (the station playing) and the files listed for each
// station kept (st_<station>.txt: the station playing and the KEEP_STATIONS played most
// recently); the lists of other stations are removed, and with them their songs.
static void CleanCache()
{
	char dir[1100];
	if(!CacheDir(dir, sizeof(dir)))
		return;
	MigrateLegacy(dir);
	int cap = 8192, nKeep = 0;
	int *keep = (int *)malloc(sizeof(int) * cap);
	if(!keep)
		return; // never remove anything when unsure what is kept

	LWP_MutexLock(pfLock);
	for(int i = 0; i < PF_SLOTS; i++)
	{
		if(!pfSlots[i].token[0])
			continue;
		keep[nKeep++] = FileNum(pfSlots[i].song);
		keep[nKeep++] = FileNum(pfSlots[i].cover);
	}
	LWP_MutexUnlock(pfLock);
	LWP_MutexLock(infoLock);
	keep[nKeep++] = FileNum(curCover);  // tim46: shown on the Pandora page
	keep[nKeep++] = FileNum(prevCover);
	for(int i = 0; played && i < PLAYED_MAX; i++) // tim59: may be played again
	{
		if(!played[i].at)
			continue;
		keep[nKeep++] = FileNum(played[i].file);
		keep[nKeep++] = FileNum(played[i].cover);
	}
	LWP_MutexUnlock(infoLock);

	// the stations whose lists are kept
	static char keepFiles[KEEP_STATIONS + 1][80]; // their names in the folder, with a / in front
	static char recent[1024], cur[64];
	int nFiles = 0;
	LWP_MutexLock(netLock);
	snprintf(cur, sizeof(cur), "%s", stationToken);
	LWP_MutexUnlock(netLock);
	if(cur[0])
		StationFile("", cur, keepFiles[nFiles++], sizeof(keepFiles[0]));
	snprintf(recent, sizeof(recent), "%s", WiiSettings.pandoraRecent);
	char *save = NULL;
	for(char *tok = strtok_r(recent, ",", &save); tok && nFiles < KEEP_STATIONS + 1; tok = strtok_r(NULL, ",", &save))
		if(strcmp(tok, cur) != 0)
			StationFile("", tok, keepFiles[nFiles++], sizeof(keepFiles[0]));
	// tim63: the list of recent stations is saved with the settings, not at every shuffle: after a
	// power-off it does not know the last ones. Other stations stay too while there is room.
	int room = KEEP_STATIONS + 1 - nFiles;

	static char full[1400], line[3200];
	DIR *d = opendir(dir);
	if(!d)
	{
		free(keep);
		return;
	}
	struct dirent *e;
	LWP_MutexLock(saveLock);
	while((e = readdir(d)) != NULL)
	{
		if(strncmp(e->d_name, "st_", 3) != 0)
			continue;
		snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
		bool wanted = false;
		for(int i = 0; i < nFiles && !wanted; i++)
			wanted = strcmp(e->d_name, keepFiles[i] + 1) == 0;
		if(!wanted && room > 0)
		{
			room--;
			wanted = true;
		}
		if(!wanted)
		{
			remove(full);
			continue;
		}
		FILE *f = fopen(full, "rb");
		if(!f)
			continue;
		while(fgets(line, sizeof(line), f))
		{
			if(strncmp(line, "song\t", 5) != 0)
				continue;
			char *song = line + 5;
			char *tab = strchr(song, '\t');
			if(!tab)
				continue;
			*tab = 0;
			char *cover = tab + 1;
			char *tab2 = strchr(cover, '\t');
			if(tab2)
				*tab2 = 0;
			if(nKeep + 2 > cap)
			{
				int *k2 = (int *)realloc(keep, sizeof(int) * cap * 2);
				if(!k2)
				{
					fclose(f);
					LWP_MutexUnlock(saveLock);
					closedir(d);
					free(keep);
					return;
				}
				keep = k2;
				cap *= 2;
			}
			keep[nKeep++] = FileNum(song);
			keep[nKeep++] = FileNum(cover);
		}
		fclose(f);
	}
	LWP_MutexUnlock(saveLock);
	rewinddir(d);
	while((e = readdir(d)) != NULL)
	{
		int num; char tail[8];
		if(sscanf(e->d_name, "p%d.%7s", &num, tail) != 2 || (strcasecmp(tail, "mp3") != 0
				&& strcasecmp(tail, "aac") != 0 && strcasecmp(tail, "jpg") != 0))
			continue;
		if(num > pfCounter)
			pfCounter = num; // (tim40) new files never take the name of one kept from before
		bool wanted = false;
		for(int i = 0; i < nKeep && !wanted; i++)
			wanted = keep[i] == num;
		if(!wanted)
		{
			snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
			remove(full);
		}
	}
	closedir(d);
	free(keep);
	readyDirty = 1;
}

/****************************************************************************
 * tim57: which stations have songs on the card. Those start at once, and the
 * stations page marks them with a tick. Tim (Dec 28): "indicate how long one
 * should expect based on ... what was already previously loaded for that
 * specific channel vs what still needs to be loaded".
 ***************************************************************************/
#define READY_MAX (KEEP_STATIONS + 6)
typedef struct { char token[64]; int n; } ReadyEntry;
static ReadyEntry readyTab[READY_MAX];
static int readyCount = 0;
static void ReadyChanged(); // (below: the stations page reads its tiles again)

// reads every station's list in the cache folder and looks for its songs' files: for a background
// thread. tim63: the folder is read once and the numbers of its files noted; with 48 stations kept
// there can be 600 songs, and asking for each file by name reads through the folder every time.
#define READY_NUMS 65536
static void ReadyScan()
{
	static ReadyEntry found[READY_MAX];
	static char full[1400], line[3200];
	char dir[1100];
	if(saveLock == LWP_MUTEX_NULL || readyLock == LWP_MUTEX_NULL || !CacheDir(dir, sizeof(dir)))
		return;
	DIR *d = opendir(dir);
	if(!d)
		return;
	int n = 0;
	struct dirent *e;
	u8 *there = (u8 *)calloc(READY_NUMS / 8, 1); // (without it each file is asked for by name)
	while(there && (e = readdir(d)) != NULL)
	{
		int num = FileNum(e->d_name);
		if(num >= 0 && num < READY_NUMS)
			there[num / 8] |= 1 << (num % 8);
	}
	if(there)
		rewinddir(d);
	while((e = readdir(d)) != NULL && n < READY_MAX)
	{
		if(strncmp(e->d_name, "st_", 3) != 0)
			continue;
		snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
		ReadyEntry *r = &found[n];
		r->token[0] = 0;
		r->n = 0;
		LWP_MutexLock(saveLock);
		FILE *f = fopen(full, "rb");
		while(f && fgets(line, sizeof(line), f))
		{
			char *end = strpbrk(line, "\r\n");
			if(end) *end = 0;
			if(strncmp(line, "station\t", 8) == 0)
			{
				snprintf(r->token, sizeof(r->token), "%s", line + 8);
				continue;
			}
			if(strncmp(line, "song\t", 5) != 0)
				continue;
			char *song = line + 5;
			char *tab = strchr(song, '\t');
			if(tab) *tab = 0;
			struct stat sb;
			int num = FileNum(song);
			if(there && num >= 0 && num < READY_NUMS)
				r->n += (there[num / 8] >> (num % 8)) & 1;
			else if(song[0] && stat(song, &sb) == 0 && sb.st_size >= 16*1024) // (as LoadKept)
				r->n++;
		}
		if(f)
			fclose(f);
		LWP_MutexUnlock(saveLock);
		if(r->token[0] && r->n > 0)
			n++;
	}
	closedir(d);
	free(there);

	LWP_MutexLock(readyLock);
	bool changed = n != readyCount; // (only whether a station has songs matters to the page)
	for(int i = 0; i < n && !changed; i++)
	{
		bool had = false;
		for(int j = 0; j < readyCount && !had; j++)
			had = strcmp(found[i].token, readyTab[j].token) == 0;
		changed = !had;
	}
	memcpy(readyTab, found, sizeof(ReadyEntry) * n);
	readyCount = n;
	LWP_MutexUnlock(readyLock);
	if(changed)
		ReadyChanged();
}

int PandoraStationReady(const char *token)
{
	int n = 0;
	if(readyLock == LWP_MUTEX_NULL || !token)
		return 0;
	LWP_MutexLock(readyLock);
	for(int i = 0; i < readyCount; i++)
		if(strcmp(readyTab[i].token, token) == 0)
			n = readyTab[i].n;
	LWP_MutexUnlock(readyLock);
	return n;
}

// the song k places after the one due (k = 0: queue[queuePos]); asks Pandora for more songs
// when the queue is too short. Call with netLock held.
static bool PeekAhead(int k, PandoraSong *out)
{
	Settle();
	if(!queue || queueCount <= 0)
		return false;
	if(queuePos + k >= queueCount)
	{
		PandoraSong *songs = NULL;
		int n = GetSongList(&songs);
		if(n <= 0)
			return false;
		// the songs not yet played stay in front, so queuePos still points at the one due
		int keep = queueCount - queuePos;
		PandoraSong *q = (PandoraSong *)malloc(sizeof(PandoraSong) * (keep + n));
		if(!q)
		{
			free(songs);
			return false;
		}
		memcpy(q, &queue[queuePos], sizeof(PandoraSong) * keep);
		memcpy(&q[keep], songs, sizeof(PandoraSong) * n);
		free(songs);
		SetQueue(q, keep + n);
	}
	if(queuePos + k >= queueCount)
		return false;
	*out = queue[queuePos + k];
	return true;
}

// downloads s into path, trying for up to 5 minutes; each try carries on where the last stopped
// tim59: *part is how much of the file is there already, from an earlier round (0 = none), and
// on failure how much there is now. A second round used to begin again from nothing: on Dec 28 a
// song given up at 3098 of 3305 kB started over.
// (tim70 tried gentler downloads, paced and with a small receive window: on Jan 1 neither got more through
// between two stalls than full speed on a bad connection, and both took twice as long)
static bool FetchSong(const PandoraSong *s, const char *path, float *seconds, u32 *part)
{
	FILE *f = *part ? fopen(path, "r+b") : NULL;
	if(!f)
	{
		*part = 0;
		f = fopen(path, "wb");
	}
	if(!f)
	{
		StreamLogNote("download: couldn't create %s on the card", path);
		return false;
	}
	u64 t0 = gettime();
	u32 have = *part, total = 0;
	int tries = 0;
	bool ok = false;
	pfFinishBy = 0; // (left by a change of channel in the very moment the song before was done)
	pfInSong = 1;
	if(have)
		StreamLogNote("download: going on from %u kB: \"%s - %s\"", have/1024, s->artist, s->title);
	// tim57: the box on the screen follows the download of a starting station's first song
	bool live = (pfStarting || wantState == WANT_BUSY) && startTok[0] && strcmp(s->trackToken, startTok) == 0;
	u32 tryKb = 0;
	float trySecs = 0;
	// (the connection can drop for minutes at a time: a few seconds apart at first, then every 15 s)
	while(!pfAbort && !ExitRequested && (tries == 0 || diff_sec(t0, gettime()) < 300))
	{
		tries++;
		if(live)
			startTries = tries;
		u32 t = 0;
		u32 before = have;
		u64 tryStart = gettime();
		int r = http_download_part_live(s->audioUrl, f, have, &t, &pfAbort, live ? &startHave : NULL, live ? &startTotal : NULL);
		if(t) total = t;
		if(r >= 0) // (less than before when the server sent the whole file again)
			have = r;
		tryKb = have > before ? (have - before) / 1024 : 0;
		trySecs = diff_msec(tryStart, gettime()) / 1000.0f;
		if(total && have >= total)
		{
			ok = true;
			break;
		}
		PandoraFinishCheck();
		if(pfAbort || ExitRequested)
			break;
		char reason[100], net[160];
		snprintf(reason, sizeof(reason), "%s", http_last_error());
		int down = NetWatchDownSecs();
		if(down > 0) // (tim70: the link watch knows already; the check takes up to 12 s when nothing answers)
			snprintf(net, sizeof(net), "router: not answering for %d s (link watch)", down);
		else
			http_net_check(net, sizeof(net));
		StreamLogNote("download: try %d stopped at %u of %u kB (%s); %s [%u kB in %.1f s]", tries, have/1024, total/1024,
			reason, net, tryKb, trySecs);
		// tim70: the next try comes as soon as the router answers again. It used to come after 3 s, and from the
		// third try on after 15 s, whatever the connection was doing; on a bad day the connection is only there for
		// half a minute at a time, and tries were made into the gaps.
		int pause = tries < 3 ? 30 : 150; // tenths of a second
		for(int i = 0; i < pause && !pfAbort && !ExitRequested && NetWatchDownSecs() == 0; i++)
			usleep(100000);
		for(int i = 0; i < 900 && !pfAbort && !ExitRequested && (NetWatchDownSecs() > 0 || !NetworkIsReady()); i++)
		{
			usleep(100000);
			PandoraFinishCheck();
		}
	}
	pfInSong = 0;
	pfFinishBy = 0;
	fclose(f);
	*seconds = diff_msec(t0, gettime()) / 1000.0f;
	if(ok)
		StreamLogNote("download: song ready, %u kB in %.1f s (%d tr%s): \"%s - %s\" [%u kB in %.1f s]",
			total/1024, *seconds, tries, tries == 1 ? "y" : "ies", s->artist, s->title, tryKb, trySecs);
	else
	{
		StreamLogNote("download: gave up after %.1f s, %u of %u kB%s: \"%s - %s\" [%u kB in %.1f s]", *seconds,
			have/1024, total/1024, (pfAbort || ExitRequested) ? " (no longer needed)" : "", s->artist, s->title,
			tryKb, trySecs);
		if(pfAbort || ExitRequested)
		{
			remove(path);
			have = 0;
		}
	}
	*part = have;
	return ok;
}

// downloads the cover of s into path: 2 tries
static bool FetchCover(const PandoraSong *s, const char *path)
{
	for(int tries = 1; tries <= 2 && !pfAbort && !ExitRequested; tries++)
	{
		FILE *f = fopen(path, "wb");
		if(!f)
			return false;
		u64 t0 = gettime();
		u32 total = 0;
		int r = http_download_part(s->coverArt, f, 0, &total, &pfAbort);
		fclose(f);
		float took = diff_msec(t0, gettime()) / 1000.0f;
		if(total && r >= (int)total)
		{
			StreamLogNote("cover ready: %u kB in %.1f s (try %d): \"%s\"", total/1024, took, tries, s->title);
			return true;
		}
		if(pfAbort || ExitRequested)
			break;
		StreamLogNote("cover FAILED: stopped at %d of %u kB after %.1f s (%s), try %d: \"%s\"", r < 0 ? 0 : r/1024,
			total/1024, took, http_last_error(), tries, s->title);
		for(int i = 0; i < 50 && !pfAbort && !ExitRequested; i++) // 5 s
			usleep(100000);
	}
	remove(path);
	return false;
}

static void *PrefetchThread(void *arg)
{
	// plan[0]: the song that is playing. plan[1]: the song due (queue[queuePos]) - the same song,
	// except while the player waits for the next one. plan[2..]: the songs after it.
	static PandoraSong plan[PF_AHEAD + 2];
	static char playing[1100], cleanedFor[512], dir[1100], path[1100];
	static char planStation[64]; // tim71: the station the plan is for
	u64 pandoraFailed = 0;
	int pandoraWait = 30;

	while(!ExitRequested)
	{
		usleep(300000);
		if(saveWanted)
		{
			saveWanted = 0;
			SaveKept();
		}
		if(wantState == WANT_ASKED && CacheDir(dir, sizeof(dir)))
		{
			FetchWanted(dir);
			continue;
		}

		LWP_MutexLock(pfLock);
		int gen = pfGen;
		LWP_MutexUnlock(pfLock);

		// what is wanted
		int n = 1;
		// after a failed request for more songs: ask again in 30 s when Pandora didn't answer,
		// in 10 minutes when Pandora answered with a refusal (it may limit how often songs are asked for)
		bool asked = pandoraFailed == 0 || (!HopSoon() && diff_sec(pandoraFailed, gettime()) >= (u32)pandoraWait);
		LWP_MutexLock(netLock);
		if(stationGen != gen)
		{
			// tim55: a station is being set up: the list of songs is still the old station's, and
			// the slots are filling with the new one's. Going on here threw the new station's
			// songs out of their slots (Dec 27: the switch to Eivor Radio found its first song's
			// file gone from the table, and nothing played) and "downloaded" kept songs, which
			// have no address any more.
			LWP_MutexUnlock(netLock);
			continue;
		}
		snprintf(planStation, sizeof(planStation), "%s", stationToken);
		LWP_MutexLock(infoLock);
		bool have = haveCurrent;
		plan[0] = current;
		snprintf(playing, sizeof(playing), "%s", curPath);
		bool settled = diff_sec(curStart, gettime()) >= 4; // the song has had a moment to get going
		LWP_MutexUnlock(infoLock);
		bool starting = pfStarting != 0; // (tim36) the first song of a station is waited for
		bool pandoraPlaying = have && strcmp(loadedFile, playing) == 0;
		if(!pandoraPlaying)
		{
			memset(&plan[0], 0, sizeof(PandoraSong)); // nothing of Pandora's is playing
			settled = false;
		}
		if(pandoraPlaying || starting) // only while a Pandora song is loaded or wanted
		{
			have = true;
			int ahead = (settled && asked) ? PF_AHEAD : 0;
			Settle();
			for(int k = 0; k <= ahead; k++)
			{
				if(!asked && queuePos + k >= queueCount)
					break; // (tim59) even the due song may have to be asked for, while an old one plays
				if(!PeekAhead(k, &plan[n]))
				{
					if(k > 0 || queuePos >= queueCount)
					{
						pandoraFailed = gettime();
						pandoraWait = PandoraErrorCode() >= 0 ? 600 : 30;
					}
					break;
				}
				if(asked)
					pandoraFailed = 0; // (tim64: only then. A song already in the list cleared it too, so the 30 s
				n++;                   // and 10 min of waiting never happened: Pandora was asked without a break)
			}
		}
		else
			have = false;
		LWP_MutexUnlock(netLock);
		if(!have || !CacheDir(dir, sizeof(dir)))
			continue;

		// tim63: channel shuffle: once a few songs of this channel are on the card, the next channel
		// comes before the rest of them
		if(WiiSettings.pandoraShuffle && settled && pandoraPlaying)
		{
			int done = 0;
			LWP_MutexLock(pfLock);
			for(int i = 1; i < n; i++)
			{
				PfSlot *sl = FindSlot(plan[i].trackToken);
				if(sl && sl->songState == PF_DONE)
					done++;
			}
			LWP_MutexUnlock(pfLock);
			if(done >= 3 && PrepareNext(gen, dir))
				continue;
		}

		// pick the next thing to download, most urgent first
		int job = -1;
		bool jobCover = false;
		u32 part = 0;
		PfSlot *slot = NULL;
		LWP_MutexLock(pfLock);
		if(gen != pfGen)
		{
			LWP_MutexUnlock(pfLock);
			continue;
		}
		// Forget the songs no longer wanted (CleanCache removes their files) - but only when the
		// whole list of wanted songs is known. tim35 did this with the short list it has in the
		// first 4 s of a song, which threw the songs ahead away at every song change: each was
		// downloaded twice, and for a while after each change there was no reserve.
		bool complete = n == PF_AHEAD + 2;
		for(int i = 0; i < PF_SLOTS && complete; i++)
		{
			bool wanted = false;
			for(int j = 0; j < n && !wanted; j++)
				wanted = strcmp(pfSlots[i].token, plan[j].trackToken) == 0;
			if(pfSlots[i].token[0] && !wanted)
				memset(&pfSlots[i], 0, sizeof(PfSlot));
		}
		int there = 0; // tim73: songs ahead that are on the card
		for(int i = 1; i < n; i++)
		{
			PfSlot *sl = FindSlot(plan[i].trackToken);
			if(sl && sl->songState == PF_DONE && strcmp(plan[i].trackToken, plan[0].trackToken) != 0)
				there++;
		}
		for(int round = 0, pass = 0; round < 2 && job < 0; pass + 1 < 2 * n ? pass++ : (pass = 0, round++))
		{
			// (round 1: what is left when everything else is there: covers that failed before)
			// order: the due song (when the player is waiting for it), the playing song's cover,
			// then each song ahead followed by its cover
			int i = pass == 0 ? 1 : pass == 1 ? 0 : pass / 2;
			bool cover = pass == 0 ? false : pass == 1 ? true : (pass % 2) == 1;
			if(i >= n || !plan[i].trackToken[0])
				continue;
			if(pass == 1 && !pandoraPlaying)
				continue;
			bool isPlaying = strcmp(plan[i].trackToken, plan[0].trackToken) == 0;
			if(!cover && isPlaying)
				continue; // the song that is playing needs no download
			PfSlot *s = FindSlot(plan[i].trackToken);
			if(!s)
			{
				for(int j = 0; j < PF_SLOTS && !s; j++)
					if(!pfSlots[j].token[0])
						s = &pfSlots[j];
				for(int j = 0; j < PF_SLOTS && !s; j++) // all in use: take one that is not on the list
				{
					bool wanted = false;
					for(int k = 0; k < n && !wanted; k++)
						wanted = strcmp(pfSlots[j].token, plan[k].trackToken) == 0;
					if(!wanted)
						s = &pfSlots[j];
				}
				if(!s)
					continue;
				memset(s, 0, sizeof(PfSlot));
				snprintf(s->token, sizeof(s->token), "%s", plan[i].trackToken);
			}
			if(cover)
			{
				if(s->coverState != PF_NONE || (!isPlaying && s->songState != PF_DONE))
					continue;
				// tim73: a cover that failed: after a while, and the songs come first. The one playing
				// needs only two of them on the card: it is looked at now
				if(s->coverRounds && ((s64)(gettime() - s->coverAgain) < 0 || (round == 0 && (!isPlaying || there < 2))))
					continue;
				if(isPlaying)
				{
					// tim59: a song played again: its cover is on the card already
					PlayedCover(plan[i].trackToken, s->cover, sizeof(s->cover));
					if(s->cover[0])
					{
						s->coverState = PF_DONE;
						continue;
					}
				}
				if(!plan[i].coverArt[0])
				{
					s->coverState = PF_FAILED; // Pandora sent no cover for this song
					continue;
				}
				snprintf(s->cover, sizeof(s->cover), "%s/p%d.jpg", dir, ++pfCounter);
				s->coverState = PF_BUSY;
			}
			else
			{
				if(s->songState != PF_NONE)
					continue;
				if(!plan[i].audioUrl[0])
				{
					s->songState = PF_FAILED; // tim55: a kept song without its file has no address to fetch it from
					continue;
				}
				if(!s->partial || !s->song[0])
				{
					s->partial = 0;
					snprintf(s->song, sizeof(s->song), "%s/p%d.%s", dir, ++pfCounter,
						strcmp(plan[i].format, "mp3") == 0 ? "mp3" : "aac");
				}
				part = s->partial;
				s->songState = PF_BUSY;
			}
			job = i;
			jobCover = cover;
			slot = s;
			snprintf(path, sizeof(path), "%s", cover ? s->cover : s->song);
		}
		pfAbort = 0;
		LWP_MutexUnlock(pfLock);

		if(job < 0)
		{
			// nothing to fetch. Once per song, when it is well under way (so the song before is
			// closed), remove the files nothing refers to any more.
			if(settled && strcmp(cleanedFor, plan[0].trackToken) != 0)
			{
				snprintf(cleanedFor, sizeof(cleanedFor), "%s", plan[0].trackToken);
				CleanCache();
				continue;
			}
			// tim44: this station's songs ahead are all on the card: get another station ready
			if(complete && settled && pandoraPlaying && !HopSoon())
				PrepareStation(gen, dir);
			continue;
		}

		float seconds = 0;
		bool ok = jobCover ? FetchCover(&plan[job], path) : FetchSong(&plan[job], path, &seconds, &part);

		bool pause = false;
		bool saveNow = false;
		bool keep = false;
		bool aborted = pfAbort != 0;
		LWP_MutexLock(pfLock);
		if(gen == pfGen && strcmp(slot->token, plan[job].trackToken) == 0)
		{
			if(jobCover)
			{
				// tim73: it was given up after one round (two tries), and the song went without its
				// cover for good. Now it is asked for again while the song is waiting or playing.
				if(!ok && !aborted)
				{
					slot->coverRounds++;
					slot->coverAgain = gettime() + secs_to_ticks(slot->coverRounds < 4 ? 20 : 60);
				}
				slot->coverState = ok ? PF_DONE : slot->coverRounds >= COVER_ROUNDS ? PF_FAILED : PF_NONE;
				if(!ok)
					slot->cover[0] = 0;
			}
			else if(ok)
			{
				slot->songState = PF_DONE;
				saveNow = true;
				slot->seconds = seconds;
			}
			else
			{
				// one more round later; after two failed rounds the song is passed over
				if(!aborted) // (tim66: not when it was stopped for something more urgent)
					slot->songRounds++;
				slot->partial = part;
				slot->songState = slot->songRounds >= 2 ? PF_FAILED : PF_NONE;
				pause = !aborted;
			}
		}
		else if(ok && !jobCover)
			keep = true; // another station started meanwhile (tim71: it was thrown away)
		else if(ok)
			remove(path);
		LWP_MutexUnlock(pfLock);
		if(keep)
			KeepForChannel(dir, planStation, &plan[job], path);
		if(saveNow)
			SaveKept();
		for(int i = 0; pause && i < 100 && !pfAbort && !ExitRequested; i++) // 10 s
			usleep(100000);
	}
	return NULL;
}

/****************************************************************************
 * Songs kept between sessions (tim40; one list per station since tim44)
 * The songs downloaded ahead that have not been played yet are listed in
 * <app folder>/pandora_cache/saved.txt, with what is needed to play them
 * (file, cover, artist, title...). When the same station is started again,
 * the first of them plays at once, before anything is asked of Pandora, and
 * the rest follow; new songs are fetched behind them. Songs of any other
 * station are dropped when a station starts. Like/Dislike may not register
 * for a song kept from an earlier day (Pandora's song references expire).
 ***************************************************************************/
// <cache>/st_<station>.txt (tim44; tim40 to tim43 kept one station, in saved.txt)
static void StationFile(const char *dir, const char *token, char *out, size_t size)
{
	char safe[64];
	int j = 0;
	for(int i = 0; token[i] && j < 60; i++)
	{
		char c = token[i];
		safe[j++] = (isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
	}
	safe[j] = 0;
	snprintf(out, size, "%s/st_%s.txt", dir, safe);
}

// tim40 to tim43's saved.txt (one station) becomes that station's list
static void MigrateLegacy(const char *dir)
{
	char path[1200], target[1200], line[200];
	snprintf(path, sizeof(path), "%s/saved.txt", dir);
	FILE *f = fopen(path, "rb");
	if(!f)
		return;
	char token[64] = "";
	if(fgets(line, sizeof(line), f) && strncmp(line, "station\t", 8) == 0)
	{
		snprintf(token, sizeof(token), "%s", line + 8);
		token[strcspn(token, "\r\n")] = 0;
	}
	fclose(f);
	struct stat sb;
	if(token[0])
	{
		StationFile(dir, token, target, sizeof(target));
		if(stat(target, &sb) != 0 && rename(path, target) == 0)
			return;
	}
	remove(path);
}

static void Clean(char *dst, const char *src, int size) // no tabs or line breaks in a field
{
	snprintf(dst, size, "%s", src ? src : "");
	for(char *c = dst; *c; c++)
		if(*c == '\t' || *c == '\r' || *c == '\n')
			*c = ' ';
}

// writes the list of downloaded songs not yet played, in the order they will play
static void SaveKeptIn(bool haveNet);
static void SaveKept()
{
	if(saveLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(saveLock);
	SaveKeptIn(false);
	LWP_MutexUnlock(saveLock);
}

// call with saveLock held; haveNet: with netLock held too
static void SaveKeptIn(bool haveNet)
{
	static PandoraSong ahead[PF_AHEAD + 2];
	static char station[64];
	static char line[3200];
	char dir[1100], path[1200];
	if(pfLock == LWP_MUTEX_NULL || !CacheDir(dir, sizeof(dir)))
		return;
	int n = 0;
	if(!haveNet)
		LWP_MutexLock(netLock);
	snprintf(station, sizeof(station), "%s", stationToken);
	int sg = stationGen;
	Settle();
	// (tim59: while an old song plays again, the due song has not been played either)
	for(int k = holdPlace ? 0 : 1; queue && queuePos + k < queueCount && n < PF_AHEAD + 2; k++)
		ahead[n++] = queue[queuePos + k];
	if(!haveNet)
		LWP_MutexUnlock(netLock);
	LWP_MutexLock(pfLock);
	bool changing = sg != pfGen; // (tim44) a station is starting: the slots no longer match this list
	LWP_MutexUnlock(pfLock);
	if(changing || !station[0])
		return;

	StationFile(dir, station, path, sizeof(path));
	FILE *f = fopen(path, "wb");
	if(f)
	{
		fprintf(f, "station\t%s\n", station);
		int kept = 0;
		for(int i = 0; i < n; i++)
		{
			char song[1100] = "", cover[1100] = "";
			LWP_MutexLock(pfLock);
			PfSlot *slot = FindSlot(ahead[i].trackToken);
			if(slot && slot->songState == PF_DONE)
			{
				snprintf(song, sizeof(song), "%s", slot->song);
				if(slot->coverState == PF_DONE)
					snprintf(cover, sizeof(cover), "%s", slot->cover);
			}
			LWP_MutexUnlock(pfLock);
			if(!song[0])
				continue;
			char a[128], al[128], t[128], cu[512];
			Clean(a, ahead[i].artist, sizeof(a));
			Clean(al, ahead[i].album, sizeof(al));
			Clean(t, ahead[i].title, sizeof(t));
			Clean(cu, ahead[i].coverArt, sizeof(cu));
			snprintf(line, sizeof(line), "song\t%s\t%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%s\t%s\n",
				song, cover[0] ? cover : "-", ahead[i].trackToken, ahead[i].format, ahead[i].bitrate,
				ahead[i].length, cu[0] ? cu : "-", a, al, t, ahead[i].stationToken);
			fputs(line, f);
			kept++;
		}
		fclose(f);
	}
	readyDirty = 1;
}

static char *Field(char **p) // next tab-separated field
{
	char *start = *p;
	if(!start)
		return (char *)"";
	char *tab = strchr(start, '\t');
	if(tab) { *tab = 0; *p = tab + 1; }
	else
	{
		char *nl = strpbrk(start, "\r\n");
		if(nl) *nl = 0;
		*p = NULL;
	}
	return start;
}

// the songs kept for station token: into kept[] (and their slots, as downloaded); returns how many
static int LoadKeptIn(const char *token, PandoraSong *kept, int max);
static int LoadKept(const char *token, PandoraSong *kept, int max)
{
	if(saveLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&saveLock, false);
	LWP_MutexLock(saveLock);
	int n = LoadKeptIn(token, kept, max);
	LWP_MutexUnlock(saveLock);
	return n;
}

static int LoadKeptIn(const char *token, PandoraSong *kept, int max) // call with saveLock held
{
	char dir[1100], path[1200];
	static char line[3200];
	if(!CacheDir(dir, sizeof(dir)))
		return 0;
	MigrateLegacy(dir);
	StationFile(dir, token, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if(!f)
		return 0;
	int n = 0;
	bool rightStation = false;
	while(fgets(line, sizeof(line), f))
	{
		char *p = line;
		char *kind = Field(&p);
		if(strcmp(kind, "station") == 0)
		{
			rightStation = strcmp(Field(&p), token) == 0;
			continue;
		}
		if(strcmp(kind, "song") != 0 || !rightStation || n >= max)
			continue;
		char *song = Field(&p), *cover = Field(&p), *track = Field(&p), *format = Field(&p);
		int bitrate = atoi(Field(&p)), length = atoi(Field(&p));
		char *coverUrl = Field(&p), *artist = Field(&p), *album = Field(&p), *title = Field(&p), *st = Field(&p);
		struct stat sb;
		if(!song[0] || !track[0] || stat(song, &sb) != 0 || sb.st_size < 16*1024)
			continue; // the file is gone or too small to be a song
		PandoraSong *s = &kept[n];
		memset(s, 0, sizeof(*s));
		snprintf(s->trackToken, sizeof(s->trackToken), "%s", track);
		snprintf(s->format, sizeof(s->format), "%s", format);
		s->bitrate = bitrate;
		s->length = length;
		snprintf(s->coverArt, sizeof(s->coverArt), "%s", strcmp(coverUrl, "-") ? coverUrl : "");
		snprintf(s->artist, sizeof(s->artist), "%s", artist);
		snprintf(s->album, sizeof(s->album), "%s", album);
		snprintf(s->title, sizeof(s->title), "%s", title);
		snprintf(s->stationToken, sizeof(s->stationToken), "%s", st[0] ? st : token);
		// (no audioUrl: the address will have expired; the song plays from its file)

		LWP_MutexLock(pfLock);
		PfSlot *slot = NULL;
		for(int j = 0; j < PF_SLOTS && !slot; j++)
			if(!pfSlots[j].token[0])
				slot = &pfSlots[j];
		if(slot)
		{
			memset(slot, 0, sizeof(*slot));
			snprintf(slot->token, sizeof(slot->token), "%s", track);
			snprintf(slot->song, sizeof(slot->song), "%s", song);
			slot->songState = PF_DONE;
			// (tim73: tim55 to tim72 could save the station's picture here; then the cover is fetched)
			if(strcmp(cover, "-") != 0 && !strstr(cover, "/pandora_art/") && stat(cover, &sb) == 0)
			{
				snprintf(slot->cover, sizeof(slot->cover), "%s", cover);
				slot->coverState = PF_DONE;
			}
		}
		LWP_MutexUnlock(pfLock);
		if(slot)
			n++;
	}
	fclose(f);
	return n;
}

/****************************************************************************
 * Stations got ready in the background (tim44)
 * Tim: "take advantage of storage space to keep things downloaded and queued
 * locally when possible to save on as much load time as we can across
 * multiple stations". While a station plays and its own songs ahead are all
 * on the card, the download thread gets the stations played most recently on
 * the Wii ready too: for one that has fewer than 2 songs on the card, it asks
 * Pandora for a list and downloads up to 4 songs and their covers into that
 * station's list. Starting such a station then plays at once. Each station is
 * asked at most once in 3 hours, one station at a time, a minute or more
 * apart. A new station started meanwhile stops it at once.
 ***************************************************************************/
#define PREP_STATIONS 6 // the stations played most recently (besides the one playing)
#define PREP_SONGS 4

static void KeptLine(char *line, int size, const PandoraSong *s, const char *song, const char *cover)
{
	char a[128], al[128], t[128], cu[512];
	Clean(a, s->artist, sizeof(a));
	Clean(al, s->album, sizeof(al));
	Clean(t, s->title, sizeof(t));
	Clean(cu, s->coverArt, sizeof(cu));
	snprintf(line, size, "song\t%s\t%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%s\t%s\n",
		song, cover[0] ? cover : "-", s->trackToken, s->format, s->bitrate,
		s->length, cu[0] ? cu : "-", a, al, t, s->stationToken);
}

// songs on the card for station token (download thread)
static int CountKept(const char *dir, const char *token)
{
	char path[1200];
	static char line[3200];
	StationFile(dir, token, path, sizeof(path));
	LWP_MutexLock(saveLock);
	FILE *f = fopen(path, "rb");
	int n = 0;
	if(f)
	{
		while(fgets(line, sizeof(line), f))
		{
			if(strncmp(line, "song\t", 5) != 0)
				continue;
			char *song = line + 5;
			char *tab = strchr(song, '\t');
			if(tab)
				*tab = 0;
			struct stat sb;
			if(stat(song, &sb) == 0 && sb.st_size >= 16*1024)
				n++;
		}
		fclose(f);
	}
	LWP_MutexUnlock(saveLock);
	return n;
}

static void AppendKeptIn(const char *dir, const char *token, const PandoraSong *s, const char *song, const char *cover) // call with saveLock held
{
	char path[1200];
	static char line[3200];
	StationFile(dir, token, path, sizeof(path));
	struct stat sb;
	bool isNew = stat(path, &sb) != 0;
	FILE *f = fopen(path, "ab");
	if(f)
	{
		if(isNew)
			fprintf(f, "station\t%s\n", token);
		KeptLine(line, sizeof(line), s, song, cover);
		fputs(line, f);
		fclose(f);
	}
	readyDirty = 1;
}
static void AppendKept(const char *dir, const char *token, const PandoraSong *s, const char *song, const char *cover)
{
	LWP_MutexLock(saveLock);
	AppendKeptIn(dir, token, s, song, cover);
	LWP_MutexUnlock(saveLock);
}

// tim71: call with saveLock and netLock held: song s, just finished, joins the songs of the channel that is
// playing, behind those already on the card
static bool JoinQueue(const PandoraSong *s, const char *song)
{
	LWP_MutexLock(pfLock);
	bool ours = stationGen == pfGen; // (otherwise another station is being set up)
	LWP_MutexUnlock(pfLock);
	Settle();
	if(!ours || !queue || queuePos >= queueCount)
		return false;
	int n = queueCount - queuePos, at = 1; // (the first is the one playing or due)
	PandoraSong *q = (PandoraSong *)malloc(sizeof(PandoraSong) * (n + 1));
	if(!q)
		return false;
	LWP_MutexLock(pfLock);
	PfSlot *slot = NULL;
	for(int i = 0; i < PF_SLOTS && !slot; i++)
		if(!pfSlots[i].token[0])
			slot = &pfSlots[i];
	if(slot)
	{
		memset(slot, 0, sizeof(*slot));
		snprintf(slot->token, sizeof(slot->token), "%s", s->trackToken);
		snprintf(slot->song, sizeof(slot->song), "%s", song);
		slot->songState = PF_DONE;
		for(; at < n; at++)
		{
			PfSlot *o = FindSlot(queue[queuePos + at].trackToken);
			if(!o || o->songState != PF_DONE)
				break;
		}
	}
	LWP_MutexUnlock(pfLock);
	if(!slot)
	{
		free(q);
		return false;
	}
	memcpy(q, &queue[queuePos], sizeof(PandoraSong) * at);
	q[at] = *s;
	memcpy(&q[at + 1], &queue[queuePos + at], sizeof(PandoraSong) * (n - at));
	SetQueue(q, n + 1);
	SaveKeptIn(true);
	return true;
}

// tim71 (download thread): a song that was finished after shuffle had gone on goes into its channel's list on
// the card. When its channel is the one playing now (it was being got ready and is the one shuffle went to:
// the usual case) it joins the songs there. (A change of channel holds saveLock and netLock, in this order;
// netLock can be held for a minute by a question to Pandora, and saveLock must not be held all that time.)
static void KeepForChannel(const char *dir, const char *token, const PandoraSong *s, const char *song)
{
	while(true)
	{
		LWP_MutexLock(saveLock);
		if(LWP_MutexTryLock(netLock) == 0)
			break;
		LWP_MutexUnlock(saveLock);
		usleep(50000);
	}
	bool keep = token[0] != 0, here = keep && strcmp(token, stationToken) == 0;
	if(here)
		keep = JoinQueue(s, song);
	else if(keep)
		AppendKeptIn(dir, token, s, song, "");
	LWP_MutexUnlock(netLock);
	LWP_MutexUnlock(saveLock);
	if(!keep)
		remove(song);
	StreamLogNote("download: finished after shuffle went on: %s: \"%s - %s\"", !keep ? "not kept" : here ? "kept for the channel playing now" : "kept for its channel", s->artist, s->title);
}

// tim66: download thread: the first song of the station the user has picked. It is added to that
// station's list on the card, so the station then starts like any other with songs on the card.
#define WANTED (id == wantId && !startCancel && !ExitRequested)
static void FetchWanted(const char *dir)
{
	static char tok[64], name[96], file[1100];
	LWP_MutexLock(infoLock);
	if(wantState != WANT_ASKED) // cancelled just now
	{
		LWP_MutexUnlock(infoLock);
		return;
	}
	int id = wantId;
	snprintf(tok, sizeof(tok), "%s", wantTok);
	snprintf(name, sizeof(name), "%s", wantName);
	wantState = WANT_BUSY;
	LWP_MutexUnlock(infoLock);
	pfAbort = 0;
	u64 t0 = gettime();
	netWanted++;
	PandoraSong *songs = NULL;
	int n = -1;
	LWP_MutexLock(netLock);
	for(int attempt = 0; attempt < 3 && n < 0 && WANTED; attempt++)
	{
		n = GetSongListFor(tok, &songs, NULL);
		if(n < 0 && PandoraErrorCode() >= 0)
			break; // refused: asking again at once would only make it worse
	}
	LWP_MutexUnlock(netLock);
	int listSecs = (int)diff_sec(t0, gettime()), got = -1;
	if(n > 0 && WANTED)
	{
		u64 t1 = gettime();
		startListSecs = listSecs;
		for(int i = 0; i < n && i < 2 && got < 0 && WANTED && diff_sec(t1, gettime()) < 200; i++) // (a second one when the first can't be had)
		{
			if(!songs[i].stationToken[0])
				snprintf(songs[i].stationToken, sizeof(songs[i].stationToken), "%s", tok);
			startHave = startTotal = 0;
			snprintf(startTok, sizeof(startTok), "%s", songs[i].trackToken);
			StartPhase(PANDORA_START_DOWNLOAD);
			snprintf(file, sizeof(file), "%s/p%d.%s", dir, ++pfCounter, strcmp(songs[i].format, "mp3") == 0 ? "mp3" : "aac");
			float secs = 0;
			u32 part = 0;
			if(FetchSong(&songs[i], file, &secs, &part))
				got = i;
			else
				remove(file);
		}
		startTok[0] = 0;
		if(got >= 0)
		{
			AppendKept(dir, tok, &songs[got], file, "");
			StreamLogNote("station \"%s\": songs from Pandora in %d s, first song on the card after %d s more; the song before played on",
				name, listSecs, (int)diff_sec(t1, gettime()));
		}
	}
	netWanted--;
	if(got < 0)
		StreamLogNote("station \"%s\": %s after %d s, with %u of %u kB of its first song; the song before plays on", name,
			!(WANTED) ? "cancelled" : "NOT started", (int)diff_sec(t0, gettime()), (unsigned)(startHave/1024), (unsigned)(startTotal/1024));
	LWP_MutexLock(infoLock);
	if(id == wantId && got >= 0)
	{
		free(wantMore);
		wantMore = NULL;
		wantMoreN = n - got - 1;
		if(wantMoreN > 0 && (wantMore = (PandoraSong *)malloc(sizeof(PandoraSong) * wantMoreN)) != NULL)
			memcpy(wantMore, songs + got + 1, sizeof(PandoraSong) * wantMoreN);
		else
			wantMoreN = 0;
		wantState = WANT_DONE;
	}
	else if(id == wantId)
	{
		if(n > 0) // (otherwise Pandora's own reason is shown)
			snprintf(startProblem, sizeof(startProblem), "The connection is too slow or keeps dropping: the first song did not arrive.");
		wantState = WANT_FAILED;
	}
	LWP_MutexUnlock(infoLock);
	free(songs);
}

static int PrepareOne(int gen, const char *dir, const char *token) // returns the songs it brought
{
	static char name[80];
	snprintf(name, sizeof(name), "%s", NameOf(token));
	PandoraSong *songs = NULL;
	LWP_MutexLock(netLock);
	int n = GetSongListFor(token, &songs, name);
	LWP_MutexUnlock(netLock);
	if(n <= 0)
	{
		free(songs);
		return 0;
	}
	static char song[1100], cover[1100];
	int got = 0;
	for(int i = 0; i < n && i < PREP_SONGS; i++)
	{
		if(gen != pfGen || pfAbort || ExitRequested)
			break;
		PandoraSong *s = &songs[i];
		if(!s->stationToken[0])
			snprintf(s->stationToken, sizeof(s->stationToken), "%s", token);
		float secs = 0;
		snprintf(song, sizeof(song), "%s/p%d.%s", dir, ++pfCounter, strcmp(s->format, "mp3") == 0 ? "mp3" : "aac");
		u32 part = 0;
		if(!FetchSong(s, song, &secs, &part))
			continue; // (FetchSong removes a failed download)
		if(gen != pfGen) // tim71: shuffle has gone on meanwhile
		{
			KeepForChannel(dir, token, s, song);
			got++;
			break;
		}
		cover[0] = 0;
		if(s->coverArt[0])
		{
			snprintf(cover, sizeof(cover), "%s/p%d.jpg", dir, ++pfCounter);
			if(!FetchCover(s, cover))
				cover[0] = 0;
		}
		if(gen != pfGen)
		{
			remove(song); // a station started meanwhile (perhaps this one): this list is no longer ours to add to
			if(cover[0]) remove(cover);
			break;
		}
		AppendKept(dir, token, s, song, cover);
		got++;
	}
	free(songs);
	StreamLogNote("getting \"%s\" ready: %d song%s on the card for it now", name, got, got == 1 ? "" : "s");
	return got;
}

/****************************************************************************
 * Channel shuffle (tim63)
 * Tim (Dec 31): "it can play maybe 5 songs from one channel, then hop over to
 * another channel, and keep the music changing and different as it plays all
 * day". While a channel plays, the download thread picks the next one and gets
 * songs of it on the card (PrepareNext); after the set number of songs the
 * player goes over to it between two songs (ShuffleHop). It only ever goes to
 * a channel with songs on the card, so there is no silence: until one is
 * ready the channel that is playing goes on.
 * (Pandora's own "Shuffle" station is something else: it mixes single songs.)
 ***************************************************************************/
#define SHUF_PAST 64
static int ShuffleSongs() { return WiiSettings.pandoraShuffleSongs > 0 ? WiiSettings.pandoraShuffleSongs : 5; }
static volatile int shufCount = 0;        // songs begun on this channel
static volatile int shufAsked = 0;         // tim72: goes up when other channels are chosen for it
static char shufNext[64] = "";            // guarded by infoLock: the channel to go to
static char shufPast[SHUF_PAST][64];      // guarded by infoLock: channels played, newest at shufPastN-1
static int shufPastN = 0;

static bool ShufflePick(char *out, bool readyOnly); // (below, with the stations)

// tim64: the last song of this channel is playing, the next channel is ready and Pandora does not
// answer. Then nothing more is asked of it: each try holds netLock for up to a minute, one after the
// other, and the change to the next channel needs it. (In a long outage in tools/puitest the shuffle
// stayed on a channel until its last song.)
static bool HopSoon()
{
	return WiiSettings.pandoraShuffle && pandoraOut && shufNext[0] && shufCount >= ShuffleSongs();
}

static void ShuffleStarted(const char *token) // a channel starts, by hand or by shuffle
{
	LWP_MutexLock(infoLock);
	shufCount = 1;
	shufNext[0] = 0;
	snprintf(shufPast[shufPastN % SHUF_PAST], 64, "%s", token);
	shufPastN++;
	LWP_MutexUnlock(infoLock);
}

// download thread: chooses the next channel and gets songs of it on the card. True when it took time.
static bool PrepareNext(int gen, const char *dir)
{
	static char tok[64];
	static u64 lastLook = 0, failedAt = 0;
	u64 now = gettime();
	LWP_MutexLock(infoLock);
	bool have = shufNext[0] != 0;
	LWP_MutexUnlock(infoLock);
	if(have || (lastLook && diff_sec(lastLook, now) < 5))
		return false;
	lastLook = now;
	int asked = shufAsked;
	// after a failure (no connection, or Pandora refuses): for 10 minutes only channels with songs already
	bool ask = !failedAt || diff_sec(failedAt, now) >= 600;
	if(!ShufflePick(tok, !ask))
		return false;
	int kept = CountKept(dir, tok);
	bool took = false;
	if(ask && kept < 2)
	{
		took = true;
		int got = PrepareOne(gen, dir, tok);
		if(gen != pfGen)
			return true; // another station was started meanwhile
		kept += got;
		failedAt = got > 0 ? 0 : gettime();
	}
	if(kept < 1 && (!ShufflePick(tok, true) || CountKept(dir, tok) < 1))
		return took;
	LWP_MutexLock(infoLock);
	if(gen == pfGen && asked == shufAsked) // (tim72: the channels to choose from may have been changed meanwhile)
		snprintf(shufNext, sizeof(shufNext), "%s", tok);
	LWP_MutexUnlock(infoLock);
	return took;
}

// one station at a time; true when it did something
static bool PrepareStation(int gen, const char *dir)
{
	static u64 lastLook = 0;
	static char triedTok[16][64];
	static u64 triedAt[16];
	static int triedNext = 0;
	static char recent[1024], cur[64];
	u64 now = gettime();
	if(lastLook && diff_sec(lastLook, now) < 60)
		return false;
	lastLook = now;
	LWP_MutexLock(netLock);
	snprintf(cur, sizeof(cur), "%s", stationToken);
	LWP_MutexUnlock(netLock);
	snprintf(recent, sizeof(recent), "%s", WiiSettings.pandoraRecent);
	int seen = 0;
	char *save = NULL;
	for(char *tok = strtok_r(recent, ",", &save); tok && seen < PREP_STATIONS; tok = strtok_r(NULL, ",", &save))
	{
		if(!tok[0] || strcmp(tok, cur) == 0)
			continue;
		seen++;
		bool tried = false;
		for(int i = 0; i < 16 && !tried; i++)
			tried = triedAt[i] && strcmp(triedTok[i], tok) == 0 && diff_sec(triedAt[i], now) < 3*3600;
		if(tried || CountKept(dir, tok) >= 2)
			continue;
		snprintf(triedTok[triedNext], 64, "%s", tok);
		triedAt[triedNext] = now;
		triedNext = (triedNext + 1) % 16;
		PrepareOne(gen, dir, tok);
		return true;
	}
	return false;
}

static void StartPrefetch()
{
	if(pfLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&pfLock, false);
	if(saveLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&saveLock, false);
	if(pfThread == LWP_THREAD_NULL && appPath[0])
	{
		CleanCache(); // files from an earlier session that are not kept for this station
		LWP_CreateThread(&pfThread, PrefetchThread, NULL, pfStack, sizeof(pfStack), 40);
	}
}

// a new station: nothing fetched for the old one is wanted
// finish (tim71, shuffle only): a song that is coming in may still be finished, for its own channel
static void ForgetPrefetch(bool finish = false)
{
	if(pfLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(pfLock);
	if(finish && pfInSong && !pfAbort)
	{
		if(!pfFinishBy)
			pfFinishBy = (u32)ticks_to_secs(gettime()) + FINISH_SECS;
	}
	else
		pfAbort = 1;
	pfGen++;
	memset(pfSlots, 0, sizeof(pfSlots));
	LWP_MutexUnlock(pfLock);
}

// A station's first song, from the GUI thread: its file on the card, once it is there. "" = it
// didn't come (cancelled, or no part of it for a minute after the first four).
// tim59: it is never streamed any more. Until tim56 it was after 90 s, and until tim58 when it
// had stopped coming in by then.
static void WaitForFirst(const PandoraSong *s, char *out, size_t size)
{
	out[0] = 0;
	if(pfLock == LWP_MUTEX_NULL)
		return;
	u64 t0 = gettime();
	bool said = false;
	u32 seen = 0;       // how much of it had come in when last looked at,
	u64 seenAt = t0;    // and when that last grew
	while(!startCancel && !ExitRequested)
	{
		float secs = 0;
		LWP_MutexLock(pfLock);
		PfSlot *slot = FindSlot(s->trackToken);
		int st = slot ? slot->songState : PF_NONE;
		if(st == PF_DONE)
		{
			snprintf(out, size, "%s", slot->song);
			secs = slot->seconds;
		}
		LWP_MutexUnlock(pfLock);
		int waited = (int)diff_sec(t0, gettime());
		if(st == PF_DONE)
		{
			StreamLogNote("playing from the card (downloaded in %.1f s)", secs);
			return;
		}
		if(startHave != seen)
		{
			seen = startHave;
			seenAt = gettime();
		}
		if(st == PF_FAILED || (waited >= 240 && diff_sec(seenAt, gettime()) >= 60))
		{
			StreamLogNote("first song: given up after %d s, with %u of %u kB", waited, (unsigned)(seen/1024), (unsigned)(startTotal/1024));
			return;
		}
		if(!said && waited >= 90)
		{
			said = true;
			StreamLogNote("first song: %u of %u kB after %d s; still waiting for it", (unsigned)(seen/1024), (unsigned)(startTotal/1024), waited);
		}
		usleep(250000);
	}
}

// The cover of s on the card. 1 = ready (path in out), 0 = not yet, -1 = there is none.
// tim73: only ever the song's own. From tim55 a song without one got its station's picture. That is
// the cover of another album, and looked like the wrong cover (Tim, Jan 1: Rumours for a song by
// Blue Oyster Cult).
int PandoraCoverFile(const PandoraSong *s, char *out, int size)
{
	out[0] = 0;
	if(!s || pfLock == LWP_MUTEX_NULL || !s->coverArt[0])
		return -1;
	LWP_MutexLock(pfLock);
	PfSlot *slot = FindSlot(s->trackToken);
	int st = slot ? slot->coverState : PF_NONE;
	if(st == PF_DONE)
		snprintf(out, size, "%s", slot->cover);
	LWP_MutexUnlock(pfLock);
	if(st == PF_DONE)
		return 1;
	PlayedCover(s->trackToken, out, size); // tim59: a song played again
	return out[0] ? 1 : st == PF_FAILED ? -1 : 0;
}

// tim46: remembers where the current song's cover is, before its slot is given up
static void KeepCover()
{
	static PandoraSong was; // one caller at a time: SetCurrent has netLock, PandoraStartStation comes first
	char path[1100];
	LWP_MutexLock(infoLock);
	was = current;
	LWP_MutexUnlock(infoLock);
	if(!was.trackToken[0] || PandoraCoverFile(&was, path, sizeof(path)) != 1)
		return;
	LWP_MutexLock(infoLock);
	if(strcmp(current.trackToken, was.trackToken) == 0)
		snprintf(curCover, sizeof(curCover), "%s", path);
	LWP_MutexUnlock(infoLock);
}

bool PandoraPlaying(char *token, int size)
{
	token[0] = 0;
	if(infoLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(infoLock);
	bool is = haveCurrent && strcmp(loadedFile, curPath) == 0;
	if(is)
		snprintf(token, size, "%s", playingToken);
	LWP_MutexUnlock(infoLock);
	return is;
}

bool PandoraPrevious(PandoraSong *out, char *cover, int size)
{
	if(infoLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(infoLock);
	bool is = previous.trackToken[0] != 0;
	*out = previous;
	snprintf(cover, size, "%s", prevCover);
	LWP_MutexUnlock(infoLock);
	return is;
}

/****************************************************************************
 * tim57: what the box on the screen shows while a station starts
 ***************************************************************************/
void PandoraStartBegin(const char *token, const char *name)
{
	startCancel = 0;
	http_cancel = 0;
	startKept = PandoraStationReady(token); // (PandoraStartStation counts them itself, later)
	startListSecs = -1;
	startHave = startTotal = 0;
	startTries = 0;
	snprintf(startName, sizeof(startName), "%s", name ? name : "");
	StartPhase(PANDORA_START_STOPPING);
}

void PandoraStartEnd()
{
	startPhase = PANDORA_START_NONE;
	startCancel = 0;
	http_cancel = 0;
}

void PandoraStartCancel()
{
	if(startPhase == PANDORA_START_NONE || startPhase == PANDORA_START_PLAY || startKept > 0)
		return; // nothing to give up, or the song is about to play
	startCancel = 1;
	http_cancel = 1; // a connection that is being opened stops at once
}

const char *PandoraStartProblem()
{
	return startProblem[0] ? startProblem : PandoraError();
}

bool PandoraStartCancelled()
{
	return startCancel != 0;
}

// (for the GUI: it keeps the download's speed between calls, so one caller at a time while a song downloads)
void PandoraStartStatus(PandoraStartInfo *o)
{
	static u64 at = 0, grewAt = 0;
	static u32 was = 0;
	static float rate = 0;
	memset(o, 0, sizeof(*o));
	o->phase = startPhase;
	snprintf(o->name, sizeof(o->name), "%s", startName);
	o->kept = startKept;
	o->listSecs = startListSecs;
	u64 now = gettime();
	o->secs = startPhaseAt ? (int)diff_sec(startPhaseAt, now) : 0;
	o->have = startHave;
	o->total = startTotal;
	o->tries = startTries;
	o->cancelling = startCancel;
	o->linkDown = NetWatchDownSecs();
	if(o->phase != PANDORA_START_DOWNLOAD || o->have < was || at == 0)
	{
		at = grewAt = now; // not downloading, or the download began again
		was = o->have;
		rate = 0;
	}
	else if(diff_msec(at, now) >= 1000)
	{
		float lately = (o->have - was) * 1000.0f / diff_msec(at, now);
		rate = rate > 0 ? rate * 0.6f + lately * 0.4f : lately;
		if(o->have > was)
			grewAt = now;
		at = now;
		was = o->have;
	}
	o->rate = rate;
	o->quiet = (int)diff_sec(grewAt, now);
}

// tim66: before the music is changed for a station the user has picked: waits until its first song
// is on the card, while whatever is playing plays on. Tim (Dec 31): "Is the previous song supposed to
// continue playing while a new channel gets selected and is loading? Currently the music cuts out".
// True: PandoraStartStation will find it there. False: cancelled or failed; nothing has changed.
// GUI thread, between PandoraStartBegin and PandoraStartEnd.
bool PandoraFetchFirst(const char *token, const char *name)
{
	Init();
	LocksInit();
	StartPrefetch();
	char dir[1100];
	if(pfThread == LWP_THREAD_NULL || !CacheDir(dir, sizeof(dir)) || CountKept(dir, token) > 0)
		return true; // it starts at once (or, without the thread, the old way)
	startKept = 0; // (the table of ready stations can be a moment behind)
	startProblem[0] = 0;
	NetWatchStart();
	StartPhase(PANDORA_START_SONGS);
	LWP_MutexLock(infoLock);
	int id = ++wantId;
	snprintf(wantTok, sizeof(wantTok), "%s", token);
	snprintf(wantName, sizeof(wantName), "%s", name ? name : "");
	wantState = WANT_ASKED;
	LWP_MutexUnlock(infoLock);
	pfAbort = 1; // what is being downloaded can wait (it is started again later)
	while(id == wantId && (wantState == WANT_ASKED || wantState == WANT_BUSY) && !startCancel && !ExitRequested)
		usleep(50000);
	if(startCancel || ExitRequested)
	{
		LWP_MutexLock(infoLock);
		wantId++; // whatever still comes in is only added to the station's songs
		bool busy = wantState == WANT_BUSY;
		wantState = WANT_NONE;
		LWP_MutexUnlock(infoLock);
		if(busy)
			pfAbort = 1;
		return false;
	}
	return wantState == WANT_DONE;
}

static PandoraSong keptSongs[PF_AHEAD + 1]; // a station's songs from the card (one caller at a time: see ChooseNext)
bool PandoraStartStation(const char *token, const char *name)
{
	Init();
	if(startCancel)
	{
		// tim57: cancelled while the song before was being stopped: nothing has changed yet
		StreamLogNote("station start: cancelled before it began");
		return false;
	}
	KeepCover();
	if(pfLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&pfLock, false);
	if(saveLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&saveLock, false);
	ForgetPrefetch();
	ForgetPlayed(token); // (tim59)
	holdPlace = false;
	startProblem[0] = 0;
	startHave = startTotal = 0;
	startTries = 0;
	startTok[0] = 0;

	// tim40: songs kept from the last session of this station play first, at once
	PandoraSong *kept = keptSongs;
	int nKept = appPath[0] ? LoadKept(token, kept, PF_AHEAD + 1) : 0;
	// tim66: its first song has just been fetched while the song before played
	bool fetched = wantState == WANT_DONE && strcmp(wantTok, token) == 0 && nKept > 0;
	startKept = fetched ? 0 : nKept; // (the box goes on with its two steps)

	StartPrefetch(); // (removes the files of songs not kept)
	NetWatchStart();
	netWanted++; // the link watch looks after the connection while the station starts
	u64 t0 = gettime();
	static PandoraSong first; // static: only the GUI thread comes here
	bool ok = false;
	LWP_MutexLock(netLock);
	snprintf(stationToken, sizeof(stationToken), "%s", token);
	snprintf(stationName, sizeof(stationName), "%s", name ? name : "");
	stationGen = pfGen; // (tim44) SaveKept may write this station's list from now on
	if(nKept > 0)
	{
		LWP_MutexLock(infoLock);
		int more = fetched ? wantMoreN : 0; // the other songs that came with it: no need to ask again
		PandoraSong *q = (PandoraSong *)malloc(sizeof(PandoraSong) * (nKept + more));
		if(q)
		{
			memcpy(q, kept, sizeof(PandoraSong) * nKept);
			if(more > 0)
				memcpy(q + nKept, wantMore, sizeof(PandoraSong) * more);
		}
		free(wantMore);
		wantMore = NULL;
		wantMoreN = 0;
		wantState = WANT_NONE;
		LWP_MutexUnlock(infoLock);
		if(q)
		{
			SetQueue(q, nKept + more);
			ok = true;
		}
	}
	if(!ok)
	{
		nKept = 0;
		startKept = 0;
		StartPhase(PANDORA_START_SONGS);
		ok = FetchSongs();
		if(startCancel)
			ok = false; // (tim57) given up: as when there are no songs
		if(!ok)
		{
			// tim55: no songs: the list still holds the old station's, which must not be fetched
			// (and kept) as this station's
			SetQueue(NULL, 0);
			LWP_MutexLock(infoLock);
			haveCurrent = false;
			LWP_MutexUnlock(infoLock);
		}
	}
	if(ok)
	{
		first = queue[0];
		// a song of the station before may still be playing: it is no longer "the Pandora
		// song", so that its end does not pull the next song of the new station
		LWP_MutexLock(infoLock);
		haveCurrent = false;
		LWP_MutexUnlock(infoLock);
	}
	LWP_MutexUnlock(netLock);
	if(!ok)
	{
		netWanted--;
		if(startCancel)
			StreamLogNote("station \"%s\": cancelled while Pandora was being asked for its songs (%d s)", stationName, (int)diff_sec(t0, gettime()));
		return false;
	}

	static char file[1100];
	if(nKept > 0)
	{
		// its file is on the card already (LoadKept checked it)
		LWP_MutexLock(pfLock);
		PfSlot *slot = FindSlot(first.trackToken);
		snprintf(file, sizeof(file), "%s", slot ? slot->song : "");
		LWP_MutexUnlock(pfLock);
		if(!file[0]) // (should not happen since tim55)
			StreamLogNote("station change: the first song's file is missing from the table");
		StreamLogNote("station \"%s\": %d song%s on the card for it (kept or got ready earlier); playing the first at once",
			stationName, nKept, nKept == 1 ? "" : "s");
	}
	else
	{
		// tim36: the first song is downloaded before it plays, like every other song
		int listSecs = (int)diff_sec(t0, gettime());
		u64 t1 = gettime();
		startListSecs = listSecs;
		snprintf(startTok, sizeof(startTok), "%s", first.trackToken);
		StartPhase(PANDORA_START_DOWNLOAD);
		pfStarting = 1;
		WaitForFirst(&first, file, sizeof(file));
		pfStarting = 0;
		if(startCancel || !file[0])
		{
			// tim57: given up. Nothing of this station is played: its song list is dropped, as when
			// Pandora sends none, and the download in hand is stopped.
			pfAbort = 1;
			StreamLogNote("station \"%s\": %s after %d s, with %u of %u kB of its first song", stationName,
				startCancel ? "cancelled" : "NOT started", (int)diff_sec(t0, gettime()), (unsigned)(startHave/1024), (unsigned)(startTotal/1024));
			LWP_MutexLock(netLock);
			SetQueue(NULL, 0);
			LWP_MutexLock(infoLock);
			haveCurrent = false;
			LWP_MutexUnlock(infoLock);
			LWP_MutexUnlock(netLock);
			startTok[0] = 0;
			netWanted--;
			if(!startCancel)
				snprintf(startProblem, sizeof(startProblem), "The connection is too slow or keeps dropping: the first song did not arrive.");
			return false;
		}
		StreamLogNote("station \"%s\": songs from Pandora in %d s, first song on the card after %d s more", stationName, listSecs,
			(int)diff_sec(t1, gettime()));
	}

	StartPhase(PANDORA_START_PLAY);
	startTok[0] = 0;
	LWP_MutexLock(netLock); // (the download thread reads the queue and the current song together)
	SetCurrent(&first, file[0] ? file : NULL); // (without a file: only if a kept song's file is missing, which cannot be since tim55)
	LWP_MutexUnlock(netLock);
	netWanted--;
	ShuffleStarted(token);
	saveWanted = 1; // the song now playing is no longer among the kept ones

	// remember it for the "most recently played" order (saved now, in case of a power-off)
	PandoraRememberStation(WiiSettings.pandoraRecent, sizeof(WiiSettings.pandoraRecent), token);
	SaveSettings(SILENT);
	return true;
}

// tim38: which song to play next. The due song when it is on the card. When it is not, and a
// later song is, the songs in between are passed over (after 15 s if the due song is still
// downloading): in an outage the due song cannot arrive, and streaming it cannot work either.
// tim59: when none is on the card, a song that was played before is played again, after
// `patience` seconds; new ones are looked for again when it ends. Nothing is streamed any more.
// Call without any lock held.
enum { NEXT_NONE, NEXT_NEW, NEXT_AGAIN };
static PandoraSong look[PF_AHEAD + 2]; // static: one caller at a time (the player, or the GUI while the player is idle)
static int ChooseNext(PandoraSong *s, char *file, int size, int patience)
{
	u64 t0 = gettime();
	bool said = false;
	int n = 0;
	file[0] = 0;
	while(controlledbygui != 2 && !ExitRequested)
	{
		n = LookAhead(look, PF_AHEAD + 2);
		int waited = (int)diff_sec(t0, gettime());

		int dueState = PF_NONE, ready = -1, failed = 0;
		float secs = 0;
		LWP_MutexLock(pfLock);
		for(int k = 0; k < n; k++)
		{
			PfSlot *slot = FindSlot(look[k].trackToken);
			int st = slot ? slot->songState : PF_NONE;
			if(k == 0)
				dueState = st;
			if(st == PF_FAILED)
				failed++;
			if(st == PF_DONE)
			{
				ready = k;
				snprintf(file, size, "%s", slot->song);
				secs = slot->seconds;
				break;
			}
		}
		if(ready < 0 && n > 0 && failed == n) // every one was given up: try them all again
			for(int k = 0; k < n; k++)
			{
				PfSlot *slot = FindSlot(look[k].trackToken);
				if(slot && look[k].audioUrl[0])
				{
					slot->songState = PF_NONE;
					slot->songRounds = 0;
				}
			}
		bool skip = ready > 0 && (dueState != PF_BUSY || waited >= 15);
		if(skip)
		{
			// stop downloading a song that is being passed over
			for(int k = 0; k < ready; k++)
			{
				PfSlot *slot = FindSlot(look[k].trackToken);
				if(slot && slot->songState == PF_BUSY)
					pfAbort = 1;
			}
		}
		if(ready == 0 && pfFinishBy)
			pfAbort = 1; // tim71: this channel's own song is needed now
		LWP_MutexUnlock(pfLock);

		if(ready == 0)
		{
			*s = look[0];
			if(said)
				StreamLogNote("playing from the card (downloaded in %.1f s; waited %d s for it)", secs, waited);
			else
				StreamLogNote("playing from the card (downloaded in %.1f s)", secs);
			return NEXT_NEW;
		}
		if(skip)
		{
			*s = look[ready];
			LWP_MutexLock(infoLock); // (more songs may have been added meanwhile, but only at the end)
			owedSteps += ready;
			LWP_MutexUnlock(infoLock);
			StreamLogNote("passed over %d song%s not on the card (first: \"%s - %s\"); playing the next one that is",
				ready, ready == 1 ? "" : "s", look[0].artist, look[0].title);
			return NEXT_NEW;
		}
		file[0] = 0;
		int minutes = 0;
		if(waited >= patience && PlayAgain(s, file, size, &minutes))
		{
			StreamLogNote("nothing new is on the card yet (the song due: %s): playing one again from %d min ago",
				n == 0 ? "Pandora has not sent any" : dueState == PF_BUSY ? "downloading" : dueState == PF_FAILED ? "its download failed" : "not begun", minutes);
			return NEXT_AGAIN;
		}
		if(waited >= 300)
			return NEXT_NONE; // nothing to play again either: the caller tries again
		if(!said)
		{
			said = true;
			StreamLogNote("waiting for this song's download (no later song is on the card)");
		}
		usleep(250000);
	}
	return NEXT_NONE;
}

// tim63: is a song of this station on the card, to be played next?
static bool SongReady()
{
	bool ready = false;
	int n = LookAhead(look, PF_AHEAD + 2);
	LWP_MutexLock(pfLock);
	for(int k = 0; k < n && !ready; k++)
	{
		PfSlot *slot = FindSlot(look[k].trackToken);
		ready = slot && slot->songState == PF_DONE;
	}
	LWP_MutexUnlock(pfLock);
	return ready;
}

// tim63: channel shuffle: goes over to the next channel, with its first song from the card. False:
// not now, the channel that is playing goes on. Called between two songs, holdPlace set. It never
// waits long: the two locks are taken only when they are free (the download thread holds netLock
// while Pandora is asked for songs, a minute and more over a bad connection).
static bool ShuffleHop()
{
	static char next[64], old[64], oldName[128], name[96], file[1100];
	u64 t0 = gettime();
	LWP_MutexLock(infoLock);
	snprintf(next, sizeof(next), "%s", shufNext);
	int songs = shufCount;
	bool picking = wantState == WANT_ASKED || wantState == WANT_BUSY;
	LWP_MutexUnlock(infoLock);
	if(picking)
		return false; // tim66: the user has just picked a station
	if(!next[0] && !ShufflePick(next, true))
		return false;
	if(!PandoraStationName(next, name, sizeof(name)) || saveLock == LWP_MUTEX_NULL || pfLock == LWP_MUTEX_NULL)
		return false;
	while(true)
	{
		if(LWP_MutexTryLock(saveLock) == 0)
		{
			if(LWP_MutexTryLock(netLock) == 0)
				break;
			LWP_MutexUnlock(saveLock);
		}
		if(diff_msec(t0, gettime()) > 1500 || controlledbygui == 2 || ExitRequested)
		{
			StreamLogNote("channel shuffle: not now (Pandora is being asked for songs): one more song here");
			return false;
		}
		usleep(20000);
	}
	LWP_MutexLock(pfLock);
	bool settled = stationGen == pfGen;
	LWP_MutexUnlock(pfLock);
	PandoraSong *q = NULL;
	int n = 0;
	file[0] = 0;
	if(settled && strcmp(next, stationToken) != 0)
	{
		SaveKeptIn(true); // this station's songs wait for its next turn
		snprintf(old, sizeof(old), "%s", stationToken);
		snprintf(oldName, sizeof(oldName), "%s", stationName);
		ForgetPrefetch(true);
		n = LoadKeptIn(next, keptSongs, PF_AHEAD + 1);
		if(n > 0 && (q = (PandoraSong *)malloc(sizeof(PandoraSong) * n)) != NULL)
		{
			memcpy(q, keptSongs, sizeof(PandoraSong) * n);
			LWP_MutexLock(pfLock);
			PfSlot *slot = FindSlot(keptSongs[0].trackToken);
			snprintf(file, sizeof(file), "%s", slot ? slot->song : "");
			LWP_MutexUnlock(pfLock);
		}
		if(!file[0])
		{
			// its songs are gone after all: stay, with the songs just saved
			free(q);
			q = NULL;
			ForgetPrefetch();
			LoadKeptIn(old, keptSongs, PF_AHEAD + 1);
			stationGen = pfGen; // (the queue is still this station's)
		}
	}
	if(q)
	{
		SetQueue(q, n);
		snprintf(stationToken, sizeof(stationToken), "%s", next);
		snprintf(stationName, sizeof(stationName), "%s", name);
		stationGen = pfGen;
		ForgetPlayed(next);
		holdPlace = false;
		SetCurrent(&keptSongs[0], file);
		PandoraRememberStation(WiiSettings.pandoraRecent, sizeof(WiiSettings.pandoraRecent), next);
	}
	LWP_MutexUnlock(netLock);
	LWP_MutexUnlock(saveLock);
	if(!q)
	{
		LWP_MutexLock(infoLock);
		shufNext[0] = 0; // another one is chosen
		LWP_MutexUnlock(infoLock);
		StreamLogNote("channel shuffle: \"%s\" has no songs on the card after all: staying here", name);
		return false;
	}
	ShuffleStarted(next);
	saveWanted = 1;
	StreamLogNote("channel shuffle: %d song%s of \"%s\", now \"%s\" (%d on the card for it; changed in %d ms)",
		songs, songs == 1 ? "" : "s", oldName, name, n, (int)diff_msec(t0, gettime()));
	return true;
}

bool PandoraAdvance()
{
	Init();
	// one song on, unless the one that has ended was an old one
	bool more = false;
	int patience = holdPlace ? 3 : 12; // in an outage: no long gap before every song
	LWP_MutexLock(infoLock);
	if(!holdPlace)
		owedSteps++;
	for(int i = 0; played && i < PLAYED_MAX; i++)
		more |= played[i].at != 0;
	LWP_MutexUnlock(infoLock);
	holdPlace = true; // until a new song plays
	// tim63: on to another channel, after enough songs of this one or when it has none left on the card
	if(WiiSettings.pandoraShuffle && (shufCount >= ShuffleSongs() || !SongReady()) && ShuffleHop())
		return true;
	if(!more && LookAhead(NULL, 1) == 0)
	{
		// nothing to fall back on: Pandora is asked here and now when it has sent no more songs
		LWP_MutexLock(netLock);
		Settle();
		bool ok = queuePos < queueCount || FetchSongs();
		LWP_MutexUnlock(netLock);
		if(!ok)
		{
			LWP_MutexLock(infoLock);
			haveCurrent = false;
			LWP_MutexUnlock(infoLock);
			return false;
		}
	}
	static PandoraSong s; // static: one caller at a time, as in ChooseNext
	static char file[1100];
	int what = ChooseNext(&s, file, sizeof(file), patience);
	if(what == NEXT_NONE)
		return false;
	if(what == NEXT_NEW)
		holdPlace = false;
	SetCurrent(&s, file);
	LWP_MutexLock(infoLock);
	shufCount++;
	LWP_MutexUnlock(infoLock);
	saveWanted = 1; // the song now playing is no longer among the kept ones
	return true;
}

bool PandoraIsSong(const char *file)
{
	if(!file || !file[0] || infoLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(infoLock);
	bool is = haveCurrent && strcmp(file, curPath) == 0;
	LWP_MutexUnlock(infoLock);
	return is;
}

bool PandoraSongInfo(const char *file, PandoraSong *out)
{
	if(!file || !file[0] || infoLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(infoLock);
	bool is = haveCurrent && strcmp(file, curPath) == 0;
	if(is)
		*out = current;
	LWP_MutexUnlock(infoLock);
	return is;
}

int PandoraRateCurrent(bool love)
{
	PandoraSong s;
	if(!PandoraSongInfo(loadedFile, &s))
		return -1;
	LWP_MutexLock(netLock);
	int r = SignIn() ? PandoraRate(&s, love ? 1 : 0) : -1;
	LWP_MutexUnlock(netLock);
	if(!love)
	{
		LWP_MutexLock(infoLock); // tim59: never played again
		for(int i = 0; played && i < PLAYED_MAX; i++)
			if(strcmp(played[i].song.trackToken, s.trackToken) == 0)
				played[i].at = 0;
		LWP_MutexUnlock(infoLock);
	}
	if(r == 0 && love)
	{
		LWP_MutexLock(infoLock);
		if(haveCurrent && strcmp(current.trackToken, s.trackToken) == 0)
			current.rating = 1;
		LWP_MutexUnlock(infoLock);
	}
	return r;
}

/****************************************************************************
 * The stations of the Pandora page (tim46): their names, when each was last
 * played, and a picture for each on the card.
 *
 * Pictures (Tim: "let's use album covers from the seed stations for the
 * station cover art"). For each station, the best of:
 *   3  the album cover of a song the station was made from, or of a song by
 *      its seed artist that was liked on it (station.getStation)
 *   2  the album cover of a song by its seed artist that Pandora has sent
 *      for the station since
 *   1  Pandora's own picture for the station (genre stations have no seeds
 *      with a cover; artist stations until one of the above turns up)
 * They are kept in <app folder>/pandora_art, one JPEG a station, with what is
 * known about each station in stations.txt, so each is fetched only once. A
 * thread of its own fetches them, those on screen first, one at a time.
 ***************************************************************************/
typedef struct
{
	char token[64];
	char id[64];
	char name[96];
	char seed[96];    // the artist it was made from
	char url[300];    // the best picture known
	int kind;         // of url: 3, 2, 1 as above; 0 = none
	int seedDone;     // Pandora has been asked for its seeds
	u32 have;         // hash of the address of the picture on the card; 0 = none
	int version;      // goes up when the picture on the card changes; 0 = none
	double last;      // last played, seconds since 1970 UTC; 0 = not known
	int shuffle;
	int pick;         // tim72: chosen for channel shuffle (when Shuffle From is "Channels I choose")
	int place;        // in Pandora's own order
	u64 waitFrom;     // a fetch failed then: leave it alone for waitFor seconds
	int waitFor;
} StInfo;

static StInfo *stInfo = NULL;              // guarded by stLock
static int stCount = 0;
static short stOrder[PANDORA_MAX_STATIONS]; // most recently played first
static volatile int stVersion = 0;
static mutex_t stLock = LWP_MUTEX_NULL;
static volatile bool stDirty = false;      // stations.txt is to be written
static volatile int artFirst = 0;
static volatile bool artOpen = false;
static lwp_t artThread = LWP_THREAD_NULL;
static u8 artStack[48*1024] ATTRIBUTE_ALIGN(32);

static u32 Hash(const char *s)
{
	u32 h = 2166136261u;
	for(; *s; s++)
		h = (h ^ (u8)*s) * 16777619u;
	return h ? h : 1;
}

static bool ArtDir(char *dir, size_t size)
{
	if(!appPath[0])
		return false;
	snprintf(dir, size, "%s/pandora_art", appPath);
	mkdir(dir, 0777);
	return true;
}

static void ArtPath(char *out, size_t size, const char *dir, const char *token, u32 hash)
{
	char safe[64];
	int j = 0;
	for(int i = 0; token[i] && j < 60; i++)
		safe[j++] = isalnum((unsigned char)token[i]) ? token[i] : '_';
	safe[j] = 0;
	snprintf(out, size, "%s/%s_%08x.jpg", dir, safe, (unsigned)hash);
}

static double UtcNow() // by Pandora's clock (the Wii's own runs on local time)
{
	return (double)time(NULL) - (double)PandoraClockOffset();
}

static StInfo *FindStation(const char *token) // call with stLock held
{
	for(int i = 0; i < stCount && token[0]; i++)
		if(strcmp(stInfo[i].token, token) == 0)
			return &stInfo[i];
	return NULL;
}

// most recently played first; then those played on this Wii without a date; then Pandora's order
static int RecentPlace(const char *token)
{
	const char *p = WiiSettings.pandoraRecent;
	int len = strlen(token);
	for(int n = 0; *p; n++)
	{
		const char *end = strchr(p, ',');
		int l = end ? (int)(end - p) : (int)strlen(p);
		if(l == len && strncmp(p, token, l) == 0)
			return n;
		p += l;
		if(*p == ',') p++;
	}
	return 9999;
}

static void OrderStations() // call with stLock held
{
	static int recent[PANDORA_MAX_STATIONS];
	for(int i = 0; i < stCount; i++)
	{
		stOrder[i] = i;
		recent[i] = RecentPlace(stInfo[i].token);
	}
	for(int i = 1; i < stCount; i++)
	{
		short k = stOrder[i];
		int j = i - 1;
		for(; j >= 0; j--)
		{
			const StInfo *a = &stInfo[k], *b = &stInfo[stOrder[j]];
			bool before;
			if(a->last != b->last && (a->last > 0 || b->last > 0))
				before = a->last > b->last;
			else if(recent[k] != recent[stOrder[j]])
				before = recent[k] < recent[stOrder[j]];
			else
				before = a->place < b->place;
			if(!before)
				break;
			stOrder[j+1] = stOrder[j];
		}
		stOrder[j+1] = k;
	}
	stVersion++;
}

static char *StField(char **p)
{
	return Field(p);
}

// what is known from before (stations.txt), into stations of the list
static void LoadStationInfo() // call with stLock held
{
	char dir[1100], path[1200];
	static char line[900];
	if(!ArtDir(dir, sizeof(dir)))
		return;
	snprintf(path, sizeof(path), "%s/stations.txt", dir);
	FILE *f = fopen(path, "rb");
	if(!f)
		return;
	while(fgets(line, sizeof(line), f))
	{
		char *p = line;
		char *token = StField(&p);
		StInfo *st = FindStation(token);
		if(!st || st->version)
			continue;
		int kind = atoi(StField(&p)), seedDone = atoi(StField(&p));
		u32 have = strtoul(StField(&p), NULL, 16);
		double last = atof(StField(&p));
		char *seed = StField(&p), *url = StField(&p);
		struct stat sb;
		ArtPath(path, sizeof(path), dir, token, have);
		if(have && stat(path, &sb) == 0 && sb.st_size > 500)
		{
			st->have = have;
			st->version = 1;
		}
		if(last > st->last)
			st->last = last;
		st->seedDone = seedDone;
		if(strcmp(seed, "-") != 0)
			snprintf(st->seed, sizeof(st->seed), "%s", seed);
		if(kind > st->kind && strcmp(url, "-") != 0)
		{
			st->kind = kind;
			snprintf(st->url, sizeof(st->url), "%s", url);
		}
	}
	fclose(f);
}

static void SaveStationInfo()
{
	char dir[1100], path[1200], seed[96];
	if(!ArtDir(dir, sizeof(dir)))
		return;
	snprintf(path, sizeof(path), "%s/stations.txt", dir);
	LWP_MutexLock(stLock);
	stDirty = false;
	FILE *f = fopen(path, "wb");
	if(f)
	{
		for(int i = 0; i < stCount; i++)
		{
			StInfo *st = &stInfo[i];
			Clean(seed, st->seed, sizeof(seed));
			fprintf(f, "%s\t%d\t%d\t%08x\t%.0f\t%s\t%s\n", st->token, st->kind, st->seedDone, (unsigned)st->have,
				st->last, seed[0] ? seed : "-", st->url[0] ? st->url : "-");
		}
		fclose(f);
	}
	LWP_MutexUnlock(stLock);
}

/****************************************************************************
 * tim72: the channels chosen for channel shuffle, one by one (Tim, Jan 1: "an
 * option to choose which individual stations are included in the station
 * shuffle"). In <app folder>/pandora_shuffle.txt, a line for each: its token
 * and its name. Until some have been chosen for the first time, those that
 * took part anyway are (not the Christmas ones, which would then play all
 * year: a chosen channel plays in any season).
 ***************************************************************************/
static bool picksKnown = false, picksDirty = false; // guarded by stLock
static bool IsChristmas(const char *name);

static bool PicksPath(char *path, size_t size)
{
	if(!appPath[0])
		return false;
	snprintf(path, size, "%s/pandora_shuffle.txt", appPath);
	return true;
}

static void LoadPicks() // call with stLock held
{
	char path[1100], line[300];
	FILE *f = PicksPath(path, sizeof(path)) ? fopen(path, "rb") : NULL;
	if(!f)
		return;
	picksKnown = true;
	while(fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\t\r\n")] = 0;
		StInfo *st = FindStation(line);
		if(st && !st->shuffle)
			st->pick = 1;
	}
	fclose(f);
}

static void FirstPicks() // call with stLock held
{
	if(picksKnown || stCount == 0)
		return;
	picksKnown = picksDirty = true;
	for(int i = 0; i < stCount; i++)
		stInfo[i].pick = !stInfo[i].shuffle && !IsChristmas(stInfo[i].name) && (WiiSettings.pandoraShuffleAll == 1 || stInfo[i].last > 0);
}

// (page thread) the channels to choose from, by name; returns how many
static int ByName(const void *a, const void *b) { return strcasecmp(((const PandoraPick *)a)->name, ((const PandoraPick *)b)->name); }
int PandoraPicks(PandoraPick *out, int max)
{
	if(stLock == LWP_MUTEX_NULL)
		return 0;
	int n = 0;
	LWP_MutexLock(stLock);
	FirstPicks();
	for(int i = 0; i < stCount && n < max; i++)
	{
		const StInfo *st = &stInfo[i];
		if(st->shuffle)
			continue; // Pandora's own Shuffle is not a channel
		memset(&out[n], 0, sizeof(out[n]));
		snprintf(out[n].token, sizeof(out[n].token), "%s", st->token);
		snprintf(out[n].name, sizeof(out[n].name), "%s", st->name);
		int l = strlen(out[n].name);
		if(l > 6 && strcmp(&out[n].name[l - 6], " Radio") == 0)
			out[n].name[l - 6] = 0; // (as on the stations page)
		out[n].on = st->pick != 0;
		n++;
	}
	LWP_MutexUnlock(stLock);
	qsort(out, n, sizeof(PandoraPick), ByName);
	return n;
}

// token NULL: all of them
void PandoraPickSet(const char *token, bool on)
{
	if(stLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(stLock);
	FirstPicks();
	for(int i = 0; i < stCount; i++)
		if(!stInfo[i].shuffle && (!token || strcmp(stInfo[i].token, token) == 0))
			stInfo[i].pick = on;
	picksDirty = true;
	LWP_MutexUnlock(stLock);
}

int PandoraPickCount(int *total) // how many are chosen; total: of how many (0: there is no station list yet)
{
	int n = 0;
	*total = 0;
	if(stLock == LWP_MUTEX_NULL)
		return 0;
	LWP_MutexLock(stLock);
	if(WiiSettings.pandoraShuffleAll == 2)
		FirstPicks();
	for(int i = 0; i < stCount; i++)
		if(!stInfo[i].shuffle)
		{
			(*total)++;
			n += stInfo[i].pick != 0;
		}
	LWP_MutexUnlock(stLock);
	return n;
}

static bool OnlyPick(const char *token) // tim72: nowhere to go on to
{
	bool only = false;
	if(stLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(stLock);
	StInfo *st = FindStation(token);
	if(st && st->pick)
	{
		only = true;
		for(int i = 0; i < stCount; i++)
			if(&stInfo[i] != st && stInfo[i].pick && !stInfo[i].shuffle)
				only = false;
	}
	LWP_MutexUnlock(stLock);
	return only;
}

// Shuffle From or the chosen channels have changed: the card, and the channel that was to be next
void PandoraPicksChanged()
{
	char path[1100];
	if(stLock == LWP_MUTEX_NULL)
		return;
	int n = 0;
	LWP_MutexLock(stLock);
	if(WiiSettings.pandoraShuffleAll == 2)
		FirstPicks();
	FILE *f = picksDirty && WiiSettings.pandoraShuffleAll == 2 && PicksPath(path, sizeof(path)) ? fopen(path, "wb") : NULL;
	for(int i = 0; i < stCount; i++)
		if(stInfo[i].pick)
		{
			n++;
			if(f)
				fprintf(f, "%s\t%s\n", stInfo[i].token, stInfo[i].name);
		}
	if(f)
	{
		fclose(f);
		picksDirty = false;
	}
	LWP_MutexUnlock(stLock);
	if(infoLock != LWP_MUTEX_NULL)
	{
		LWP_MutexLock(infoLock);
		shufAsked++;
		shufNext[0] = 0; // it may not be among them any more: another one is chosen
		LWP_MutexUnlock(infoLock);
	}
	static const char *from[3] = { "channels played before", "all channels", "channels chosen" };
	StreamLogNote("channel shuffle: from %s (%d chosen)", from[WiiSettings.pandoraShuffleAll % 3], n);
}

// a list has come from Pandora (warm-up thread, netLock held)
static void PutStations(const PandoraStation *list, int n)
{
	if(stLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&stLock, false);
	if(n > PANDORA_MAX_STATIONS)
		n = PANDORA_MAX_STATIONS;
	StInfo *now = (StInfo *)mem2_calloc(n, sizeof(StInfo), MEM2_OTHER);
	if(!now)
		return;
	LWP_MutexLock(stLock);
	bool first = stInfo == NULL;
	for(int i = 0; i < n; i++)
	{
		StInfo *was = FindStation(list[i].token);
		if(was)
			now[i] = *was;
		StInfo *st = &now[i];
		snprintf(st->token, sizeof(st->token), "%s", list[i].token);
		snprintf(st->id, sizeof(st->id), "%s", list[i].id);
		Clean(st->name, list[i].name, sizeof(st->name));
		st->shuffle = list[i].isQuickMix;
		st->place = i;
		if(list[i].lastPlayed / 1000.0 > st->last)
			st->last = list[i].lastPlayed / 1000.0;
		if(list[i].art[0] && st->kind <= 1)
		{
			st->kind = 1;
			snprintf(st->url, sizeof(st->url), "%s", list[i].art);
		}
	}
	if(stInfo)
		mem2_free(stInfo, MEM2_OTHER);
	stInfo = now;
	stCount = n;
	if(first)
		LoadStationInfo();
	if(!picksDirty) // (each time: one may have come back that was missing from the list before)
		LoadPicks();
	OrderStations();
	stDirty = true;
	LWP_MutexUnlock(stLock);
	haveStations = true;
}

static int webDated, webMatched;
static void GotWebStation(const char *id, double last, const char *art, void *ctx)
{
	LWP_MutexLock(stLock);
	for(int i = 0; i < stCount; i++)
	{
		StInfo *st = &stInfo[i];
		if(strcmp(st->token, id) != 0 && strcmp(st->id, id) != 0)
			continue;
		webMatched++;
		if(last > 0)
			webDated++;
		if(last > st->last)
			st->last = last;
		if(art[0] && st->kind == 0)
		{
			st->kind = 1;
			snprintf(st->url, sizeof(st->url), "%s", art);
		}
		break;
	}
	LWP_MutexUnlock(stLock);
}

static void ReadWebDates() // warm-up thread, no lock held
{
	u64 t0 = gettime();
	int n = -1;
	for(int attempt = 0; attempt < 3 && n < 0 && !ExitRequested; attempt++)
	{
		if(attempt > 0)
		{
			// tim55: only after a broken connection (a refused sign-in is not repeated)
			if(!strstr(PandoraWebError(), "onnect"))
				break;
			StreamLogNote("Pandora website: %s; trying again in 30 s", PandoraWebError());
			for(int i = 0; i < 150 && !ExitRequested; i++)
				usleep(200000);
			if(ExitRequested)
				return;
		}
		webDated = webMatched = 0;
		n = PandoraWebStations(WiiSettings.pandoraEmail, WiiSettings.pandoraPassword, GotWebStation, NULL);
	}
	if(n < 0)
	{
		StreamLogNote("Pandora website: no last-played dates (%s) after %d s; using the ones from this Wii",
			PandoraWebError(), (int)diff_sec(t0, gettime()));
		return;
	}
	StreamLogNote("Pandora website: %d stations in %d s, %d of them in the list, %d with a last-played date%s%s", n,
		(int)diff_sec(t0, gettime()), webMatched, webDated, PandoraWebError()[0] ? "; stopped early: " : "", PandoraWebError());
	LWP_MutexLock(stLock);
	OrderStations();
	stDirty = true;
	LWP_MutexUnlock(stLock);
}

static void NotePlayed(const char *token) // a song of this station is starting
{
	if(stLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(stLock);
	StInfo *st = FindStation(token);
	if(st)
	{
		double now = UtcNow();
		bool fresh = now - st->last > 20*60;
		if(now > st->last)
			st->last = now;
		if(fresh)
		{
			OrderStations();
			stDirty = true;
		}
	}
	LWP_MutexUnlock(stLock);
}

// the artist a station was made from: known from its seeds, else from its name
static void SeedName(const StInfo *st, char *out, int size)
{
	snprintf(out, size, "%s", st->seed[0] ? st->seed : st->name);
	if(st->seed[0])
		return;
	static const char *tails[] = { " Radio", " + more", NULL };
	for(int i = 0; tails[i]; i++)
	{
		int len = strlen(out), l = strlen(tails[i]);
		if(len > l && strcmp(out + len - l, tails[i]) == 0)
			out[len - l] = 0;
	}
}

static void NoteSongCovers(const char *token, const PandoraSong *songs, int n)
{
	if(stLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(stLock);
	StInfo *st = FindStation(token);
	if(st && st->kind < 2 && !st->shuffle)
	{
		char seed[96];
		SeedName(st, seed, sizeof(seed));
		for(int i = 0; i < n; i++)
			if(songs[i].coverArt[0] && strlen(songs[i].coverArt) < sizeof(st->url) && strcasecmp(songs[i].artist, seed) == 0)
			{
				snprintf(st->url, sizeof(st->url), "%s", songs[i].coverArt);
				st->kind = 2;
				st->waitFor = 0;
				stDirty = true;
				break;
			}
	}
	LWP_MutexUnlock(stLock);
}

// Fetches url to path; true when a JPEG is there. Pandora's pictures come in several sizes, with
// the size in the name: the 500 px one is asked for first (it is also shown large).
static bool FetchPicture(const char *url, const char *path)
{
	static volatile int abort = 0;
	char big[340], tmp[1220];
	snprintf(big, sizeof(big), "%s", url);
	static const char *small[] = { "_90W_90H", "_130W_130H", NULL };
	for(int i = 0; small[i]; i++)
	{
		const char *at = strstr(url, small[i]);
		if(at)
			snprintf(big, sizeof(big), "%.*s_500W_500H%s", (int)(at - url), url, at + strlen(small[i]));
	}
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	for(int pass = 0; pass < 2 && !ExitRequested; pass++)
	{
		if(pass == 1 && strcmp(big, url) == 0)
			break;
		FILE *f = fopen(tmp, "wb");
		if(!f)
			return false;
		u32 total = 0;
		int r = http_download_part(pass == 0 ? big : url, f, 0, &total, &abort);
		fclose(f);
		u8 first[2] = { 0, 0 };
		f = fopen(tmp, "rb");
		if(f)
		{
			if(fread(first, 1, 2, f) != 2)
				first[0] = 0;
			fclose(f);
		}
		if(r > 500 && (total == 0 || r >= (int)total) && first[0] == 0xFF && first[1] == 0xD8)
		{
			remove(path);
			if(rename(tmp, path) == 0)
				return true;
		}
		remove(tmp);
	}
	return false;
}

static void *ArtThread(void *arg)
{
	static char dir[1100], path[1200], old[1200], url[300], token[64], name[96], cover[300], artist[96];
	u64 lastAsked = 0, lastSaved = 0;
	int fetched = 0, asked = 0, albums = 0;
	bool told = false;

	while(!ExitRequested)
	{
		usleep(200000);
		if(!artOpen && !told) // in the background: no hurry, and out of the way of the songs
			usleep(2000000);
		if(stDirty && diff_sec(lastSaved, gettime()) >= 10)
		{
			lastSaved = gettime();
			SaveStationInfo();
		}
		if(readyDirty && haveStations) // (tim57) which stations have songs on the card
		{
			readyDirty = 0;
			ReadyScan();
		}
		// (a station that is starting, or a sign-in, has the network to itself)
		if(!haveStations || netWanted > 0 || pfStarting || HopSoon() || !NetworkIsReady() || !ArtDir(dir, sizeof(dir)))
			continue;

		// What to do next: for the stations on screen, their picture, then their seeds; then the
		// same for all others, seeds first (so that most are fetched only once)
		int job = 0; // 1 = fetch the picture, 2 = ask for the seeds
		bool canAsk = lastAsked == 0 || diff_msec(lastAsked, gettime()) >= 3000;
		u32 want = 0, have = 0;
		LWP_MutexLock(stLock);
		for(int pass = 0; pass < 4 && !job; pass++)
		{
			bool near = pass < 2;
			int kind = (pass == 0 || pass == 3) ? 1 : 2;
			for(int o = 0; o < stCount && !job; o++)
			{
				if(near && !(artOpen && o >= artFirst && o < artFirst + 15))
					continue;
				StInfo *st = &stInfo[stOrder[o]];
				if(st->shuffle || (st->waitFor && diff_sec(st->waitFrom, gettime()) < (u32)st->waitFor))
					continue; // (Shuffle has a picture of WiiMC's own)
				if(kind == 1 && st->kind && Hash(st->url) != st->have)
					job = 1;
				else if(kind == 2 && !st->seedDone && st->kind < 3)
					job = 2;
				if(job)
				{
					snprintf(token, sizeof(token), "%s", st->token);
					snprintf(name, sizeof(name), "%s", st->name);
					snprintf(url, sizeof(url), "%s", st->url);
					have = st->have;
					want = Hash(url);
				}
			}
			if(job == 2 && !canAsk)
			{
				job = 0;
				break; // its turn comes in a moment
			}
		}
		LWP_MutexUnlock(stLock);

		if(job == 1)
		{
			ArtPath(path, sizeof(path), dir, token, want);
			u64 t0 = gettime();
			bool ok = FetchPicture(url, path);
			LWP_MutexLock(stLock);
			StInfo *st = FindStation(token);
			if(st && ok)
			{
				st->have = want;
				st->version++;
				st->waitFor = 0;
				stDirty = true;
				fetched++;
			}
			else if(st)
			{
				st->waitFrom = gettime();
				st->waitFor = st->waitFor ? st->waitFor * 4 : 60; // 1, 4, 16 minutes...
				if(st->waitFor > 3600) st->waitFor = 3600;
			}
			LWP_MutexUnlock(stLock);
			if(ok && have && have != want)
			{
				ArtPath(old, sizeof(old), dir, token, have);
				remove(old);
			}
			if(!ok)
				StreamLogNote("station picture failed after %d s (%s): \"%s\"", (int)diff_sec(t0, gettime()), http_last_error(), name);
		}
		else if(job == 2)
		{
			LWP_MutexLock(netLock);
			PandoraSetTries(1); // a station may be waiting to start: don't hold netLock through retries
			int r = SignIn() ? PandoraGetSeedArt(token, cover, sizeof(cover), artist, sizeof(artist)) : -1;
			int code = PandoraErrorCode();
			PandoraSetTries(3);
			LWP_MutexUnlock(netLock);
			lastAsked = gettime();
			LWP_MutexLock(stLock);
			StInfo *st = FindStation(token);
			if(st && r == 0)
			{
				st->seedDone = 1;
				asked++;
				Clean(st->seed, artist, sizeof(st->seed));
				if(cover[0])
				{
					st->kind = 3;
					snprintf(st->url, sizeof(st->url), "%s", cover);
					st->waitFor = 0;
					albums++;
				}
				stDirty = true;
			}
			else if(st)
			{
				st->waitFrom = gettime();
				st->waitFor = code >= 0 ? 3600 : 120;
			}
			LWP_MutexUnlock(stLock);
			if(r != 0)
				StreamLogNote("station seeds: no answer for \"%s\" (code %d)", name, code);
		}
		else if(canAsk && !told && (fetched || asked))
		{
			told = true;
			StreamLogNote("station pictures: all done for now (%d fetched, %d stations asked about, %d with an album cover)",
				fetched, asked, albums);
		}
	}
	return NULL;
}

static void StartArt()
{
	if(artThread == LWP_THREAD_NULL)
		LWP_CreateThread(&artThread, ArtThread, NULL, artStack, sizeof(artStack), 35);
}

int PandoraListVersion()
{
	return stVersion;
}

int PandoraTiles(PandoraTile *out, int max)
{
	if(stLock == LWP_MUTEX_NULL)
		return 0;
	LWP_MutexLock(stLock);
	int n = stCount < max ? stCount : max;
	for(int i = 0; i < n; i++)
	{
		const StInfo *st = &stInfo[stOrder[i]];
		memset(&out[i], 0, sizeof(out[i]));
		snprintf(out[i].token, sizeof(out[i].token), "%s", st->token);
		snprintf(out[i].name, sizeof(out[i].name), "%s", st->name);
		out[i].last = st->last;
		out[i].shuffle = st->shuffle != 0;
	}
	LWP_MutexUnlock(stLock);
	for(int i = 0; i < n; i++) // (tim57; not under stLock: ReadyChanged takes that lock too)
		out[i].ready = PandoraStationReady(out[i].token);
	return n;
}

bool PandoraStationName(const char *token, char *out, int size)
{
	out[0] = 0;
	if(stLock == LWP_MUTEX_NULL || !token)
		return false;
	LWP_MutexLock(stLock);
	for(int i = 0; i < stCount && !out[0]; i++)
		if(strcmp(stInfo[i].token, token) == 0)
			snprintf(out, size, "%s", stInfo[i].name);
	LWP_MutexUnlock(stLock);
	return out[0] != 0;
}

// tim63: Christmas stations only take part in channel shuffle from Nov 20 to Jan 1
static bool IsChristmas(const char *name)
{
	char low[96];
	int i = 0;
	for(; name[i] && i < 95; i++)
		low[i] = tolower((unsigned char)name[i]);
	low[i] = 0;
	return strstr(low, "christmas") || strstr(low, "xmas");
}
static bool OutOfSeason(const char *name)
{
	if(!IsChristmas(name))
		return false;
	time_t t = time(NULL);
	struct tm *d = localtime(&t);
	if(!d)
		return false;
	int day = (d->tm_mon + 1) * 100 + d->tm_mday;
	return day > 101 && day < 1120;
}

// tim63: a channel for the shuffle: any but the one playing and those played lately (two thirds of
// them are left out, newest first, so each has its turn). readyOnly: only those with songs on the card.
static bool ShufflePick(char *out, bool readyOnly)
{
	static u32 seed = 0;
	static short pool[PANDORA_MAX_STATIONS], since[PANDORA_MAX_STATIONS];
	out[0] = 0;
	if(stLock == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(stLock);
	int n = 0;
	if(WiiSettings.pandoraShuffleAll == 2) // tim72: those chosen, however few
	{
		FirstPicks();
		for(int i = 0; i < stCount && n < PANDORA_MAX_STATIONS; i++)
			if(stInfo[i].pick && !stInfo[i].shuffle)
				pool[n++] = i;
	}
	bool chosen = n > 0; // (none chosen: those played before)
	for(int all = WiiSettings.pandoraShuffleAll == 1 ? 1 : 0; !chosen && all < 2 && n < 3; all++)
	{
		// only those played before; all of them if that leaves fewer than 3
		n = 0;
		for(int i = 0; i < stCount && n < PANDORA_MAX_STATIONS; i++)
		{
			if(stInfo[i].shuffle || (!all && stInfo[i].last <= 0) || OutOfSeason(stInfo[i].name))
				continue;
			pool[n++] = i;
		}
	}
	int total = n;
	LWP_MutexLock(infoLock);
	int past = shufPastN < SHUF_PAST ? shufPastN : SHUF_PAST;
	for(int i = 0; i < n; i++)
	{
		since[i] = 999; // how many channels ago it played
		for(int k = 0; k < past && since[i] == 999; k++)
			if(strcmp(shufPast[(shufPastN - 1 - k) % SHUF_PAST], stInfo[pool[i]].token) == 0)
				since[i] = k;
	}
	LWP_MutexUnlock(infoLock);
	int rest = total * 2 / 3;
	if(rest < 1) rest = 1;
	int left = 0;
	for(; rest >= 1 && !left; rest = rest > 1 ? rest / 2 : 0) // (few with songs on the card: a shorter rest)
	{
		for(int i = 0; i < n; i++)
			if(since[i] >= rest && (!readyOnly || PandoraStationReady(stInfo[pool[i]].token) > 0))
				left++;
		if(left)
		{
			seed = (seed ^ (u32)gettime()) * 1664525u + 1013904223u;
			seed ^= seed >> 15;
			int k = seed % left;
			for(int i = 0; i < n && !out[0]; i++)
				if(since[i] >= rest && (!readyOnly || PandoraStationReady(stInfo[pool[i]].token) > 0) && k-- == 0)
					snprintf(out, 64, "%s", stInfo[pool[i]].token);
		}
	}
	LWP_MutexUnlock(stLock);
	return out[0] != 0;
}

// tim63: the shuffle was switched on or off: the song playing now counts as the first
void PandoraShuffleSwitched()
{
	if(infoLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(infoLock);
	shufCount = 1;
	shufNext[0] = 0;
	LWP_MutexUnlock(infoLock);
	StreamLogNote("channel shuffle: %s", WiiSettings.pandoraShuffle ? "on" : "off");
}

// tim63: the shuffle's line on the song's page, "" when it is off
void PandoraShuffleText(char *out, int size)
{
	static char next[64], name[96];
	out[0] = 0;
	if(!WiiSettings.pandoraShuffle || infoLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(infoLock);
	int n = shufCount;
	snprintf(next, sizeof(next), "%s", shufNext);
	static char here[64];
	snprintf(here, sizeof(here), "%s", shufPastN ? shufPast[(shufPastN - 1) % SHUF_PAST] : "");
	LWP_MutexUnlock(infoLock);
	if(WiiSettings.pandoraShuffleAll == 2 && !next[0] && OnlyPick(here))
	{
		snprintf(out, size, "Only this channel is chosen");
		return;
	}
	bool known = next[0] && PandoraStationName(next, name, sizeof(name));
	if(n < ShuffleSongs())
		snprintf(out, size, known ? "Song %d of %d, then %s" : "Song %d of %d", n, ShuffleSongs(), name);
	else
		snprintf(out, size, known ? "Next: %s" : "Getting the next channel ready", name);
}

// tim57: a station has gained or lost its songs on the card: the page reads its tiles again
static void ReadyChanged()
{
	if(stLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(stLock);
	stVersion++;
	LWP_MutexUnlock(stLock);
}

int PandoraArtFile(const char *token, char *out, int size)
{
	char dir[1100];
	out[0] = 0;
	if(stLock == LWP_MUTEX_NULL || !ArtDir(dir, sizeof(dir)))
		return 0;
	LWP_MutexLock(stLock);
	StInfo *st = FindStation(token);
	int v = st && st->have ? st->version : 0;
	if(v)
		ArtPath(out, size, dir, token, st->have);
	LWP_MutexUnlock(stLock);
	return v;
}

void PandoraArtShow(int first, bool open)
{
	artFirst = first;
	artOpen = open;
}

// the calendar days between then and now, by the Wii's own (local) clock
void PandoraWhen(double last, char *out, int size)
{
	out[0] = 0;
	if(last <= 0)
		return;
	double offset = (double)PandoraClockOffset();
	int days = (int)(floor((double)time(NULL) / 86400.0) - floor((last + offset) / 86400.0));
	if(days <= 0)
		snprintf(out, size, "Today");
	else if(days == 1)
		snprintf(out, size, "Yesterday");
	else if(days < 60)
		snprintf(out, size, "%d days ago", days);
	else if(days < 365)
		snprintf(out, size, "%d months ago", days / 30);
	else if(days < 730)
		snprintf(out, size, "1 year ago");
	else
		snprintf(out, size, "%d years ago", days / 365);
}
