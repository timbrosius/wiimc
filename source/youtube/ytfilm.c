/****************************************************************************
 * WiiMC - Tim's build
 * ytfilm.c (see ytfilm.h)
 ***************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "ytfilm.h"

typedef unsigned char u8_;
typedef unsigned int u32_;
typedef unsigned long long u64_;
typedef long long s64_;

#define MAX_SAMPLES 1600            // in one piece
#define MOOF_MAX (96*1024)
#define OUT_BUF (64*1024)
#ifndef YT_ALLOC                    // the Wii build takes the larger buffers from its second memory
#define YT_ALLOC malloc
#define YT_FREE free
#endif
#define AHEAD_MAX (384u*1024*1024)  // on the card ahead of the player
#define BEHIND_MAX (96u*1024*1024)  // and behind it (for jumping back)
#define GIVE_UP_MS (5*60*1000)      // without a single byte
#define GIVE_UP_OPEN_MS (45*1000)   // the same before the video has started

typedef struct { u32_ off, size, t, dur; } Piece; // t, dur in milliseconds
typedef struct { u32_ size, off; s64_ dts; int cto; u8_ key; } Sample; // dts in the track's own units

typedef struct
{
	YtSource src;
	u32_ scale;
	int w, h, rate, channels;
	u8_ priv[256]; int privLen;
	u32_ defDur, defSize, defFlags;
	s64_ skip;                      // the edit list's start
	u32_ frame;                     // how long the first sample lasts
	Piece *piece; int n;
} Track;

struct YtFilm
{
	YtHost host;
	char dir[512];
	Track v, a;
	u8_ *head; int headLen;
	u32_ *pos, *cap;                // place of each cluster, and the room it has
	volatile u32_ *have;            // its real length once on the card
	int n;
	u32_ total;
	volatile int stop, want;        // want: the cluster the player reads now
	char err[128];

	// being built
	int last;                       // the cluster built last
	volatile int now;               // the one being built, -1 none
	int nextAudio;                  // next piece of sound to fetch
	u8_ *abuf; int abufLen, abufMax;
	Sample *as; int nas, has;       // sound waiting to be written: as[has..nas-1]
	Sample *vs;
	u8_ *moof, *out;
	int outLen; FILE *of; u32_ ofLen;
	// where the current request stands
	Track *rt; u32_ rFrom, rLeft; int rOpen;
	u32_ netBytes, netMs, sumBytes, sumMs, allBytes, allMs; volatile u32_ speed; volatile int sure;

	// the player's side
	FILE *rf; int rfSlot; u32_ rfPos;
};

static u32_ r32(const u8_ *p) { return (u32_)p[0]<<24 | p[1]<<16 | p[2]<<8 | p[3]; }
static u64_ r64(const u8_ *p) { return (u64_)r32(p)<<32 | r32(p+4); }
static int r16(const u8_ *p) { return p[0]<<8 | p[1]; }
#define TAG(a,b,c,d) ((u32_)(a)<<24|(b)<<16|(c)<<8|(d))

static void Fail(YtFilm *f, const char *fmt, ...)
{
	va_list ap; va_start(ap, fmt);
	if(!f->err[0])
		vsnprintf(f->err, sizeof(f->err), fmt, ap);
	va_end(ap);
}
static void Note(YtFilm *f, const char *fmt, ...)
{
	char t[200]; va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof(t), fmt, ap); va_end(ap);
	if(f->host.note) f->host.note(t);
}
static void Lock(YtFilm *f, int on) { if(f->host.lock) f->host.lock(f->host.ctx, on); }

/****************************************************************************
 * Reading from the network, carrying on where it broke off
 ***************************************************************************/

// The player went somewhere else, to a cluster that is not here: leave the one being fetched
static int Stopped(YtFilm *f) { return f->stop || (f->host.stop && *f->host.stop); }

static int Moved(YtFilm *f, int building)
{
	int w = f->want;
	if(Stopped(f)) return 1;
	return building >= 0 && w != building && !f->have[w] && (w < building || w > building + 1);
}

static void Ask(YtFilm *f, Track *t, u32_ from, u32_ len) { f->rt = t; f->rFrom = from; f->rLeft = len; f->rOpen = 0; }

