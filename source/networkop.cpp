/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * networkop.cpp
 * Network and SMB support routines
 ****************************************************************************/

#include <network.h>
#include <errno.h>
#include <unistd.h>
#include <ogc/lwp_watchdog.h>
#include <smb.h>
#include <mxml.h>

#include "wiimc.h"
#include "fileop.h"
#include "filebrowser.h"
#include "menu.h"
#include "streamlog.h"
#include "networkop.h"
#include "settings.h"
#include "utils/ftp_devoptab.h"
#include "utils/http.h"
#include "utils/gettext.h"
#include "libwiigui/gui.h"
#include "utils/3ds.h"

extern bool want3DS;

void ShowAction (const char *msg, UpdateCallback c);

static volatile int netHalt = 0;
static volatile bool netTrying = false; // tim61: the network thread is starting the network just now
static u64 netTrySince = 0;
static bool networkInit = false;
static bool networkShareInit[MAX_SHARES] = { false, false, false, false, false };
static bool ftpInit[MAX_SHARES] = { false, false, false, false, false };
char wiiIP[16] = { 0 };

/****************************************************************************
 * InitializeNetwork
 * Initializes the Wii/GameCube network interface
 ***************************************************************************/

static lwp_t networkthread = LWP_THREAD_NULL;
static u8 netstack[32768] ATTRIBUTE_ALIGN (32);

// tim43: why a start of the Wii's network failed, in words, for streamlog.txt
static const char *NetFailWhy(s32 res)
{
	switch(res)
	{
		case -EBUSY: return "still starting when the wait ran out";
		case -ETIMEDOUT: return "the router gave the Wii no address";
		case -ENETDOWN: return "stopped";
		case -ENOENT: return "a part of the Wii's system software was missing";
		case -EINVAL: return "refused by the Wii's system software";
		default: return "error";
	}
}

// tim43: Dec 14 log: after 122 restarts in 10 hours the Wii's network never came back
// (35 minutes of tries), and Tim found the same after only restarting WiiMC: only a full
// Wii restart cleared it. One possible cause is connections left open inside the Wii's
// system software at every restart, piling up. Before each restart, close every socket
// number the Wii could have handed out, and say how many were still open.
static int CloseLeftoverSockets()
{
	int closed = 0;
	for(s32 sd = 0; sd < 32; sd++)
	{
		if(net_close(sd) >= 0)
			closed++;
	}
	return closed;
}

static volatile bool closeLeftovers = false;

static void * netcb (void *arg)
{
	s32 res=-1;
	int retry;
	int wait;
	static bool prevInit = false;
	static int failedTries = 0; // tim43: tries in a row that did not bring the network up

	while(netHalt != 2)
	{
		retry = 5;
		netTrySince = gettime();
		netTrying = true;
		
		while (retry > 0 && netHalt != 2)
		{
			if(closeLeftovers)
			{
				closeLeftovers = false;
				int n = CloseLeftoverSockets();
				StreamLogNote("network restart: %d connection%s still open in the Wii's system software, closed", n, n == 1 ? " was" : "s were");
			}

			net_deinit();
			
			if(prevInit)
			{
				// tim43: every time, not only once. Each start also starts WiiConnect24 (Nintendo's
				// background service, whose servers are gone) again; it is stopped before each start.
				net_wc24cleanup(); // kill wc24
				usleep(10000);
			}

			u64 tryStart = gettime();
			res = net_init_async(NULL, NULL);

			if(res != 0)
			{
				failedTries++;
				StreamLogNote("network start FAILED (try %d in a row): could not begin (%d)", failedTries, (int)res);
				sleep(1);
				retry--;
				continue;
			}

			res = net_get_status();
			wait = 500; // up to 100 s (500 x 0.2 s)

			while (res == -EBUSY && wait > 0 && netHalt != 2)
			{
				usleep(200000);
				res = net_get_status();
				wait--;
				if(wait == 425) // tim61: so that a start that never ends leaves a trace when WiiMC is left before 100 s
					StreamLogNote("network start: no result after %d s; still waiting for the Wii's system software",
						(int)diff_sec(tryStart, gettime()));
			}

			if (res == 0)
			{
				//3DS Controller
				if(want3DS)
					CTRInit();
				
				struct in_addr hostip;
				hostip.s_addr = net_gethostip();
				
				if (hostip.s_addr)
				{
					strcpy(wiiIP, inet_ntoa(hostip));
					networkInit = true;
					prevInit = true;
					{
						static int starts = 0; // Tim's build: note every restart in streamlog.txt
						if(++starts > 1)
							StreamLogNote("the Wii's network is back (start %d), address %s%s", starts, wiiIP,
								failedTries ? " (after failed tries)" : "");
					}
					failedTries = 0;
					break;
				}
				failedTries++;
				StreamLogNote("network start FAILED (try %d in a row): started but the Wii has no address, after %d s",
					failedTries, (int)diff_sec(tryStart, gettime()));
			}
			else if(netHalt != 2)
			{
				failedTries++;
				StreamLogNote("network start FAILED (try %d in a row): %s (%d) after %d s", failedTries,
					NetFailWhy(res), (int)res, (int)diff_sec(tryStart, gettime()));
			}

			retry--;
			usleep(2000);
		}

		if(netHalt != 2)
		{
			netTrying = false;
			LWP_SuspendThread(networkthread);
			usleep(100);
		}
	}

	// tim61: WiiMC is closing: take back a start that is still going on. This does not come back
	// when the Wii's system software never answers (NetworkStopStarting only waits a while)
	if(ExitRequested && !networkInit)
		net_deinit();
	netTrying = false;
	
	return NULL;
}

