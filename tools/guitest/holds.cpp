// The screen thread and the threads that stop it (menu.cpp's SuspendGui and ResumeGui, taken as they
// are by extract.py), on a PC: three threads stop the screen, change something and let it go on, as
// the page, the cover thread and the progress window do. Two things must never happen: a thread
// waiting for ever, and the screen drawing while a thread is changing what it draws.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <time.h>
#include <atomic>
typedef uint64_t u64; typedef uint32_t u32; typedef int lwp_t; typedef pthread_mutex_t *mutex_t;
#define LWP_THREAD_NULL -1
#define LWP_MUTEX_NULL NULL
#define THREAD_SLEEP 100
static u64 gettime() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1000000ull + t.tv_nsec/1000; }
static u32 diff_sec(u64 a, u64 b) { return (b - a)/1000000; }
static void StreamLogNote(const char *f, ...) {}
static thread_local lwp_t me = 0; static lwp_t LWP_GetSelf() { return me; }
static void LWP_MutexInit(mutex_t *m, bool) { *m = new pthread_mutex_t; pthread_mutex_init(*m, 0); }
static void LWP_MutexLock(mutex_t m) { pthread_mutex_lock(m); } static void LWP_MutexUnlock(mutex_t m) { pthread_mutex_unlock(m); }
static pthread_mutex_t sm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t sc = PTHREAD_COND_INITIALIZER; static bool asleep = false;
static bool LWP_ThreadIsSuspended(lwp_t) { pthread_mutex_lock(&sm); bool a = asleep; pthread_mutex_unlock(&sm); return a; }
static void LWP_ResumeThread(lwp_t) { pthread_mutex_lock(&sm); asleep = false; pthread_cond_broadcast(&sc); pthread_mutex_unlock(&sm); }
static void LWP_SuspendThread(lwp_t) { pthread_mutex_lock(&sm); asleep = true; while (asleep) pthread_cond_wait(&sc, &sm); pthread_mutex_unlock(&sm); }
static lwp_t guithread = 99; static volatile int guiHalt = 1; static bool guiShutdown = false;
#include "holds.h"
static std::atomic<int> changing[4], turns[4]; static std::atomic<long> drawn, torn; static std::atomic<bool> over;
static void *Screen(void *) { me = 99; while (!over) { if (guiHalt == 1) LWP_SuspendThread(99); bool bad = false; for (int i = 0; i < 40; i++) { for (int k = 1; k < 4; k++) if (changing[k]) bad = true; usleep(2); } if (bad) torn++; drawn++; usleep(100); } return 0; }
static void *User(void *p) { int k = me = (int)(intptr_t)p; unsigned r = k*77; while (!over) { SuspendGui(); changing[k] = 1; usleep(rand_r(&r) % 60); changing[k] = 0; ResumeGui(); turns[k]++; usleep(rand_r(&r) % 400); } return 0; }
// Pandora to Radio, over and over: the page stops the screen once to add its list, and in the same
// moment the cover thread stops it twice (old picture down, new one up). Then nobody else does.
static std::atomic<int> go, pageDone, coverDone;
static void *Page(void *) { me = 1; unsigned r = 5; for (int n = 1; ; n++) { while (go < n) usleep(20); usleep(rand_r(&r) % 600); SuspendGui(); usleep(20); ResumeGui(); pageDone = n; } }
static void *Cover(void *) { me = 2; unsigned r = 9; for (int n = 1; ; n++) { while (go < n) usleep(20); for (int i = 0; i < 2; i++) { SuspendGui(); usleep(rand_r(&r) % 60); ResumeGui(); usleep(rand_r(&r) % 300); } coverDone = n; } }
static int Switches(int n)
{
	pthread_t t; pthread_create(&t, 0, Page, 0); pthread_create(&t, 0, Cover, 0);
	for (int i = 1; i <= n; i++)
	{
		go = i; int w = 0; while ((pageDone < i || coverDone < i) && w < 10000) { usleep(100); w++; }
		if (w >= 10000) { printf("switch %d from Pandora to Radio: the page waits for ever (screen %s)\n", i, asleep ? "stopped" : "running"); fflush(stdout); _exit(1); }
	}
	printf("%d switches from Pandora to Radio: none stuck\n", n); return 0;
}
int main(int argc, char **argv)
{
	int secs = argc > 1 ? atoi(argv[1]) : 20;
#ifndef OLD
	ResetGuiHolds();
#endif
	pthread_t t; pthread_create(&t, 0, Screen, 0); usleep(50000); me = 1; ResumeGui();
	int stuck = Switches(argc > 2 ? atoi(argv[2]) : 3000);
	for (int k = 1; k < 4; k++) pthread_create(&t, 0, User, (void *)(intptr_t)k);
	int last[4] = {0}, longest = 0, still[4] = {0};
	for (int i = 0; i < secs*10; i++) { usleep(100000); for (int k = 1; k < 4; k++) { if (turns[k] == last[k]) still[k]++; else still[k] = 0; last[k] = turns[k]; if (still[k] > longest) longest = still[k]; } }
	long d = drawn; usleep(300000); bool alive = drawn > d;
	printf("turns %d %d %d; screens drawn %ld, %ld of them while something was being changed; longest wait %.1f s; screen %s\n", (int)turns[1], (int)turns[2], (int)turns[3], (long)drawn, (long)torn, longest/10.0, alive ? "running" : "STOPPED");
	bool ok = !stuck && alive && torn == 0 && longest < 10; puts(ok ? "ALL OK" : "FAIL"); fflush(stdout); _exit(!ok);
}
