/****************************************************************************
 * WiiMC (Tim's build)
 * pandoraview.cpp - see pandoraview.h
 *
 * Who runs what: the GUI thread calls Draw, DrawBack and Update; the menu's
 * thread calls the Set... functions; a picture thread calls LoadPictures.
 * Texts are only touched by the GUI thread (ApplyTexts), pictures are made
 * ready off screen and then switched to.
 ***************************************************************************/

#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#include "pandoraview.h"
#include "video.h"
#include "input.h"
#include "wiimc.h"
#include "filelist.h"
#include "utils/mem2_manager.h"
#include "utils/jmemsrc.h"

#define WHITE   (GXColor){255, 255, 255, 255}
#define SOFT    (GXColor){207, 220, 255, 255}
#define SOFTER  (GXColor){227, 234, 255, 255}
#define BARCOL  (GXColor){10, 23, 104, 255}

// where things are (854 x 480)
#define GRID_X 44      // 4 units are 3 real pixels on a wide screen: steps that are multiples of 4 stay even
#define GRID_Y 72
#define COL_W 148
#define ROW_H 157
#define NAME_W 142
#define BAR_Y 380
#define COVER_X 92      // the playing song in the bar
#define COVER_Y 412
#define SONG_X 152
#define SONG_W 220
#define LEVELS_W 24     // the columns of dots before the title in the bar, with the gap after them
#define BIGLEVELS_W 32  // ... and before the title on the song page
#define BIGTITLE_W 384
#define SCROLL_X (screenwidth - UI_MARGIN - 32)
#define TRACK_Y 108
#define TRACK_H 232
#define THUMB_H 36
#define BIG_X ((screenwidth - PV_BIG) / 2)
#define BIG_Y 76
#define SIDE_Y 136

// The pictures are made for the pixel grid (video.h): one that shows size x size in the
// layout is PicW(size) real pixels across by size down, in a texture TexW(size) across.
static inline int PicW(int size) { return TexPx(size); }
static inline int TexW(int size) { return (PicW(size) + 3) & ~3; }

static u8 *TexAlloc(int size)
{
	return (u8 *)mem2_memalign(32, TexW(size) * size * 4, MEM2_BROWSER);
}

static void TexFree(u8 *p)
{
	if(p) mem2_free(p, MEM2_BROWSER);
}

static inline u32 TexAt(int x, int y, int w)
{
	return (((y >> 2) << 4) * w) + ((x >> 2) << 6) + ((((y & 3) << 2) + (x & 3)) << 1);
}

// makes the corners of a picture see-through, rounded with radius r (in the layout: the
// corner is r down and r * gridTex texels across)
static void RoundCorners(u8 *tex, int size, int r)
{
	int pw = PicW(size), tw = TexW(size);
	float rx = r * gridTex;
	int nx = (int)ceilf(rx);
	for(int y = 0; y < r; y++)
		for(int x = 0; x < nx; x++)
		{
			float dx = (rx - x - 0.5f) * r / rx, dy = r - y - 0.5f; // in layout units from the corner's centre
			float cover = r - sqrtf(dx*dx + dy*dy) + 0.5f;
			if(cover >= 1) continue;
			u8 a = cover <= 0 ? 0 : (u8)(cover * 255);
			tex[TexAt(x, y, tw)] = a;
			tex[TexAt(pw-1-x, y, tw)] = a;
			tex[TexAt(x, size-1-y, tw)] = a;
			tex[TexAt(pw-1-x, size-1-y, tw)] = a;
		}
	DCFlushRange(tex, tw * size * 4);
}

// a smaller copy of a picture (each pixel the average of the ones it covers)
static void Shrink(const u8 *src, int from, u8 *dst, int to)
{
	int fw = PicW(from), ftw = TexW(from), tw = PicW(to), ttw = TexW(to);
	memset(dst, 0, ttw * to * 4);
	for(int y = 0; y < to; y++)
		for(int x = 0; x < tw; x++)
		{
			int x0 = x * fw / tw, x1 = (x + 1) * fw / tw;
			int y0 = y * from / to, y1 = (y + 1) * from / to;
			int r = 0, g = 0, b = 0, n = 0;
			for(int yy = y0; yy < y1; yy++)
				for(int xx = x0; xx < x1; xx++)
				{
					u32 o = TexAt(xx, yy, ftw);
					r += src[o+1]; g += src[o+32]; b += src[o+33]; n++;
				}
			u32 o = TexAt(x, y, ttw);
			if(!n) n = 1;
			dst[o] = 255; dst[o+1] = r/n; dst[o+32] = g/n; dst[o+33] = b/n;
		}
}