// Exactly len bytes of the piece asked for. 0 ok, -1 stopped, moved or failed.
static int Get(YtFilm *f, u8_ *buf, u32_ len, int building)
{
	u32_ since = f->host.now();
	int tries = 0; u32_ giveUp = building < 0 ? GIVE_UP_OPEN_MS : GIVE_UP_MS;
	while(len)
	{
		if(Moved(f, building))
			return -1;
		if(!f->rOpen)
		{
			u32_ t0 = f->host.now();
			int st = f->host.ask(f->host.ctx, f->rt->src.url, f->rFrom, f->rLeft);
			f->netMs += f->host.now() - t0;
			if(st == 0)
				f->rOpen = 1;
			else
			{
				if((st == 403 || st == 410) && f->host.refresh && tries < 6)
				{
					Note(f, "YouTube: address refused (%d), asking for a new one", st);
					f->host.refresh(f->host.ctx, &f->v.src, &f->a.src);
				}
				else if(st >= 400 && tries >= 3) { Fail(f, "YouTube refused the video (HTTP error %d)", st); return -1; }
				tries++;
				if(f->host.now() - since > giveUp) { Fail(f, "The connection to YouTube was lost"); return -1; }
				int wait; for(wait = 0; wait < (tries > 5 ? 5000 : tries*500) && !Moved(f, building); wait += 100) f->host.sleep(100);
				continue;
			}
		}
		u32_ t0 = f->host.now();
		int r = f->host.read(f->host.ctx, buf, len > 32768 ? 32768 : (int)len);
		f->netMs += f->host.now() - t0;
		if(r <= 0)
		{
			f->rOpen = 0; // ask again from here
			if(f->host.now() - since > giveUp) { Fail(f, "The connection to YouTube was lost"); return -1; }
			f->host.sleep(200);
			continue;
		}
		since = f->host.now(); tries = 0;
		buf += r; len -= r; f->rFrom += r; f->rLeft -= r; f->netBytes += r;
		if(f->netMs > 3000 || f->netBytes > 512*1024)
		{
			// yt9: all bytes over all the time, the older ones counting less and less. Before, one
			// slow answer at the start (3 s for a few kB) stood for the whole connection.
			f->sumBytes += f->netBytes; f->sumMs += f->netMs;
			f->allBytes += f->netBytes; f->allMs += f->netMs;
			f->speed = (u32_)((u64_)f->sumBytes * 1000 / (f->sumMs ? f->sumMs : 1));
			if(!f->speed) f->speed = 1;
			if(f->sumMs > 8000 || f->sumBytes > 8*1024*1024) { f->sumBytes /= 2; f->sumMs /= 2; }
			if(f->allBytes >= 384*1024 || f->allMs >= 10000) f->sure = 1;
			f->netBytes = f->netMs = 0;
		}
		if(f->host.pace) f->host.pace(r);
	}
	return 0;
}

/****************************************************************************
 * MP4
 ***************************************************************************/

// The next box in p..end; 0 when there is none
static const u8_ *Box(const u8_ *p, const u8_ *end, u32_ *type, const u8_ **body, const u8_ **next)
{
	if(end - p < 8) return 0;
	u64_ size = r32(p); int h = 8;
	*type = r32(p + 4);
	if(size == 1) { if(end - p < 16) return 0; size = r64(p + 8); h = 16; }
	if(size == 0) size = end - p;
	if(size < (u64_)h || size > (u64_)(end - p)) return 0;
	*body = p + h; *next = p + size;
	return p;
}

static const u8_ *Desc(const u8_ *p, const u8_ *end, int *tag, int *len) // an MPEG-4 descriptor in esds
{
	int l = 0, i;
	if(end - p < 2) return 0;
	*tag = *p++;
	for(i = 0; i < 4 && p < end; i++) { l = l << 7 | (*p & 0x7f); if(!(*p++ & 0x80)) break; }
	if(l > end - p) l = end - p;
	*len = l;
	return p;
}

static void Entry(Track *t, const u8_ *p, const u8_ *end) // one stsd entry (type and size already taken off)
{
	const u8_ *b, *nx; u32_ ty;
	int video = t->w == -1;
	if(end - p < (video ? 78 : 28)) return;
	if(video) { t->w = r16(p + 24); t->h = r16(p + 26); p += 78; }
	else { t->channels = r16(p + 16); t->rate = r32(p + 24) >> 16; p += 28; }
	while(Box(p, end, &ty, &b, &nx))
	{
		if(ty == TAG('a','v','c','C') && nx - b <= (int)sizeof(t->priv)) { t->privLen = nx - b; memcpy(t->priv, b, t->privLen); }
		if(ty == TAG('e','s','d','s'))
		{
			int tag, len; const u8_ *q = Desc(b + 4, nx, &tag, &len);
			if(q && tag == 3) q = Desc(q + 3, nx, &tag, &len);
			if(q && tag == 4) q = Desc(q + 13, nx, &tag, &len);
			if(q && tag == 5 && len <= (int)sizeof(t->priv)) { t->privLen = len; memcpy(t->priv, q, len); }
		}
		p = nx;
	}
}

