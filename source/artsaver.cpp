/****************************************************************************
 * WiiMC - Tim's build
 * artsaver.cpp
 *
 * Full-screen music screensaver modes (see artsaver.h).
 ***************************************************************************/

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>

#include "artsaver.h"
#include "settings.h"
#include "video.h"
#include "wiimc.h"
#include "utils/mem2_manager.h"
#include "utils/jmemsrc.h"
#include "utils/mp4cover.h"
#include "utils/http.h"
#include "pandoraui.h"
#include "filelist.h"

bool artSaverFullRes = false; // read by DecodeJPEG: keep covers at full resolution (up to 640 px)

#define BLUR 16               // backdrop texture size (texels per side)
#define FADE_MS 800           // crossfade between covers
#define TEXT_FADE_MS 600
#define START_FADE_MS 700
#define PAN_SECONDS 30.0f     // each direction
#define PAN_LEFT_INSET 8      // Tim's TV hides a few pixels at the left edge of the widescreen
                              // screensaver but none at the right; start the image this far in
#define TAG_MAX (640*1024)   // tags bigger than this (huge covers) are skipped
#define SLOT_BYTES (ARTSAVER_MAX_SIZE*ARTSAVER_MAX_SIZE*4)
#define SETTLE_US 2000000     // wait this long after a song starts before loading its cover
// Pandora covers are a second download next to the song's own stream. Fetching one while the
// song is still starting competes with it (seen as a missing cover and stuttering sound), so
// wait until the song has played for a few seconds, and try again if a fetch fails.
#define COVER_AFTER_S 4.0     // seconds of the song played before its cover is fetched
#define COVER_GAP_US 8000000  // between attempts
#define COVER_TRIES 3
#define COVER_WAIT_US 25000000 // a song that never gets going still gets its text after this

#include "streamlog.h"

extern char streamtitle[128]; // ICY data from the radio station (http.c)
extern char streamname[128];

static bool IsStream(const char *file)
{
	return strncmp(file, "http", 4) == 0 || strncmp(file, "mms", 3) == 0;
}

/****************************************************************************
 * ID3 tag reading
 ***************************************************************************/

static u32 SyncSafe(const u8 *p) { return (p[0]<<21) | (p[1]<<14) | (p[2]<<7) | p[3]; }
static u32 Plain32(const u8 *p) { return (p[0]<<24) | (p[1]<<16) | (p[2]<<8) | p[3]; }

// Removes ID3 unsynchronisation (FF 00 -> FF) in place; returns the new length
static u32 Unsync(u8 *p, u32 len)
{
	u32 o = 0;
	for(u32 i = 0; i < len; i++)
	{
		p[o++] = p[i];
		if(p[i] == 0xFF && i+1 < len && p[i+1] == 0x00)
			i++;
	}
	return o;
}

static int PutUtf8(u32 c, char *out, int pos, int max)
{
	if(c < 0x80) { if(pos+1 >= max) return pos; out[pos++] = c; }
	else if(c < 0x800) { if(pos+2 >= max) return pos; out[pos++] = 0xC0 | (c>>6); out[pos++] = 0x80 | (c & 0x3F); }
	else if(c < 0x10000) { if(pos+3 >= max) return pos; out[pos++] = 0xE0 | (c>>12); out[pos++] = 0x80 | ((c>>6) & 0x3F); out[pos++] = 0x80 | (c & 0x3F); }
	else { if(pos+4 >= max) return pos; out[pos++] = 0xF0 | (c>>18); out[pos++] = 0x80 | ((c>>12) & 0x3F); out[pos++] = 0x80 | ((c>>6) & 0x3F); out[pos++] = 0x80 | (c & 0x3F); }
	return pos;
}

// Converts one ID3 text field (first string only) to UTF-8
static void TextToUtf8(const u8 *p, int len, char *out, int max)
{
	int pos = 0;
	out[0] = 0;
	if(len < 1) return;
	int enc = p[0];
	p++; len--;

	if(enc == 0 || enc == 3) // Latin-1 or UTF-8
	{
		for(int i = 0; i < len && p[i]; i++)
		{
			if(enc == 3) { if(pos+1 >= max) break; out[pos++] = p[i]; }
			else pos = PutUtf8(p[i], out, pos, max);
		}
	}
	else // UTF-16 with BOM (1) or UTF-16BE (2)
	{
		bool le = false;
		int i = 0;
		if(enc == 1 && len >= 2)
		{
			if(p[0] == 0xFF && p[1] == 0xFE) { le = true; i = 2; }
			else if(p[0] == 0xFE && p[1] == 0xFF) { i = 2; }
		}
		for(; i+1 < len; i += 2)
		{
			u32 c = le ? (p[i] | (p[i+1]<<8)) : ((p[i]<<8) | p[i+1]);
			if(c == 0) break;
			if(c >= 0xD800 && c < 0xDC00 && i+3 < len)
			{
				u32 c2 = le ? (p[i+2] | (p[i+3]<<8)) : ((p[i+2]<<8) | p[i+3]);
				c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);
				i += 2;
			}
			pos = PutUtf8(c, out, pos, max);
		}
	}
	out[pos] = 0;

	// trim trailing spaces
	while(pos > 0 && out[pos-1] == ' ')
		out[--pos] = 0;
}

// Picture frame: returns pointer/length of the image data inside the frame
static bool PictureData(const u8 *p, int len, bool v22, const u8 **img, int *imgLen, int *type)
{
	if(len < 4) return false;
	int enc = p[0];
	int i = 1;
	if(v22) i += 3; // 3-char image format
	else { while(i < len && p[i]) i++; i++; } // mime type
	if(i >= len) return false;
	*type = p[i++];
	// description
	if(enc == 1 || enc == 2)
	{
		while(i+1 < len && (p[i] || p[i+1])) i += 2;
		i += 2;
	}
	else
	{
		while(i < len && p[i]) i++;
		i++;
	}
	if(i >= len) return false;
	*img = p + i;
	*imgLen = len - i;
	return true;
}

