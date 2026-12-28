#pragma once
// host stand-in for libogc, enough for WiiMC's interface code
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <pthread.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef float f32; typedef double f64; typedef volatile u32 vu32;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))
typedef struct _gx_color { u8 r, g, b, a; } GXColor;
typedef f32 Mtx[3][4]; typedef f32 Mtx44[4][4];
typedef struct _vecf { f32 x, y, z; } guVector;
typedef struct { void *data; u16 w, h; u8 fmt, near; } GXTexObj;
typedef struct _gx_rmodeobj { u32 viTVMode; u16 fbWidth, efbHeight, xfbHeight, viXOrigin, viYOrigin, viWidth, viHeight; u32 xfbMode; u8 field_rendering, aa; u8 sample_pattern[12][2]; u8 vfilter[7]; } GXRModeObj;
typedef struct { u16 button; s8 stickX, stickY, substickX, substickY; u8 triggerL, triggerR, analogA, analogB; s8 err; } PADStatus;
typedef u32 mutex_t; typedef u32 lwp_t;
enum { GX_FALSE, GX_TRUE };
enum { GX_NONE, GX_DIRECT, GX_INDEX8, GX_INDEX16 };
enum { GX_VA_POS = 9, GX_VA_CLR0 = 11, GX_VA_TEX0 = 13 };
enum { GX_VTXFMT0, GX_VTXFMT1, GX_VTXFMT2 };
enum { GX_POS_XY, GX_POS_XYZ, GX_CLR_RGBA = 1, GX_TEX_ST = 1 };
enum { GX_U8, GX_S8, GX_U16, GX_S16, GX_F32, GX_RGBA8 = 5 };
enum { GX_QUADS = 0x80, GX_TRIANGLEFAN = 0xA0, GX_LINESTRIP = 0xB0 };
enum { GX_MODULATE, GX_DECAL, GX_BLEND, GX_REPLACE, GX_PASSCLR };
enum { GX_NEAR, GX_LINEAR };
enum { GX_CLAMP, GX_REPEAT };
enum { GX_TF_I8 = 1, GX_TF_RGBA8 = 6 };
enum { GX_TEVSTAGE0 }; enum { GX_TEXMAP0 }; enum { GX_PNMTX0 };
#ifdef __cplusplus
extern "C" {
#endif
void GX_Begin(u8 prim, u8 fmt, u16 n); void GX_End(void);
void GX_Position3f32(f32 x, f32 y, f32 z); void GX_Position2f32(f32 x, f32 y); void GX_Position2s16(s16 x, s16 y);
void GX_Color4u8(u8 r, u8 g, u8 b, u8 a); void GX_TexCoord2f32(f32 s, f32 t);
void GX_InitTexObj(GXTexObj *o, void *img, u16 w, u16 h, u8 fmt, u8 ws, u8 wt, u8 mip);
void GX_InitTexObjFilterMode(GXTexObj *o, u8 minf, u8 magf);
void GX_LoadTexObj(GXTexObj *o, u8 map); void GX_InvalidateTexAll(void);
void GX_SetTevOp(u8 stage, u8 mode); void GX_SetTevColorIn(u8 stage, u8 a, u8 b, u8 c, u8 d); enum { GX_CC_RASC = 10, GX_CC_ZERO = 15 }; void GX_SetVtxDesc(u8 attr, u8 type);
void GX_SetVtxAttrFmt(u8 fmt, u32 attr, u32 comptype, u32 compsize, u32 frac);
void GX_LoadPosMtxImm(Mtx m, u32 id);
void guMtxIdentity(Mtx m); void guMtxConcat(Mtx a, Mtx b, Mtx ab); void guMtxScaleApply(Mtx s, Mtx d, f32 x, f32 y, f32 z);
void guMtxTransApply(Mtx s, Mtx d, f32 x, f32 y, f32 z); void guMtxRotAxisDeg(Mtx m, guVector *axis, f32 deg);
static inline void DCFlushRange(void *p, u32 n) {}
u64 gettime(void); u32 diff_usec(u64 a, u64 b); static inline u32 diff_msec(u64 a, u64 b) { return diff_usec(a, b) / 1000; }
#define diff_ticks(a,b) ((b)-(a))
#define ticks_to_microsecs(t) (t)
#define ticks_to_millisecs(t) ((t)/1000)
static inline s32 LWP_MutexInit(mutex_t *m, int r) { return 0; } static inline s32 LWP_MutexLock(mutex_t m) { return 0; }
static inline s32 LWP_MutexUnlock(mutex_t m) { return 0; } static inline s32 LWP_MutexDestroy(mutex_t m) { return 0; }
#ifdef __cplusplus
}
#endif
#define PAD_BUTTON_LEFT 1
#define PAD_BUTTON_RIGHT 2
#define PAD_BUTTON_DOWN 4
#define PAD_BUTTON_UP 8
#define PAD_BUTTON_A 0x100
