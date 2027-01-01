/****************************************************************************
 * WiiMC - Tim's build
 * ytlive.c (see ytlive.h)
 ***************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>

#include "ytlive.h"

#ifdef GEKKO // the larger buffers come from the Wii's second memory
#include <gctypes.h>
#include "../utils/mem2_manager.h"
#define BIG_ALLOC(n) mem2_malloc(n, MEM2_OTHER)
#define BIG_FREE(p) mem2_free(p, MEM2_OTHER)
#else
#define BIG_ALLOC(n) malloc(n)
#define BIG_FREE(p) free(p)
#endif

typedef unsigned char u8_;
typedef unsigned int u32_;
typedef unsigned long long u64_;
typedef long long s64_;

#define VIDEO_MAX (400*1024)       // one picture
#define AUDIO_MAX (32*1024)
#define OUT_BUF (64*1024)
#define VERSIONS 6
#define LISTED 24                  // pieces known but not fetched yet
#define SLOTS 1024                 // clusters remembered
#define AHEAD_MS (4*60*1000)       // on the card ahead of the player (when it is paused)
#define BEHIND_MAX (24u*1024*1024)
#define START_MS 20000
#define DRY_MS 6000                // after running dry: this much before it goes on
#define GIVE_UP_MS (3*60*1000)

typedef struct { int w, h, fps; u32_ rate; char *url; } Version;
typedef struct { u32_ seq; int ms; char url[YT_LIVE_URL]; } Listed;
typedef struct { u32_ pos, len; int ms; } Slot;

struct YtLive
{
	YtLiveHost host;
	char dir[512], err[160];
	volatile int stop, ended;
	Version ver[VERSIONS]; int nver, cur;

	// the list of pieces
	Listed *list; int nlist;
	u32_ next; int haveNext;       // the piece wanted next (YouTube's number)
	u32_ polled, heard; int target;
	char line[YT_LIVE_URL + 200];
	u8_ rb[4096]; int rbPos, rbLen;

	// on the card
	Slot *slot; volatile int first, count; // clusters first..count-1 are there
	u32_ total;                    // the next one's place in the film
	volatile int want, dry;
	u8_ head[1024]; int headLen;

	// taking a piece apart
	int pmt, vpid, apid;
	u8_ *v, *a, *out; int vLen, aLen, carry;
	u8_ sps[128], pps[128]; int spsLen, ppsLen, asc, rate, channels;
	s64_ base, lastRaw, segRaw, audioT; int haveBase, segStart, lastMs;
	s64_ dts0, dts1; int nDts; u32_ frame; // frame: of the picture, in 1/90000 s
	FILE *of; int outLen; u32_ ofLen; s64_ tc; int haveTc, pictures;

	u32_ sumBytes, sumMs; volatile u32_ speed;
	u32_ needBytes, needMs;
	FILE *rf; int rfSlot; u32_ rfPos;
};

static void Fail(YtLive *f, const char *fmt, ...)
{
	va_list ap; va_start(ap, fmt);
	if(!f->err[0]) vsnprintf(f->err, sizeof(f->err), fmt, ap);
	va_end(ap);
}
static void Note(YtLive *f, const char *fmt, ...)
{
	char t[240]; va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof(t), fmt, ap); va_end(ap);
	if(f->host.note) f->host.note(t);
}
static void Lock(YtLive *f, int on) { if(f->host.lock) f->host.lock(f->host.ctx, on); }
static int Stopped(YtLive *f) { return f->stop || (f->host.stop && *f->host.stop); }

/****************************************************************************
 * The lists (m3u8)
 ***************************************************************************/

static int Line(YtLive *f) // 1 a line (without its end), 0 no more, -1 broken off
{
	int k = 0, any = 0;
	while(1)
	{
		if(f->rbPos == f->rbLen)
		{
			int r = f->host.read(f->host.ctx, 0, f->rb, sizeof(f->rb));
			if(r < 0) return -1;
			if(r == 0) break;
			f->rbPos = 0; f->rbLen = r;
		}
		char c = f->rb[f->rbPos++];
		any = 1;
		if(c == '\n') break;
		if(c != '\r' && k < (int)sizeof(f->line) - 1) f->line[k++] = c;
	}
	f->line[k] = 0;
	return any;
}

static void Join(const char *base, const char *ref, char *out, int size) // ref as seen from base
{
	const char *e;
	if(strncasecmp(ref, "https://", 8) == 0 || strncasecmp(ref, "http://", 7) == 0) { snprintf(out, size, "%s", ref); return; }
	e = strstr(base, "://"); e = e ? strchr(e + 3, '/') : NULL;
	if(!e) { out[0] = 0; return; }
	if(ref[0] != '/') { const char *q = strchr(base, '?'), *s; if(!q) q = base + strlen(base); for(s = e; s < q; s++) if(*s == '/') e = s + 1; }
	snprintf(out, size, "%.*s%s", (int)(e - base), base, ref);
}

static const char *Attr(const char *line, const char *name) // the value behind NAME=, or ""
{
	int n = strlen(name); const char *p = line; int quoted = 0;
	for(; *p; p++)
	{
		if(*p == '"') quoted = !quoted;
		if(!quoted && (*p == ',' || *p == ':') && strncmp(p + 1, name, n) == 0 && p[n + 1] == '=') return p + n + 2;
	}
	return "";
}

