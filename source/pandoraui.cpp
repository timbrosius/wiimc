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

	LWP_MutexLock(netLock);
	if(SignIn())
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
	if(diff_sec(t0, gettime()) >= 10)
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
static bool FetchSongs()
{
	PandoraSong *songs = NULL;
	int n = -1;
	for(int attempt = 0; attempt < 3 && n < 0; attempt++)
		if(SignIn())
			n = PandoraGetPlaylist(stationToken, &songs);
	if(n <= 0)
		return false;
	free(queue);
	queue = songs;
	queueCount = n;
	queuePos = 0;
	return true;
}

/****************************************************************************
 * Songs fetched ahead (tim33)
 * The first song of a station streams, so it starts at once. While a song
 * plays, the next one is downloaded whole into <app folder>/pandora_cache
 * and then played from the card, so gaps in the connection are not heard.
 * Files are named p1.mp3, p2.mp3 ... (.aac for AAC songs); only the playing song's file and the
 * one being fetched are kept. Nothing outside that folder is touched.
 ***************************************************************************/

enum { PF_NONE, PF_BUSY, PF_DONE, PF_FAILED };

static lwp_t pfThread = LWP_THREAD_NULL;
static u8 pfStack[64*1024] ATTRIBUTE_ALIGN(32);
static mutex_t pfLock = LWP_MUTEX_NULL;   // guards the pf* fields
static char pfToken[512];                 // trackToken of the song being or been fetched
static char pfPath[1100];                 // its file on the card
static int pfState = PF_NONE;
static volatile int pfAbort = 0;
static int pfCounter = 0;
static float pfSeconds = 0;               // how long it took

static bool CacheDir(char *dir, size_t size)
{
	if(!appPath[0])
		return false;
	snprintf(dir, size, "%s/pandora_cache", appPath);
	mkdir(dir, 0777);
	return true;
}

// removes the downloaded songs other than keepA and keepB (only p<number>.mp3/.aac in our folder)
static void CleanCache(const char *keepA, const char *keepB)
{
	char dir[1100];
	if(!CacheDir(dir, sizeof(dir)))
		return;
	DIR *d = opendir(dir);
	if(!d)
		return;
	struct dirent *e;
	char full[1400];
	while((e = readdir(d)) != NULL)
	{
		int num; char tail[8];
		if(sscanf(e->d_name, "p%d.%7s", &num, tail) != 2 || (strcasecmp(tail, "mp3") != 0 && strcasecmp(tail, "aac") != 0))
			continue;
		snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
		if((keepA && strcmp(full, keepA) == 0) || (keepB && strcmp(full, keepB) == 0))
			continue;
		remove(full);
	}
	closedir(d);
}

// the song after the current one (fetches more songs from Pandora when the queue has none);
// call with netLock held
static bool PeekNext(PandoraSong *out)
{
	if(queuePos + 1 >= queueCount)
	{
		PandoraSong *songs = NULL;
		int n = -1;
		if(SignIn())
			n = PandoraGetPlaylist(stationToken, &songs);
		if(n <= 0)
			return false;
		// keep the current song at the front so queuePos still points at it
		PandoraSong *q = (PandoraSong *)malloc(sizeof(PandoraSong) * (n + 1));
		if(!q)
		{
			free(songs);
			return false;
		}
		q[0] = queue && queueCount > 0 ? queue[queuePos] : songs[0];
		memcpy(&q[1], songs, sizeof(PandoraSong) * n);
		free(songs);
		free(queue);
		queue = q;
		queueCount = n + 1;
		queuePos = 0;
	}
	*out = queue[queuePos + 1];
	return true;
}

// downloads s into path: up to 6 tries, each carrying on where the last stopped
static bool FetchSong(const PandoraSong *s, const char *path)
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
	// tim34: keep trying for up to 5 minutes (the connection can drop for minutes at a time),
	// a few seconds apart at first, then every 15 s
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
		char reason[100], net[120];
		snprintf(reason, sizeof(reason), "%s", http_last_error());
		http_net_check(net, sizeof(net));
		StreamLogNote("download: try %d stopped at %u of %u kB (%s); %s", tries, have/1024, total/1024, reason, net);
		int pause = tries < 3 ? 30 : 150; // tenths of a second
		for(int i = 0; i < pause && !pfAbort && !ExitRequested; i++)
			usleep(100000);
	}
	fclose(f);
	pfSeconds = diff_msec(t0, gettime()) / 1000.0f;
	if(ok)
		StreamLogNote("download: next song ready, %u kB in %.1f s (%d tr%s): \"%s - %s\"",
			total/1024, pfSeconds, tries, tries == 1 ? "y" : "ies", s->artist, s->title);
	else
	{
		StreamLogNote("download: gave up after %.1f s, %u of %u kB%s: \"%s - %s\"", pfSeconds,
			have/1024, total/1024, pfAbort ? " (no longer needed)" : "", s->artist, s->title);
		remove(path);
	}
	return ok;
}