// Reads title/artist/album/year and the cover from an MP3's ID3v2 tag.
// *tag receives a malloc'd buffer that *img points into (free it after decoding).
// ownBuf/ownMax: when given, the tag is read into the caller's buffer instead of a new block
// (then *tag stays NULL and there is nothing to free).
static void ReadTags(const char *path, char *title, char *artist, char *album, char *year,
	u8 **tag, const u8 **img, int *imgLen, u8 *ownBuf = NULL, u32 ownMax = 0)
{
	title[0] = artist[0] = album[0] = year[0] = 0;
	*tag = NULL; *img = NULL; *imgLen = 0;

	FILE *f = fopen(path, "rb");
	if(!f) return;

	u8 hdr[10];
	if(fread(hdr, 1, 10, f) != 10 || memcmp(hdr, "ID3", 3) != 0)
	{
		fclose(f);
		return;
	}

	int ver = hdr[3];
	int flags = hdr[5];
	u32 size = SyncSafe(hdr+6);
	if(ver < 2 || ver > 4 || size == 0 || size > (ownBuf ? ownMax : (u32)TAG_MAX))
	{
		fclose(f);
		return;
	}

	u8 *buf = ownBuf ? ownBuf : (u8 *)mem2_malloc(size, MEM2_PICTURE);
	if(!buf) { fclose(f); return; }
	size = fread(buf, 1, size, f);
	fclose(f);

	if((flags & 0x80) && ver < 4)
		size = Unsync(buf, size);

	u32 pos = 0;
	if((flags & 0x40) && ver >= 3 && size >= 4) // extended header
		pos = (ver == 3) ? Plain32(buf) + 4 : SyncSafe(buf);

	bool v22 = (ver == 2);
	int idLen = v22 ? 3 : 4;
	int hdrLen = v22 ? 6 : 10;
	int bestType = -1;

	while(pos + hdrLen <= size)
	{
		u8 *fh = buf + pos;
		if(fh[0] == 0) break; // padding

		u32 flen;
		int fflags = 0;
		if(v22) flen = (fh[3]<<16) | (fh[4]<<8) | fh[5];
		else if(ver == 4) { flen = SyncSafe(fh+4); fflags = (fh[8]<<8) | fh[9]; }
		else { flen = Plain32(fh+4); fflags = (fh[8]<<8) | fh[9]; }

		if(flen == 0 || pos + hdrLen + flen > size) break;

		u8 *d = fh + hdrLen;
		int dlen = flen;
		bool skip = false;

		if(ver == 3)
		{
			if(fflags & 0x00C0) skip = true;           // compressed / encrypted
			if(fflags & 0x0020) { d++; dlen--; }       // grouping id
		}
		else if(ver == 4)
		{
			if(fflags & 0x000C) skip = true;           // compressed / encrypted
			if(fflags & 0x0040) { d++; dlen--; }       // grouping id
			if(fflags & 0x0001) { d += 4; dlen -= 4; } // data length indicator
			if(fflags & 0x0002 && dlen > 0) dlen = Unsync(d, dlen);
		}

		if(!skip && dlen > 0)
		{
			char id[5] = {0};
			memcpy(id, fh, idLen);

			if(!strcmp(id, "TIT2") || !strcmp(id, "TT2"))
				TextToUtf8(d, dlen, title, 256);
			else if(!strcmp(id, "TPE1") || !strcmp(id, "TP1"))
				TextToUtf8(d, dlen, artist, 256);
			else if(!strcmp(id, "TALB") || !strcmp(id, "TAL"))
				TextToUtf8(d, dlen, album, 256);
			else if(!strcmp(id, "TYER") || !strcmp(id, "TDRC") || !strcmp(id, "TYE"))
			{
				char tmp[32];
				TextToUtf8(d, dlen, tmp, sizeof(tmp));
				strncpy(year, tmp, 4);
				year[4] = 0;
			}
			else if(!strcmp(id, "APIC") || !strcmp(id, "PIC"))
			{
				const u8 *pi; int pl, type;
				if(PictureData(d, dlen, v22, &pi, &pl, &type) && (bestType != 3 || type == 3))
				{
					if(bestType == -1 || type == 3)
					{
						*img = pi; *imgLen = pl; bestType = type;
					}
				}
			}
		}
		pos += hdrLen + flen;
	}

	if(ownBuf)
		return;
	if(*img)
		*tag = buf;
	else
		mem2_free(buf, MEM2_PICTURE);
}

/****************************************************************************
 * ArtSaverReadCover
 *
 * For the browser's thumbnail thread: copies the JPEG cover embedded in an
 * MP3, or the poster embedded in an MP4, to the start of buf and returns its
 * length (0 = none). Uses only the caller's buffer, so it allocates nothing.
 ***************************************************************************/
int ArtSaverReadCover(const char *path, u8 *buf, int max)
{
	if(!path || !buf || max < 1024)
		return 0;
	int len = strlen(path);
	if(len < 5)
		return 0;
	const char *ext = path + len - 4;
	if(strcasecmp(ext, ".mp4") == 0 || strcasecmp(ext, ".m4v") == 0 || strcasecmp(ext, ".m4a") == 0 || strcasecmp(ext, ".mov") == 0)
		return Mp4ReadCover(path, buf, max); // the poster stored inside the video
	if(strcasecmp(ext, ".mp3") != 0)
		return 0;

	static char t[256], a[256], al[256], y[16]; // thumbnail thread only
	u8 *tag; const u8 *img; int imgLen;
	ReadTags(path, t, a, al, y, &tag, &img, &imgLen, buf, max);
	if(!img || imgLen < 16 || img[0] != 0xFF || img[1] != 0xD8)
		return 0;
	memmove(buf, img, imgLen);
	return imgLen;
}