static void Moov(Track *t, const u8_ *p, const u8_ *end)
{
	const u8_ *b, *nx; u32_ ty;
	while(Box(p, end, &ty, &b, &nx))
	{
		int len = nx - b;
		switch(ty)
		{
			case TAG('t','r','a','k'): case TAG('m','d','i','a'): case TAG('m','i','n','f'):
			case TAG('s','t','b','l'): case TAG('m','v','e','x'): case TAG('e','d','t','s'):
				Moov(t, b, nx); break;
			case TAG('m','d','h','d'):
				if(len >= 24) t->scale = r32(b + (b[0] ? 20 : 12));
				break;
			case TAG('e','l','s','t'):
				if(len >= 20 && r32(b + 4) == 1)
				{
					s64_ m = b[0] ? (len >= 28 ? (s64_)r64(b + 16) : 0) : (int)r32(b + 12);
					if(m > 0) t->skip = m;
				}
				break;
			case TAG('t','r','e','x'):
				if(len >= 24) { t->defDur = r32(b + 12); t->defSize = r32(b + 16); t->defFlags = r32(b + 20); }
				break;
			case TAG('s','t','s','d'):
				if(len >= 16) { const u8_ *b2, *n2; u32_ t2; if(Box(b + 8, nx, &t2, &b2, &n2)) Entry(t, b2, n2); }
				break;
		}
		p = nx;
	}
}

static int Sidx(Track *t, const u8_ *b, const u8_ *end, u32_ after) // after: the file offset behind the index
{
	if(end - b < 24) return -1;
	u32_ scale = r32(b + 8); u64_ time, first; const u8_ *p;
	if(b[0]) { if(end - b < 32) return -1; time = r64(b + 12); first = r64(b + 20); p = b + 28; }
	else { time = r32(b + 12); first = r32(b + 16); p = b + 20; }
	int i, n = r16(p + 2); p += 4;
	if(!scale || n < 1 || end - p < n * 12) return -1;
	t->piece = (Piece *)calloc(n, sizeof(Piece));
	if(!t->piece) return -1;
	u64_ off = after + first, t0 = time;
	for(i = 0; i < n; i++, p += 12)
	{
		u32_ size = r32(p) & 0x7fffffff, dur = r32(p + 4);
		if(r32(p) >> 31 || off + size > t->src.size) break; // an index of indexes, or past the end
		t->piece[i].off = off; t->piece[i].size = size;
		t->piece[i].t = (time - t0) * 1000 / scale;
		t->piece[i].dur = (u64_)dur * 1000 / scale;
		off += size; time += dur;
	}
	t->n = i;
	return i ? 0 : -1;
}

// The samples of one moof, appended to s. first: set to where the data starts, from the moof's first byte.
static int Moof(Track *t, const u8_ *p, const u8_ *end, Sample *s, int n, int max, u32_ *first)
{
	const u8_ *b, *nx, *b2, *n2; u32_ ty, ty2; int got = 0;
	*first = 0;
	while(Box(p, end, &ty, &b, &nx))
	{
		if(ty == TAG('t','r','a','f'))
		{
			u32_ dDur = t->defDur, dSize = t->defSize, dFlags = t->defFlags; s64_ dts = 0;
			for(p = b; Box(p, nx, &ty2, &b2, &n2); p = n2)
			{
				u32_ fl = r32(b2) & 0xffffff; const u8_ *q = b2 + 4;
				if(ty2 == TAG('t','f','h','d'))
				{
					q += 4;
					if(fl & 1) q += 8;
					if(fl & 2) q += 4;
					if(fl & 8) { dDur = r32(q); q += 4; }
					if(fl & 0x10) { dSize = r32(q); q += 4; }
					if(fl & 0x20) { dFlags = r32(q); q += 4; }
				}
				else if(ty2 == TAG('t','f','d','t'))
					dts = b2[0] ? (s64_)r64(q) : (s64_)r32(q);
				else if(ty2 == TAG('t','r','u','n'))
				{
					u32_ cnt = r32(q), i, ff = dFlags; int hasFirst = 0; q += 4;
					if(fl & 1) { if(!*first) *first = r32(q); q += 4; }
					if(fl & 4) { ff = r32(q); hasFirst = 1; q += 4; }
					int per = 4 * (!!(fl & 0x100) + !!(fl & 0x200) + !!(fl & 0x400) + !!(fl & 0x800));
					if((u64_)cnt * per > (u64_)(n2 - q)) return -1;
					for(i = 0; i < cnt; i++)
					{
						u32_ dur = dDur, size = dSize, sf = (i == 0 && hasFirst) ? ff : dFlags; int cto = 0;
						if(fl & 0x100) { dur = r32(q); q += 4; }
						if(fl & 0x200) { size = r32(q); q += 4; }
						if(fl & 0x400) { sf = r32(q); q += 4; }
						if(fl & 0x800) { cto = (int)r32(q); q += 4; }
						if(n + got >= max) return -1;
						s[n + got].size = size; s[n + got].dts = dts; s[n + got].cto = cto; s[n + got].key = !(sf & 0x10000);
						got++; dts += dur;
					}
				}
			}
		}
		p = nx;
	}
	return got;
}