static void *PrefetchThread(void *arg)
{
	while(!ExitRequested)
	{
		usleep(500000);

		// only while a Pandora song plays, and once it has had a few seconds to get going
		char playing[1100];
		LWP_MutexLock(infoLock);
		bool have = haveCurrent;
		snprintf(playing, sizeof(playing), "%s", curPath);
		u64 started = curStart;
		LWP_MutexUnlock(infoLock);
		if(!have || strcmp(loadedFile, playing) != 0 || diff_sec(started, gettime()) < 4)
			continue;

		PandoraSong next;
		LWP_MutexLock(netLock);
		bool got = PeekNext(&next);
		LWP_MutexUnlock(netLock);
		if(!got)
		{
			for(int i = 0; i < 60 && !ExitRequested; i++) // Pandora didn't answer: wait 30 s
				usleep(500000);
			continue;
		}

		char dir[1100], path[1100];
		if(!CacheDir(dir, sizeof(dir)))
			continue;
		LWP_MutexLock(pfLock);
		if(strcmp(pfToken, next.trackToken) == 0 && pfState != PF_NONE)
		{
			LWP_MutexUnlock(pfLock);
			continue; // already fetched, being fetched, or failed: nothing to do
		}
		snprintf(pfToken, sizeof(pfToken), "%s", next.trackToken);
		snprintf(path, sizeof(path), "%s/p%d.%s", dir, ++pfCounter, strcmp(next.format, "mp3") == 0 ? "mp3" : "aac");
		snprintf(pfPath, sizeof(pfPath), "%s", path);
		pfState = PF_BUSY;
		pfAbort = 0;
		LWP_MutexUnlock(pfLock);

		CleanCache(playing, path);
		bool ok = FetchSong(&next, path);

		LWP_MutexLock(pfLock);
		if(strcmp(pfToken, next.trackToken) == 0)
		{
			pfState = ok ? PF_DONE : PF_FAILED;
		}
		LWP_MutexUnlock(pfLock);
	}
	return NULL;
}

static void StartPrefetch()
{
	if(pfLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&pfLock, false);
	if(pfThread == LWP_THREAD_NULL && appPath[0])
	{
		CleanCache(NULL, NULL); // songs left from an earlier session
		LWP_CreateThread(&pfThread, PrefetchThread, NULL, pfStack, sizeof(pfStack), 40);
	}
}

static void ForgetPrefetch()
{
	if(pfLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(pfLock);
	pfAbort = 1;
	pfToken[0] = 0;
	pfState = PF_NONE;
	LWP_MutexUnlock(pfLock);
}

// the file to play for s: its download when ready (waits up to 20 s for one under way),
// otherwise "" (stream it)
static void PrefetchedFile(const PandoraSong *s, char *out, size_t size)
{
	out[0] = 0;
	if(pfLock == LWP_MUTEX_NULL)
		return;
	u64 t0 = gettime();
	for(int i = 0; i < 1200; i++) // tim34: up to 5 minutes (was 20 s)
	{
		LWP_MutexLock(pfLock);
		bool mine = strcmp(pfToken, s->trackToken) == 0;
		int st = pfState;
		if(mine && st == PF_DONE)
			snprintf(out, size, "%s", pfPath);
		LWP_MutexUnlock(pfLock);

		if(!mine)
		{
			StreamLogNote("streaming this song: it was not downloaded ahead");
			return;
		}
		if(st == PF_DONE)
		{
			if(i > 0)
				StreamLogNote("playing from the card (downloaded in %.1f s; waited %d s for it)", pfSeconds, (int)diff_sec(t0, gettime()));
			else
				StreamLogNote("playing from the card (downloaded in %.1f s)", pfSeconds);
			return;
		}
		if(st != PF_BUSY)
		{
			StreamLogNote("streaming this song: its download failed");
			return;
		}
		if(i == 0)
			StreamLogNote("waiting for this song's download to finish");
		if(controlledbygui == 2 || ExitRequested)
			return;
		usleep(250000);
	}
	LWP_MutexLock(pfLock);
	pfAbort = 1; // stop it: the song streams instead
	LWP_MutexUnlock(pfLock);
	StreamLogNote("streaming this song: its download was not done after 5 minutes");
}

bool PandoraStartStation(const char *token, const char *name)
{
	Init();
	ForgetPrefetch();
	StartPrefetch();
	LWP_MutexLock(netLock);
	snprintf(stationToken, sizeof(stationToken), "%s", token);
	snprintf(stationName, sizeof(stationName), "%s", name ? name : "");
	bool ok = FetchSongs();
	if(ok)
		SetCurrent(&queue[0], NULL); // the first song streams, so it starts at once
	LWP_MutexUnlock(netLock);

	if(ok) // remember it for the "most recently played" order (saved now, in case of a power-off)
	{
		PandoraRememberStation(WiiSettings.pandoraRecent, sizeof(WiiSettings.pandoraRecent), token);
		SaveSettings(SILENT);
	}
	return ok;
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
	static PandoraSong s; // static: only the MPlayer thread comes here
	if(ok)
		s = queue[queuePos];
	LWP_MutexUnlock(netLock);
	if(!ok)
	{
		LWP_MutexLock(infoLock);
		haveCurrent = false;
		LWP_MutexUnlock(infoLock);
		return false;
	}
	// tim33: play it from the card when it was downloaded ahead
	static char file[1100];
	PrefetchedFile(&s, file, sizeof(file));
	SetCurrent(&s, file[0] ? file : NULL);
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