/****************************************************************************
 * Texture helpers
 ***************************************************************************/

static inline u32 TexOffset(int x, int y, int padW)
{
	return (((y >> 2) << 4) * padW) + ((x >> 2) << 6) + ((((y & 3) << 2) + (x & 3)) << 1);
}

// Builds a BLURxBLUR RGBA8 texture of averaged colours (bilinear upscaling turns it into a soft blur)
static u8 *MakeBlurTex(u8 *src, int w, int h)
{
	if(!src || w < 8 || h < 8) return NULL;
	int padW = (w + 3) & ~3;

	static float grid[BLUR][BLUR][3]; // static: GUI thread only, keeps 3 KB off its stack
	for(int cy = 0; cy < BLUR; cy++)
	for(int cx = 0; cx < BLUR; cx++)
	{
		float r = 0, g = 0, b = 0;
		int n = 0;
		for(int sy = 0; sy < 4; sy++)
		for(int sx = 0; sx < 4; sx++)
		{
			int x = (cx * w + (sx * 2 + 1) * w / 8) / BLUR;
			int y = (cy * h + (sy * 2 + 1) * h / 8) / BLUR;
			if(x >= w) x = w-1;
			if(y >= h) y = h-1;
			u32 o = TexOffset(x, y, padW);
			r += src[o+1]; g += src[o+32]; b += src[o+33]; n++;
		}
		grid[cy][cx][0] = r/n; grid[cy][cx][1] = g/n; grid[cy][cx][2] = b/n;
	}

	u8 *tex = (u8 *)memalign(32, BLUR*BLUR*4);
	if(!tex) return NULL;

	for(int y = 0; y < BLUR; y++)
	for(int x = 0; x < BLUR; x++)
	{
		// soften with a 3x3 box filter
		float c[3] = {0, 0, 0}; int n = 0;
		for(int dy = -1; dy <= 1; dy++)
		for(int dx = -1; dx <= 1; dx++)
		{
			int xx = x+dx, yy = y+dy;
			if(xx < 0 || yy < 0 || xx >= BLUR || yy >= BLUR) continue;
			c[0] += grid[yy][xx][0]; c[1] += grid[yy][xx][1]; c[2] += grid[yy][xx][2]; n++;
		}
		u32 o = TexOffset(x, y, BLUR);
		tex[o] = 255;
		tex[o+1] = (u8)(c[0]/n);
		tex[o+32] = (u8)(c[1]/n);
		tex[o+33] = (u8)(c[2]/n);
	}
	DCFlushRange(tex, BLUR*BLUR*4);
	return tex;
}

static float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
// 64-bit: diff_usec() is 32-bit and wraps after 71.6 minutes
static float MsSince(u64 t) { return (float)(ticks_to_microsecs(diff_ticks(t, gettime())) / 1000.0); }
static GXColor Col(u8 r, u8 g, u8 b, u8 a) { GXColor c = {r, g, b, a}; return c; }

static GXColor Hsv(float h, float s, float v, u8 a)
{
	h -= floorf(h);
	float r, g, b;
	int i = (int)(h * 6);
	float f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
	switch(i % 6)
	{
		case 0: r = v; g = t; b = p; break;
		case 1: r = q; g = v; b = p; break;
		case 2: r = p; g = v; b = t; break;
		case 3: r = p; g = q; b = v; break;
		case 4: r = t; g = p; b = v; break;
		default: r = v; g = p; b = q; break;
	}
	return Col((u8)(r * 255), (u8)(g * 255), (u8)(b * 255), a);
}

/****************************************************************************
 * GuiArtSaver
 ***************************************************************************/

GuiArtSaver::GuiArtSaver(GuiImage *fallbackArt)
{
	fallback = fallbackArt;
	mode = ART_REFLECT;
	startTime = changeTime = textTime = gettime();
	frameTime = 0;
	frameSince = frameFade = frameTextFade = 0;
	retries = 0;
	retryTime = 0;
	art.data = prevArt.data = pendingArt.data = NULL;
	slot[0] = slot[1] = NULL;
	fileSeen = 0;
	waitFile[0] = 0;
	blur = prevBlur = NULL;
	blurKey = NULL;
	pendingReady = false;
	title[0] = artist[0] = album[0] = year[0] = 0;
	lastFile[0] = 0;
	textDirty = false;
	numLines = 0;
	dividerX = dividerY = -1;
	measure = new GuiText(NULL, 20, (GXColor){255, 255, 255, 255});
	width = screenwidth;
	height = screenheight;
	for(int i = 0; i < ARTSAVER_MAX_LINES; i++)
		lines[i].text = NULL;
	levelsX = levelsY = -1;
	fromPandora = false;
	sourceIcon = new GuiImageData(pv_t_pandora_png); // WiiMC's own icon for the Pandora section
	sourceName = new GuiText("Pandora", 15, (GXColor){255, 255, 255, 255});
	sourceName->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	sourceName->SetParent(this);
	sourceName->SetLook(FTGX_LOOK_SMOOTH | FTGX_LOOK_BOLD);
	VisInit(&vis, 48);
	visTime = 0;
	lastIcy[0] = 0;
}

GuiArtSaver::~GuiArtSaver()
{
	Stop();
	delete measure;
	delete sourceName;
	delete sourceIcon;
}