static GuiText *Text(GuiElement *parent, int size, GXColor c, int x, int y, int max, int align = ALIGN_LEFT)
{
	GuiText *t = new GuiText(NULL, size, c);
	t->SetParent(parent);
	t->SetAlignment(align, ALIGN_TOP);
	t->SetPosition(x, y);
	if(max) t->SetMaxWidth(max);
	return t;
}

// sets a text, cut to fit max with "..." at its end (GUI thread only: it measures)
static void Fit(GuiText *t, const char *s, int max)
{
	char buf[160];
	snprintf(buf, sizeof(buf) - 4, "%s", s);
	t->SetText(buf[0] ? buf : NULL);
	int len = strlen(buf);
	while(len > 1 && t->GetTextWidth() > max)
	{
		do len--; while(len > 0 && ((u8)buf[len] & 0xC0) == 0x80); // whole characters
		while(len > 0 && buf[len-1] == ' ') len--;
		strcpy(buf + len, "...");
		t->SetText(buf);
	}
}

// "Enya Radio" is shown as "Enya" under its thumbnail
static void ShortName(const char *name, char *out, int size)
{
	snprintf(out, size, "%s", name);
	int len = strlen(out);
	if(len > 6 && strcmp(out + len - 6, " Radio") == 0)
		out[len - 6] = 0;
}

GuiPandoraView::GuiPandoraView()
{
	width = screenwidth;
	height = screenheight;
	focus = 0; // takes the d-pad
	LWP_MutexInit(&lock, false);
	tiles = (PandoraTile *)mem2_calloc(PANDORA_MAX_STATIONS, sizeof(PandoraTile), MEM2_BROWSER);
	badVersion = (int *)mem2_calloc(PANDORA_MAX_STATIONS, sizeof(int), MEM2_BROWSER);
	count = 0;
	playing[0] = 0;
	memset(&song, 0, sizeof(song));
	memset(&before, 0, sizeof(before));
	haveSong = haveBefore = false;
	beforeCover[0] = 0;
	snprintf(openingText, sizeof(openingText), "Signing in and reading your stations");
	textsDirty = true;
	mode = PV_OPENING;
	top = sel = 0;
	click = -1;
	moved = dragging = false;
	lastX = lastY = -1000;
	tick = 0;
	hoverArrow = 0;
	VisInit(&vis, 4);
	visSamples = (short *)mem2_calloc(VIS_FFT_SIZE, sizeof(short), MEM2_BROWSER);
	visTime = 0;
	titleW = 0;
	for(int i = 0; i < 4; i++)
	{
		visLow[i] = 0.4f;
		visHigh[i] = 0.8f;
		level[i] = 0;
	}

	for(int i = 0; i < PV_SLOTS; i++)
	{
		memset(&slot[i], 0, sizeof(Slot));
		slot[i].tex = TexAlloc(PV_TILE);
	}
	for(int i = 0; i < 2; i++)
	{
		big[i] = TexAlloc(PV_BIG);
		small[i] = TexAlloc(PV_SMALL);
		side[i] = TexAlloc(PV_SIDE);
		sideReady[i] = false;
		sideFor[i][0] = 0;
	}
	bigShown = -1;
	bigFor[0] = 0;

	ring = new GuiImageData(pv_ring_png);
	plate = new GuiImageData(pv_plate_png);
	shuffle = new GuiImageData(pv_shuffle_png);
	badge = new GuiImageData(pv_badge_png);
	track = new GuiImageData(pv_track_png);
	thumb = new GuiImageData(pv_thumb_png);
	up = new GuiImageData(pv_up_png);
	upOver = new GuiImageData(pv_up_over_png);
	down = new GuiImageData(pv_down_png);
	downOver = new GuiImageData(pv_down_over_png);
	cornerL = new GuiImageData(pv_corner_l_png);
	cornerR = new GuiImageData(pv_corner_r_png);
	antenna = new GuiImageData(pv_antenna_png);
	dot = new GuiImageData(pv_dot_png);
	dotBig = new GuiImageData(pv_dot_big_png);

	for(int i = 0; i < PV_COLS*PV_ROWS; i++)
	{
		int x = GRID_X + (i % PV_COLS) * COL_W, y = GRID_Y + (i / PV_COLS) * ROW_H;
		name[i] = Text(this, 14, WHITE, x, y + PV_TILE + 5, 0);
		when[i] = Text(this, 13, SOFT, x, y + PV_TILE + 22, 0);
		initial[i] = Text(this, 44, WHITE, 0, 0, 0);
		initial[i]->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		initial[i]->SetPosition(x + PV_TILE/2 - screenwidth/2, y + PV_TILE/2 - screenheight/2);
	}
	barTitle = Text(this, 13, WHITE, SONG_X + LEVELS_W, COVER_Y + 10, 0);
	barArtist = Text(this, 12, SOFT, SONG_X + LEVELS_W, COVER_Y + 27, 0);
	bigTitle = Text(this, 22, WHITE, BIGLEVELS_W/2, 316, BIGTITLE_W - BIGLEVELS_W, ALIGN_CENTRE);
	bigTitle->SetScroll(SCROLL_HORIZONTAL);
	bigArtist = Text(this, 16, SOFTER, 0, 345, 0, ALIGN_CENTRE);
	for(int i = 0; i < 2; i++)
	{
		int x = i == 0 ? 56 : screenwidth - 56 - PV_SIDE;
		sideLabel[i] = Text(this, 15, SOFT, x, SIDE_Y - 25, 0);
		sideName[i] = Text(this, 15, WHITE, x, SIDE_Y + PV_SIDE + 7, 0);
	}
	sideLabel[0]->SetText("Just played");
	sideLabel[1]->SetText("Station");
	openTitle = Text(this, 40, WHITE, 0, 226, 0, ALIGN_CENTRE);
	openTitle->SetText("Pandora");
	openSub = Text(this, 18, SOFTER, 0, 284, 0, ALIGN_CENTRE);
}