static int Versions(YtLive *f, const char *url)
{
	int st, r, i, k, ok = 0, seen = 0; Version v; char info[200];
	for(i = 0; i < f->nver; i++) free(f->ver[i].url);
	f->nver = 0; f->rbPos = f->rbLen = 0;
	if((st = f->host.get(f->host.ctx, 0, url)) != 0) return st;
	memset(&v, 0, sizeof(v));
	while((r = Line(f)) > 0)
	{
		if(strncmp(f->line, "#EXT-X-STREAM-INF:", 18) == 0)
		{
			const char *c = Attr(f->line, "CODECS"), *s = Attr(f->line, "RESOLUTION"); char codecs[80];
			seen++;
			snprintf(codecs, sizeof(codecs), "%.70s", c[0] == '"' ? c + 1 : c);
			if(strchr(codecs, '"')) *strchr(codecs, '"') = 0;
			memset(&v, 0, sizeof(v));
			sscanf(s, "%dx%d", &v.w, &v.h);
			v.rate = strtoul(Attr(f->line, "BANDWIDTH"), NULL, 10) / 8;
			v.fps = (int)(atof(Attr(f->line, "FRAME-RATE")) + 0.5);
			ok = strstr(codecs, "avc1") && strstr(codecs, "mp4a") && !Attr(f->line, "AUDIO")[0] && v.h > 0 && v.w <= 864 && v.h <= 864 && v.fps <= 31;
			snprintf(info, sizeof(info), "%dx%d, %d a second, %u kB/s, %s%s", v.w, v.h, v.fps, v.rate / 1024, codecs, Attr(f->line, "AUDIO")[0] ? ", sound apart" : "");
			if(!f->haveNext) Note(f, "YouTube live: version %s%s", info, ok ? "" : " (not for the Wii)");
		}
		else if(f->line[0] && f->line[0] != '#' && ok)
		{
			char full[YT_LIVE_URL];
			ok = 0;
			Join(url, f->line, full, sizeof(full));
			for(i = 0; i < f->nver && f->ver[i].h > v.h; i++) ;
			if(i < f->nver && f->ver[i].h == v.h) continue; // the same size again
			if(f->nver == VERSIONS) continue;
			v.url = strdup(full);
			if(!v.url) continue;
			for(k = f->nver++; k > i; k--) f->ver[k] = f->ver[k-1];
			f->ver[i] = v;
		}
	}
	if(!f->nver && r == 0 && seen) return -2;
	return f->nver ? 0 : -1;
}

static int Poll(YtLive *f) // the newest list of pieces: what is in it from 'next' on goes into list[]. 0 ok
{
	int st, r, ms = 0, n = 0, got = 0; u32_ seq = 0;
	f->polled = f->host.now();
	f->rbPos = f->rbLen = 0;
	if((st = f->host.get(f->host.ctx, 0, f->ver[f->cur].url)) != 0) return st;
	while((r = Line(f)) > 0)
	{
		const char *l = f->line;
		if(n == 0 && strncmp(l, "#EXTM3U", 7) != 0) { r = -1; break; }
		n++;
		if(strncmp(l, "#EXT-X-MEDIA-SEQUENCE:", 22) == 0) seq = strtoul(l + 22, NULL, 10);
		else if(strncmp(l, "#EXT-X-TARGETDURATION:", 22) == 0) { f->target = atoi(l + 22) * 1000; if(f->target < 1000) f->target = 1000; if(f->target > 10000) f->target = 10000; }
		else if(strncmp(l, "#EXTINF:", 8) == 0) ms = (int)(atof(l + 8) * 1000);
		else if(strncmp(l, "#EXT-X-ENDLIST", 14) == 0) f->ended = 1;
		else if(l[0] && l[0] != '#')
		{
			u32_ s = seq++;
			if(f->haveNext && (int)(s - f->next) < 0) continue;
			if(f->nlist && (int)(s - f->list[f->nlist-1].seq) <= 0) continue;
			if(f->nlist == LISTED)
			{
				if(f->haveNext) break; // the rest next time
				memmove(f->list, f->list + 1, (LISTED - 1) * sizeof(Listed)); f->nlist--; // not started yet: only the newest count
			}
			Listed *q = &f->list[f->nlist];
			q->seq = s; q->ms = ms > 0 ? ms : f->target;
			Join(f->ver[f->cur].url, l, q->url, sizeof(q->url));
			f->nlist++; got++;
		}
	}
	if(r < 0 && !got) return -1;
	return 0;
}

/****************************************************************************
 * Matroska
 ***************************************************************************/

