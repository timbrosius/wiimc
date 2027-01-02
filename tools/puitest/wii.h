// stand-ins for the Wii's threads and clock, so that pandoraui.cpp runs on a PC
#ifndef PUIH_WII_H
#define PUIH_WII_H
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <malloc.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef pthread_mutex_t *mutex_t;
typedef pthread_t *lwp_t;
#define LWP_MUTEX_NULL ((mutex_t)0)
#define LWP_THREAD_NULL ((lwp_t)0)
static inline int LWP_MutexInit(mutex_t *m, int rec) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); *m = (mutex_t)malloc(sizeof(pthread_mutex_t)); return pthread_mutex_init(*m, &a); }
static inline int LWP_MutexLock(mutex_t m) { return pthread_mutex_lock(m); }
static inline int LWP_MutexTryLock(mutex_t m) { return pthread_mutex_trylock(m); }
static inline int LWP_MutexUnlock(mutex_t m) { return pthread_mutex_unlock(m); }
static inline int LWP_CreateThread(lwp_t *t, void *(*fn)(void *), void *arg, void *stack, unsigned size, int prio) { *t = (lwp_t)malloc(sizeof(pthread_t)); return pthread_create(*t, NULL, fn, arg); }
static inline int LWP_JoinThread(lwp_t t, void **r) { return pthread_join(*t, r); }
extern double puih_speed; // time runs this much faster for the code under test
static inline uint64_t gettime() { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)(((uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec) * puih_speed); }
static inline int puih_usleep(unsigned us) { return usleep((useconds_t)(us / puih_speed) + 1); }
#define usleep(us) puih_usleep(us)
#define diff_sec(a, b) ((uint64_t)(((b) - (a)) / 1000000000ull))
#define diff_msec(a, b) ((uint64_t)(((b) - (a)) / 1000000ull))
#define diff_usec(a, b) ((uint64_t)(((b) - (a)) / 1000ull))
#define diff_ticks(a, b) ((b) - (a))
#define ticks_to_secs(t) ((uint64_t)((t) / 1000000000ull))
#define secs_to_ticks(s) ((uint64_t)(s) * 1000000000ull)
#define ticks_to_millisecs(t) ((uint64_t)((t) / 1000000ull))
#define ATTRIBUTE_ALIGN(n)
#ifdef __cplusplus
}
#endif
#endif