GuiPandoraView::~GuiPandoraView()
{
	for(int i = 0; i < PV_SLOTS; i++)
		TexFree(slot[i].tex);
	for(int i = 0; i < 2; i++)
	{
		TexFree(big[i]);
		TexFree(small[i]);
		TexFree(side[i]);
		delete sideLabel[i];
		delete sideName[i];
	}
	delete ring; delete plate; delete shuffle; delete badge; delete track; delete thumb;
	delete up; delete upOver; delete down; delete downOver; delete cornerL; delete cornerR; delete antenna; delete dot; delete dotBig;
	for(int i = 0; i < PV_COLS*PV_ROWS; i++)
	{
		delete name[i];
		delete when[i];
		delete initial[i];
	}
	delete barTitle; delete barArtist; delete bigTitle; delete bigArtist; delete openTitle; delete openSub;
	if(tiles) mem2_free(tiles, MEM2_BROWSER);
	if(badVersion) mem2_free(badVersion, MEM2_BROWSER);
	if(visSamples) mem2_free(visSamples, MEM2_BROWSER);
	LWP_MutexDestroy(lock);
}

/****************************************************************************
 * From the menu's thread
 ***************************************************************************/

void GuiPandoraView::SetMode(int m)
{
	mode = m;
	click = -1;
	dragging = false;
	textsDirty = true;
}

void GuiPandoraView::ReadStations()
{
	if(!tiles || !badVersion)
		return;
	LWP_MutexLock(lock);
	char was[64] = "";
	if(count > 0 && sel < count)
		snprintf(was, sizeof(was), "%s", tiles[sel].token);
	count = PandoraTiles(tiles, PANDORA_MAX_STATIONS);
	memset(badVersion, 0, sizeof(int) * PANDORA_MAX_STATIONS);
	int now = 0;
	if(moved && was[0]) // stay on the station the user was at
		for(int i = 0; i < count; i++)
			if(strcmp(tiles[i].token, was) == 0)
				now = i;
	sel = now;
	KeepVisible();
	textsDirty = true;
	int first = top * PV_COLS;
	LWP_MutexUnlock(lock);
	PandoraArtShow(first, true);
}

void GuiPandoraView::SetPlaying(const char *token)
{
	if(strcmp(token, playing) == 0)
		return;
	LWP_MutexLock(lock);
	snprintf(playing, sizeof(playing), "%s", token);
	textsDirty = true;
	LWP_MutexUnlock(lock);
}

void GuiPandoraView::SetSong(const PandoraSong *s)
{
	if(s ? (haveSong && strcmp(s->trackToken, song.trackToken) == 0 && s->rating == song.rating) : !haveSong)
		return;
	static PandoraSong b; // the menu's thread only
	static char cover[1100];
	bool hb = PandoraPrevious(&b, cover, sizeof(cover));
	LWP_MutexLock(lock);
	haveSong = s != NULL;
	if(s) song = *s;
	haveBefore = hb;
	if(hb) before = b;
	snprintf(beforeCover, sizeof(beforeCover), "%s", hb ? cover : "");
	textsDirty = true;
	LWP_MutexUnlock(lock);
}