static s64_ Ms(Track *t, s64_ v) { v = v * 1000 + t->scale / 2; return v >= 0 ? v / t->scale : -((-v + t->scale - 1) / t->scale); }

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

static int Head(YtFilm *f, Buf *b) // the segment's first byte is returned
{
	int m, k, i, seg;
	b->len = 0;
	m = Open(b, 0x1A45DFA3); UInt(b, 0x4286, 1); UInt(b, 0x42F7, 1); UInt(b, 0x42F2, 4); UInt(b, 0x42F3, 8);
	Bin(b, 0x4282, "matroska", 8); UInt(b, 0x4287, 2); UInt(b, 0x4285, 2); Close(b, m);
	{ u8_ all[8] = {1,255,255,255,255,255,255,255}; Id(b, 0x18538067); Put(b, all, 8); } // to the end of the file
	seg = b->len;
	m = Open(b, 0x1549A966); UInt(b, 0x2AD7B1, 1000000);
	{ Piece *l = &f->v.piece[f->v.n - 1]; Real(b, 0x4489, (float)(l->t + l->dur)); }
	Bin(b, 0x4D80, "WiiMC", 5); Bin(b, 0x5741, "WiiMC", 5); Close(b, m);
	m = Open(b, 0x1654AE6B);
	k = Open(b, 0xAE); UInt(b, 0xD7, 1); UInt(b, 0x73C5, 1); UInt(b, 0x83, 1); UInt(b, 0x9C, 0);
	if(f->v.frame) UInt(b, 0x23E383, (u32_)((u64_)f->v.frame * 1000000000u / f->v.scale));
	Bin(b, 0x86, "V_MPEG4/ISO/AVC", 15); Bin(b, 0x63A2, f->v.priv, f->v.privLen);
	i = Open(b, 0xE0); UInt(b, 0xB0, f->v.w); UInt(b, 0xBA, f->v.h); Close(b, i); Close(b, k);
	k = Open(b, 0xAE); UInt(b, 0xD7, 2); UInt(b, 0x73C5, 2); UInt(b, 0x83, 2); UInt(b, 0x9C, 0);
	Bin(b, 0x86, "A_AAC", 5); Bin(b, 0x63A2, f->a.priv, f->a.privLen);
	i = Open(b, 0xE1); Real(b, 0xB5, (float)f->a.rate); UInt(b, 0x9F, f->a.channels); Close(b, i); Close(b, k);
	Close(b, m);
	m = Open(b, 0x1C53BB6B);
	for(i = 0; i < f->n; i++)
	{
		int c = Open(b, 0xBB); UInt(b, 0xB3, f->v.piece[i].t);
		int q = Open(b, 0xB7); UInt(b, 0xF7, 1); UInt(b, 0xF1, f->pos[i] - seg); Close(b, q); Close(b, c);
	}
	Close(b, m);
	return seg;
}

static int Layout(YtFilm *f)
{
	int i; u64_ at; Buf b = {0,0,0};
	Piece *l = &f->a.piece[f->a.n - 1];
	u32_ aBytes = l->off + l->size - f->a.piece[0].off, aMs = l->t + l->dur;
	f->n = f->v.n;
	f->pos = (u32_ *)calloc(f->n, 4); f->cap = (u32_ *)calloc(f->n, 4); f->have = (volatile u32_ *)calloc(f->n, 4);
	if(!f->pos || !f->cap || !f->have) return -1;
	Head(f, &b); f->headLen = b.len; // every number in it has a fixed width
	f->head = (u8_ *)malloc(f->headLen);
	if(!f->head) return -1;
	for(at = f->headLen, i = 0; i < f->n; i++)
	{
		Piece *p = &f->v.piece[i];
		u64_ room = p->size + (u64_)aBytes * (p->dur + 500) / (aMs ? aMs : 1) * 5 / 4 + p->dur + 32768;
		if(i == f->n - 1) room += 256*1024; // whatever sound is left
		if(at + room > 0x7ff00000u) return -2;
		f->pos[i] = at; f->cap[i] = room; at += room;
	}
	f->total = at;
	b.p = f->head; b.max = f->headLen;
	Head(f, &b);
	return b.len == f->headLen ? 0 : -1;
}

/****************************************************************************
 * Building a cluster on the card
 ***************************************************************************/

static void Path(YtFilm *f, int i, char *o, int size) { snprintf(o, size, "%s/c%05d.bin", f->dir, i); }

