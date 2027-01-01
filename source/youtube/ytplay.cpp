/****************************************************************************
 * WiiMC - Tim's build
 * ytplay.cpp (see ytplay.h)
 *
 * One thread does everything that waits for the network: searching, asking where
 * a video's files are, and fetching the video ahead of the player. A video is
 * joined from YouTube's separate picture and sound on the card (ytfilm.c) in
 * apps/wiimc/youtube_cache; its pieces are removed when it is closed.
 ***************************************************************************/

#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <ogc/lwp_watchdog.h>

#include "ytplay.h"
#include "ytclient.h"
#include "ytfilm.h"
#include "ytlive.h"
#include "ytnet.h"
#include "../wiimc.h"
#include "../filebrowser.h"
#include "../netwatch.h"
#include "../streamlog.h"
#include "../utils/http.h"
#include "../utils/mem2_manager.h"
extern "C" {
#include "../utils/wiitls.h"
}

#define SEARCH_FILE "ytq://"
#define TEST_ID "aqz-KE-bpKQ"
#define TEST_TITLE "Test video: Big Buck Bunny (10:35)"
#define MAX_HITS 24
#define START_SECONDS 20        // on the card before a video starts, when the connection is fast enough
#define START_SECONDS_SLOW 60   // and when it is slower than even the smallest version needs

enum { JOB_NONE, JOB_SEARCH, JOB_VIDEO };

static u8 stack[64*1024] ATTRIBUTE_ALIGN(32);
static lwp_t thread = LWP_THREAD_NULL;
static mutex_t filmLock = LWP_MUTEX_NULL;  // the pointer 'film' and what it points to
static mutex_t clusterLock = LWP_MUTEX_NULL; // used by ytfilm.c

static volatile int job = JOB_NONE;
static volatile bool busy = false;
static volatile int stopNow = 0;           // give up the job; also ends the video's downloads
static volatile int state = YOUTUBE_FAILED;
static volatile bool playerOpen = false;
static volatile bool broke = false;        // the video stopped because of an error
static volatile unsigned changeSpeed = 0;
static volatile int pick = 0, pickNext = -1; // which of video.video[]; the one to change to

static char wantId[24] = "", words[128] = "", heading[160] = "";
static char error[200] = "", brokeWhy[200] = "";
static YtHit hits[MAX_HITS];
static int hitCount = 0;
static YtVideo video;
static YtFilm *film = NULL;
static YtNet net;
static YtLive *live = NULL;                // yt17: a live stream instead of a film
static YtNet listNet;                      // and the connection for its lists
static unsigned lastSpeed = 0;             // bytes a second, from the video before
static u64 noteTime = 0;
static bool heavy = false;                 // yt9: 480 lines came out late on this Wii: up to 360 from now on

// yt9: the player's side (mplayer.c, cache2.c)
extern "C" {
extern volatile int wii_late_frames, wii_late_worst; // pictures over 0.1 s behind the sound; the worst, in ms, since last read
int wii_cache_ahead_kb(void);
}
static bool settingsRead = false;

/****************************************************************************
 * What the C parts need from the Wii
 ***************************************************************************/

static unsigned int Now() { return (unsigned int)ticks_to_millisecs(gettime()); }