void GuiPandoraView::SetOpeningText(const char *t)
{
	LWP_MutexLock(lock);
	snprintf(openingText, sizeof(openingText), "%s", t);
	textsDirty = true;
	LWP_MutexUnlock(lock);
}

int GuiPandoraView::TakeClick()
{
	int c = click;
	if(c != -1)
		click = -1;
	return c;
}

bool GuiPandoraView::Station(int i, char *token, char *nm)
{
	LWP_MutexLock(lock);
	bool ok = i >= 0 && i < count;
	if(ok)
	{
		snprintf(token, 64, "%s", tiles[i].token);
		snprintf(nm, 128, "%s", tiles[i].name);
	}
	LWP_MutexUnlock(lock);
	return ok;
}

int GuiPandoraView::Find(const char *token)
{
	int r = -1;
	LWP_MutexLock(lock);
	for(int i = 0; i < count && r < 0 && token[0]; i++)
		if(strcmp(tiles[i].token, token) == 0)
			r = i;
	LWP_MutexUnlock(lock);
	return r;
}

void GuiPandoraView::SelectedName(char *nm)
{
	char token[64];
	if(!Station(sel, token, nm))
		nm[0] = 0;
}

/****************************************************************************
 * Pictures (picture thread)
 ***************************************************************************/

GuiPandoraView::Slot *GuiPandoraView::FindSlot(const char *token)
{
	for(int i = 0; i < PV_SLOTS && token[0]; i++)
		if(slot[i].ready && strcmp(slot[i].token, token) == 0)
			return &slot[i];
	return NULL;
}

bool GuiPandoraView::LoadFile(const char *path, int size, int radius, u8 *tex)
{
	if(!tex)
		return false;
	FILE *f = fopen(path, "rb");
	if(!f)
		return false;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	bool ok = false;
	u8 *buf = (len > 100 && len <= 1024*1024) ? (u8 *)mem2_malloc(len, MEM2_BROWSER) : NULL;
	if(buf)
	{
		if(fread(buf, 1, len, f) == (size_t)len && DecodeJPEGSquare(buf, len, size, PicW(size), TexW(size), tex))
		{
			RoundCorners(tex, size, radius);
			ok = true;
		}
		mem2_free(buf, MEM2_BROWSER);
	}
	fclose(f);
	return ok;
}

bool GuiPandoraView::LoadPictures()
{
	static char path[1200], want[512]; // one picture thread
	static PandoraSong s;

	if(mode == PV_OPENING || !tiles || !badVersion)
		return false;

	// 1. the playing song's cover, large and small
	LWP_MutexLock(lock);
	bool have = haveSong;
	s = song;
	LWP_MutexUnlock(lock);
	if(have && strcmp(bigFor, s.trackToken) != 0)
	{
		int st = PandoraCoverFile(&s, path, sizeof(path)); // 0 = not on the card yet
		if(st != 0)
		{
			int into = bigShown == 0 ? 1 : 0;
			if(st == 1 && big[into] && small[into] && LoadFile(path, PV_BIG, 10, big[into]))
			{
				Shrink(big[into], PV_BIG, small[into], PV_SMALL);
				RoundCorners(small[into], PV_SMALL, 6);
				bigShown = into;
			}
			else
				bigShown = -1;
			snprintf(bigFor, sizeof(bigFor), "%s", s.trackToken);
			return true;
		}
		else if(bigShown >= 0 && wiiGetTimePos() > 5)
			bigShown = -1; // the cover is late: don't show the last song's for long
	}
	else if(!have && bigShown >= 0)
	{
		bigShown = -1;
		bigFor[0] = 0;
	}

	// 2. left and right of it
	if(mode == PV_PLAYING)
	{
		for(int i = 0; i < 2; i++)
		{
			path[0] = 0;
			LWP_MutexLock(lock);
			if(i == 0)
			{
				snprintf(want, sizeof(want), "%s", haveBefore ? before.trackToken : "");
				snprintf(path, sizeof(path), "%s", beforeCover);
			}
			else
				snprintf(want, sizeof(want), "%s", playing);
			LWP_MutexUnlock(lock);
			if(i == 1 && want[0])
			{
				int v = PandoraArtFile(want, path, sizeof(path));
				int len = strlen(want);
				snprintf(want + len, sizeof(want) - len, "/%d", v);
			}
			if(strcmp(want, sideFor[i]) == 0)
				continue;
			sideReady[i] = false;
			usleep(40000); // the screen may be drawing it right now
			sideReady[i] = path[0] && LoadFile(path, PV_SIDE, 8, side[i]);
			snprintf(sideFor[i], sizeof(sideFor[i]), "%s", want);
			return true;
		}
		return false;
	}

	// 3. the stations on screen, then the row after them
	static char wanted[PV_COLS*(PV_ROWS+1)][64];
	int nw = 0, first = top * PV_COLS;
	LWP_MutexLock(lock);
	for(int i = first; i < count && nw < PV_COLS*(PV_ROWS+1); i++)
		snprintf(wanted[nw++], 64, "%s", tiles[i].shuffle ? "" : tiles[i].token);
	LWP_MutexUnlock(lock);
	for(int i = 0; i < nw; i++)
	{
		if(!wanted[i][0])
			continue;
		int v = PandoraArtFile(wanted[i], path, sizeof(path));
		if(v == 0 || badVersion[first + i] == v)
			continue;
		Slot *old = FindSlot(wanted[i]);
		if(old && old->version == v)
		{
			old->used = tick;
			continue;
		}
		// into a slot that is free, or whose station is not wanted (the one longest unused)
		Slot *into = NULL;
		for(int k = 0; k < PV_SLOTS; k++)
		{
			if(!slot[k].tex)
				continue;
			bool needed = false;
			for(int j = 0; slot[k].ready && j < nw && !needed; j++)
				needed = strcmp(slot[k].token, wanted[j]) == 0;
			if(needed)
				continue;
			if(!into || (into->ready && (!slot[k].ready || slot[k].used < into->used)))
				into = &slot[k];
		}
		if(!into)
			return false;
		if(into->ready)
		{
			into->ready = false;
			usleep(40000);
		}
		if(LoadFile(path, PV_TILE, 8, into->tex))
		{
			snprintf(into->token, sizeof(into->token), "%s", wanted[i]);
			into->version = v;
			into->used = tick;
			if(old) old->ready = false;
			into->ready = true;
		}
		else
			badVersion[first + i] = v;
		return true;
	}
	return false;
}