void GuiArtSaver::Start(int m)
{
	mode = m;
	width = screenwidth;
	height = screenheight;
	startTime = changeTime = textTime = gettime();
	frameTime = 0;
	retries = 0;
	coverWanted = false;
	coverTries = 0;
	coverTime = 0;
	lastFile[0] = 0; // forces Poll() to load the playing song
	waitFile[0] = 0;
	lastIcy[0] = 0;
	VisInit(&vis, screenwidth > 700 ? 48 : 40);
	visTime = 0;
	for(int i = 0; i < 2; i++)
		if(!slot[i])
			slot[i] = (u8 *)mem2_memalign(32, SLOT_BYTES, MEM2_PICTURE);
	textDirty = true;
}

void GuiArtSaver::Stop()
{
	pendingReady = false;
	pendingArt.data = NULL;
	art.data = NULL;      // the two cover buffers stay allocated for next time
	prevArt.data = NULL;
	if(blur) { free(blur); blur = NULL; }
	if(prevBlur) { free(prevBlur); prevBlur = NULL; }
	blurKey = NULL;
	ClearText();
	lastFile[0] = 0;
}

void GuiArtSaver::Poll()
{
	if(pendingReady)
		return; // the GUI thread hasn't taken the last song yet

	static char file[1024]; // static: only the screensaver thread calls Poll()
	strncpy(file, loadedFile, sizeof(file)-1);
	file[sizeof(file)-1] = 0;
	u64 now = gettime();

	static PandoraSong ps;
	bool pandora = PandoraSongInfo(file, &ps); // Pandora songs have covers: shown like music
	if(IsStream(file) && !pandora)
	{
		PollStream(file);
		return;
	}

	const bool wantCover = pandora && mode != ART_VIS && ps.coverArt[0];
	const bool again = strcmp(file, lastFile) == 0; // this song's text is already on screen

	if(again)
	{
		if(wantCover && coverWanted)
		{
			if(diff_usec(coverTime, now) < 1500000) // look for the cover on the card every 1.5 s
				return;
		}
		else if(!(retries > 0 && diff_usec(retryTime, now) > 1000000))
			return;
	}
	else
	{
		retries = 0;
		coverWanted = false;
		coverTries = 0;
		// A new song: let MPlayer finish opening it before reading the file ourselves
		// (not needed for the screensaver's first load, when the song is already playing)
		if(lastFile[0])
		{
			if(strcmp(file, waitFile) != 0)
			{
				strcpy(waitFile, file);
				fileSeen = now;
				return;
			}
			if(diff_usec(fileSeen, now) < SETTLE_US)
				return;
			// Pandora: keep the previous song on screen until this one is under way, so its
			// text and cover arrive together
			if(wantCover && wiiGetTimePos() < COVER_AFTER_S && diff_usec(fileSeen, now) < COVER_WAIT_US)
				return;
		}
	}

	// decode into the buffer that isn't on screen, once the last crossfade has finished
	if(prevArt.data || !slot[0] || !slot[1])
		return;
	u8 *dst = (art.data == slot[0]) ? slot[1] : slot[0];

	strcpy(lastFile, file);
	pendingArt.data = NULL;
	pendingTitle[0] = pendingArtist[0] = pendingAlbum[0] = pendingYear[0] = 0;

	if(file[0] && !pandora && strncmp(file, "http", 4) != 0) // (tim33: Pandora songs can be files on the card)
	{
		u8 *tag; const u8 *img; int imgLen;
		ReadTags(file, pendingTitle, pendingArtist, pendingAlbum, pendingYear, &tag, &img, &imgLen);
		bool failed = false;
		if(mode != ART_VIS && img && imgLen > 8 && img[0] == 0xFF && img[1] == 0xD8) // JPEG covers only
		{
			int w = 0, h = 0;
			artSaverFullRes = true;
			u8 *r = DecodeJPEG(img, imgLen, &w, &h, dst);
			artSaverFullRes = false;
			if(r && w > 0 && h > 0 && w <= ARTSAVER_MAX_SIZE && h <= ARTSAVER_MAX_SIZE)
			{
				DCFlushRange(dst, SLOT_BYTES);
				pendingArt.data = dst; pendingArt.w = w; pendingArt.h = h;
			}
			else
				failed = true;
		}
		if(tag) mem2_free(tag, MEM2_PICTURE);

		if(failed && retries < 5)
		{
			retries++;
			retryTime = gettime();
			return; // keep showing the previous song for a moment rather than the wrong art
		}
		retries = 0;

		if(!pendingTitle[0]) // no title tag: use the file name
		{
			const char *s = strrchr(file, '/');
			strncpy(pendingTitle, s ? s+1 : file, 255);
			pendingTitle[255] = 0;
			char *dot = strrchr(pendingTitle, '.');
			if(dot) *dot = 0;
		}
	}
	else if(pandora)
	{
		snprintf(pendingTitle, sizeof(pendingTitle), "%s", ps.title);
		snprintf(pendingArtist, sizeof(pendingArtist), "%s", ps.artist);
		snprintf(pendingAlbum, sizeof(pendingAlbum), "%s", ps.album);

		// tim35: the cover is downloaded to the card by Pandora's download thread (pandoraui.cpp).
		// This thread only reads it from there. It used to download the cover itself, and when
		// the connection was down it sat in that download for up to 49 s at a time: the
		// screensaver stopped following the music, could not be left properly (the pointer
		// stayed hidden) and held up quitting.
		bool got = false;
		if(wantCover)
		{
			static char cpath[1100];
			int st = PandoraCoverFile(&ps, cpath, sizeof(cpath));
			if(st == 1)
			{
				long len = 0;
				int w = 0, h = 0;
				u8 first[2] = { 0, 0 };
				bool pool = true;
				char *buf = NULL;
				FILE *cf = fopen(cpath, "rb");
				if(cf)
				{
					fseek(cf, 0, SEEK_END);
					len = ftell(cf);
					fseek(cf, 0, SEEK_SET);
					if(len > 8 && len <= 1024*1024)
					{
						// from the picture pool when it has room, so the main heap is left to the player
						buf = (char *)mem2_malloc(len, MEM2_PICTURE);
						if(!buf)
						{
							pool = false;
							buf = (char *)malloc(len);
						}
						if(buf && fread(buf, 1, len, cf) != (size_t)len)
							len = 0;
					}
					fclose(cf);
				}
				const u8 *img = (const u8 *)buf;
				if(buf && len > 8)
				{
					first[0] = img[0]; first[1] = img[1];
					if(img[0] == 0xFF && img[1] == 0xD8)
					{
						artSaverFullRes = true;
						u8 *r = DecodeJPEG(img, len, &w, &h, dst);
						artSaverFullRes = false;
						if(r && w > 0 && h > 0 && w <= ARTSAVER_MAX_SIZE && h <= ARTSAVER_MAX_SIZE)
						{
							DCFlushRange(dst, SLOT_BYTES);
							pendingArt.data = dst; pendingArt.w = w; pendingArt.h = h;
							got = true;
						}
					}
				}
				if(buf)
				{
					if(pool) mem2_free(buf, MEM2_PICTURE);
					else free(buf);
				}
				if(!got)
					StreamLogNote("cover not usable: %ld kB (starts %02X %02X, decoded %dx%d)%s", len/1024,
						first[0], first[1], w, h, !cf ? ", file would not open" : (!buf ? ", too big or no memory" : ""));
			}
			coverWanted = (st == 0); // not on the card yet: look again shortly
			coverTime = gettime();
		}
		if(again && !got)
			return; // the text is already up and there is still no cover: nothing new to show
	}
	pendingReady = true;
}