static void Tick() // from whatever the thread is doing
{
	if(ExitRequested && !stopNow)
	{
		stopNow = 1;
		if(film) YtFilmStop(film);
		if(live) YtLiveStop(live);
	}
	if(live && playerOpen && diff_sec(noteTime, gettime()) >= 60)
	{
		noteTime = gettime();
		int worst = wii_late_worst;
		wii_late_worst = 0;
		StreamLogNote("YouTube live: player's buffer %d kB, %d s more on the card; connection %u kB/s, stream needs %u kB/s, %u connections made; picture at most %d ms late, %d pictures late so far",
			wii_cache_ahead_kb(), YtLiveReady(live), YtLiveSpeed(live) / 1024, YtLiveNeeds(live) / 1024, net.opened + listNet.opened, worst, wii_late_frames);
		StreamLogMemory("live stream playing");
	}
	if(film && playerOpen && diff_sec(noteTime, gettime()) >= 60)
	{
		noteTime = gettime();
		int ready = YtFilmReady(film), worst = wii_late_worst;
		wii_late_worst = 0;
		char on[40];
		if(ready >= 99999) snprintf(on, sizeof(on), "the rest of the video");
		else snprintf(on, sizeof(on), "%d s more", ready);
		StreamLogNote("YouTube: player's buffer %d kB, %s on the card; connection %u kB/s, video needs %u kB/s, %u connections made; picture at most %d ms late, %d pictures late so far",
			wii_cache_ahead_kb(), on, YtFilmSpeed(film) / 1024, YtFilmNeeds(film) / 1024, net.opened, worst, wii_late_frames);
		StreamLogMemory("video playing");
	}
}

static void Sleep(int ms) { usleep(ms * 1000); Tick(); }

static int SockSend(int fd, const void *buf, int len)
{
	int r = wiitls_send(fd, buf, len, 0);
	return r == 0 || r == -56 || r == -EAGAIN ? 0 : r;
}
static int SockRecv(int fd, void *buf, int len)
{
	int r = wiitls_recv(fd, buf, len, 0);
	return r == -EAGAIN ? -2 : r < 0 ? -1 : r;
}
static void SockClose(int fd) { wiitls_close(fd); }
static const YtSockets sockets = { http_tls_open, SockSend, SockRecv, SockClose, Sleep, Now };

static char askNote[160] = "";
static int Ask(void *ctx, const char *url, unsigned int from, unsigned int len)
{
	int r = YtNetAsk(&net, url, from, len);
	if(r != 0 && !stopNow)
	{
		char now[160]; // once for each different reason, not for every try
		snprintf(now, sizeof(now), "%s", net.error[0] ? net.error : http_last_error());
		if(strcmp(now, askNote) != 0)
		{
			snprintf(askNote, sizeof(askNote), "%s", now);
			StreamLogNote("YouTube: a request for the video failed: %s", now);
		}
	}
	return r;
}
static int Read(void *ctx, unsigned char *buf, int len)
{
	int r = YtNetRead(&net, buf, len);
	if(r > 0) askNote[0] = 0;
	return r;
}

// yt9: while a video plays, the download goes no faster than it has to. Decrypting it, joining it and
// writing it to the card at full speed takes the Wii's time (and its memory's) from the picture.
static void Pace(int bytes)
{
	static u64 since = 0;
	static u32 got = 0;
	if(!playerOpen || (!film && !live))
	{
		since = 0;
		return;
	}
	u32 rate = live ? YtLiveNeeds(live) : YtFilmNeeds(film);
	int ready = live ? YtLiveReady(live) : YtFilmReady(film), ahead = wii_cache_ahead_kb();
	if(ready < 10 && ahead < (int)(rate / 1024 * 10)) // after a jump, or running short: as fast as it can
	{
		since = 0;
		return;
	}
	u64 now = gettime();
	if(!since || diff_msec(since, now) > 4000) { since = now; got = 0; }
	got += bytes;
	rate = live ? rate * 2 : ready < 30 ? rate * 3 : rate + rate / 2;
	if(rate < 48*1024) rate = 48*1024;
	int early = (int)((u64)got * 1000 / rate) - (int)diff_msec(since, now);
	while(early > 20 && !stopNow)
	{
		int ms = early > 100 ? 100 : early;
		Sleep(ms);
		early -= ms;
	}
}
static void ClusterLock(void *ctx, int on) { if(on) LWP_MutexLock(clusterLock); else LWP_MutexUnlock(clusterLock); }
static void Note(const char *text) { StreamLogNote("%s", text); }