typedef struct { u8_ *p; int len, max; } Buf;
static void Put(Buf *b, const void *d, int n) { if(b->len + n <= b->max) memcpy(b->p + b->len, d, n); b->len += n; }
static void Id(Buf *b, u32_ id) { u8_ t[4] = {(u8_)(id>>24),(u8_)(id>>16),(u8_)(id>>8),(u8_)id}; int s = id>>24 ? 0 : id>>16 ? 1 : id>>8 ? 2 : 3; Put(b, t + s, 4 - s); }
static void Size4(u8_ *p, u32_ n) { p[0] = 0x10 | n>>24; p[1] = n>>16; p[2] = n>>8; p[3] = n; }
static void UInt(Buf *b, u32_ id, u32_ v) { u8_ t[5] = {0x84,(u8_)(v>>24),(u8_)(v>>16),(u8_)(v>>8),(u8_)v}; Id(b, id); Put(b, t, 5); }
static void Bin(Buf *b, u32_ id, const void *d, int n) { u8_ t[4]; Id(b, id); Size4(t, n); Put(b, t, 4); Put(b, d, n); }
static void Real(Buf *b, u32_ id, float v) { union { float f; u32_ u; } x; x.f = v; u8_ t[4] = {(u8_)(x.u>>24),(u8_)(x.u>>16),(u8_)(x.u>>8),(u8_)x.u}; Bin(b, id, t, 4); }
static int Open(Buf *b, u32_ id) { u8_ z[4] = {0}; Id(b, id); Put(b, z, 4); return b->len; }
static void Close(Buf *b, int at) { if(b->len <= b->max) Size4(b->p + at - 4, b->len - at); }

static int Head(YtLive *f)
{
	static const int rates[] = {96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000};
	static const u32_ usual[] = {1500, 1502, 3000, 3003, 3600, 3750, 3754}; // 60, 59.94, 30, 29.97, 25, 24, 23.976 a second
	Version *v = &f->ver[f->cur]; Buf b = { f->head, 0, sizeof(f->head) }; u8_ priv[300], asc[2]; int m, k, i, n = 0;
	if(!f->spsLen || !f->ppsLen || !f->asc) return -1;
	f->frame = f->nDts > 1 ? (u32_)((f->dts1 - f->dts0 + (f->nDts - 1) / 2) / (f->nDts - 1)) : v->fps > 0 ? 90000 / v->fps : 3000;
	// (a picture left out by the sender makes the average a little too long)
	for(i = 0; i < 7; i++) { int d = (int)f->frame - (int)usual[i]; if(d >= -1 && d <= (int)usual[i] / 50) { f->frame = usual[i]; break; } }
	if(f->frame < 1400 || f->frame > 18000) f->frame = 3000;
	priv[n++] = 1; priv[n++] = f->sps[1]; priv[n++] = f->sps[2]; priv[n++] = f->sps[3]; priv[n++] = 0xFF; priv[n++] = 0xE1;
	priv[n++] = f->spsLen >> 8; priv[n++] = f->spsLen; memcpy(priv + n, f->sps, f->spsLen); n += f->spsLen;
	priv[n++] = 1; priv[n++] = f->ppsLen >> 8; priv[n++] = f->ppsLen; memcpy(priv + n, f->pps, f->ppsLen); n += f->ppsLen;
	asc[0] = f->asc >> 8; asc[1] = f->asc;
	i = f->asc >> 7 & 15; f->rate = rates[i > 11 ? 11 : i];
	m = Open(&b, 0x1A45DFA3); UInt(&b, 0x4286, 1); UInt(&b, 0x42F7, 1); UInt(&b, 0x42F2, 4); UInt(&b, 0x42F3, 8);
	Bin(&b, 0x4282, "matroska", 8); UInt(&b, 0x4287, 2); UInt(&b, 0x4285, 2); Close(&b, m);
	{ u8_ all[8] = {1,255,255,255,255,255,255,255}; Id(&b, 0x18538067); Put(&b, all, 8); }
	m = Open(&b, 0x1549A966); UInt(&b, 0x2AD7B1, 1000000);
	Bin(&b, 0x4D80, "WiiMC", 5); Bin(&b, 0x5741, "WiiMC", 5); Close(&b, m);
	m = Open(&b, 0x1654AE6B);
	k = Open(&b, 0xAE); UInt(&b, 0xD7, 1); UInt(&b, 0x73C5, 1); UInt(&b, 0x83, 1); UInt(&b, 0x9C, 0);
	UInt(&b, 0x23E383, (u32_)((u64_)f->frame * 1000000000u / 90000));
	Bin(&b, 0x86, "V_MPEG4/ISO/AVC", 15); Bin(&b, 0x63A2, priv, n);
	i = Open(&b, 0xE0); UInt(&b, 0xB0, v->w); UInt(&b, 0xBA, v->h); Close(&b, i); Close(&b, k);
	k = Open(&b, 0xAE); UInt(&b, 0xD7, 2); UInt(&b, 0x73C5, 2); UInt(&b, 0x83, 2); UInt(&b, 0x9C, 0);
	Bin(&b, 0x86, "A_AAC", 5); Bin(&b, 0x63A2, asc, 2);
	i = Open(&b, 0xE1); Real(&b, 0xB5, (float)f->rate); UInt(&b, 0x9F, f->channels ? f->channels : 2); Close(&b, i); Close(&b, k);
	Close(&b, m);
	if(b.len > b.max) return -1;
	f->headLen = b.len;
	return 0;
}