/****************************************************************************
 * StartNetworkThread
 *
 * Signals the network thread to resume, or creates a new thread
 ***************************************************************************/
void StartNetworkThread()
{
	if(ExitRequested) // tim61: not again while closing
		return;

	netHalt = 0;

	if(networkthread == LWP_THREAD_NULL)
		LWP_CreateThread(&networkthread, netcb, NULL, netstack, 32768, 40);
	else
		LWP_ResumeThread(networkthread);
}

/****************************************************************************
 * StopNetworkThread
 *
 * Signals the network thread to stop
 ***************************************************************************/
static void StopNetworkThread()
{
	if(networkthread == LWP_THREAD_NULL || !LWP_ThreadIsSuspended(networkthread))
		return;

	netHalt = 2;

	LWP_ResumeThread(networkthread);

	// wait for thread to finish
	LWP_JoinThread(networkthread, NULL);
	networkthread = LWP_THREAD_NULL;
}

extern "C"{
void CheckMplayerNetwork() //to use in cache2.c in mplayer
{
	if(net_gethostip()==0)
	{
		networkInit = false;
		StartNetworkThread();	
	}
}
}

// Tim's build (tim39): shuts the Wii's network down and starts it again, whatever state it is
// in (CheckMplayerNetwork only does so when the Wii has no address). NetworkIsReady() is false
// until it is back; the network thread notes that in streamlog.txt.
void NetworkRestart()
{
	networkInit = false;
	closeLeftovers = true; // tim43: done by the network thread just before it shuts the network down
	StartNetworkThread();
}

bool NetworkThreadIdle()
{
	return networkthread == LWP_THREAD_NULL || LWP_ThreadIsSuspended(networkthread);
}

// Tim's build: true once the Wii has an address. Code that isn't started through
// InitializeNetwork() must check this before using sockets: socket calls made while
// the Wii is still starting its network can leave the network stuck.
bool NetworkIsReady()
{
	return networkInit;
}

// tim61: how long the network has been starting (s), -1 when it isn't
int NetworkStarting()
{
	return netTrying ? (int)diff_sec(netTrySince, gettime()) : -1;
}

// tim61: for closing WiiMC (ExitRequested is set). Going back to the Homebrew Channel while the
// Wii's system software was still starting the network ended in a black screen (Dec 4 and Dec 28).
// True: nothing is pending (any more). False: it doesn't answer, and only a restart of the Wii helps.
bool NetworkStopStarting()
{
	if(!netTrying)
		return true;
	netHalt = 2;
	for(int i = 0; i < 60 && netTrying; i++) // 3 s
		usleep(50 * 1000);
	return !netTrying;
}

#define NET_WAIT_MAX 45 // s; it takes 4 to 13 s when all is well
static bool cancelNetworkInit = false;

static void networkInitCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		cancelNetworkInit = true;
	}
}

bool InitializeNetwork(bool silent)
{
	if(networkInit)
		return true;

	ShowAction("Initializing network...", networkInitCallback);
	cancelNetworkInit = false;
	u64 since = gettime();
	bool tooLong = false;

	while(!networkInit)
	{
		StartNetworkThread();

		// Tim's build: also stop waiting when the app is exiting (Home pressed);
		// this loop used to keep the app alive behind a black screen
		while (!LWP_ThreadIsSuspended(networkthread) && !cancelNetworkInit && !ExitRequested && !tooLong)
		{
			usleep(50 * 1000);
			if(!silent && diff_sec(since, gettime()) >= NET_WAIT_MAX)
				tooLong = true; // tim61: it waited here for ever
		}

		StopNetworkThread();

		if(silent || cancelNetworkInit || ExitRequested || tooLong)
			break;
	}

	CancelAction();

	if(!networkInit && !silent && !ExitRequested)
	{
		StreamLogNote("waiting for the Wii's network: %s after %d s", cancelNetworkInit ? "cancelled" : "given up",
			(int)diff_sec(since, gettime()));
		if(!cancelNetworkInit)
			ErrorPrompt("The Wii's network isn't starting. Turn the Wii off and on again, then try once more.");
	}

	return networkInit;
}