/****************************************************************************
 * Drawing (GUI thread)
 ***************************************************************************/

void GuiPandoraView::ApplyTexts()
{
	if(!textsDirty)
		return;
	textsDirty = false;
	LWP_MutexLock(lock);
	char s[128];
	for(int i = 0; i < PV_COLS*PV_ROWS; i++)
	{
		int k = top * PV_COLS + i;
		if(k >= count)
		{
			name[i]->SetText(NULL);
			when[i]->SetText(NULL);
			initial[i]->SetText(NULL);
			continue;
		}
		bool on = playing[0] && strcmp(tiles[k].token, playing) == 0;
		ShortName(tiles[k].name, s, sizeof(s));
		Fit(name[i], s, NAME_W);
		// the first letter, for a station without a picture (a whole UTF-8 character)
		int l = 1;
		while(((u8)s[l] & 0xC0) == 0x80) l++;
		s[l] = 0;
		initial[i]->SetText(s);
		if(on)
			snprintf(s, sizeof(s), "Now playing");
		else
			PandoraWhen(tiles[k].last, s, sizeof(s));
		when[i]->SetText(s[0] ? s : NULL);
		when[i]->SetColor(on ? WHITE : SOFT);
	}
	Fit(barTitle, haveSong ? song.title : "", SONG_W);
	char line[300] = "";
	if(haveSong)
		snprintf(line, sizeof(line), "%s%s", song.rating ? "Liked: " : "", song.artist);
	Fit(barArtist, line, SONG_W);
	bigTitle->SetText(haveSong ? song.title : NULL);
	titleW = haveSong ? bigTitle->GetTextWidth() : 0;
	if(titleW > BIGTITLE_W - BIGLEVELS_W)
		titleW = BIGTITLE_W - BIGLEVELS_W;
	if(haveSong)
		snprintf(line, sizeof(line), "%s%s%s%s", song.rating ? "Liked: " : "", song.artist, song.artist[0] && song.album[0] ? ", " : "", song.album);
	Fit(bigArtist, line, 384);
	Fit(sideName[0], haveBefore ? before.title : "", PV_SIDE);
	s[0] = 0;
	for(int i = 0; i < count; i++)
		if(playing[0] && strcmp(tiles[i].token, playing) == 0)
			ShortName(tiles[i].name, s, sizeof(s));
	Fit(sideName[1], s, PV_SIDE);
	openSub->SetText(openingText);
	LWP_MutexUnlock(lock);
}