// yt17: a live stream (ytlive.c)
static int LiveGet(void *ctx, int which, const char *url)
{
	YtNet *n = which ? &net : &listNet;
	int r = YtNetGet(n, url);
	if(r != 0 && !stopNow)
	{
		char now[160];
		snprintf(now, sizeof(now), "%s", n->error[0] ? n->error : http_last_error());
		if(strcmp(now, askNote) != 0)
		{
			snprintf(askNote, sizeof(askNote), "%s", now);
			StreamLogNote("YouTube live: a request for %s failed: %s", which ? "a piece" : "the list", now);
		}
	}
	return r;
}
static int LiveRead(void *ctx, int which, unsigned char *buf, int len)
{
	int r = YtNetBody(which ? &net : &listNet, buf, len);
	if(r > 0) askNote[0] = 0;
	return r;
}
static int LiveRefresh(void *ctx, char *url, int size)
{
	static YtVideo again;
	static int turn = 0;
	YtClientForget();
	YtClientTurn(turn++ & 1);
	if(YtClientVideo(video.id, &again) != 0 || !again.live)
		return -1;
	snprintf(url, size, "%s", again.hls);
	return 0;
}

static int Refresh(void *ctx, YtSource *v, YtSource *a) // the addresses have run out (after about 6 hours)
{
	static YtVideo again;
	// yt13: also when YouTube stops giving the rest of the file (see Probe in ytfilm.c): the same
	// visitor number got the same answer again (Dec 31: 8 new addresses, all refused)
	static int turn = 0;
	YtClientForget();
	YtClientTurn(turn++ & 1);
	if(YtClientVideo(video.id, &again) != 0)
		return -1;
	for(int i = 0; i < again.qualities; i++)
		if(again.video[i].itag == v->itag && again.video[i].size == v->size && again.audio.size == a->size)
		{
			*v = again.video[i];
			*a = again.audio;
			return 0;
		}
	return -1;
}

/****************************************************************************
 * The thread
 ***************************************************************************/

static bool CacheDir(char *dir, int size) // and empty it: only files this wrote (c00000.bin and so on)
{
	if(!appPath[0])
		return false;
	snprintf(dir, size, "%s/youtube_cache", appPath);
	mkdir(dir, 0777);
	DIR *d = opendir(dir);
	if(!d)
		return false;
	static int nums[512];
	int n;
	do
	{
		n = 0;
		struct dirent *e;
		rewinddir(d);
		while(n < 512 && (e = readdir(d)) != NULL)
		{
			int num, end = 0;
			if(strlen(e->d_name) == 10 && sscanf(e->d_name, "c%5d.bin%n", &num, &end) == 1 && end == 10)
				nums[n++] = num;
		}
		for(int i = 0; i < n; i++)
		{
			char path[1100];
			snprintf(path, sizeof(path), "%s/c%05d.bin", dir, nums[i]);
			if(remove(path) != 0) { n = 0; break; }
		}
	} while(n == 512);
	closedir(d);
	return true;
}

static void ReadSettings()
{
	if(settingsRead || !appPath[0])
		return;
	settingsRead = true;
	char path[1100];
	snprintf(path, sizeof(path), "%s/youtube.txt", appPath);
	FILE *f = fopen(path, "rb");
	if(!f)
		return;
	static char text[2048];
	int n = fread(text, 1, sizeof(text) - 1, f);
	fclose(f);
	text[n > 0 ? n : 0] = 0;
	YtClientSettings(text);
	StreamLogNote("YouTube: settings read from youtube.txt");
}

static unsigned Needs(int i) // bytes a second
{
	return (unsigned)(((u64)video.video[i].size + video.audio.size) / (video.seconds > 0 ? video.seconds : 1));
}