// Internet radio: no cover; the text is the station and the song the station
// announces (ICY title, usually "Artist - Title"), updated when it changes
void GuiArtSaver::PollStream(const char *file)
{
	static char key[512], t[128], n[128]; // static: only the screensaver thread calls this
	strncpy(t, streamtitle, sizeof(t)-1); t[sizeof(t)-1] = 0;
	strncpy(n, streamname, sizeof(n)-1); n[sizeof(n)-1] = 0;
	snprintf(key, sizeof(key), "%s\n%s\n%s", t, n, file);
	if(strcmp(key, lastIcy) == 0)
		return;
	strcpy(lastIcy, key);
	strcpy(lastFile, file);
	retries = 0;

	pendingArt.data = NULL;
	pendingTitle[0] = pendingArtist[0] = pendingAlbum[0] = pendingYear[0] = 0;

	// trim spaces
	int len = strlen(t);
	while(len > 0 && t[len-1] == ' ') t[--len] = 0;
	char *s = t;
	while(*s == ' ') s++;

	const char *station = loadedFileDisplay[0] ? loadedFileDisplay : n;

	char *dash = strstr(s, " - ");
	if(dash && dash > s && dash[3])
	{
		snprintf(pendingArtist, sizeof(pendingArtist), "%.*s", (int)(dash - s), s);
		snprintf(pendingTitle, sizeof(pendingTitle), "%s", dash + 3);
	}
	else if(s[0])
		snprintf(pendingTitle, sizeof(pendingTitle), "%s", s);

	if(!pendingTitle[0])
		snprintf(pendingTitle, sizeof(pendingTitle), "%s", station[0] ? station : "Internet Radio");
	else if(station[0])
		snprintf(pendingAlbum, sizeof(pendingAlbum), "%s", station);

	pendingReady = true;
}

void GuiArtSaver::TakePending()
{
	if(!pendingReady)
		return;

	if(prevBlur) free(prevBlur);
	prevArt = art;
	prevBlur = blur;
	art = pendingArt;
	blur = NULL;
	blurKey = NULL;
	pendingArt.data = NULL;

	strcpy(title, pendingTitle);
	strcpy(artist, pendingArtist);
	strcpy(album, pendingAlbum);
	strcpy(year, pendingYear);
	textDirty = true;
	changeTime = gettime();
	pendingReady = false;
}

void GuiArtSaver::ClearText()
{
	for(int i = 0; i < ARTSAVER_MAX_LINES; i++)
	{
		if(lines[i].text) delete lines[i].text;
		lines[i].text = NULL;
	}
	numLines = 0;
	dividerX = dividerY = -1;
	levelsX = levelsY = -1;
}

/****************************************************************************
 * Text layout: bottom-left corner, styled like the 480x360 cards
 ***************************************************************************/

// tim46: smaller (was 30, 21 and 18), after Tim: "we can get away with it being significantly smaller"
#define TITLE_SIZE 13 // tim50: every line the same size and evenly spaced; the title is bold
#define ARTIST_SIZE 13
#define INFO_SIZE 13

static int LineHeight(int size) { return size + size/4; }

// Greedy word wrap using the real font metrics. Returns the number of lines written.
static int TextW(GuiText *m, const char *t) { m->SetText(t); return m->GetTextWidth(); }

