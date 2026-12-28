#pragma once
#include <gccore.h>
enum { MEM2_GUI, MEM2_PICTURE, MEM2_BROWSER, MEM2_OTHER };
#ifdef __cplusplus
extern "C" {
#endif
static inline void *mem2_malloc(size_t n, int a) { return malloc(n); }
static inline void *mem2_calloc(size_t n, size_t m, int a) { return calloc(n, m); }
static inline void mem2_free(void *p, int a) { free(p); }
static inline void *mem2_memalign(size_t al, size_t n, int a) { return memalign(al, n); }
static inline char *mem2_strdup(const char *s, int a) { return strdup(s); }
#ifdef __cplusplus
}
#endif
