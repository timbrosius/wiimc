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

// netLock: one Pandora request at a time (GUI and MPlayer threads both make them).
// infoLock: the current song; held only for a copy, so the screen never waits on the network.
static mutex_t netLock = LWP_MUTEX_NULL;
static mutex_t infoLock = LWP_MUTEX_NULL;

static PandoraSong *queue = NULL;
static int queueCount = 0, queuePos = 0;
static char stationToken[64];
static char stationName[128];

static PandoraSong current;
static bool haveCurrent = false;

static void Init()
{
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
	LWP_MutexUnlock(netLock);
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
static u8 warmStack[32*1024] ATTRIBUTE_ALIGN(32);
static PandoraStation *warmList = NULL;   // guarded by netLock
static int warmCount = -1;
static u64 warmTime = 0;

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
	if(ExitRequested)
		return NULL;
	if(!NetworkIsReady())
	{
		StreamLogNote("Pandora warm-up: the Wii's network did not start in 2 minutes after launch");
		return NULL;
	}
	int netSecs = (int)diff_sec(t0, gettime());
	u64 t1 = gettime();
	netWanted++; // the link watch looks after the connection meanwhile
	NetWatchStart();
	PandoraStation *list = NULL;
	int n = -1;
	LWP_MutexLock(netLock);
	if(SignIn())
		n = PandoraGetStations(&list);
	if(n > 0)
	{
		free(warmList);
		warmList = list;
		warmCount = n;
		warmTime = gettime();
	}
	else
		free(list);
	char err[256];
	snprintf(err, sizeof(err), "%s", PandoraError());
	LWP_MutexUnlock(netLock);
	netWanted--;
	if(n > 0)
		StreamLogNote("Pandora warm-up: network up %d s after launch; signed in and got %d stations in %d s more",
			netSecs, n, (int)diff_sec(t1, gettime()));
	else
		StreamLogNote("Pandora warm-up: network up %d s after launch; sign-in or station list failed after %d s (%s)",
			netSecs, (int)diff_sec(t1, gettime()), err);
	return NULL;
}

// for the link watch (netwatch.cpp): Pandora needs the network although no song is loaded
bool PandoraNetWanted()
{
	return netWanted > 0;
}

void PandoraWarmUp()
{
	Init();
	if(!WiiSettings.pandoraEmail[0] || !WiiSettings.pandoraPassword[0] || warmThread != LWP_THREAD_NULL)
		return;
	LWP_CreateThread(&warmThread, WarmUpThread, NULL, warmStack, sizeof(warmStack), 40);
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
static void SetCurrent(const PandoraSong *s, const char *file)
{
	LWP_MutexLock(infoLock);
	current = *s;
	haveCurrent = true;
	snprintf(curPath, sizeof(curPath), "%s", file ? file : s->audioUrl);
	curStart = gettime();
	snprintf(loadedFile, 1024, "%s", curPath);
	snprintf(loadedFileDisplay, 128, "%.60s - %.60s", s->artist, s->title);
	LWP_MutexUnlock(infoLock);
}

// next block of songs for the station; call with netLock held
// tim38: every request for more songs goes through here, and each one is noted in
// streamlog.txt with how many songs came back, or Pandora's exact refusal (code and message),
// and how many requests were made in the hour before. Pandora is known to refuse with code
// 1039 ("too many requests for a new playlist") at some rate it does not publish.
static u64 listTimes[64];
static int listCount = 0;
static int GetSongList(PandoraSong **songs)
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
		return -1;
	}
	int n = PandoraGetPlaylist(stationToken, songs);
	if(n > 0)
		StreamLogNote("Pandora song list: %d songs (request %d in the last hour)", n, lastHour);
	else if(PandoraErrorCode() >= 0)
		StreamLogNote("Pandora song list REFUSED: code %d, \"%s\" (request %d in the last hour)",
			PandoraErrorCode(), PandoraError(), lastHour);
	else
		StreamLogNote("Pandora song list: no answer (%s) (request %d in the last hour)", PandoraError(), lastHour);
	return n;
}

static bool FetchSongs()
{
	PandoraSong *songs = NULL;
	int n = -1;
	for(int attempt = 0; attempt < 3 && n < 0; attempt++)
	{
		n = GetSongList(&songs);
		if(n < 0 && PandoraErrorCode() == 1039)
			break; // asking again at once would only make it worse
	}
	if(n <= 0)
		return false;
	free(queue);
	queue = songs;
	queueCount = n;
	queuePos = 0;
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
	int songRounds;    // rounds of trying to download the song that failed
	float seconds;     // how long the song's download took
} PfSlot;