static int Flush(YtFilm *f)
{
	if(f->outLen && fwrite(f->out, 1, f->outLen, f->of) != (size_t)f->outLen) { Fail(f, "The card is full or can't be written to"); return -1; }
	f->outLen = 0;
	return 0;
}
static int Out(YtFilm *f, const u8_ *d, int n)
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
static int BlockHead(YtFilm *f, int track, int rel, int key, u32_ size)
{
	u8_ h[9]; if(rel > 32767) rel = 32767; if(rel < -32768) rel = -32768;
	h[0] = 0xA3; Size4(h + 1, size + 4); h[5] = 0x80 | track; h[6] = rel >> 8; h[7] = rel; h[8] = key ? 0x80 : 0;
	return Out(f, h, 9);
}

// Another piece of sound into memory
static int MoreSound(YtFilm *f, int building)
{
	Piece *p = &f->a.piece[f->nextAudio]; int i;
	if(f->has) // move what is still waiting to the front
	{
		int from = f->has < f->nas ? (int)f->as[f->has].off : f->abufLen;
		memmove(f->abuf, f->abuf + from, f->abufLen - from); f->abufLen -= from;
		memmove(f->as, f->as + f->has, (f->nas - f->has) * sizeof(Sample)); f->nas -= f->has; f->has = 0;
		for(i = 0; i < f->nas; i++) f->as[i].off -= from;
	}
	if(p->size > (u32_)(f->abufMax - f->abufLen)) { Fail(f, "The sound of this video is in too large pieces"); return -1; }
	Ask(f, &f->a, p->off, p->size);
	if(Get(f, f->abuf + f->abufLen, p->size, building)) return -1;
	const u8_ *s = f->abuf + f->abufLen, *q = s, *end = s + p->size, *b, *nx; u32_ ty, first;
	while(Box(q, end, &ty, &b, &nx))
	{
		if(ty == TAG('m','o','o','f'))
		{
			int got = Moof(&f->a, b, nx, f->as, f->nas, MAX_SAMPLES * 2, &first);
			if(got < 0) { Fail(f, "Can't read the sound of this video"); return -1; }
			u32_ off = (q - f->abuf) + first;
			for(i = 0; i < got; i++) { Sample *a = &f->as[f->nas + i]; a->off = off; off += a->size; }
			if(off > (u32_)(end - f->abuf)) { Fail(f, "Can't read the sound of this video"); return -1; }
			f->nas += got;
		}
		q = nx;
	}
	f->abufLen += p->size;
	f->nextAudio++;
	return 0;
}

static int Sound(YtFilm *f, int i, s64_ until, u32_ videoLeft) // the sound up to that moment
{
	while(f->has < f->nas)
	{
		Sample *a = &f->as[f->has];
		s64_ t = Ms(&f->a, a->dts + a->cto - f->a.skip);
		if(t >= until) break;
		if(f->ofLen + a->size + videoLeft + 64 > f->cap[i]) break; // no room: it goes into the next one
		if(BlockHead(f, 2, (int)(t - f->v.piece[i].t), 1, a->size) || Out(f, f->abuf + a->off, a->size)) return -1;
		f->has++;
	}
	return 0;
}

