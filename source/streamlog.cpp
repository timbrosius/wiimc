/****************************************************************************
 * Tim's build: stream health log. See streamlog.h.
 ***************************************************************************/
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <malloc.h>
#include <sys/stat.h>

#include "wiimc.h"
#include "streamlog.h"
#include "settings.h"
#include "utils/mem2_manager.h"
#include "utils/wiitls.h"
#include "pandoraui.h"

extern "C" {
extern float cache_fill_status;     // player's buffer, percent full; -1 when the whole file is in
extern int wii_low_cache_events;    // times the player paused to refill its buffer
extern int wii_cache_giveups;       // times the player stopped waiting for data and ended the stream
extern int wii_cache_empty_reads;   // reads from the network that brought nothing
extern volatile int wii_player_busy, wii_player_opens; // mplayer.c
const char *wiiPlayerStep(void);
extern const char * volatile wii_net_step;
char wii_cache_state(void);
int wii_cache_ahead_kb(void);       // data read ahead of the player (kB); -1 = no buffer in use
bool wiiAudioOnly();
bool wiiIsPaused();
bool wiiIsPlaying();
double wiiGetTimePos();
double wiiGetTimeLength();
}

#define LOG_MAX_BYTES (300*1024) // start the file again when it has grown past this

static u64 firstTick = 0;     // when WiiMC first polled (start of this run, near enough)
static u64 lastSecond = 0;
static u64 lastLine = 0;
static bool wroteHeader = false;
static bool active = false;   // a stream was playing at the last look

// since the last line
static double lastPos = -1;
static int stallSeconds = 0;  // seconds in which the song did not move on although it was playing
static double lostSeconds = 0; // playing time that went missing (drop-outs), all told
static u64 lastPosTick = 0;
static char lastSong[1024] = "";
static int pausedSeconds = 0;
static int minAhead = -1, maxAhead = -1; // data read ahead of the player (kB), lowest and highest this minute
static int baseGive = 0, baseEmpty = 0;
static double lastLen = 0;
static unsigned baseBytes = 0, baseOther = 0, baseWait = 0, baseTimeouts = 0;
static int baseLow = 0;

static mutex_t logLock = LWP_MUTEX_NULL;

static void AppendLocked(const char *text);

static void Append(const char *text)
{
	if(appPath[0] == 0)
		return;
	if(logLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&logLock, false);
	LWP_MutexLock(logLock);
	AppendLocked(text);
	LWP_MutexUnlock(logLock);
}

void StreamLogNote(const char *fmt, ...)
{
	char line[400];
	int n = snprintf(line, sizeof(line), "note min=%d ", firstTick ? (int)(diff_sec(firstTick, gettime())/60) : 0);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line + n, sizeof(line) - n - 2, fmt, ap);
	va_end(ap);
	strcat(line, "\n");
	Append(line);
}

static void AppendLocked(const char *text)
{

	char path[1100];
	snprintf(path, sizeof(path), "%s/streamlog.txt", appPath);

	const char *mode = "a";
	if(!wroteHeader)
	{
		struct stat st;
		if(stat(path, &st) == 0 && st.st_size > LOG_MAX_BYTES)
			mode = "w";
	}

	FILE *f = fopen(path, mode);
	if(!f)
		return;

	if(!wroteHeader)
	{
		wroteHeader = true;
		time_t now = time(NULL);
		struct tm *t = localtime(&now);
		char when[40] = "";
		if(t)
			strftime(when, sizeof(when), "%Y-%m-%d %H:%M", t);
		fprintf(f, "\n=== WiiMC %s started, log opened %s ===\n"
			"min = minutes since WiiMC started; in = audio data received (kB); other = other downloads (kB, covers and so on);\n"
			"wait = seconds the player waited for data; refill = times it paused to refill; stall = seconds the song stood still;\n"
			"lost = seconds of music missing in total (sound that should have played but did not);\n"
			"socks = player connections open; ahead = audio data read ahead of the player (kB), lowest-highest in the minute (16 kB is one second at 128 kbps);\n"
			"gaveup = times the player stopped waiting for data; empty = network reads that brought nothing; mem = free memory (kB): main, gui, other, list, pictures\n",
			APPBUILD, when);
	}
	fputs(text, f);
	fclose(f);
}