static int Flush(YtLive *f)
{
	if(f->outLen && fwrite(f->out, 1, f->outLen, f->of) != (size_t)f->outLen) { Fail(f, "The card is full or can't be written to"); return -1; }
	f->outLen = 0;
	return 0;
}
static int Out(YtLive *f, const u8_ *d, int n)
{
	f->ofLen += n;
	while(n)
	{
		int k = OUT_BUF - f->outLen; if(k > n) k = n;
		memcpy(f->out + f->outLen, d, k); f->outLen += k; d += k; n -= k;
		if(f->outLen == OUT_BUF && Flush(f)) return -1;
	}
	return 0;
}
static int Block(YtLive *f, int track, s64_ ms, int key, u32_ size)
{
	u8_ h[9]; s64_ rel;
	if(!f->haveTc) { f->haveTc = 1; f->tc = ms > 0 ? ms : 0; }
	rel = ms - f->tc; if(rel > 32767) rel = 32767; if(rel < -32768) rel = -32768;
	h[0] = 0xA3; Size4(h + 1, size + 4); h[5] = 0x80 | track; h[6] = (int)rel >> 8; h[7] = (int)rel; h[8] = key ? 0x80 : 0;
	return Out(f, h, 9);
}

/****************************************************************************
 * MPEG transport stream
 ***************************************************************************/

// A time as it is in the piece (33 bits, 1/90000 s), to 1/90000 s since the first one of all. At the start
// of a piece that doesn't follow on the one before (a hole, or the sender started again) the clock is set
// so that it does.
static s64_ Time(YtLive *f, s64_ raw)
{
	const s64_ turn = (s64_)1 << 33;
	if(f->haveBase)
	{
		s64_ d = (raw - f->lastRaw) % turn;
		if(d < -turn / 2) d += turn;
		if(d > turn / 2) d -= turn;
		raw = f->lastRaw + d;
	}
	if(!f->haveBase) { f->haveBase = 1; f->base = raw; f->segRaw = raw; f->segStart = 0; f->lastMs = 0; }
	else if(f->segStart)
	{
		s64_ d = raw - (f->segRaw + (s64_)f->lastMs * 90);
		if(d > 90000 || d < -90000) f->base += d;
		f->segRaw = raw; f->segStart = 0;
	}
	f->lastRaw = raw;
	return raw - f->base;
}
static s64_ Ms(s64_ t) { return t >= 0 ? (t + 45) / 90 : -((-t + 45) / 90); }

static s64_ Stamp(const u8_ *p) { return (s64_)(p[0] >> 1 & 7) << 30 | p[1] << 22 | (p[2] >> 1) << 15 | p[3] << 7 | p[4] >> 1; }
// The times in front of a picture or some sound. Where its data starts, or -1
static int Pes(const u8_ *p, int len, s64_ *pts, s64_ *dts)
{
	int h;
	*pts = *dts = -1;
	if(len < 9 || p[0] || p[1] || p[2] != 1) return -1;
	h = 9 + p[8];
	if(h > len) return -1;
	if((p[7] & 0x80) && p[8] >= 5) *pts = *dts = Stamp(p + 9);
	if((p[7] & 0xC0) == 0xC0 && p[8] >= 10) *dts = Stamp(p + 14);
	return h;
}

static int Picture(YtLive *f) // the picture in v[]
{
	s64_ pts, dts, t; int h = Pes(f->v, f->vLen, &pts, &dts), i, n = 0, key = 0, at[256], ln[256]; u32_ size = 0;
	const u8_ *p = f->v; int len = f->vLen;
	f->vLen = 0;
	if(h < 0 || pts < 0) return 0;
	for(i = h; i + 3 < len; )
	{
		int s, e;
		if(p[i] || p[i+1] || p[i+2] != 1) { i++; continue; }
		s = i + 3;
		for(e = s; e + 2 < len; e++) { if(p[e+2] > 1) { e += 2; continue; } if(!p[e] && !p[e+1]) break; } // the next 00 00 01 or 00 00 00
		if(e + 2 >= len) e = len;
		i = e;
		if(e <= s) continue;
		int ty = p[s] & 31;
		if(ty == 9 || ty == 12 || ty == 0) continue;
		if(ty == 7 && !f->spsLen && e - s <= (int)sizeof(f->sps) && e - s > 3) { f->spsLen = e - s; memcpy(f->sps, p + s, e - s); }
		if(ty == 8 && !f->ppsLen && e - s <= (int)sizeof(f->pps)) { f->ppsLen = e - s; memcpy(f->pps, p + s, e - s); }
		if(ty == 5) key = 1;
		if(n < 256) { at[n] = s; ln[n] = e - s; size += 4 + e - s; n++; }
	}
	if(!n) return 0;
	t = Time(f, dts);
	if(!f->headLen) { if(!f->nDts) f->dts0 = t; f->dts1 = t; f->nDts++; }
	if(f->count == f->first && !f->headLen && !f->pictures && !key) return 0; // the film starts with a whole picture
	f->pictures++;
	pts = (pts - dts) & (((s64_)1 << 33) - 1);
	if(Block(f, 1, Ms(t + pts), key, size)) return -1;
	for(i = 0; i < n; i++)
	{
		u8_ l[4] = {(u8_)(ln[i]>>24),(u8_)(ln[i]>>16),(u8_)(ln[i]>>8),(u8_)ln[i]};
		if(Out(f, l, 4) || Out(f, p + at[i], ln[i])) return -1;
	}
	return 0;
}

