/****************************************************************************
 * Link watch (Tim's build, tim39)
 *
 * Tim's logs show the Wii losing its link to the home router for seconds to
 * minutes at a time (neither the router nor the internet answers), and once
 * dropping off the network for good. Why is not known.
 *
 * While a Pandora song is loaded this thread opens a connection to the router
 * every 10 s. That is a steady trickle of traffic on the link, and it shows
 * within seconds when the link has gone. When the router has not answered for
 * 20 s (30 s in tim39), the Wii's network is shut down and started again (as WiiMC already did
 * for radio streams when the Wii lost its address), and again every 2 minutes
 * while it stays down. Everything is noted in streamlog.txt, with what the
 * Wii's own system software reports about the link (raw, for comparing
 * "working" with "not working").
 ***************************************************************************/

#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/ipc.h>
#include "netwatch.h"
#include "wiimc.h"
#include "networkop.h"
#include "pandoraui.h"
#include "youtube/ytplay.h"
#include "streamlog.h"
#include "utils/http.h"

static lwp_t watchThread = LWP_THREAD_NULL;
static u8 watchStack[16*1024] ATTRIBUTE_ALIGN(32);

// What the Wii's system software says about its network link: the first bytes of the
// "link status" block (the same request the network start-up makes). Not interpreted here.
static void LinkStatus(char *out, int size)
{
	static char dev[] ATTRIBUTE_ALIGN(32) = "/dev/net/ncd/manage";
	static u8 buf[0x20] ATTRIBUTE_ALIGN(32);
	static s32 heap = -1;
	if(heap < 0)
		heap = iosCreateHeap(2048);
	if(heap < 0)
	{
		snprintf(out, size, "(not available: %d)", (int)heap);
		return;
	}
	s32 fd = IOS_Open(dev, 0);
	if(fd < 0)
	{
		snprintf(out, size, "(not available: open %d)", (int)fd);
		return;
	}
	memset(buf, 0, sizeof(buf));
	s32 r = IOS_IoctlvFormat(heap, fd, 0x07, ":d", buf, 0x20); // IOCTL_NCD_GETLINKSTATUS
	IOS_Close(fd);
	snprintf(out, size, "%d/%02X%02X%02X%02X %02X%02X%02X%02X %02X%02X%02X%02X", (int)r,
		buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7], buf[8], buf[9], buf[10], buf[11]);
}

static volatile u32 watchDownAt = 0; // tim57: the second the router stopped answering; 0 = it answers
int NetWatchDownSecs()
{
	u32 at = watchDownAt;
	if(!at)
		return 0;
	int d = (int)(ticks_to_secs(gettime()) - at);
	return d < 1 ? 1 : d;
}

static void Nap(int tenths)
{
	for(int i = 0; i < tenths && !ExitRequested; i++)
		usleep(100000);
}

void ScreenWatchCheck(); // menu.cpp (tim41)
void PandoraFinishCheck(); // pandoraui.cpp (tim71)

static void *WatchThread(void *arg)
{
	u64 firstFail = 0, downSince = 0, lastRestart = 0, notReadySince = 0, periodStart = 0;
	int fails = 0, restarts = 0;
	int checks = 0, slow = 0;
	float slowest = 0;
	bool wasActive = false;
	char why[64], link[64];

	while(!ExitRequested)
	{
		Nap(fails ? 40 : 100); // every 10 s; every 4 s while the router isn't answering
		if(ExitRequested)
			break;

		if(!PandoraIsSong(loadedFile) && !PandoraNetWanted() && !YouTubeActive()) // only while Pandora or YouTube is in use
		{
			wasActive = false;
			fails = 0;
			downSince = 0;
			watchDownAt = 0;
			notReadySince = 0;
			continue;
		}
		PandoraFinishCheck();
		ScreenWatchCheck(); // tim41: say so in the log if the screen has stopped updating

		if(!NetworkIsReady())
		{
			// the network is being started again (by this thread or another). No sockets
			// meanwhile. If it has not come up after 40 s, start it once more.
			u64 now = gettime();
			if(!notReadySince)
				notReadySince = now;
			else if(diff_sec(notReadySince, now) >= 40)
			{
				// tim43: only nudges the network thread if it has stopped trying (it tries for
				// several minutes on its own); its own notes say why each try failed
				if(NetworkThreadIdle())
				{
					StreamLogNote("link watch: the Wii's network has not come up; starting it again");
					NetworkRestart();
				}
				notReadySince = now;
			}
			continue;
		}
		notReadySince = 0;

		if(!wasActive)
		{
			wasActive = true;
			periodStart = gettime();
			checks = slow = 0;
			slowest = 0;
			LinkStatus(link, sizeof(link));
			StreamLogNote("link watch on: checking the router every 10 s; Wii link status %s", link);
		}

		float secs = 0;
		int answered = http_probe_router(why, sizeof(why), &secs);
		u64 now = gettime();
		if(answered)
		{
			checks++;
			if(secs > slowest) slowest = secs;
			if(secs >= 0.5f) slow++;
			if(downSince)
			{
				LinkStatus(link, sizeof(link));
				StreamLogNote("link watch: the router answers again after %d s without (%d network restart%s); Wii link status %s",
					(int)diff_sec(downSince, now), restarts, restarts == 1 ? "" : "s", link);
			}
			fails = 0;
			downSince = 0;
			watchDownAt = 0;
			lastRestart = 0;
			restarts = 0;
		}
		else
		{
			fails++;
			if(fails == 1)
				firstFail = now;
			if(fails == 2)
			{
				downSince = firstFail;
				watchDownAt = (u32)ticks_to_secs(firstFail);
				LinkStatus(link, sizeof(link));
				StreamLogNote("link watch: the router has stopped answering (%s); Wii link status %s", why, link);
			}
			// tim43: after 30 s again (tim40 had 20). Dec 14: 122 restarts in 10 hours, then the
			// network stopped coming back at all; some drops end by themselves within 11 to 32 s,
			// and every restart avoided may help. The 12-song reserve covers the wait.
			// tim70: after 20 s. Of 900 drops in the logs, 360 ended by themselves, 260 of them within 21 s; the rest
			// needed the restart, and each waited 10 s longer for it than it had to. On a bad day that is a quarter of
			// the time the Wii is off the network.
			if(downSince && diff_sec(downSince, now) >= 20 && (lastRestart == 0 || diff_sec(lastRestart, now) >= 120))
			{
				restarts++;
				lastRestart = now;
				StreamLogNote("link watch: no answer for %d s; restarting the Wii's network (restart %d)",
					(int)diff_sec(downSince, now), restarts);
				NetworkRestart();
			}
		}

		// a line every 10 minutes while all is well, so the log shows the link's condition between outages
		if(diff_sec(periodStart, now) >= 600)
		{
			if(checks > 0)
				StreamLogNote("link watch: %d checks answered in the last 10 min, slowest %.1f s, %d slower than 0.5 s",
					checks, slowest, slow);
			periodStart = now;
			checks = slow = 0;
			slowest = 0;
		}
	}
	return NULL;
}

void NetWatchStart()
{
	if(watchThread == LWP_THREAD_NULL)
		LWP_CreateThread(&watchThread, WatchThread, NULL, watchStack, sizeof(watchStack), 40);
}