static int Build(YtFilm *f, int i)
{
	Piece *p = &f->v.piece[i]; char path[600]; int k, ok = 0;
	s64_ endT = i == f->n - 1 ? (s64_)1 << 40 : (s64_)p->t + p->dur;

	if(i != f->last + 1 || i == 0) // jumped: start the sound afresh
	{
		f->has = f->nas = f->abufLen = 0;
		for(f->nextAudio = 0; f->nextAudio + 1 < f->a.n && f->a.piece[f->nextAudio + 1].t <= p->t; ) f->nextAudio++;
	}
	f->last = -2;
	// enough sound in memory for the whole cluster (the picture then comes in one go)
	while(f->nextAudio < f->a.n && (f->has >= f->nas || (s64_)f->a.piece[f->nextAudio].t < (s64_)p->t + p->dur + 250))
		if(MoreSound(f, i)) return -1;
	if(i && (f->nas == 0 || f->has == 0)) // after a jump: sound from before the cluster is not wanted
		while(f->has < f->nas && Ms(&f->a, f->as[f->has].dts - f->a.skip) < (s64_)p->t - 30) f->has++;

	Path(f, i, path, sizeof(path));
	f->of = fopen(path, "wb");
	if(!f->of) { Fail(f, "Can't write to the card"); return -1; }
	f->outLen = 0; f->ofLen = 0;
	{
		// its length counts the padding: the padding is inside the cluster, as its last element
		// (between two clusters it would end the film: the player takes anything there for the end)
		u8_ h[14] = {0x1F,0x43,0xB6,0x75, 0,0,0,0, 0xE7,0x84,(u8_)(p->t>>24),(u8_)(p->t>>16),(u8_)(p->t>>8),(u8_)p->t};
		Size4(h + 4, f->cap[i] - 8);
		if(Out(f, h, 14)) goto out;
	}
	Ask(f, &f->v, p->off, p->size);
	u32_ left = p->size; int ns = 0; u32_ skip = 0;
	while(left >= 8)
	{
		u8_ h[16]; if(Get(f, h, 8, i)) goto out;
		u32_ size = r32(h), ty = r32(h + 4); left -= 8;
		if(size < 8 || size - 8 > left) { Fail(f, "Can't read the picture of this video"); goto out; }
		size -= 8;
		if(ty == TAG('m','o','o','f'))
		{
			if(size > MOOF_MAX || Get(f, f->moof, size, i)) { if(size > MOOF_MAX) Fail(f, "Can't read the picture of this video"); goto out; }
			ns = Moof(&f->v, f->moof, f->moof + size, f->vs, 0, MAX_SAMPLES, &skip);
			if(ns < 0) { Fail(f, "Can't read the picture of this video"); goto out; }
			skip = skip > size + 16 ? skip - size - 16 : 0; // data that starts later than right behind the mdat's head
		}
		else if(ty == TAG('m','d','a','t') && ns > 0)
		{
			u32_ rest = size;
			if(skip && skip <= rest) { u32_ q = skip; while(q) { u32_ c = q > MOOF_MAX ? MOOF_MAX : q; if(Get(f, f->moof, c, i)) goto out; q -= c; } rest -= skip; }
			for(k = 0; k < ns; k++)
			{
				Sample *v = &f->vs[k]; u32_ sz = v->size;
				if(sz > rest) { Fail(f, "Can't read the picture of this video"); goto out; }
				if(Sound(f, i, Ms(&f->v, v->dts), rest + (ns - k) * 9 + (left - size))) goto out;
				if(BlockHead(f, 1, (int)(Ms(&f->v, v->dts + v->cto - f->v.skip) - p->t), v->key, sz)) goto out;
				rest -= sz;
				while(sz)
				{
					u32_ c = sz > MOOF_MAX ? MOOF_MAX : sz;
					if(Get(f, f->moof, c, i) || Out(f, f->moof, c)) goto out;
					sz -= c;
				}
			}
			while(rest) { u32_ c = rest > MOOF_MAX ? MOOF_MAX : rest; if(Get(f, f->moof, c, i)) goto out; rest -= c; }
			ns = 0;
		}
		else
		{
			u32_ q = size; while(q) { u32_ c = q > MOOF_MAX ? MOOF_MAX : q; if(Get(f, f->moof, c, i)) goto out; q -= c; }
		}
		left -= size;
	}
	if(i == f->n - 1)
		while(1) { if(Sound(f, i, endT, 0)) goto out; if(f->has < f->nas || f->nextAudio >= f->a.n) break; if(MoreSound(f, i)) goto out; }
	else if(Sound(f, i, endT, 0)) goto out;
	if(f->ofLen > f->cap[i] - 16) { Fail(f, "This video doesn't fit its index"); goto out; }
	if(Flush(f)) goto out;
	ok = 1;
out:
	if(fclose(f->of) && ok) { Fail(f, "The card is full or can't be written to"); ok = 0; }
	f->of = NULL;
	if(!ok) { remove(path); return -1; }
	Lock(f, 1); f->have[i] = f->ofLen; Lock(f, 0);
	f->last = i;
	return 0;
}

/****************************************************************************
 * For the outside
 ***************************************************************************/

// How long one frame lasts. The player must know it from the start: without it, it takes 25 a second and
// loses sound and picture from each other.
static void FirstFrame(Track *t, const u8_ *p, const u8_ *end)
{
	for(; p + 32 <= end; p++)
	{
		if(p[0] != 't') continue;
		u32_ ty = r32(p), fl = r32(p + 4) & 0xffffff;
		if(ty == TAG('t','f','h','d') && (fl & 8)) { t->frame = r32(p + 12 + (fl & 1 ? 8 : 0) + (fl & 2 ? 4 : 0)); if(t->frame) return; }
		if(ty == TAG('t','r','u','n')) { if(fl & 0x100) t->frame = r32(p + 12 + (fl & 1 ? 4 : 0) + (fl & 4 ? 4 : 0)); break; }
	}
	if(!t->frame) t->frame = t->defDur;
}