static int SoundOf(YtLive *f) // the sound in a[]: carry bytes left from before, then a new lot with its time
{
	static const int rates[16] = {96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350,8000,8000,8000};
	s64_ pts, dts; int h = Pes(f->a + f->carry, f->aLen - f->carry, &pts, &dts), i, len;
	if(h < 0) { f->aLen = f->carry = 0; return 0; }
	memmove(f->a + f->carry, f->a + f->carry + h, f->aLen - f->carry - h);
	len = f->aLen - h;
	if(pts >= 0) { s64_ t = Time(f, pts); if(!f->carry) f->audioT = t; }
	for(i = 0; i + 7 <= len; )
	{
		const u8_ *p = f->a + i; int n, hd;
		if(p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) { i++; continue; }
		n = (p[3] & 3) << 11 | p[4] << 3 | p[5] >> 5; hd = p[1] & 1 ? 7 : 9;
		if(n <= hd) { i++; continue; }
		if(i + n > len) break;
		if(!f->asc)
		{
			int type = (p[2] >> 6) + 1, sr = p[2] >> 2 & 15, ch = (p[2] & 1) << 2 | p[3] >> 6;
			f->asc = type << 11 | sr << 7 | ch << 3; f->channels = ch;
		}
		if(f->headLen || f->pictures || f->audioT >= 0)
			if(Block(f, 2, Ms(f->audioT), 1, n - hd) || Out(f, p + hd, n - hd)) return -1;
		f->audioT += (s64_)1024 * 90000 / rates[p[2] >> 2 & 15];
		i += n;
	}
	f->carry = len - i;
	if(f->carry > 2048) f->carry = 0;
	memmove(f->a, f->a + i, f->carry);
	f->aLen = f->carry;
	return 0;
}

static int Packet(YtLive *f, const u8_ *p)
{
	int pid = (p[1] & 31) << 8 | p[2], start = p[1] & 0x40, at = 4, n;
	if(p[3] & 0x20) at += 1 + p[4];
	if(!(p[3] & 0x10) || at >= 188) return 0;
	p += at; n = 188 - at;
	if(pid == 0 || (pid == f->pmt && pid))
	{
		int len, end, q;
		if(!start || p[0] + 9 > n) return 0;
		n -= 1 + p[0]; p += 1 + p[0];
		len = (p[1] & 15) << 8 | p[2]; end = 3 + len - 4; if(end > n) end = n;
		if(pid == 0 && p[0] == 0)
		{
			for(q = 8; q + 4 <= end; q += 4) if(p[q] << 8 | p[q+1]) { f->pmt = (p[q+2] & 31) << 8 | p[q+3]; break; }
		}
		else if(pid && p[0] == 2 && n >= 12)
		{
			f->vpid = f->apid = 0;
			for(q = 12 + ((p[10] & 15) << 8 | p[11]); q + 5 <= end; q += 5 + ((p[q+3] & 15) << 8 | p[q+4]))
			{
				int e = (p[q+1] & 31) << 8 | p[q+2];
				if(p[q] == 0x1B && !f->vpid) f->vpid = e;
				if(p[q] == 0x0F && !f->apid) f->apid = e;
			}
		}
		return 0;
	}
	if(pid == f->vpid && pid)
	{
		if(start && f->vLen && Picture(f)) return -1;
		if(!start && !f->vLen) return 0;
		if(f->vLen + n > VIDEO_MAX) { f->vLen = 0; return 0; }
		memcpy(f->v + f->vLen, p, n); f->vLen += n;
	}
	else if(pid == f->apid && pid)
	{
		if(start && f->aLen > f->carry && SoundOf(f)) return -1;
		if(!start && f->aLen == f->carry) return 0;
		if(f->aLen + n > AUDIO_MAX) { f->aLen = f->carry = 0; return 0; }
		memcpy(f->a + f->aLen, p, n); f->aLen += n;
	}
	return 0;
}

/****************************************************************************
 * One piece
 ***************************************************************************/

static void Path(YtLive *f, int i, char *o, int size) { snprintf(o, size, "%s/c%05d.bin", f->dir, i % 100000); }