// The best version a connection of this speed can keep up with; the 144-line one only when there is no other
// yt13: and one the Wii can decode in time. On Dec 31 854x480 at 30 pictures a second ran up to 0.1 s
// behind the sound all the time, with part of the deblocking left out. 720x480 at 24 (Shin Godzilla) is fine.
static bool TooMuch(int i)
{
	if(YtClientLines() >= 480 || video.height[i] <= 360)
		return false;
	return video.width[i] * video.height[i] * (video.fps[i] > 0 ? video.fps[i] : 30) > 854*480*25;
}
static int Fits(unsigned speed)
{
	int i, last = video.qualities - 1;
	while(last > 0 && video.height[last] < 200 && video.height[last] < video.height[last-1]) last--;
	for(i = 0; i < last; i++)
		if((!heavy || video.height[i] <= 360) && !TooMuch(i) && speed >= Needs(i) / 10 * 12)
			break;
	return i;
}

static void DoSearch()
{
	u64 t0 = gettime();
	static YtHit found[MAX_HITS];
	int n = YtClientSearch(words, found, MAX_HITS);
	StreamLogNote("YouTube: search took %d ms: %d results%s%s", (int)diff_msec(t0, gettime()), n, n < 0 ? ": " : "", n < 0 ? YtClientError() : "");
	if(stopNow)
		return;
	if(n <= 0)
	{
		snprintf(error, sizeof(error), "%s", n < 0 ? YtClientError() : "No videos found.");
		state = YOUTUBE_FAILED;
		return;
	}
	memcpy(hits, found, sizeof(hits));
	hitCount = n;
	snprintf(heading, sizeof(heading), "Results for \"%s\"", words);
	state = YOUTUBE_READY;
}

static void DoLive(const char *dir, u64 t0) // yt17
{
	char err[160];
	YtLiveHost host = { NULL, LiveGet, LiveRead, Sleep, Now, ClusterLock, LiveRefresh, Note, Pace, &stopNow };
	StreamLogNote("YouTube live: \"%s\" (%s); address after %d ms", video.title, video.id, (int)diff_msec(t0, gettime()));
	StreamLogMemory("live stream");
	askNote[0] = 0;
	YtNetInit(&net, &sockets, &stopNow);
	YtNetInit(&listNet, &sockets, &stopNow);
	int lines = YtClientLines() >= 144 ? YtClientLines() : 360;
	YtLive *f = YtLiveOpen(&host, video.hls, dir, lines, lastSpeed, err, sizeof(err));
	if(!f)
	{
		if(!stopNow)
		{
			snprintf(error, sizeof(error), "%s", err);
			StreamLogNote("YouTube live: %s", err);
			state = YOUTUBE_FAILED;
		}
	}
	else
	{
		StreamLogNote("YouTube live: %dx%d, first piece %d ms after the start, connection %u kB/s, stream needs %u kB/s", YtLiveWidth(f), YtLiveLines(f),
			(int)diff_msec(t0, gettime()), YtLiveSpeed(f) / 1024, YtLiveNeeds(f) / 1024);
		noteTime = gettime();
		LWP_MutexLock(filmLock);
		live = f;
		LWP_MutexUnlock(filmLock);
		if(stopNow) YtLiveStop(f);

		YtLiveWork(f); // until stopped or failed

		if(YtLiveError(f)[0] && !stopNow)
		{
			StreamLogNote("YouTube live: %s", YtLiveError(f));
			snprintf(error, sizeof(error), "%s", YtLiveError(f));
			if(state != YOUTUBE_READY)
				state = YOUTUBE_FAILED;
			else
			{
				snprintf(brokeWhy, sizeof(brokeWhy), "The live stream stopped: %s", YtLiveError(f));
				broke = true;
			}
			while(playerOpen && !stopNow) Sleep(50);
		}
		if(YtLiveSpeed(f)) lastSpeed = YtLiveSpeed(f);
		while(playerOpen) usleep(20 * 1000);
		LWP_MutexLock(filmLock);
		live = NULL;
		LWP_MutexUnlock(filmLock);
		YtLiveFree(f);
	}
	YtNetClose(&listNet);
	YtNetClose(&net);
}