static int Wrap(GuiText *measure, const char *text, int size, int maxW, int maxLines, char out[][256])
{
	// static buffers: only the GUI thread lays out text, and its stack is small
	int n = 0;
	static char cur[256], test[512], part[256], tmp[300];
	cur[0] = 0;
	const char *p = text;
	measure->SetFontSize(size);

	while(n < maxLines)
	{
		while(*p == ' ') p++;
		if(!*p) break;
		int wl = 0;
		while(p[wl] && p[wl] != ' ' && wl < 200) wl++;

		if(cur[0]) snprintf(test, sizeof(test), "%s %.*s", cur, wl, p);
		else snprintf(test, sizeof(test), "%.*s", wl, p);

		if(strlen(test) < 256 && TextW(measure, test) <= maxW)
		{
			strcpy(cur, test);
			p += wl;
		}
		else if(cur[0])
		{
			strcpy(out[n++], cur); // line full: the word starts the next line
			cur[0] = 0;
		}
		else
		{
			// one word wider than the column: cut it on a character boundary
			int len = wl;
			for(;;)
			{
				do { len--; } while(len > 1 && (p[len] & 0xC0) == 0x80);
				if(len > 255) continue;
				memcpy(part, p, len); part[len] = 0;
				if(len <= 1 || TextW(measure, part) <= maxW) break;
			}
			strcpy(out[n++], part);
			p += len;
		}
	}

	while(*p == ' ') p++;
	bool more = *p != 0;
	if(cur[0])
	{
		if(n < maxLines) strcpy(out[n++], cur);
		else more = true;
	}

	// text left over: end the last line with "..."
	if(more && n > 0)
	{
		char *last = out[n-1];
		for(;;)
		{
			snprintf(tmp, sizeof(tmp), "%s...", last);
			int len = strlen(last);
			if(len < 2 || TextW(measure, tmp) <= maxW) break;
			do { len--; } while(len > 1 && (last[len] & 0xC0) == 0x80);
			last[len] = 0;
			while(len > 0 && last[len-1] == ' ') last[--len] = 0;
		}
		strncpy(last, tmp, 255); last[255] = 0;
	}
	return n;
}

int GuiArtSaver::ArtLeft()
{
	int a = ArtSize();
	int x = (screenwidth - a) / 2 + 40;
	int minX = Margin() + 250 + 24;
	if(x < minX) x = minX;
	if(x + a > screenwidth - 30) x = screenwidth - 30 - a;
	return x;
}

int GuiArtSaver::ArtSize() { return screenwidth > 700 ? 300 : 280; }
int GuiArtSaver::Margin() { return screenwidth > 700 ? 52 : 40; }

void GuiArtSaver::LayoutText()
{
	ClearText();
	textDirty = false;
	textTime = gettime();
	fromPandora = !UseVis() && PandoraIsSong(loadedFile);
	if(!title[0])
		return;

	int x = Margin();
	if(!UseVis())
	{
		levelsX = x;
		x += SOUNDLEVELS_W;
	}
	int maxW = (mode == ART_REFLECT && !UseVis()) ? ArtLeft() - x - 28 : screenwidth - 2*x;
	if(maxW > 470) maxW = 470;

	static char tl[3][256], al[2][256], bl[2][256];
	// tim51: smooth letters here, and a title whose outline is thickened (it was drawn twice, a pixel apart)
	measure->SetLook(FTGX_LOOK_SMOOTH | FTGX_LOOK_BOLD);
	int nt = Wrap(measure, title, TITLE_SIZE, maxW, 3, tl);
	measure->SetLook(FTGX_LOOK_SMOOTH);
	int na = artist[0] ? Wrap(measure, artist, ARTIST_SIZE, maxW, 2, al) : 0;
	int nb = album[0] ? Wrap(measure, album, INFO_SIZE, maxW, 2, bl) : 0;
	bool hasInfo = nb > 0 || year[0];

	int total = nt * LineHeight(TITLE_SIZE);
	if(na) total += na * LineHeight(ARTIST_SIZE);
	if(hasInfo) total += LineHeight(INFO_SIZE) + nb * LineHeight(INFO_SIZE) + (year[0] ? LineHeight(INFO_SIZE) : 0);

	int y = screenheight - 44 - total - 2; // the title 2 higher: thicker letters want a little more room beneath
	GXColor white = {255, 255, 255, 255};
	GXColor light = {210, 210, 210, 255};
	GXColor grey = {178, 178, 178, 255};

	#define ADD_LINE(str, sz, col, isBold) \
		if(numLines < ARTSAVER_MAX_LINES) { \
			GuiText *t = new GuiText(str, sz, col); \
			t->SetAlignment(ALIGN_LEFT, ALIGN_TOP); \
			t->SetParent(this); \
			t->SetLook(isBold ? (FTGX_LOOK_SMOOTH | FTGX_LOOK_BOLD) : FTGX_LOOK_SMOOTH); \
			lines[numLines].text = t; lines[numLines].x = x; lines[numLines].y = y; \
			lines[numLines].bold = isBold; lines[numLines].color = col; numLines++; }

	levelsY = y - 2; // the dots are centred on the title's first line
	for(int i = 0; i < nt; i++) { ADD_LINE(tl[i], TITLE_SIZE, white, true); y += LineHeight(TITLE_SIZE); }
	y += 2;
	for(int i = 0; i < na; i++) { ADD_LINE(al[i], ARTIST_SIZE, light, false); y += LineHeight(ARTIST_SIZE); }
	if(hasInfo)
	{
		dividerX = x; dividerY = y + 8; // takes the room of one line, midway between the letters above and below
		y += LineHeight(INFO_SIZE);
		for(int i = 0; i < nb; i++) { ADD_LINE(bl[i], INFO_SIZE, grey, false); y += LineHeight(INFO_SIZE); }
		if(year[0]) { ADD_LINE(year, INFO_SIZE, grey, false); }
	}
	#undef ADD_LINE
}

