/****************************************************************************
 * Tim's build: stream health log. See streamlog.h.
 ***************************************************************************/
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <malloc.h>
#include <sys/stat.h>

#include "wiimc.h"
#include "streamlog.h"
#include "utils/mem2_manager.h"
#include "utils/wiitls.h"

extern "C" {
extern float cache_fill_status;     // player's buffer, percent full; -1 when the whole file is in
extern int wii_low_cache_events;    // times the player paused to refill its buffer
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
static int pausedSeconds = 0;
static float minFill = 1000;
static unsigned baseBytes = 0, baseOther = 0, baseWait = 0, baseTimeouts = 0;
static int baseLow = 0;

static void Append(const char *text)
{
	if(appPath[0] == 0)
		return;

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
			"socks = player connections open; buf = lowest buffer level (percent; 'all' = whole song downloaded); mem = free memory (kB): main, gui, other, list, pictures\n",
			APPBUILD, when);
	}
	fputs(text, f);
	fclose(f);
}

static void WriteLine(const char *tag)
{
	unsigned bytes, other, waitMs, timeouts;
	wiitls_stats(&bytes, &other, &waitMs, &timeouts);

	struct mallinfo mi = mallinfo();
	unsigned mem1 = (unsigned)mi.fordblks + ((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo());

	char buf[32];
	if(minFill > 999)
		strcpy(buf, "-");
	else if(minFill < 0)
		strcpy(buf, "all");
	else
		snprintf(buf, sizeof(buf), "%d", (int)minFill);

	char name[80];
	snprintf(name, sizeof(name), "%s", loadedFileDisplay);

	char line[512];
	snprintf(line, sizeof(line),
		"%s min=%d pos=%d/%d in=%u other=%u wait=%.1f refill=%d stall=%d paused=%d timeouts=%u socks=%d buf=%s mem=%u,%u,%u,%u,%u \"%s\"\n",
		tag,
		(int)(diff_sec(firstTick, gettime())/60),
		(int)wiiGetTimePos(), (int)wiiGetTimeLength(),
		(bytes - baseBytes)/1024, (other - baseOther)/1024,
		(waitMs - baseWait)/1000.0,
		wii_low_cache_events - baseLow,
		stallSeconds, pausedSeconds,
		timeouts - baseTimeouts,
		wiitls_timed_count(),
		buf,
		mem1/1024, (unsigned)mem2_size(MEM2_GUI)/1024, (unsigned)mem2_size(MEM2_OTHER)/1024,
		(unsigned)mem2_size(MEM2_BROWSER)/1024, (unsigned)mem2_size(MEM2_PICTURE)/1024,
		name);
	Append(line);

	baseBytes = bytes; baseOther = other; baseWait = waitMs; baseTimeouts = timeouts;
	baseLow = wii_low_cache_events;
	stallSeconds = 0;
	pausedSeconds = 0;
	minFill = 1000;
}

void StreamLogPoll()
{
	u64 now = gettime();

	if(firstTick == 0)
		firstTick = lastSecond = lastLine = now;

	if(diff_msec(lastSecond, now) < 1000)
		return;
	lastSecond = now;

	bool streaming = wiiAudioOnly() && wiitls_is_http_url(loadedFile);

	if(!streaming)
	{
		if(active)
		{
			active = false;
			WriteLine("end ");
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
		minFill = 1000;
		lastPos = -1;
		lastLine = now;
	}

	// once a second: is the song moving?
	double pos = wiiGetTimePos();
	if(wiiIsPaused())
		pausedSeconds++;
	else if(lastPos >= 0 && pos >= lastPos && pos - lastPos < 0.5)
		stallSeconds++;
	lastPos = pos;

	if(cache_fill_status < minFill)
		minFill = cache_fill_status;

	if(diff_sec(lastLine, now) >= 60)
	{
		lastLine = now;
		WriteLine("play");
	}
}
