// Closing WiiMC, and waiting for the network, in every state the Wii's network can be in: networkop.cpp's
// own thread and functions (taken as they are by extract_net.py) with a stand-in for the Wii's system
// software that answers quickly, slowly, with a refusal, or never. One second here is 50 ms.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <arpa/inet.h>
#include <atomic>
#undef usleep
#define SPEED 20
typedef uint64_t u64; typedef uint32_t u32; typedef int32_t s32; typedef uint8_t u8; typedef int lwp_t;
#define LWP_THREAD_NULL -1
#define ATTRIBUTE_ALIGN(x)
static void Nap(long us) { timespec t = {us/SPEED/1000000, (us/SPEED%1000000)*1000}; nanosleep(&t, 0); }
#define usleep(x) Nap(x)
#define sleep(x) Nap((x)*1000000L)
static u64 gettime() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (t.tv_sec*1000000ull + t.tv_nsec/1000)*SPEED; }
static u32 diff_sec(u64 a, u64 b) { return (b - a)/1000000; }
static bool ExitRequested = false, want3DS = false; static void CTRInit() {} static int prompts = 0, notes = 0;
static void StreamLogNote(const char *f, ...) { notes++; }
static void ErrorPrompt(const char *) { prompts++; } static void CancelAction() {}
enum { STATE_CLICKED }; struct GuiButton { int GetState() { return 1; } void ResetState() {} };
typedef void (*UpdateCallback)(void *); static void ShowAction(const char *, UpdateCallback) {}
static pthread_mutex_t sm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t sc = PTHREAD_COND_INITIALIZER; static bool asleep = false; static pthread_t nt;
static bool LWP_ThreadIsSuspended(lwp_t) { pthread_mutex_lock(&sm); bool a = asleep; pthread_mutex_unlock(&sm); return a; }
static void LWP_ResumeThread(lwp_t) { pthread_mutex_lock(&sm); asleep = false; pthread_cond_broadcast(&sc); pthread_mutex_unlock(&sm); }
static void LWP_SuspendThread(lwp_t) { pthread_mutex_lock(&sm); asleep = true; while (asleep) pthread_cond_wait(&sc, &sm); pthread_mutex_unlock(&sm); }
static void LWP_CreateThread(lwp_t *t, void *(*f)(void *), void *a, void *, int, int) { *t = 5; pthread_create(&nt, 0, f, a); }
static void LWP_JoinThread(lwp_t, void *) { pthread_join(nt, 0); }
// the Wii's system software
static int answer = 0; static s32 verdict = 0; static bool busy = false; static u64 began; static s32 last = -1; static std::atomic<bool> up;
static void Look() { if (busy && answer >= 0 && diff_sec(began, gettime()) >= (u32)answer) { busy = false; last = verdict; up = verdict == 0; } }
static s32 net_init_async(void *, void *) { if (busy) return -EBUSY; busy = true; began = gettime(); last = -EBUSY; return 0; }
static s32 net_get_status() { Look(); return last; }
static void net_deinit() { while (busy) { if (answer >= 0) { usleep(100000); busy = false; } else usleep(50); } up = false; last = -ENETDOWN; }
static void net_wc24cleanup() {} static s32 net_close(s32) { return -1; } static u32 net_gethostip() { return up ? 0x0100007f : 0; }
#define MAX_SHARES 5
#include "netexit.h"
int main(int argc, char **argv)
{
	answer = atoi(argv[1]); verdict = atoi(argv[2]); int leaveAt = atoi(argv[3]); bool wait = atoi(argv[4]); // (leaveAt: seconds)
	bool ok = true; u64 t0 = gettime(); StartNetworkThread();
	if (wait) { bool r = InitializeNetwork(false); int s = diff_sec(t0, gettime()); printf("  waiting box: %s after %d s, %d message\n", r ? "network up" : "no network", s, prompts); ok = s <= 46 && r == (answer >= 0 && answer < 45 && verdict == 0) && (r || prompts == 1); }
	while (diff_sec(t0, gettime()) < (u32)leaveAt) usleep(100000);
	int st = NetworkStarting(); ExitRequested = true; u64 t1 = gettime(); bool clean = NetworkStopStarting(); double s = (gettime() - t1)/1e6;
	StartNetworkThread(); usleep(500000);
	printf("  closing at %d s (network: %s): %s in %.1f s\n", leaveAt, st >= 0 ? "still starting" : up ? "up" : "not trying", clean ? "Homebrew Channel" : "restart the Wii", s);
	ok = ok && s < 3.5 && clean == !busy; puts(ok ? "  ok" : "  FAIL"); fflush(stdout); _Exit(!ok);
}