void GuiArtSaver::DrawText(u8 a)
{
	for(int i = 0; i < numLines; i++)
	{
		GuiText *t = lines[i].text;
		GXColor c = lines[i].color;
		// soft drop shadow, then the text (twice, 1 px apart, for a bold title)
		t->SetColor((GXColor){0, 0, 0, 255});
		t->SetAlpha(a * 140 / 255);
		t->SetPosition(lines[i].x + 2, lines[i].y + 2);
		t->Draw();
		t->SetColor(c);
		t->SetAlpha(a);
		t->SetPosition(lines[i].x, lines[i].y);
		t->Draw();
	}
	if(dividerY >= 0)
		Menu_DrawGradient(dividerX, dividerY, 34, 2, Col(120, 120, 120, a), Col(120, 120, 120, a));
	if(levelsX >= 0)
		levels.Draw(levelsX, levelsY, false, a);
}

// Top left: which service the music comes from (it stays put from song to song)
void GuiArtSaver::DrawSource()
{
	const int x = Margin(), y = 36;
	if(mode == ART_PAN) // over the cover, which can be pale there
		Menu_DrawGradient(0, 0, screenwidth, 110, Col(0, 0, 0, 120), Col(0, 0, 0, 0));
	sourceIcon->Draw(x, y, 230);
	sourceName->SetColor((GXColor){0, 0, 0, 255});
	sourceName->SetAlpha(140);
	sourceName->SetPosition(x + 32, y + 5);
	sourceName->Draw();
	sourceName->SetColor((GXColor){255, 255, 255, 255});
	sourceName->SetAlpha(230);
	sourceName->SetPosition(x + 30, y + 3);
	sourceName->Draw();
}

/****************************************************************************
 * Drawing
 ***************************************************************************/

// Draws an image at (x, y, w, h) but only the part that is on screen, so no vertex goes far
// off screen (the tiled 16:9 renderer misdraws geometry that does)
static void DrawClipped(float x, float y, float w, float h, u8 *data, int tw, int th, GXColor top, GXColor bottom)
{
	float sh = screenheight;
	float y0 = y < 0 ? 0 : y;
	float y1 = (y + h) > sh ? sh : (y + h);
	if(y1 <= y0) return;
	float v0 = (y0 - y) / h, v1 = (y1 - y) / h;
	// keep the vertical colour gradient consistent with the unclipped image
	GXColor t = top, b = bottom;
	t.r = top.r + (bottom.r - top.r) * v0; t.g = top.g + (bottom.g - top.g) * v0; t.b = top.b + (bottom.b - top.b) * v0;
	b.r = top.r + (bottom.r - top.r) * v1; b.g = top.g + (bottom.g - top.g) * v1; b.b = top.b + (bottom.b - top.b) * v1;
	Menu_DrawTexRegion(x, y0, w, y1 - y0, data, tw, th, GX_TF_RGBA8, 0, v0, 1, v1, t, b);
}

void GuiArtSaver::DrawArt(u8 *data, int w, int h, u8 *bl, u8 a, float panMs)
{
	if(!data || w <= 0 || h <= 0)
		return;

	int sw = screenwidth, sh = screenheight;

	if(mode == ART_PAN)
	{
		float x0 = (sw > 700) ? PAN_LEFT_INSET : 0;
		float dw = sw - x0, dh = dw * h / w;
		float y;
		if(dh > sh)
		{
			float phase = fmodf(panMs / 1000.0f, 2*PAN_SECONDS) / (2*PAN_SECONDS);
			float e = (1 - cosf(phase * 2 * M_PI)) / 2; // 0 -> 1 -> 0, easing at both ends
			y = -(dh - sh) * e;
		}
		else
			y = (sh - dh) / 2;
		if(x0 > 0)
			Menu_DrawGradient(0, 0, x0, sh, Col(0, 0, 0, 255), Col(0, 0, 0, 255));
		DrawClipped(x0, y, dw, dh, data, w, h, Col(255, 255, 255, a), Col(255, 255, 255, a));
		return;
	}

	// ART_REFLECT: blurred backdrop filling the screen
	if(bl)
	{
		float s = sw > sh ? sw : sh;
		DrawClipped((sw - s)/2, (sh - s)/2, s, s, bl, BLUR, BLUR, Col(105, 105, 105, a), Col(70, 70, 70, a));
	}

	// the cover, bottom-aligned in a square box
	int A = ArtSize();
	float dw = A, dh = (float)A * h / w;
	if(dh > A) { dh = A; dw = (float)A * w / h; }
	float x = ArtLeft() + (A - dw) / 2;
	float y = 30 + (A - dh);
	Menu_DrawTexRegion(x, y, dw, dh, data, w, h, GX_TF_RGBA8, 0, 0, 1, 1, Col(255, 255, 255, a), Col(255, 255, 255, a));

	// mirrored reflection that fades out: alpha = 0.38 * (1-t)^1.6, drawn in strips
	float R = A * 0.36f;
	float ry = y + dh + 3;
	const int N = 10;
	for(int i = 0; i < N; i++)
	{
		float t0 = (float)i / N, t1 = (float)(i+1) / N;
		float a0 = 0.38f * powf(1 - t0, 1.6f), a1 = 0.38f * powf(1 - t1, 1.6f);
		float v0 = 1 - t0 * R / dh, v1 = 1 - t1 * R / dh;
		Menu_DrawTexRegion(x, ry + t0*R, dw, (t1 - t0)*R, data, w, h, GX_TF_RGBA8, 0, v0, 1, v1,
			Col(255, 255, 255, (u8)(a * a0)), Col(255, 255, 255, (u8)(a * a1)));
	}
}

bool GuiArtSaver::UseVis()
{
	return mode == ART_VIS || (IsStream(loadedFile) && !PandoraIsSong(loadedFile));
}