static lwp_t pfThread = LWP_THREAD_NULL;
static u8 pfStack[64*1024] ATTRIBUTE_ALIGN(32);
static mutex_t pfLock = LWP_MUTEX_NULL;   // guards pfSlots and pfGen
static PfSlot pfSlots[PF_SLOTS];
static int pfGen = 0;                     // goes up when a station starts: work begun before that is dropped
static volatile int pfAbort = 0;
static volatile int pfStarting = 0;      // a station is starting: its first song is wanted on the card
static int pfCounter = 0;
static void SaveKept(); // (tim40, below; download thread only)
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

// removes the files in our folder that no slot refers to (only p<number>.mp3/.aac/.jpg)
static void CleanCache()
{
	static char keep[PF_SLOTS*2][1100]; // static: only the download thread comes here
	int nKeep = 0;
	LWP_MutexLock(pfLock);
	for(int i = 0; i < PF_SLOTS; i++)
	{
		if(!pfSlots[i].token[0])
			continue;
		if(pfSlots[i].song[0]) strcpy(keep[nKeep++], pfSlots[i].song);
		if(pfSlots[i].cover[0]) strcpy(keep[nKeep++], pfSlots[i].cover);
	}
	LWP_MutexUnlock(pfLock);

	char dir[1100];
	if(!CacheDir(dir, sizeof(dir)))
		return;
	DIR *d = opendir(dir);
	if(!d)
		return;
	struct dirent *e;
	static char full[1400];
	while((e = readdir(d)) != NULL)
	{
		int num; char tail[8];
		if(sscanf(e->d_name, "p%d.%7s", &num, tail) != 2 || (strcasecmp(tail, "mp3") != 0
				&& strcasecmp(tail, "aac") != 0 && strcasecmp(tail, "jpg") != 0))
			continue;
		if(num > pfCounter)
			pfCounter = num; // (tim40) new files never take the name of one kept from before
		snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
		bool wanted = false;
		for(int i = 0; i < nKeep && !wanted; i++)
			wanted = strcmp(full, keep[i]) == 0;
		if(!wanted)
			remove(full);
	}
	closedir(d);
}

// the song k places after the one due (k = 0: queue[queuePos]); asks Pandora for more songs
// when the queue is too short. Call with netLock held.
static bool PeekAhead(int k, PandoraSong *out)
{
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
		free(queue);
		queue = q;
		queueCount = keep + n;
		queuePos = 0;
	}
	if(queuePos + k >= queueCount)
		return false;
	*out = queue[queuePos + k];
	return true;
}