static int Front(YtFilm *f, Track *t) // moov and sidx, and a look at the first moof
{
	u32_ len = t->src.indexEnd + 1; int ok = -1;
	if(len < 100 || len > 512*1024) return -1;
	len += 512; if(len > t->src.size) len = t->src.size;
	u8_ *d = (u8_ *)malloc(len);
	if(!d) return -1;
	Ask(f, t, 0, len);
	if(Get(f, d, len, -1) == 0)
	{
		const u8_ *p = d, *b, *nx; u32_ ty;
		while(Box(p, d + len, &ty, &b, &nx))
		{
			if(ty == TAG('m','o','o','v')) Moov(t, b, nx);
			if(ty == TAG('s','i','d','x') && !t->piece) ok = Sidx(t, b, nx, nx - d);
			p = nx;
		}
		if(!t->scale || !t->privLen) ok = -1;
		if(ok == 0 && t->piece[0].off < len) FirstFrame(t, d + t->piece[0].off, d + len);
	}
	free(d);
	return ok;
}

// yt13: On Dec 31 YouTube gave the index and the first 20 seconds of both videos and refused
// (403) everything behind about 1 MB, so the picture stopped soon after the start, and at once
// after a jump. Whether it does that depends on the visitor number. So a few bytes from further on
// are asked for before the video starts: 0 = given, or no answer (then the usual way goes on), 1 = refused.
static int heldBack = 0;
int YtFilmHeldBack(void) { return heldBack; }
static int Probe(YtFilm *f)
{
	u32_ from = f->v.src.size / 2; u8_ b[256]; int st, got = 0, r;
	if(from > 3*1024*1024) from = 3*1024*1024;
	if(from < 1200*1024) from = f->v.src.size > 1300*1024 ? 1200*1024 : f->v.src.size - sizeof(b);
	st = f->host.ask(f->host.ctx, f->v.src.url, from, sizeof(b));
	if(st == 0)
		while(got < (int)sizeof(b) && (r = f->host.read(f->host.ctx, b, sizeof(b) - got)) > 0) got += r; // (the connection is used again)
	f->rOpen = 0;
	return st == 403;
}

YtFilm *YtFilmOpen(const YtHost *host, const YtSource *v, const YtSource *a, const char *dir, char *err, int errSize)
{
	YtFilm *f = (YtFilm *)calloc(1, sizeof(YtFilm)); int r;
	heldBack = 0;
	if(!f) { snprintf(err, errSize, "Not enough memory"); return NULL; }
	f->host = *host; f->v.src = *v; f->a.src = *a; f->v.w = -1;
	snprintf(f->dir, sizeof(f->dir), "%s", dir);
	f->rfSlot = -1; f->last = -2; f->now = -1;
	f->as = (Sample *)YT_ALLOC(MAX_SAMPLES * 2 * sizeof(Sample)); f->vs = (Sample *)YT_ALLOC(MAX_SAMPLES * sizeof(Sample));
	f->moof = (u8_ *)YT_ALLOC(MOOF_MAX); f->out = (u8_ *)YT_ALLOC(OUT_BUF);
	if(!f->as || !f->vs || !f->moof || !f->out) Fail(f, "Not enough memory");
	else if(Front(f, &f->v) || Front(f, &f->a)) Fail(f, "Can't read this video's index");
	else if((heldBack = Probe(f)) != 0) Fail(f, "YouTube gives only the start of this video at the moment. Try again later.");
	else if((r = Layout(f)) != 0) Fail(f, r == -2 ? "This video is too long" : "Not enough memory");
	else
	{
		u32_ most = 0; int i;
		for(i = 0; i < f->a.n; i++) if(f->a.piece[i].size > most) most = f->a.piece[i].size;
		f->abufMax = most * 3 + 32768;
		f->abuf = f->abufMax < 4*1024*1024 ? (u8_ *)YT_ALLOC(f->abufMax) : NULL;
		if(!f->abuf) Fail(f, "Not enough memory");
	}
	if(f->err[0]) { snprintf(err, errSize, "%s", f->err); YtFilmFree(f); return NULL; }
	return f;
}

void YtFilmFree(YtFilm *f)
{
	int i; char path[600];
	if(!f) return;
	if(f->rf) fclose(f->rf);
	for(i = 0; i < f->n && f->have; i++)
		if(f->have[i]) { Path(f, i, path, sizeof(path)); remove(path); }
	if(f->abuf) YT_FREE(f->abuf);
	if(f->as) YT_FREE(f->as);
	if(f->vs) YT_FREE(f->vs);
	if(f->moof) YT_FREE(f->moof);
	if(f->out) YT_FREE(f->out);
	free(f->v.piece); free(f->a.piece); free(f->head); free(f->pos); free(f->cap); free((void *)f->have);
	free(f);
}

void YtFilmStop(YtFilm *f) { f->stop = 1; }