static int Build(YtLive *f, Listed *q) // 0 ok, -1 failed (again, perhaps), else the HTTP status
{
	char path[600]; u8_ *buf = f->rb, h[14] = {0x1F,0x43,0xB6,0x75, 0,0,0,0, 0xE7,0x84, 0,0,0,0};
	int st, r, left = 0, ok = 0, good = 0, i; u32_ t0 = f->host.now(), ms, bytes = 0;
	// what a try that breaks off must not leave behind
	s64_ base = f->base, lastRaw = f->lastRaw, segRaw = f->segRaw; int haveBase = f->haveBase, lastMs = f->lastMs;

	st = f->host.get(f->host.ctx, 1, q->url);
	if(st) return st;
	Path(f, f->count, path, sizeof(path));
	f->of = fopen(path, "wb");
	if(!f->of) { Fail(f, "Can't write to the card"); return -1; }
	f->outLen = 0; f->ofLen = 0; f->haveTc = 0; f->pictures = 0; f->segStart = 1;
	f->vLen = f->aLen = f->carry = 0; f->nDts = 0;
	if(Out(f, h, 14)) goto out;
	ms = f->host.now() - t0;
	while(1)
	{
		u32_ t = f->host.now();
		if(Stopped(f)) goto out;
		r = f->host.read(f->host.ctx, 1, buf + left, sizeof(f->rb) - left);
		ms += f->host.now() - t;
		if(r < 0) goto out;
		if(r == 0) break;
		bytes += r; left += r;
		for(i = 0; i + 188 <= left; )
		{
			if(buf[i] != 0x47) { i++; continue; }
			if(Packet(f, buf + i)) goto out;
			good++; i += 188;
		}
		left -= i; memmove(buf, buf + i, left);
		if(f->host.pace) f->host.pace(r);
	}
	if(f->vLen && Picture(f)) goto out;
	if(f->aLen > f->carry && SoundOf(f)) goto out;
	if(!f->pictures) { Note(f, "YouTube live: no picture in a piece (%u bytes, %d packets, picture %d, sound %d)", bytes, good, f->vpid, f->apid); goto out; }
	if(Flush(f)) goto out;
	Size4(h + 4, f->ofLen - 8);
	h[10] = f->tc >> 24; h[11] = f->tc >> 16; h[12] = f->tc >> 8; h[13] = f->tc;
	if(fseek(f->of, 0, SEEK_SET) || fwrite(h, 1, 14, f->of) != 14) { Fail(f, "The card is full or can't be written to"); goto out; }
	ok = 1;
out:
	if(fclose(f->of) && ok) { Fail(f, "The card is full or can't be written to"); ok = 0; }
	f->of = NULL;
	if(!ok)
	{
		remove(path);
		f->base = base; f->lastRaw = lastRaw; f->segRaw = segRaw; f->haveBase = haveBase; f->lastMs = lastMs;
		if(!f->headLen) f->haveBase = 0;
		return -1;
	}
	if(!f->headLen)
	{
		if(Head(f)) { Fail(f, "Can't read this live stream"); remove(path); return -1; }
		f->total = f->headLen;
	}
	f->lastMs = q->ms;
	f->sumBytes += bytes; f->sumMs += ms ? ms : 1;
	f->speed = (u32_)((u64_)f->sumBytes * 1000 / f->sumMs); if(!f->speed) f->speed = 1;
	if(f->sumBytes > 4*1024*1024) { f->sumBytes /= 2; f->sumMs /= 2; }
	f->needBytes += bytes; f->needMs += q->ms; if(f->needMs > 60000) { f->needBytes /= 2; f->needMs /= 2; }
	Lock(f, 1);
	f->slot[f->count % SLOTS].pos = f->total; f->slot[f->count % SLOTS].len = f->ofLen; f->slot[f->count % SLOTS].ms = q->ms;
	f->total += f->ofLen;
	f->count++;
	Lock(f, 0);
	return 0;
}

static void Shift(YtLive *f) { f->nlist--; memmove(f->list, f->list + 1, f->nlist * sizeof(Listed)); }

static void Drop(YtLive *f) // what the player left far behind
{
	u32_ behind = 0; int i;
	for(i = f->want - 1; i >= f->first; i--) behind += f->slot[i % SLOTS].len;
	while(f->first < f->want - 1 && (behind > BEHIND_MAX || f->count - f->first > SLOTS - 4))
	{
		char path[600]; int gone = -1;
		Lock(f, 1);
		if(f->rfSlot != f->first) { gone = f->first; behind -= f->slot[gone % SLOTS].len; f->first++; }
		Lock(f, 0);
		if(gone < 0) break;
		Path(f, gone, path, sizeof(path)); remove(path);
	}
}

static int Ahead(YtLive *f) { int i, ms = 0; for(i = f->want; i < f->count; i++) ms += f->slot[i % SLOTS].ms; return ms; }

/****************************************************************************
 * For the outside
 ***************************************************************************/

static int Choose(YtLive *f, int lines, u32_ speed)
{
	int i;
	for(i = 0; i < f->nver - 1; i++)
		if(f->ver[i].h <= lines && (!speed || speed >= f->ver[i].rate / 10 * 12)) break;
	return i;
}

static int Begin(YtLive *f) // the list, where to start in it, and the first piece
{
	int i, ms = 0, st, tries;
	f->nlist = 0; f->haveNext = 0;
	for(tries = 0; (st = Poll(f)) != 0 || !f->nlist; tries++)
	{
		if(Stopped(f)) return -1;
		if(tries >= 4) { Fail(f, st > 0 ? "YouTube refused the live stream (HTTP error %d)" : "The live stream's list can't be read", st); return -1; }
		f->host.sleep(1000);
	}
	for(i = f->nlist - 1; i > 0 && ms < START_MS; i--) ms += f->list[i].ms;
	Note(f, "YouTube live: %dx%d; the list has %d pieces of %d ms, starting at the %d. from the end", f->ver[f->cur].w, f->ver[f->cur].h, f->nlist, f->list[0].ms, f->nlist - i);
	while(i--) Shift(f);
	for(tries = 0; f->nlist; tries++)
	{
		st = Build(f, &f->list[0]);
		if(st == 0) { f->next = f->list[0].seq + 1; f->haveNext = 1; Shift(f); return 0; }
		if(Stopped(f) || f->err[0]) return -1;
		if(tries >= 2) { Shift(f); tries = 0; }
		if(st > 0) Note(f, "YouTube live: a piece was refused (HTTP error %d)", st);
		f->host.sleep(300);
	}
	Fail(f, st > 0 ? "YouTube refused the live stream (HTTP error %d)" : "The live stream can't be read", st);
	return -1;
}