// Spectrum bars with falling peak caps and a faint reflection, over a dark
// backdrop with a glow that pulses with the bass. Colours drift slowly.
void GuiArtSaver::DrawVis()
{
	int sw = screenwidth, sh = screenheight;
	int nb = vis.nbars;
	float base = sh * 0.62f, maxH = sh * 0.50f;
	int margin = Margin();
	float pitch = (float)(sw - 2*margin) / nb;
	float bw = pitch * 0.70f;
	if(bw < 2) bw = 2;
	float hue0 = 0.52f + frameSince / 120000.0f; // one trip round the colour wheel every 2 minutes

	Menu_DrawGradient(0, 0, sw, base, Col(8, 10, 24, 255), Col(3, 4, 10, 255));
	Menu_DrawGradient(0, base, sw, sh - base, Col(3, 4, 10, 255), Col(0, 0, 0, 255));

	float g = vis.bass * 1.2f;
	if(g > 1) g = 1;
	u8 ga = (u8)(25 + 110 * g);
	GXColor glow0 = Hsv(hue0 + 0.12f, 0.8f, 0.9f, 0);
	GXColor glow1 = glow0; glow1.a = ga;
	GXColor glow2 = glow0; glow2.a = (u8)(ga * 0.7f);
	Menu_DrawGradient(0, base - maxH * 0.9f, sw, maxH * 0.9f, glow0, glow1);
	Menu_DrawGradient(0, base, sw, sh * 0.16f, glow2, glow0);

	for(int b = 0; b < nb; b++)
	{
		float x = margin + b * pitch + (pitch - bw) / 2;
		float l = vis.level[b];
		float h = l * maxH;
		if(h < 2) h = 2;
		float hue = hue0 + (float)b / nb * 0.32f;
		GXColor bottom = Hsv(hue, 0.9f, 0.5f, 255);
		GXColor top = Hsv(hue + 0.05f * l, 0.85f - 0.35f * l, 1.0f, 255);
		Menu_DrawGradient(x, base - h, bw, h, top, bottom);

		GXColor r0 = bottom; r0.a = 110;
		GXColor r1 = bottom; r1.a = 0;
		Menu_DrawGradient(x, base + 2, bw, h * 0.38f, r0, r1);

		if(vis.peak[b] > 0.015f)
		{
			float py = base - vis.peak[b] * maxH - 5;
			Menu_DrawGradient(x, py, bw, 3, Col(255, 255, 255, 225), Col(255, 255, 255, 225));
		}
	}

	// darken the bottom so the text stays readable
	Menu_DrawGradient(0, base + 4, sw, sh - base - 4, Col(0, 0, 0, 0), Col(0, 0, 0, 205));
}

void GuiArtSaver::Draw()
{
	if(!this->IsVisible())
		return;

	TakePending();
	if(textDirty)
		LayoutText();

	int sw = screenwidth, sh = screenheight;

	// The 16:9 screensaver draws the screen in two halves, one after the other. Both halves
	// must use the same animation time, or the pan and fades tear down the middle.
	u64 now = gettime();
	if(frameTime == 0 || diff_usec(frameTime, now) > 8000)
	{
		frameTime = now;
		frameSince = MsSince(startTime);
		frameFade = Clamp01(MsSince(changeTime) / FADE_MS);
		frameTextFade = Clamp01(MsSince(textTime) / TEXT_FADE_MS);

		if(UseVis())
		{
			int rate = 48000;
			int n = wiiVisGetSamples(visSamples, VIS_FFT_SIZE, &rate);
			float dt = visTime ? MsSince(visTime) / 1000.0f : 1.0f / 60;
			visTime = now;
			VisUpdate(&vis, visSamples, n, rate, dt);
		}
	}
	float since = frameSince;
	bool useVis = UseVis();

	// current cover: the embedded art, or the browser thumbnail when the song has none (tim73: not for
	// Pandora: the thumbnail is the cover of the song that played when the screensaver came on)
	u8 *data; int w, h;
	if(art.data) { data = art.data; w = art.w; h = art.h; }
	else if(fallback && !fromPandora) { data = fallback->GetImage(); w = fallback->GetWidth(); h = fallback->GetHeight(); }
	else { data = NULL; w = h = 0; }

	if(mode == ART_REFLECT && !useVis && data && (!blur || blurKey != data))
	{
		if(blur) free(blur);
		blur = MakeBlurTex(data, w, h);
		blurKey = data;
	}

	float f = frameFade;
	if(f >= 1 && prevArt.data) // crossfade finished: its buffer can take the next cover
	{
		prevArt.data = NULL;
		if(prevBlur) { free(prevBlur); prevBlur = NULL; }
	}

	if(useVis)
		DrawVis();
	else
	{
		if(!data && fromPandora) // no cover (yet): plain blue, like the Pandora pages
			Menu_DrawGradient(0, 0, sw, sh, Col(28, 61, 216, 255), Col(15, 35, 146, 255));
		else if(mode != ART_PAN || !data)
			Menu_DrawGradient(0, 0, sw, sh, Col(0, 0, 0, 255), Col(0, 0, 0, 255));

		bool fading = f < 1 && prevArt.data;
		if(fading)
			DrawArt(prevArt.data, prevArt.w, prevArt.h, prevBlur, 255, since);
		DrawArt(data, w, h, blur, (u8)(255 * (fading ? f : 1)), since);
	}

	if(mode == ART_PAN && !useVis) // darken the bottom so the text stays readable
		Menu_DrawGradient(0, sh * 0.42f, sw, sh * 0.58f + 1, Col(0, 0, 0, 0), Col(0, 0, 0, 215));

	if(!useVis)
		levels.Update();
	DrawText((u8)(255 * frameTextFade));
	if(fromPandora && !useVis)
		DrawSource();

	// fade in from black when the screensaver starts
	float g = Clamp01(since / START_FADE_MS);
	if(g < 1)
		Menu_DrawGradient(0, 0, sw, sh, Col(0, 0, 0, (u8)(255 * (1 - g))), Col(0, 0, 0, (u8)(255 * (1 - g))));
}