void YtFilmWork(YtFilm *f)
{
	while(!Stopped(f) && !f->err[0])
	{
		int i, w = f->want; u32_ ahead = 0, behind = 0;
		for(i = w; i < f->n && f->have[i]; i++) ahead += f->have[i];
		if(i >= f->n || ahead > AHEAD_MAX) { f->host.sleep(200); continue; }
		f->ofLen = 0; f->now = i;
		Build(f, i);
		f->now = -1;
		// room on the card: drop what the player left far behind
		for(i = w - 1; i >= 0; i--)
		{
			if(!f->have[i]) continue;
			behind += f->have[i];
			if(behind <= BEHIND_MAX) continue;
			Lock(f, 1);
			if(f->rfSlot != i && f->want > i) { char path[600]; f->have[i] = 0; Path(f, i, path, sizeof(path)); remove(path); }
			Lock(f, 0);
		}
	}
}

unsigned int YtFilmSize(YtFilm *f) { return f->total; }
int YtFilmSeconds(YtFilm *f) { Piece *l = &f->v.piece[f->v.n - 1]; return (l->t + l->dur) / 1000; }
unsigned int YtFilmSpeed(YtFilm *f) { return f->speed; }
int YtFilmSpeedSure(YtFilm *f) { return f->sure; }
unsigned int YtFilmNeeds(YtFilm *f) { int s = YtFilmSeconds(f); return (u32_)(((u64_)f->v.src.size + f->a.src.size) / (s ? s : 1)); }
const char *YtFilmError(YtFilm *f) { return f->err; }
int YtFilmReady(YtFilm *f)
{
	int i, w = f->want; u32_ ms = 0;
	for(i = w; i < f->n && f->have[i]; i++) ms += f->v.piece[i].dur;
	return i >= f->n ? 99999 : (int)(ms / 1000);
}

int YtFilmPart(YtFilm *f)
{
	int i, w = f->want; u32_ done = f->ofLen, all;
	for(i = w; i < f->n && f->have[i]; i++) ;
	if(i >= f->n || f->now != i) return 0;
	all = f->v.piece[i].size;
	return done >= all ? 99 : (int)((u64_)done * 100 / (all ? all : 1));
}

static int At(YtFilm *f, u32_ pos) // the cluster that holds pos
{
	int lo = 0, hi = f->n - 1;
	while(lo < hi) { int m = (lo + hi + 1) / 2; if(f->pos[m] <= pos) lo = m; else hi = m - 1; }
	return lo;
}

int YtFilmHas(YtFilm *f, unsigned int pos)
{
	int i, has;
	if(Stopped(f) || f->err[0] || pos >= f->total || pos < (u32_)f->headLen) return 1;
	i = At(f, pos);
	Lock(f, 1); f->want = i; has = f->have[i] != 0; Lock(f, 0);
	return has;
}

int YtFilmRead(YtFilm *f, unsigned int pos, unsigned char *buf, int len)
{
	int lo; u32_ in, have;
	if(pos >= f->total || len <= 0) return 0;
	if(pos < (u32_)f->headLen)
	{
		if(len > f->headLen - (int)pos) len = f->headLen - pos;
		memcpy(buf, f->head + pos, len);
		return len;
	}
	lo = At(f, pos);
	in = pos - f->pos[lo];
	Lock(f, 1); f->want = lo; have = f->have[lo]; Lock(f, 0);
	while(!have)
	{
		if(Stopped(f) || f->err[0]) return -1;
		f->host.sleep(20);
		have = f->have[lo];
	}
	if((u32_)len > f->cap[lo] - in) len = f->cap[lo] - in;
	if(in >= have) // the padding behind a cluster: one "void" element up to its end
	{
		u32_ gap = f->cap[lo] - have, at = in - have, body = gap - 9; int k;
		u8_ h[9] = {0xEC, 1, 0,0,0, (u8_)(body>>24),(u8_)(body>>16),(u8_)(body>>8),(u8_)body};
		for(k = 0; k < len; k++) buf[k] = at + k < 9 ? h[at + k] : 0;
		return len;
	}
	if((u32_)len > have - in) len = have - in;
	if(f->rfSlot != lo)
	{
		char path[600];
		if(f->rf) fclose(f->rf);
		Lock(f, 1); f->rfSlot = lo; Lock(f, 0);
		Path(f, lo, path, sizeof(path));
		f->rf = fopen(path, "rb"); f->rfPos = 0;
	}
	if(!f->rf) { f->rfSlot = -1; Fail(f, "Can't read from the card"); return -1; }
	if(f->rfPos != in && fseek(f->rf, in, SEEK_SET)) return -1;
	len = fread(buf, 1, len, f->rf);
	if(len <= 0) { Fail(f, "Can't read from the card"); return -1; }
	f->rfPos = in + len;
	return len;
}