void GuiPandoraView::DrawBack()
{
	const float w = screenwidth, h = screenheight;
	const GXColor a = {28, 61, 216, 255}, b = {21, 47, 180, 255}, c = {15, 35, 146, 255};
	Menu_DrawGradient(0, 0, w, h * 0.55f, a, b);
	Menu_DrawGradient(0, h * 0.55f, w, h * 0.45f + 1, b, c);
	int k = bigShown;
	if(mode == PV_PLAYING && k >= 0) // the song's cover, faintly, behind everything
	{
		const GXColor faint = {255, 255, 255, 30};
		float span = h / w;
		Menu_DrawTexRegion(0, 0, w, h, big[k], PicW(PV_BIG), PV_BIG, GX_TF_RGBA8, 0, (1 - span) / 2, 1, (1 + span) / 2, faint, faint);
	}
	if(mode == PV_OPENING)
		return;
	const GXColor bar = BARCOL;
	cornerL->Draw(0, BAR_Y);
	cornerR->Draw(w - 28, BAR_Y);
	Menu_DrawGradient(28, BAR_Y, w - 56, 28, bar, bar);
	Menu_DrawGradient(0, BAR_Y + 28, w, h - BAR_Y - 27, bar, bar);
}

// a picture drawn at x, y, drawn x drawn; the plain plate when it isn't ready
void GuiPandoraView::Pic(u8 *tex, bool ready, int size, int x, int y, int drawn, int a)
{
	const GXColor c = {255, 255, 255, (u8)a};
	if(!ready || !tex) // the plate, at whatever size
	{
		if(drawn == PV_TILE)
			plate->Draw(x, y, a);
		else
		{
			f32 x0 = GridSnapX(x);
			Menu_DrawTexRegion(x0, y, GridSnapX(x + drawn) - x0, drawn, plate->GetImage(),
				plate->GetTexWidth() ? PicW(PV_TILE) : PV_TILE, PV_TILE, GX_TF_RGBA8, 0, 0, 1, 1, c, c);
		}
	}
	else if(drawn == size)
		Menu_DrawImgT(x, y, size, size, TexW(size), tex, 0, 1, 1, a, GX_TF_RGBA8);
	else
	{
		f32 x0 = GridSnapX(x);
		Menu_DrawTexRegion(x0, y, GridSnapX(x + drawn) - x0, drawn, tex, PicW(size), size, GX_TF_RGBA8, 0, 0, 1, 1, c, c);
	}
}

void GuiPandoraView::DrawScroll()
{
	if(Rows() <= PV_ROWS)
		return;
	int x = SCROLL_X;
	(hoverArrow < 0 ? upOver : up)->Draw(x, GRID_Y);
	track->Draw(x, TRACK_Y);
	(hoverArrow > 0 ? downOver : down)->Draw(x, TRACK_Y + TRACK_H + 4);
	int y = TRACK_Y + 4 + (TRACK_H - 8 - THUMB_H) * top / LastTop();
	thumb->Draw(x + 4, y);
}

// How high the four columns by the title stand, from the sound playing right now (low notes at
// the left, high ones at the right). Each column moves between the quietest and the loudest it
// has been lately, so it keeps moving whatever the music. Paused or silent: they sink.
void GuiPandoraView::ReadSound()
{
	if(!haveSong || !visSamples || (tick & 1)) // 30 times a second is plenty
		return;
	u64 now = gettime();
	float dt = visTime ? diff_usec(visTime, now) / 1000000.0f : 1.0f / 30;
	if(dt > 0.1f) dt = 0.1f;
	visTime = now;
	int rate = 48000;
	int n = wiiVisGetSamples(visSamples, VIS_FFT_SIZE, &rate);
	bool sound = false;
	for(int i = 0; i < n && !sound; i++)
		sound = visSamples[i] != 0;
	VisUpdate(&vis, visSamples, sound ? n : 0, rate, dt);
	for(int i = 0; i < 4; i++)
	{
		float v = vis.level[i], want = 0;
		if(sound)
		{
			// the range follows a new high or low quickly and closes in again slowly
			float mid = (visLow[i] + visHigh[i]) / 2;
			visHigh[i] += (v > visHigh[i] ? v - visHigh[i] : mid - visHigh[i]) * (v > visHigh[i] ? 8 : 0.35f) * dt;
			visLow[i] += (v < visLow[i] ? v - visLow[i] : mid - visLow[i]) * (v < visLow[i] ? 8 : 0.35f) * dt;
			float range = visHigh[i] - visLow[i];
			if(range < 0.12f) range = 0.12f;
			want = (v - visLow[i]) / range;
			if(want < 0) want = 0;
			if(want > 1) want = 1;
			want *= 0.55f + 0.45f * want; // the full height is for the loud moments
		}
		float k = dt * (want > level[i] ? 14 : 6);
		level[i] += (want - level[i]) * (k > 1 ? 1 : k);
	}
}