static unsigned MainFree()
{
	struct mallinfo mi = mallinfo();
	return (unsigned)mi.fordblks + ((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo());
}

// yt12: there are no play lines while a video plays, so nothing said how much memory is left then
void StreamLogMemory(const char *when)
{
	StreamLogNote("memory free, %s (kB): main %u, gui %u, other %u, list %u, pictures %u", when, MainFree()/1024,
		(unsigned)mem2_size(MEM2_GUI)/1024, (unsigned)mem2_size(MEM2_OTHER)/1024,
		(unsigned)mem2_size(MEM2_BROWSER)/1024, (unsigned)mem2_size(MEM2_PICTURE)/1024);
}

static void WriteLine(const char *tag)
{
	unsigned bytes, other, waitMs, timeouts;
	wiitls_stats(&bytes, &other, &waitMs, &timeouts);

	unsigned mem1 = MainFree();

	char buf[32];
	if(maxAhead < 0)
		strcpy(buf, "-");
	else
		snprintf(buf, sizeof(buf), "%d-%d", minAhead, maxAhead);

	char name[80];
	snprintf(name, sizeof(name), "%s", loadedFileDisplay);

	char line[512];
	snprintf(line, sizeof(line),
		"%s min=%d pos=%d/%d in=%u other=%u wait=%.1f refill=%d stall=%d lost=%.1f paused=%d timeouts=%u socks=%d ahead=%s gaveup=%d empty=%d mem=%u,%u,%u,%u,%u \"%s\"\n",
		tag,
		(int)(diff_sec(firstTick, gettime())/60),
		(int)wiiGetTimePos(), (int)wiiGetTimeLength(),
		(bytes - baseBytes)/1024, (other - baseOther)/1024,
		(waitMs - baseWait)/1000.0,
		wii_low_cache_events - baseLow,
		stallSeconds, lostSeconds, pausedSeconds,
		timeouts - baseTimeouts,
		wiitls_timed_count(),
		buf, wii_cache_giveups - baseGive, wii_cache_empty_reads - baseEmpty,
		mem1/1024, (unsigned)mem2_size(MEM2_GUI)/1024, (unsigned)mem2_size(MEM2_OTHER)/1024,
		(unsigned)mem2_size(MEM2_BROWSER)/1024, (unsigned)mem2_size(MEM2_PICTURE)/1024,
		name);
	Append(line);

	baseBytes = bytes; baseOther = other; baseWait = waitMs; baseTimeouts = timeouts;
	baseLow = wii_low_cache_events;
	stallSeconds = 0;
	lostSeconds = 0;
	pausedSeconds = 0;
	minAhead = maxAhead = -1;
	baseGive = wii_cache_giveups;
	baseEmpty = wii_cache_empty_reads;
}

// tim59: a file that takes long to open or to close: where is the player? (Dec 23 and Dec 28: it
// went into opening a song from the internet and never came back, and the log did not say where.)
static void WatchPlayer(u64 now)
{
	static int lastBusy = 0, lastOpens = -1, told = 0;
	static u64 since = 0;
	int busy = wii_player_busy, opens = wii_player_opens;
	if(busy != lastBusy || opens != lastOpens)
	{
		if(told && !busy)
			StreamLogNote("player: it got past that after %d s", (int)diff_sec(since, now));
		lastBusy = busy;
		lastOpens = opens;
		since = now;
		told = 0;
		return;
	}
	static const int when[4] = { 30, 120, 600, 3600 };
	if(!busy || told >= 4 || (int)diff_sec(since, now) < when[told])
		return;
	told++;
	StreamLogNote("player: still %s \"%.80s\" after %d s: step %s, network: %s, buffer thread: %c, %d kB ahead%s",
		busy == 1 ? "opening" : "closing", loadedFile, (int)diff_sec(since, now), wiiPlayerStep(), wii_net_step,
		wii_cache_state(), wii_cache_ahead_kb(), controlledbygui == 2 ? "; it has been told to stop" : "");
}

void StreamLogPoll()
{
	u64 now = gettime();

	if(firstTick == 0)
		firstTick = lastSecond = lastLine = now;

	if(diff_msec(lastSecond, now) < 1000)
		return;
	lastSecond = now;
	WatchPlayer(now);

	bool streaming = wiiAudioOnly() && (wiitls_is_http_url(loadedFile) || PandoraIsSong(loadedFile)); // tim33: Pandora songs play from the card too

	if(!streaming)
	{
		if(active)
		{
			active = false;
			WriteLine("end ");
			if(lastPos >= 0)
				StreamLogNote("nothing is playing now; the last song stopped at %d of %d s", (int)lastPos, (int)lastLen);
		}
		return;
	}

	if(!active)
	{
		// a stream has started: count from here
		active = true;
		unsigned t;
		wiitls_stats(&baseBytes, &baseOther, &baseWait, &t);
		baseTimeouts = t;
		baseLow = wii_low_cache_events;
		stallSeconds = pausedSeconds = 0;
		lostSeconds = 0;
		minAhead = maxAhead = -1;
		baseGive = wii_cache_giveups;
		baseEmpty = wii_cache_empty_reads;
		lastPos = -1;
		lastLine = now;
		lastSong[0] = 0;
	}

	// a new song (or station): say what it is
	if(strcmp(loadedFile, lastSong) != 0)
	{
		if(lastSong[0] && lastPos >= 0)
			StreamLogNote("the song before stopped at %d of %d s", (int)lastPos, (int)lastLen);
		snprintf(lastSong, sizeof(lastSong), "%s", loadedFile);
		lastPos = -1;

		char host[80] = "";
		const char *h = strstr(loadedFile, "://");
		if(h)
		{
			snprintf(host, sizeof(host), "%s", h+3);
			char *slash = strchr(host, '/');
			if(slash) *slash = 0;
		}
		static PandoraSong ps; // only the GUI thread comes here
		if(PandoraSongInfo(loadedFile, &ps))
			StreamLogNote("song \"%s\" %s %d kbps, %d s, %s%s, cover address: %s", loadedFileDisplay,
				ps.format, ps.bitrate, ps.length,
				wiitls_is_http_url(loadedFile) ? (wiitls_is_https_url(loadedFile) ? "streaming over https from " : "streaming over http from ") : "from the card",
				wiitls_is_http_url(loadedFile) ? host : "", ps.coverArt[0] ? "yes" : "NONE");
		else
			StreamLogNote("stream \"%s\" %s from %s", loadedFileDisplay,
				wiitls_is_https_url(loadedFile) ? "https" : "http", host);
	}

	// once a second: is the song moving? Whatever part of the second the song did not
	// advance is music that went missing.
	double pos = wiiGetTimePos();
	if(wiiIsPaused())
		pausedSeconds++;
	else if(lastPos >= 0 && pos >= lastPos)
	{
		double wall = diff_msec(lastPosTick, now) / 1000.0;
		double moved = pos - lastPos;
		if(moved < 0.5)
			stallSeconds++;
		if(wall > 0 && wall < 5 && moved < wall - 0.15)
			lostSeconds += wall - moved;
	}
	lastPos = pos;
	lastPosTick = now;
	lastLen = wiiGetTimeLength();

	int ahead = wii_cache_ahead_kb();
	if(ahead >= 0)
	{
		if(minAhead < 0 || ahead < minAhead) minAhead = ahead;
		if(ahead > maxAhead) maxAhead = ahead;
	}

	if(diff_sec(lastLine, now) >= 60)
	{
		lastLine = now;
		WriteLine("play");
	}
}

// tim55: how a video played, from mplayer.c when it ends: how many pictures came too late to be
// shown, the most in a row, and the minute with the most of them
extern "C" void wii_note_video(const char *file, int w, int h, float fps, int frames, int drops, int longest, int worst, int worstAt)
{
	const char *name = strrchr(file, '/');
	StreamLogNote("video ended: \"%.100s\" %dx%d %.3f fps: %d of %d pictures dropped (%.1f%%), %d in a row at most; worst minute: %d, at %d:%02d; Skip Deblocking Filter %s, Frame Dropping %s",
		name && name[1] ? name + 1 : file, w, h, fps, drops, frames, frames > 0 ? 100.0f * drops / frames : 0.0f, longest,
		worst, worstAt / 60, worstAt % 60, WiiSettings.skipLoop ? "on" : "off", WiiSettings.frameDropping ? "on" : "off");
}