// downloads s into path, trying for up to 5 minutes; each try carries on where the last stopped
static bool FetchSong(const PandoraSong *s, const char *path, float *seconds)
{
	FILE *f = fopen(path, "wb");
	if(!f)
	{
		StreamLogNote("download: couldn't create %s on the card", path);
		return false;
	}
	u64 t0 = gettime();
	u32 have = 0, total = 0;
	int tries = 0;
	bool ok = false;
	// (the connection can drop for minutes at a time: a few seconds apart at first, then every 15 s)
	while(!pfAbort && !ExitRequested && (tries == 0 || diff_sec(t0, gettime()) < 300))
	{
		tries++;
		u32 t = 0;
		int r = http_download_part(s->audioUrl, f, have, &t, &pfAbort);
		if(t) total = t;
		if(r >= 0) // (less than before when the server sent the whole file again)
			have = r;
		if(total && have >= total)
		{
			ok = true;
			break;
		}
		if(pfAbort || ExitRequested)
			break;
		char reason[100], net[160];
		snprintf(reason, sizeof(reason), "%s", http_last_error());
		http_net_check(net, sizeof(net));
		StreamLogNote("download: try %d stopped at %u of %u kB (%s); %s", tries, have/1024, total/1024, reason, net);
		int pause = tries < 3 ? 30 : 150; // tenths of a second
		for(int i = 0; i < pause && !pfAbort && !ExitRequested; i++)
			usleep(100000);
	}
	fclose(f);
	*seconds = diff_msec(t0, gettime()) / 1000.0f;
	if(ok)
		StreamLogNote("download: song ready, %u kB in %.1f s (%d tr%s): \"%s - %s\"",
			total/1024, *seconds, tries, tries == 1 ? "y" : "ies", s->artist, s->title);
	else
	{
		StreamLogNote("download: gave up after %.1f s, %u of %u kB%s: \"%s - %s\"", *seconds,
			have/1024, total/1024, (pfAbort || ExitRequested) ? " (no longer needed)" : "", s->artist, s->title);
		remove(path);
	}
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

		LWP_MutexLock(pfLock);
		int gen = pfGen;
		LWP_MutexUnlock(pfLock);

		// what is wanted
		int n = 1;
		// after a failed request for more songs: ask again in 30 s when Pandora didn't answer,
		// in 10 minutes when Pandora answered with a refusal (it may limit how often songs are asked for)
		bool asked = pandoraFailed == 0 || diff_sec(pandoraFailed, gettime()) >= (u32)pandoraWait;
		LWP_MutexLock(netLock);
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
			for(int k = 0; k <= ahead; k++)
			{
				if(!PeekAhead(k, &plan[n]))
				{
					if(k > 0)
					{
						pandoraFailed = gettime();
						pandoraWait = PandoraErrorCode() >= 0 ? 600 : 30;
					}
					break;
				}
				if(k > 0)
					pandoraFailed = 0;
				n++;
			}
		}
		else
			have = false;
		LWP_MutexUnlock(netLock);
		if(!have || !CacheDir(dir, sizeof(dir)))
			continue;

		// pick the next thing to download, most urgent first
		int job = -1;
		bool jobCover = false;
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
		for(int pass = 0; pass < 2 * n && job < 0; pass++)
		{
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
				snprintf(s->song, sizeof(s->song), "%s/p%d.%s", dir, ++pfCounter,
					strcmp(plan[i].format, "mp3") == 0 ? "mp3" : "aac");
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
			}
			continue;
		}

		float seconds = 0;
		bool ok = jobCover ? FetchCover(&plan[job], path) : FetchSong(&plan[job], path, &seconds);

		bool pause = false;
		bool saveNow = false;
		bool aborted = pfAbort != 0;
		LWP_MutexLock(pfLock);
		if(gen == pfGen && strcmp(slot->token, plan[job].trackToken) == 0)
		{
			if(jobCover)
				slot->coverState = ok ? PF_DONE : PF_FAILED;
			else if(ok)
			{
				slot->songState = PF_DONE;
				saveNow = true;
				slot->seconds = seconds;
			}
			else
			{
				// one more round later; after two failed rounds the song is streamed or passed over
				slot->songRounds++;
				slot->songState = slot->songRounds >= 2 ? PF_FAILED : PF_NONE;
				pause = !aborted;
			}
		}
		else if(ok)
			remove(path); // a new station started meanwhile
		LWP_MutexUnlock(pfLock);
		if(saveNow)
			SaveKept();
		for(int i = 0; pause && i < 100 && !pfAbort && !ExitRequested; i++) // 10 s
			usleep(100000);
	}
	return NULL;
}

/****************************************************************************
 * Songs kept between sessions (tim40)
 * The songs downloaded ahead that have not been played yet are listed in
 * <app folder>/pandora_cache/saved.txt, with what is needed to play them
 * (file, cover, artist, title...). When the same station is started again,
 * the first of them plays at once, before anything is asked of Pandora, and
 * the rest follow; new songs are fetched behind them. Songs of any other
 * station are dropped when a station starts. Like/Dislike may not register
 * for a song kept from an earlier day (Pandora's song references expire).
 ***************************************************************************/
static mutex_t saveLock = LWP_MUTEX_NULL;

static void Clean(char *dst, const char *src, int size) // no tabs or line breaks in a field
{
	snprintf(dst, size, "%s", src ? src : "");
	for(char *c = dst; *c; c++)
		if(*c == '\t' || *c == '\r' || *c == '\n')
			*c = ' ';
}