// four columns of four dots: lit up to the column's height, faint above it
void GuiPandoraView::DrawLevels(int x, int y, bool large)
{
	GuiImageData *d = large ? dotBig : dot;
	const int down = large ? 6 : 5;
	const f32 left = GridSnapX(x), across = GridUnits(GridPx(down)); // steps of whole pixels
	for(int i = 0; i < 4; i++)
		for(int j = 0; j < 4; j++) // from the bottom, which is always lit
		{
			float lit = j == 0 ? 1 : (level[i] * 4 - j) * 2 + 0.5f;
			if(lit < 0) lit = 0;
			if(lit > 1) lit = 1;
			d->Draw(left + i * across, y + (3 - j) * down, 64 + (int)(191 * lit));
		}
}

void GuiPandoraView::DrawStations()
{
	int first = top * PV_COLS;
	for(int i = 0; i < PV_COLS*PV_ROWS && first + i < count; i++)
	{
		const PandoraTile &t = tiles[first + i];
		int x = GRID_X + (i % PV_COLS) * COL_W, y = GRID_Y + (i / PV_COLS) * ROW_H;
		Slot *s = t.shuffle ? NULL : FindSlot(t.token);
		if(t.shuffle)
			shuffle->Draw(x, y);
		else
			Pic(s ? s->tex : NULL, s != NULL, PV_TILE, x, y, PV_TILE, 255);
		if(!s && !t.shuffle)
			initial[i]->Draw();
		if(first + i == sel)
			ring->Draw(x - 4, y - 4);
		if(playing[0] && strcmp(t.token, playing) == 0)
			badge->Draw(x + 6, y + PV_TILE - 38);
		name[i]->Draw();
		when[i]->Draw();
	}
	DrawScroll();
	if(haveSong)
	{
		int k = bigShown;
		Pic(k >= 0 ? small[k] : NULL, k >= 0, PV_SMALL, COVER_X, COVER_Y, PV_SMALL, 255);
		DrawLevels(SONG_X, COVER_Y + 8, false);
		barTitle->Draw();
		barArtist->Draw();
	}
}

void GuiPandoraView::DrawPlaying()
{
	if(haveBefore)
	{
		Pic(side[0], sideReady[0], PV_SIDE, 56, SIDE_Y, PV_SIDE, 190);
		sideLabel[0]->Draw();
		sideName[0]->Draw();
	}
	if(playing[0])
	{
		Pic(side[1], sideReady[1], PV_SIDE, screenwidth - 56 - PV_SIDE, SIDE_Y, PV_SIDE, 255);
		sideLabel[1]->Draw();
		sideName[1]->Draw();
	}
	int k = bigShown;
	Pic(k >= 0 ? big[k] : NULL, k >= 0, PV_BIG, BIG_X, BIG_Y, PV_BIG, 255);
	if(haveSong)
		DrawLevels((screenwidth - titleW - BIGLEVELS_W) / 2, 318, true);
	bigTitle->Draw();
	bigArtist->Draw();
}

void GuiPandoraView::DrawOpening()
{
	antenna->Draw((screenwidth - 84) / 2, 134);
	openTitle->Draw();
	openSub->Draw();
	// a light that runs along a line: it is working
	const int w = 220, seg = 70, x = (screenwidth - w) / 2, y = 326;
	const GXColor dim = {255, 255, 255, 70}, lit = {255, 255, 255, 255};
	Menu_DrawGradient(x, y, w, 6, dim, dim);
	int at = (int)(tick * 3 % (w + seg)) - seg;
	int x0 = at < 0 ? 0 : at, x1 = at + seg > w ? w : at + seg;
	if(x1 > x0)
		Menu_DrawGradient(x + x0, y, x1 - x0, 6, lit, lit);
}

void GuiPandoraView::Draw()
{
	if(!this->IsVisible())
		return;
	if(!drawPass)
	{
		tick++;
		ReadSound();
	}
	ApplyTexts();
	switch(mode)
	{
		case PV_OPENING: DrawOpening(); break;
		case PV_PLAYING: DrawPlaying(); break;
		default: DrawStations(); break;
	}
}

/****************************************************************************
 * Pointer and buttons (GUI thread)
 ***************************************************************************/

void GuiPandoraView::KeepVisible() // scrolls so that the selected station is on screen
{
	if(sel >= count) sel = count - 1;
	if(sel < 0) sel = 0;
	int row = sel / PV_COLS, t = top;
	if(row < t) t = row;
	if(row >= t + PV_ROWS) t = row - PV_ROWS + 1;
	if(t > LastTop()) t = LastTop();
	if(t < 0) t = 0;
	top = t;
}