void CloseShare(int num)
{
	char devName[10];
	sprintf(devName, "smb%d", num);

	if(networkShareInit[num-1])
		smbClose(devName);
	networkShareInit[num-1] = false;
}

/****************************************************************************
 * Mount SMB Share
 ****************************************************************************/

bool
ConnectShare (int num, bool silent)
{
	if(!InitializeNetwork(silent))
		return false;

	char mountpoint[10];
	sprintf(mountpoint, "smb%d", num);
	int retry = 1;
	int chkS = (strlen(WiiSettings.smbConf[num-1].share) > 0) ? 0:1;
	int chkI = (strlen(WiiSettings.smbConf[num-1].ip) > 0) ? 0:1;

	if(networkShareInit[num-1])
		return true;

	// check that all parameters have been set
	if(chkS + chkI > 0)
	{
		if(!silent)
		{
			char msg[50];
			wchar_t msg2[100];
			if(chkS + chkI > 1) // more than one thing is wrong
				sprintf(msg, "Check settings file.");
			else if(chkS)
				sprintf(msg, "Share name is blank.");
			else if(chkI)
				sprintf(msg, "Share IP is blank.");

			swprintf(msg2, 100, L"%s - %s", gettext("Invalid network share settings"), gettext(msg));
			ErrorPrompt(msg2);
		}
		return false;
	}

	while(retry)
	{
		if(!silent)
			ShowAction ("Connecting to network share...");
		
		if(smbInitDevice(mountpoint, WiiSettings.smbConf[num-1].user, WiiSettings.smbConf[num-1].pwd,
					WiiSettings.smbConf[num-1].share, WiiSettings.smbConf[num-1].ip))
			networkShareInit[num-1] = true;

		if(networkShareInit[num-1] || silent)
			break;

		retry = ErrorPromptRetry("Failed to connect to network share.");
		if(retry) InitializeNetwork(silent);
	}

	if(!silent)
		CancelAction();

	return networkShareInit[num-1];
}

void ReconnectShare(int num, bool silent)
{
	CloseShare(num);
	ConnectShare(num, silent);
}

void CloseFTP(int num)
{
	char devName[10];
	sprintf(devName, "ftp%d", num);

	if(ftpInit[num-1])
		ftpClose(devName);
	ftpInit[num-1] = false;
}

/****************************************************************************
 * Mount FTP site
 ****************************************************************************/

bool
ConnectFTP (int num, bool silent)
{
	if(!InitializeNetwork(silent))
		return false;

	char mountpoint[10];
	sprintf(mountpoint, "ftp%d", num);

	int chkI = (strlen(WiiSettings.ftpConf[num-1].ip) > 0) ? 0:1;
	int chkU = (strlen(WiiSettings.ftpConf[num-1].user) > 0) ? 0:1;
	int chkP = (strlen(WiiSettings.ftpConf[num-1].pwd) > 0) ? 0:1;

	// check that all parameters have been set
	if(chkI + chkU + chkP > 0)
	{
		if(!silent)
		{
			char msg[50];
			wchar_t msg2[100];
			if(chkI + chkU + chkP > 1) // more than one thing is wrong
				sprintf(msg, "Check settings file.");
			else if(chkI)
				sprintf(msg, "IP is blank.");
			else if(chkU)
				sprintf(msg, "Username is blank.");
			else if(chkP)
				sprintf(msg, "Password is blank.");

			swprintf(msg2, 100, L"%s - %s", gettext("Invalid FTP site settings"), gettext(msg));
			ErrorPrompt(msg2);
		}
		return false;
	}

	if(!ftpInit[num-1])
	{
		if(!silent)
			ShowAction ("Connecting to FTP site...");

		if(ftpInitDevice(mountpoint, WiiSettings.ftpConf[num-1].user, 
			WiiSettings.ftpConf[num-1].pwd, WiiSettings.ftpConf[num-1].folder, 
			WiiSettings.ftpConf[num-1].ip, WiiSettings.ftpConf[num-1].port, WiiSettings.ftpConf[num-1].passive))
		{
			ftpInit[num-1] = true;
		}
		if(!silent)
			CancelAction();
	}

	if(!ftpInit[num-1] && !silent)
		ErrorPrompt("Failed to connect to FTP site.");

	return ftpInit[num-1];
}
