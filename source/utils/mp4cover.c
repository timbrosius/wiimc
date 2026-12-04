/****************************************************************************
 * mp4cover - reads the poster / cover picture stored inside an MP4 file
 * (moov > udta > meta > ilst > covr > data), without loading the movie.
 * Tim's build.
 *
 * Only small reads and seeks: the 8 or 16 byte header of each box on the way
 * down, then the picture itself. Plain C and stdio so it can be tested on a PC.
 ***************************************************************************/
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "mp4cover.h"

#define MAX_BOXES 4096 /* per level; stops a damaged file from looping forever */

typedef unsigned long long u64_t;

static int SeekTo(FILE *f, u64_t pos)
{
	if(sizeof(off_t) < 8 && pos > 0x7FFFFFFFULL)
		return 0;
	return fseeko(f, (off_t)pos, SEEK_SET) == 0;
}

/* Reads the box header at pos. Returns 0 at the end of the file or on a damaged
 * box. *body is where the box's contents start, *next where the box ends
 * (0 = the box runs to the end of its parent). */
static int ReadBox(FILE *f, u64_t pos, u64_t end, char type[4], u64_t *body, u64_t *next)
{
	unsigned char h[16];
	u64_t size;
	int head = 8;

	if(end && pos + 8 > end) return 0;
	if(!SeekTo(f, pos)) return 0;
	if(fread(h, 1, 8, f) != 8) return 0;

	size = ((u64_t)h[0] << 24) | ((u64_t)h[1] << 16) | ((u64_t)h[2] << 8) | h[3];
	memcpy(type, h + 4, 4);

	if(size == 1)
	{
		if(fread(h + 8, 1, 8, f) != 8) return 0;
		size = ((u64_t)h[8] << 56) | ((u64_t)h[9] << 48) | ((u64_t)h[10] << 40) | ((u64_t)h[11] << 32) |
		       ((u64_t)h[12] << 24) | ((u64_t)h[13] << 16) | ((u64_t)h[14] << 8) | h[15];
		head = 16;
	}

	*body = pos + head;
	if(size == 0)
		*next = end; /* runs to the end of the parent (or of the file) */
	else
	{
		if(size < (u64_t)head) return 0;
		*next = pos + size;
		if(end && *next > end) return 0;
	}
	return 1;
}

/* Finds the first child box of the given type between start and end (end 0 = end of file). */
static int FindBox(FILE *f, u64_t start, u64_t end, const char *want, u64_t *body, u64_t *bend)
{
	u64_t pos = start, b, n;
	char type[4];
	int i;

	for(i = 0; i < MAX_BOXES; i++)
	{
		if(!ReadBox(f, pos, end, type, &b, &n)) return 0;
		if(memcmp(type, want, 4) == 0)
		{
			*body = b;
			*bend = n;
			return 1;
		}
		if(n == 0 || n <= pos) return 0; /* last box of the file, or no progress */
		pos = n;
	}
	return 0;
}

int Mp4ReadCover(const char *path, unsigned char *buf, int max)
{
	FILE *f;
	u64_t b, e, pos, db, de;
	unsigned char h[8];
	char type[4];
	int i, got = 0;

	if(!path || !buf || max < 1024) return 0;
	f = fopen(path, "rb");
	if(!f) return 0;

	if(!FindBox(f, 0, 0, "moov", &b, &e)) goto done;
	if(!FindBox(f, b, e, "udta", &b, &e)) goto done;
	if(!FindBox(f, b, e, "meta", &b, &e)) goto done;

	/* MP4 files have 4 bytes of version and flags before the boxes inside "meta";
	 * QuickTime files do not. Tell them apart by looking for a box name. */
	if(!SeekTo(f, b) || fread(h, 1, 8, f) != 8) goto done;
	if(memcmp(h + 4, "hdlr", 4) != 0 && memcmp(h + 4, "ilst", 4) != 0 && memcmp(h + 4, "free", 4) != 0)
		b += 4;

	if(!FindBox(f, b, e, "ilst", &b, &e)) goto done;
	if(!FindBox(f, b, e, "covr", &b, &e)) goto done;

	/* covr holds one "data" box per picture: 4 bytes type, 4 bytes locale, then the picture */
	pos = b;
	for(i = 0; i < 16; i++)
	{
		if(!ReadBox(f, pos, e, type, &db, &de)) break;
		if(de == 0 || de <= pos) break;
		if(memcmp(type, "data", 4) == 0 && de - db > 8 + 16 && de - db - 8 <= (u64_t)max)
		{
			int len = (int)(de - db - 8);
			if(SeekTo(f, db + 8) && fread(buf, 1, len, f) == (size_t)len && buf[0] == 0xFF && buf[1] == 0xD8)
			{
				got = len;
				break;
			}
		}
		pos = de;
	}

done:
	fclose(f);
	return got;
}