YtLive *YtLiveOpen(const YtLiveHost *host, const char *url, const char *dir, int lines, u32_ speed, char *err, int errSize)
{
	YtLive *f = (YtLive *)calloc(1, sizeof(YtLive)); int st = 0, tries;
	if(!f) { snprintf(err, errSize, "Not enough memory"); return NULL; }
	f->host = *host; f->rfSlot = -1; f->target = 5000;
	snprintf(f->dir, sizeof(f->dir), "%s", dir);
	f->v = (u8_ *)BIG_ALLOC(VIDEO_MAX); f->a = (u8_ *)BIG_ALLOC(AUDIO_MAX); f->out = (u8_ *)BIG_ALLOC(OUT_BUF);
	f->list = (Listed *)BIG_ALLOC(LISTED * sizeof(Listed)); f->slot = (Slot *)BIG_ALLOC(SLOTS * sizeof(Slot));
	if(!f->v || !f->a || !f->out || !f->list || !f->slot) Fail(f, "Not enough memory");
	else
	{
		for(tries = 0; tries < 3 && !Stopped(f); tries++) { if((st = Versions(f, url)) == 0 || st > 0 || st == -2) break; f->host.sleep(700); }
		if(st == -2) Fail(f, "YouTube has no version of this live stream that the Wii can play");
		else if(st > 0) Fail(f, "YouTube refused the live stream (HTTP error %d)", st);
		else if(st) Fail(f, "The live stream's versions can't be read");
		else
		{
			f->cur = Choose(f, lines, speed);
			while(Begin(f) == 0 && f->cur < f->nver - 1 && f->speed < YtLiveNeeds(f) / 10 * 12 && !f->ended)
			{
				char path[600]; int to = Choose(f, lines, f->speed);
				if(to <= f->cur) to = f->cur + 1;
				Note(f, "YouTube live: the connection gives %u kB/s, this version needs %u; going to %d lines", f->speed / 1024, YtLiveNeeds(f) / 1024, f->ver[to].h);
				Path(f, 0, path, sizeof(path)); remove(path);
				f->cur = to; f->count = 0; f->headLen = 0; f->total = 0; f->haveBase = 0; f->spsLen = f->ppsLen = f->asc = 0; f->needBytes = f->needMs = 0; f->pmt = f->vpid = f->apid = 0;
			}
		}
	}
	if(Stopped(f)) Fail(f, "stopped");
	if(f->err[0]) { snprintf(err, errSize, "%s", f->err); YtLiveFree(f); return NULL; }
	f->heard = f->host.now();
	return f;
}

void YtLiveWork(YtLive *f)
{
	int tries = 0, refused = 0;
	while(!Stopped(f) && !f->err[0])
	{
		int st = 0;
		Drop(f);
		if(Ahead(f) > AHEAD_MS) { f->host.sleep(200); f->heard = f->host.now(); continue; }
		if(f->nlist)
		{
			if((int)(f->list[0].seq - f->next) > 0) Note(f, "YouTube live: %u pieces missed", f->list[0].seq - f->next);
			st = Build(f, &f->list[0]);
			if(st == 0) { f->next = f->list[0].seq + 1; Shift(f); tries = refused = 0; f->heard = f->host.now(); continue; }
			if(Stopped(f) || f->err[0]) break;
			if(st > 0) Note(f, "YouTube live: a piece was refused (HTTP error %d)", st);
			if(++tries >= (st == 404 ? 2 : 4)) { f->next = f->list[0].seq + 1; Shift(f); tries = 0; }
			f->host.sleep(st > 0 ? 500 : 200);
		}
		else if(f->ended) { f->host.sleep(200); continue; } // all of it is here
		else
		{
			u32_ since = f->host.now() - f->polled, wait = f->target > 4000 ? f->target / 2 : 2000;
			if(Ahead(f) > 12000 && wait < 4000) wait = 4000;
			if(since < wait) { f->host.sleep(wait - since > 100 ? 100 : wait - since); continue; }
			st = Poll(f);
		}
		if(st == 403 || st == 410)
		{
			// the address has run out (after about 6 hours), or YouTube doesn't want this visitor any more
			if(f->host.refresh && refused < 4)
			{
				char *url = (char *)malloc(YT_LIVE_URL); int h = f->ver[f->cur].h, i;
				refused++;
				Note(f, "YouTube live: address refused (%d), asking for a new one", st);
				if(url && f->host.refresh(f->host.ctx, url, YT_LIVE_URL) == 0 && Versions(f, url) == 0)
				{
					for(i = 0; i < f->nver - 1 && f->ver[i].h > h; i++) ;
					if(f->ver[i].h == h) { f->cur = i; f->nlist = 0; f->polled = f->host.now() - 60000; }
					else Fail(f, "YouTube changed this live stream");
				}
				free(url);
				if(!f->nver) Fail(f, "YouTube refused the live stream (HTTP error %d)", st);
				f->host.sleep(500);
			}
			else if(refused >= 4) Fail(f, "YouTube refused the live stream (HTTP error %d)", st);
		}
		if(f->host.now() - f->heard > GIVE_UP_MS) Fail(f, "The connection to the live stream was lost");
	}
}