static void DoVideo()
{
	static char dir[1100];
	char err[128];
	u64 t0 = gettime();

	if(!CacheDir(dir, sizeof(dir)))
	{
		snprintf(error, sizeof(error), "Can't make the folder youtube_cache on the card");
		state = YOUTUBE_FAILED;
		return;
	}
	YtClientTurn(0);
	if(YtClientVideo(wantId, &video) != 0)
	{
		snprintf(error, sizeof(error), "%s", YtClientError());
		StreamLogNote("YouTube: %s: %s (after %d ms)", wantId, error, (int)diff_msec(t0, gettime()));
		if(!stopNow) state = YOUTUBE_FAILED;
		return;
	}
	if(video.live)
	{
		DoLive(dir, t0);
		return;
	}
	pick = Fits(lastSpeed ? lastSpeed : 0x7fffffff);
	pickNext = -1;
	StreamLogNote("YouTube: \"%s\" (%s), %d:%02d, %d versions; address after %d ms", video.title, video.id,
		video.seconds / 60, video.seconds % 60, video.qualities, (int)diff_msec(t0, gettime()));

	int asked = 0; // yt13: how often it was asked as somebody new
	YtHost host = { NULL, Ask, Read, Sleep, Now, ClusterLock, Refresh, Note, Pace, &stopNow };
	YtNetInit(&net, &sockets, &stopNow);
	while(!stopNow)
	{
		askNote[0] = 0;
		YtFilm *f = YtFilmOpen(&host, &video.video[pick], &video.audio, dir, err, sizeof(err));
		if(!f && YtFilmHeldBack() && asked < 3 && !stopNow)
		{
			asked++;
			StreamLogNote("YouTube: only the start of the video is given; asking again as somebody new (%d)", asked);
			YtClientForget();
			YtClientTurn(asked == 2); // (the third time as the usual app again)
			if(YtClientVideo(wantId, &video) == 0)
			{
				pick = Fits(lastSpeed ? lastSpeed : 0x7fffffff);
				continue;
			}
			snprintf(err, sizeof(err), "%s", YtClientError());
		}
		if(!f)
		{
			if(!stopNow)
			{
				snprintf(error, sizeof(error), "%s", err);
				StreamLogNote("YouTube: %s", err);
				state = YOUTUBE_FAILED;
			}
			break;
		}
		StreamLogNote("YouTube: %dx%d, %d pictures a second, needs %u kB/s; index read %d ms after the start", video.width[pick], video.height[pick],
			video.fps[pick], YtFilmNeeds(f) / 1024, (int)diff_msec(t0, gettime()));
		noteTime = gettime();
		LWP_MutexLock(filmLock);
		film = f;
		LWP_MutexUnlock(filmLock);
		if(stopNow) YtFilmStop(f);

		YtFilmWork(f); // until stopped, changed to another version, or failed

		if(YtFilmError(f)[0] && !stopNow)
		{
			StreamLogNote("YouTube: %s", YtFilmError(f));
			snprintf(error, sizeof(error), "%s", YtFilmError(f));
			if(state != YOUTUBE_READY)
				state = YOUTUBE_FAILED;
			else
			{
				snprintf(brokeWhy, sizeof(brokeWhy), "The video stopped: %s", YtFilmError(f));
				broke = true;
			}
			// what is on the card already can still be watched
			while(playerOpen && !stopNow) Sleep(50);
		}
		if(YtFilmSpeed(f) && YtFilmSpeedSure(f)) lastSpeed = YtFilmSpeed(f);
		while(playerOpen) usleep(20 * 1000); // the player is still reading
		LWP_MutexLock(filmLock);
		film = NULL;
		LWP_MutexUnlock(filmLock);
		YtFilmFree(f);
		if(pickNext < 0 || state == YOUTUBE_FAILED)
			break;
		StreamLogNote("YouTube: the connection gives %u kB/s; changing to %d lines", changeSpeed / 1024, video.height[pickNext]);
		pick = pickNext;
		pickNext = -1;
	}
	YtNetClose(&net);
}

static void *Thread(void *arg)
{
	while(!ExitRequested)
	{
		if(job == JOB_NONE) { usleep(30 * 1000); continue; }
		int j = job;
		job = JOB_NONE;
		ReadSettings();
		if(j == JOB_SEARCH) DoSearch(); else DoVideo();
		busy = false;
	}
	return NULL;
}