static bool In(int px, int py, int x, int y, int w, int h)
{
	return px >= x && px < x + w && py >= y && py < y + h;
}

void GuiPandoraView::Update(GuiTrigger *t)
{
	if(!t || state == STATE_DISABLED || (parentElement && parentElement->GetState() == STATE_DISABLED) || !this->IsVisible())
		return;
	if(mode != PV_STATIONS || click != -1)
		return;

	bool aDown = (t->wpad->btns_d & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) || (t->pad.btns_d & PAD_BUTTON_A) || (t->cpad.data.down & CTR_BUTTON_A);
	bool aHeld = (t->wpad->btns_h & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) != 0;
	bool pointer = t->wpad->ir.valid;
	int px = pointer ? (int)t->wpad->ir.x : -1, py = pointer ? (int)t->wpad->ir.y : -1;
	// the volume slider is open over this spot: leave the pointer to it
	bool blocked = pointer && guiBlockW > 0 && In(px, py, guiBlockX, guiBlockY, guiBlockW, guiBlockH);
	int oldTop = top, oldSel = sel;

	if(pointer && !blocked)
	{
		int over = -1;
		for(int i = 0; i < PV_COLS*PV_ROWS; i++)
			if(top * PV_COLS + i < count &&
				In(px, py, GRID_X + (i % PV_COLS) * COL_W - 4, GRID_Y + (i / PV_COLS) * ROW_H - 4, PV_TILE + 28, PV_TILE + 44))
				over = top * PV_COLS + i;
		bool still = abs(px - lastX) < 5 && abs(py - lastY) < 5; // (the d-pad may have moved on)
		if(over >= 0 && !still)
		{
			if(over != sel)
				RequestRumble(t->chan);
			sel = over;
		}
		if(!still)
		{
			lastX = px;
			lastY = py;
		}

		bool scrolls = Rows() > PV_ROWS;
		hoverArrow = 0;
		if(scrolls && In(px, py, SCROLL_X - 6, GRID_Y - 4, 46, 38)) hoverArrow = -1;
		if(scrolls && In(px, py, SCROLL_X - 6, TRACK_Y + TRACK_H + 2, 46, 38)) hoverArrow = 1;
		if(scrolls && aDown && In(px, py, SCROLL_X - 6, TRACK_Y, 46, TRACK_H))
			dragging = true;

		if(aDown && over >= 0)
			click = sel = over;
		else if(aDown && haveSong && In(px, py, COVER_X, COVER_Y - 4, SONG_X - COVER_X + 200, 60))
			click = -2;
	}
	else if(t->chan == 0)
		hoverArrow = 0;

	if(dragging && pointer && aHeld)
	{
		int range = TRACK_H - 8 - THUMB_H;
		int at = py - TRACK_Y - 4 - THUMB_H/2;
		if(at < 0) at = 0;
		if(at > range) at = range;
		top = (at * LastTop() + range/2) / range;
	}
	else if(dragging && t->wpad->data_present && !aHeld)
		dragging = false;

	// the arrows: a press, then on while A is held
	if(hoverArrow && pointer && !blocked && aHeld)
	{
		static int wait = 0;
		if(aDown) wait = 0;
		if(wait <= 0)
		{
			int n = top + hoverArrow;
			if(n >= 0 && n <= LastTop()) top = n;
			wait = aDown ? 20 : 8;
		}
		else
			wait--;
	}
	if(top != oldTop) // keep the selection on screen
	{
		int row = sel / PV_COLS;
		if(row < top) sel = sel + (top - row) * PV_COLS;
		if(row >= top + PV_ROWS) sel = sel - (row - top - PV_ROWS + 1) * PV_COLS;
		if(sel >= count) sel = count - 1;
	}

	// d-pad
	int n = sel;
	if(t->Right()) n = sel + 1;
	else if(t->Left()) n = sel - 1;
	else if(t->Down()) n = sel + PV_COLS < count ? sel + PV_COLS : (sel / PV_COLS < Rows() - 1 ? count - 1 : sel);
	else if(t->Up()) n = sel - PV_COLS >= 0 ? sel - PV_COLS : sel;
	if(n != sel && n >= 0 && n < count)
	{
		sel = n;
		KeepVisible();
	}
	if(aDown && !pointer && click == -1 && count > 0)
		click = sel;

	if(top != oldTop || sel != oldSel)
		moved = true;
	if(top != oldTop)
	{
		textsDirty = true;
		PandoraArtShow(top * PV_COLS, true);
	}
}