// writes the list of downloaded songs not yet played, in the order they will play
static void SaveKept()
{
	static PandoraSong ahead[PF_AHEAD + 2];
	static char station[64];
	static char line[3200];
	char dir[1100], path[1200];
	if(saveLock == LWP_MUTEX_NULL || pfLock == LWP_MUTEX_NULL || !CacheDir(dir, sizeof(dir)))
		return;
	LWP_MutexLock(saveLock);
	int n = 0;
	LWP_MutexLock(netLock);
	snprintf(station, sizeof(station), "%s", stationToken);
	for(int k = 1; queue && queuePos + k < queueCount && n < PF_AHEAD + 2; k++)
		ahead[n++] = queue[queuePos + k];
	LWP_MutexUnlock(netLock);

	snprintf(path, sizeof(path), "%s/saved.txt", dir);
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
	LWP_MutexUnlock(saveLock);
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
static int LoadKept(const char *token, PandoraSong *kept, int max)
{
	char dir[1100], path[1200];
	static char line[3200];
	if(!CacheDir(dir, sizeof(dir)))
		return 0;
	snprintf(path, sizeof(path), "%s/saved.txt", dir);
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
			if(strcmp(cover, "-") != 0 && stat(cover, &sb) == 0)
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
static void ForgetPrefetch()
{
	if(pfLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(pfLock);
	pfAbort = 1;
	pfGen++;
	memset(pfSlots, 0, sizeof(pfSlots));
	LWP_MutexUnlock(pfLock);
}

// the file to play for s: its download, waited for up to limit seconds (in an outage streaming
// would not work either). "" = stream it (its download failed for good, or never came).
// first: called for a station's first song, from the GUI thread.
static void PrefetchedFile(const PandoraSong *s, char *out, size_t size, int limit, bool first)
{
	out[0] = 0;
	if(pfLock == LWP_MUTEX_NULL)
		return;
	u64 t0 = gettime();
	bool said = false;
	while(1)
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

		if(st == PF_DONE)
		{
			if(said)
				StreamLogNote("playing from the card (downloaded in %.1f s; waited %d s for it)", secs, (int)diff_sec(t0, gettime()));
			else
				StreamLogNote("playing from the card (downloaded in %.1f s)", secs);
			return;
		}
		if(st == PF_FAILED)
		{
			StreamLogNote("streaming this song: its download failed");
			return;
		}
		if((!first && controlledbygui == 2) || ExitRequested)
			return;
		if((int)diff_sec(t0, gettime()) >= limit)
		{
			StreamLogNote("streaming this song: it was not downloaded after %d s", limit);
			if(first)
				pfAbort = 1; // it will stream: don't let its download compete with it
			return;
		}
		if(!said)
		{
			said = true;
			if(!first)
				StreamLogNote("waiting for this song's download");
		}
		usleep(250000);
	}
}

// For the screensaver: the cover of s on the card. 1 = ready (path in out), 0 = not yet, -1 = there is none
int PandoraCoverFile(const PandoraSong *s, char *out, int size)
{
	out[0] = 0;
	if(!s || !s->coverArt[0] || pfLock == LWP_MUTEX_NULL)
		return -1;
	LWP_MutexLock(pfLock);
	PfSlot *slot = FindSlot(s->trackToken);
	int st = slot ? slot->coverState : PF_NONE;
	if(st == PF_DONE)
		snprintf(out, size, "%s", slot->cover);
	LWP_MutexUnlock(pfLock);
	return st == PF_DONE ? 1 : st == PF_FAILED ? -1 : 0;
}

bool PandoraStartStation(const char *token, const char *name)
{
	Init();
	if(pfLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&pfLock, false);
	ForgetPrefetch();

	// tim40: songs kept from the last session of this station play first, at once
	static PandoraSong kept[PF_AHEAD + 1];
	int nKept = appPath[0] ? LoadKept(token, kept, PF_AHEAD + 1) : 0;

	StartPrefetch(); // (removes the files of songs not kept)
	NetWatchStart();
	netWanted++; // the link watch looks after the connection while the station starts
	u64 t0 = gettime();
	static PandoraSong first; // static: only the GUI thread comes here
	bool ok = false;
	LWP_MutexLock(netLock);
	snprintf(stationToken, sizeof(stationToken), "%s", token);
	snprintf(stationName, sizeof(stationName), "%s", name ? name : "");
	if(nKept > 0)
	{
		PandoraSong *q = (PandoraSong *)malloc(sizeof(PandoraSong) * nKept);
		if(q)
		{
			memcpy(q, kept, sizeof(PandoraSong) * nKept);
			free(queue);
			queue = q;
			queueCount = nKept;
			queuePos = 0;
			ok = true;
		}
	}
	if(!ok)
	{
		nKept = 0;
		ok = FetchSongs();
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
		StreamLogNote("station \"%s\": %d song%s kept from last time; playing the first at once",
			stationName, nKept, nKept == 1 ? "" : "s");
	}
	else
	{
		// tim36: the first song is downloaded before it plays, like every other song. If it is
		// not on the card after 90 s (was 40) it is streamed after all. tim39's log: the
		// connection was down at the start, the song streamed after 40 s and died at once; when
		// the link drops, the link watch now has it back within about 30 s.
		int listSecs = (int)diff_sec(t0, gettime());
		u64 t1 = gettime();
		pfStarting = 1;
		PrefetchedFile(&first, file, sizeof(file), 90, true);
		pfStarting = 0;
		StreamLogNote("station \"%s\": songs from Pandora in %d s, first song %s after %d s more", stationName, listSecs,
			file[0] ? "on the card" : "NOT on the card (streaming it)", (int)diff_sec(t1, gettime()));
	}

	LWP_MutexLock(netLock); // (the download thread reads the queue and the current song together)
	SetCurrent(&first, file[0] ? file : NULL);
	LWP_MutexUnlock(netLock);
	netWanted--;
	saveWanted = 1; // the song now playing is no longer among the kept ones

	// remember it for the "most recently played" order (saved now, in case of a power-off)
	PandoraRememberStation(WiiSettings.pandoraRecent, sizeof(WiiSettings.pandoraRecent), token);
	SaveSettings(SILENT);
	return true;
}

// tim38: which song to play next. The due song when it is on the card. When it is not, and a
// later song is, the songs in between are passed over (after 15 s if the due song is still
// downloading): in an outage the due song cannot arrive, and streaming it cannot work either.
// Otherwise wait for the due song, up to 5 minutes, and then stream it as before.
// Returns the song in *s and its file in file ("" = stream it). Call without any lock held.
static void ChooseNext(PandoraSong *s, char *file, int size)
{
	static PandoraSong look[PF_AHEAD + 2]; // static: only the MPlayer thread comes here
	u64 t0 = gettime();
	bool said = false;
	file[0] = 0;
	while(1)
	{
		LWP_MutexLock(netLock);
		int n = 0;
		for(int k = 0; queue && queuePos + k < queueCount && n < PF_AHEAD + 2; k++)
			look[n++] = queue[queuePos + k];
		LWP_MutexUnlock(netLock);
		if(n == 0)
			return;
		*s = look[0];

		int dueState = PF_NONE, ready = -1;
		float secs = 0;
		LWP_MutexLock(pfLock);
		for(int k = 0; k < n; k++)
		{
			PfSlot *slot = FindSlot(look[k].trackToken);
			int st = slot ? slot->songState : PF_NONE;
			if(k == 0)
				dueState = st;
			if(st == PF_DONE)
			{
				ready = k;
				snprintf(file, size, "%s", slot->song);
				secs = slot->seconds;
				break;
			}
		}
		int waited = (int)diff_sec(t0, gettime());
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
		LWP_MutexUnlock(pfLock);

		if(ready == 0)
		{
			if(said)
				StreamLogNote("playing from the card (downloaded in %.1f s; waited %d s for it)", secs, waited);
			else
				StreamLogNote("playing from the card (downloaded in %.1f s)", secs);
			return;
		}
		if(skip)
		{
			*s = look[ready];
			LWP_MutexLock(netLock); // the queue may have been rebuilt meanwhile: find the song by its token
			for(int i = queuePos; queue && i < queueCount; i++)
				if(strcmp(queue[i].trackToken, look[ready].trackToken) == 0)
				{
					queuePos = i;
					break;
				}
			LWP_MutexUnlock(netLock);
			StreamLogNote("passed over %d song%s not on the card (first: \"%s - %s\"); playing the next one that is",
				ready, ready == 1 ? "" : "s", look[0].artist, look[0].title);
			return;
		}
		file[0] = 0;
		if(dueState == PF_FAILED)
		{
			StreamLogNote("streaming this song: its download failed and no later song is on the card");
			return;
		}
		if(controlledbygui == 2 || ExitRequested)
			return;
		if(waited >= 300)
		{
			StreamLogNote("streaming this song: it was not downloaded after 300 s");
			return;
		}
		if(!said)
		{
			said = true;
			StreamLogNote("waiting for this song's download (no later song is on the card)");
		}
		usleep(250000);
	}
}

bool PandoraAdvance()
{
	Init();
	LWP_MutexLock(netLock);
	bool ok = true;
	if(queuePos + 1 < queueCount)
		queuePos++;
	else
		ok = FetchSongs(); // the song addresses expire, so fetch only when needed
	LWP_MutexUnlock(netLock);
	if(!ok)
	{
		LWP_MutexLock(infoLock);
		haveCurrent = false;
		LWP_MutexUnlock(infoLock);
		return false;
	}
	static PandoraSong s; // static: only the MPlayer thread comes here
	static char file[1100];
	ChooseNext(&s, file, sizeof(file));
	LWP_MutexLock(netLock); // (the download thread reads the queue and the current song together)
	SetCurrent(&s, file[0] ? file : NULL);
	LWP_MutexUnlock(netLock);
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
	if(r == 0 && love)
	{
		LWP_MutexLock(infoLock);
		if(haveCurrent && strcmp(current.trackToken, s.trackToken) == 0)
			current.rating = 1;
		LWP_MutexUnlock(infoLock);
	}
	return r;
}