static void Begin(int j)
{
	if(thread == LWP_THREAD_NULL)
	{
		LWP_MutexInit(&filmLock, false);
		LWP_MutexInit(&clusterLock, false);
		YtClientInit((YtPostFn)http_post_headers, http_last_error, Note);
		if(LWP_CreateThread(&thread, Thread, NULL, stack, sizeof(stack), 40) < 0)
		{
			thread = LWP_THREAD_NULL;
			snprintf(error, sizeof(error), "Not enough memory");
			state = YOUTUBE_FAILED;
			return;
		}
	}
	NetWatchStart();
	error[0] = 0;
	stopNow = 0;
	broke = false;
	state = YOUTUBE_WORKING;
	busy = true;
	job = j;
}

/****************************************************************************
 * For the menus
 ***************************************************************************/

bool YouTubeBusy() { return busy; }
bool YouTubePlaying() { return playerOpen; }
bool YouTubeActive() { return busy; }
const char *YouTubeError() { return error; }
const char *YouTubeTitle() { return video.title; }

void YouTubeBeginSearch(const char *w)
{
	snprintf(words, sizeof(words), "%s", w);
	Begin(JOB_SEARCH);
}

void YouTubeBeginVideo(const char *file)
{
	snprintf(wantId, sizeof(wantId), "%.20s", YouTubeIsVideo(file) ? file + strlen(YOUTUBE_PREFIX) : file);
	Begin(JOB_VIDEO);
}