void YtLiveFree(YtLive *f)
{
	int i; char path[600];
	if(!f) return;
	if(f->rf) fclose(f->rf);
	for(i = f->first; i < f->count; i++) { Path(f, i, path, sizeof(path)); remove(path); }
	for(i = 0; i < f->nver; i++) free(f->ver[i].url);
	if(f->v) BIG_FREE(f->v);
	if(f->a) BIG_FREE(f->a);
	if(f->out) BIG_FREE(f->out);
	if(f->list) BIG_FREE(f->list);
	if(f->slot) BIG_FREE(f->slot);
	free(f);
}

void YtLiveStop(YtLive *f) { f->stop = 1; }
const char *YtLiveError(YtLive *f) { return f->err; }
unsigned int YtLiveSpeed(YtLive *f) { return f->speed; }
unsigned int YtLiveNeeds(YtLive *f) { u32_ ms = f->needMs; return ms ? (u32_)((u64_)f->needBytes * 1000 / ms) : 0; }
int YtLiveWidth(YtLive *f) { return f->ver[f->cur].w; }
int YtLiveLines(YtLive *f) { return f->ver[f->cur].h; }

int YtLiveReady(YtLive *f) { int ms; Lock(f, 1); ms = Ahead(f); Lock(f, 0); return ms / 1000; }
int YtLiveGoal(YtLive *f) // all that was in the list at the start, but no more than that: waiting longer gives little
{
	int ms, i; Lock(f, 1); ms = Ahead(f); Lock(f, 0);
	for(i = 0; i < f->nlist; i++) ms += f->list[i].ms;
	ms -= 1000;
	return ms > START_MS - 2000 ? START_MS / 1000 - 2 : ms < 6000 ? 6 : ms / 1000;
}
int YtLivePart(YtLive *f) { int p = YtLiveReady(f) * 100 / (DRY_MS / 1000); return p > 99 ? 99 : p; }

static int At(YtLive *f, u32_ pos) // the cluster that holds pos; count when it is not here yet, -1 when it is gone
{
	int lo = f->first, hi = f->count - 1;
	if(hi < lo || pos >= f->total) return f->count;
	if(pos < f->slot[lo % SLOTS].pos) return -1;
	while(lo < hi) { int m = (lo + hi + 1) / 2; if(f->slot[m % SLOTS].pos <= pos) lo = m; else hi = m - 1; }
	return lo;
}

int YtLiveHas(YtLive *f, unsigned int pos)
{
	int i, has = 1;
	if(Stopped(f) || f->err[0] || pos < (u32_)f->headLen) return 1;
	Lock(f, 1);
	i = At(f, pos);
	if(i >= 0)
	{
		f->want = i;
		if(i == f->count) { if(f->ended && !f->nlist) has = 1; else { f->dry = 1; has = 0; } }
		else if(f->dry) { if(Ahead(f) >= DRY_MS || f->ended) f->dry = 0; else has = 0; }
	}
	Lock(f, 0);
	return has;
}

int YtLiveRead(YtLive *f, unsigned int pos, unsigned char *buf, int len)
{
	int i; u32_ in, have;
	if(len <= 0) return 0;
	if(pos < (u32_)f->headLen)
	{
		if(len > f->headLen - (int)pos) len = f->headLen - pos;
		memcpy(buf, f->head + pos, len);
		return len;
	}
	while(1)
	{
		Lock(f, 1); i = At(f, pos); if(i >= 0) f->want = i; if(i >= 0 && i < f->count && f->rfSlot != i) { if(f->rf) fclose(f->rf); f->rf = NULL; f->rfSlot = i; } Lock(f, 0);
		if(i < 0) return -1;
		if(i < f->count) break;
		if(Stopped(f) || f->err[0]) return -1;
		if(f->ended && !f->nlist) return 0;
		f->host.sleep(20);
	}
	in = pos - f->slot[i % SLOTS].pos; have = f->slot[i % SLOTS].len;
	if((u32_)len > have - in) len = have - in;
	if(!f->rf) { char path[600]; Path(f, i, path, sizeof(path)); f->rf = fopen(path, "rb"); f->rfPos = 0; }
	if(!f->rf) { f->rfSlot = -1; Fail(f, "Can't read from the card"); return -1; }
	if(f->rfPos != in && fseek(f->rf, in, SEEK_SET)) return -1;
	len = fread(buf, 1, len, f->rf);
	if(len <= 0) { Fail(f, "Can't read from the card"); return -1; }
	f->rfPos = in + len;
	return len;
}