void YouTubeCancel()
{
	stopNow = 1;
	if(filmLock == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(filmLock);
	if(film) YtFilmStop(film);
	if(live) YtLiveStop(live);
	LWP_MutexUnlock(filmLock);
}

int YouTubeLook(int *percent)
{
	*percent = -1;
	if(state != YOUTUBE_WORKING)
		return state;
	LWP_MutexLock(filmLock);
	if(live && !YtLiveError(live)[0])
	{
		int ready = YtLiveReady(live), goal = YtLiveGoal(live);
		*percent = ready >= goal ? 100 : ready * 100 / goal;
		if(ready >= goal)
		{
			StreamLogNote("YouTube live: ready to play: %d s on the card, connection %u kB/s, stream needs %u kB/s", ready, YtLiveSpeed(live) / 1024, YtLiveNeeds(live) / 1024);
			state = YOUTUBE_READY;
		}
	}
	if(film && pickNext < 0 && !YtFilmError(film)[0])
	{
		int ready = YtFilmReady(film), goal = START_SECONDS;
		unsigned speed = YtFilmSpeed(film), needs = YtFilmNeeds(film);
		if(speed && YtFilmSpeedSure(film) && speed < needs / 10 * 11 && Fits(speed) > pick)
		{
			changeSpeed = speed;
			pickNext = Fits(speed); // a smaller version
			YtFilmStop(film);
		}
		else
		{
			if(speed && speed < needs) goal = START_SECONDS_SLOW;
			else if(speed && speed < needs / 10 * 13) goal = START_SECONDS * 2;
			*percent = ready >= goal ? 100 : (ready * 100 + YtFilmPart(film) * 5) / goal; // (a piece is about 5 s)
			if(*percent > 99 && ready < goal) *percent = 99;
			if(ready >= goal)
			{
				StreamLogNote("YouTube: ready to play: %d s on the card, connection %u kB/s, video needs %u kB/s", ready > 9999 ? video.seconds : ready, speed / 1024, needs / 1024);
				state = YOUTUBE_READY;
			}
		}
	}
	LWP_MutexUnlock(filmLock);
	return state;
}

bool YouTubeTakeError(char *out, int size)
{
	if(!broke || playerOpen)
		return false;
	broke = false;
	snprintf(out, size, "%s", brokeWhy);
	return true;
}

bool YouTubeIsFolder(const char *dir) { return dir && strcmp(dir, YOUTUBE_FOLDER "/") == 0; }
bool YouTubeIsVideo(const char *file) { return file && strncmp(file, YOUTUBE_PREFIX, strlen(YOUTUBE_PREFIX)) == 0; }
bool YouTubeIsSearch(const char *file) { return file && strcmp(file, SEARCH_FILE) == 0; }
const char *YouTubeFolderTitle() { return heading[0] ? heading : "Search, or play the test video"; }

static bool AddEntry(const char *file, const char *display, int type, int icon)
{
	BROWSERENTRY *e = AddEntryFiles();
	if(!e)
		return false;
	e->file = mem2_strdup(file, MEM2_BROWSER);
	e->display = mem2_strdup(display, MEM2_BROWSER);
	if(!e->file || !e->display)
	{
		DeleteEntryFiles(e);
		return false;
	}
	e->length = 0;
	e->type = type;
	e->isStream = type == TYPE_FILE;
	e->icon = icon;
	return true;
}

void YouTubeAddRootFolder() { AddEntry(YOUTUBE_FOLDER, YOUTUBE_FOLDER, TYPE_FOLDER, ICON_FOLDER); }

int YouTubeAddEntries()
{
	AddEntry(SEARCH_FILE, "Search YouTube...", TYPE_SEARCH, ICON_NONE);
	if(hitCount == 0)
		AddEntry(YOUTUBE_PREFIX TEST_ID, TEST_TITLE, TYPE_FILE, ICON_NONE);
	for(int i = 0; i < hitCount; i++)
	{
		char file[40], show[280];
		snprintf(file, sizeof(file), YOUTUBE_PREFIX "%s", hits[i].id);
		snprintf(show, sizeof(show), "%s (%s) - %s", hits[i].title, hits[i].length[0] ? hits[i].length : "live", hits[i].channel);
		if(!AddEntry(file, show, TYPE_FILE, ICON_NONE))
			break;
	}
	return browser.numEntries;
}

/****************************************************************************
 * For the player
 ***************************************************************************/

int YouTubeStreamOpen(const char *url, unsigned int *size)
{
	int ok = -1;
	if(filmLock == LWP_MUTEX_NULL)
		return -1;
	LWP_MutexLock(filmLock);
	if((film || live) && state == YOUTUBE_READY && !stopNow && YouTubeIsVideo(url) && strcmp(url + strlen(YOUTUBE_PREFIX), video.id) == 0)
	{
		*size = live ? 0 : YtFilmSize(film); // (0: no end, and no jumping)
		playerOpen = true;
		ok = 0;
	}
	LWP_MutexUnlock(filmLock);
	return ok;
}

// (while playerOpen is set the thread does not free the film)
int YouTubeStreamRead(unsigned int pos, unsigned char *buf, int len)
{
	if(!playerOpen)
		return -1;
	int r = live ? YtLiveRead(live, pos, buf, len) : YtFilmRead(film, pos, buf, len);
	return r > 0 ? r : -1;
}

int YouTubeStreamHas(unsigned int pos) { return !playerOpen ? 1 : live ? YtLiveHas(live, pos) : YtFilmHas(film, pos); }
int YouTubeStreamPart() { return !playerOpen ? 0 : live ? YtLivePart(live) : YtFilmPart(film); }

// yt9: from mplayer.c when a video ends. Too many late pictures at 480 lines: smaller from now on
// (until WiiMC is closed)
void YouTubePlayed(int height, int frames, int late)
{
	if(height > 360 && frames > 600 && late > frames / 25 && !heavy)
	{
		heavy = true;
		StreamLogNote("YouTube: %d of %d pictures were late at %d lines; the next videos use 360", late, frames, height);
	}
}

void YouTubeStreamClose()
{
	if(!playerOpen)
		return;
	StreamLogNote("YouTube: the player closed the video");
	stopNow = 1;
	if(live) YtLiveStop(live); else YtFilmStop(film);
	playerOpen = false; // last: the thread may free the film now
}
