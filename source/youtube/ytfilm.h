/****************************************************************************
 * WiiMC - Tim's build
 * ytfilm.h
 *
 * One YouTube film as a single file for the player.
 *
 * YouTube sends picture and sound as two files (fragmented MP4, each with an index
 * of its pieces). This joins them into Matroska, one cluster for each piece of the
 * picture (about 5 seconds). Every cluster has a fixed place in the joined file from
 * the start, with room to spare that reads as padding, so the player gets a complete
 * index at once and can jump anywhere: the clusters needed next are fetched first.
 * Clusters are kept on the card (c<number>.bin) and read back from there.
 *
 * Plain C with no Wii code in it (see ytnet.h for the network, ytplay.cpp for threads).
 ***************************************************************************/
#ifndef _YTFILM_H_
#define _YTFILM_H_

#ifdef __cplusplus
extern "C" {
#endif

#define YT_URL 2048

typedef struct
{
	char url[YT_URL];
	unsigned int size;      // of the whole file
	unsigned int indexEnd;  // last byte of the index at its front
	unsigned int bitrate;
	int itag;
} YtSource;

typedef struct YtFilm YtFilm;

// The network, as the film needs it: a request for part of a file, then its bytes in order.
typedef struct
{
	void *ctx;
	int (*ask)(void *ctx, const char *url, unsigned int from, unsigned int len); // 0 ok; else an HTTP status, or -1
	int (*read)(void *ctx, unsigned char *buf, int len);                         // > 0, or -1
	void (*sleep)(int ms);
	unsigned int (*now)(void);                                                   // milliseconds
	void (*lock)(void *ctx, int on);
	int (*refresh)(void *ctx, YtSource *v, YtSource *a); // new addresses for the same files; 0 ok
	void (*note)(const char *text);
	void (*pace)(int bytes); // may be NULL. Called after bytes came in; waits there when it goes too fast (yt9)
	volatile int *stop;                                                          // may be NULL; not 0: as YtFilmStop
} YtHost;

// Reads the indexes of both files. NULL on failure (reason in err).
YtFilm *YtFilmOpen(const YtHost *host, const YtSource *v, const YtSource *a, const char *dir, char *err, int errSize);
int YtFilmHeldBack(void);   // yt13: the last YtFilmOpen failed because YouTube gives only the start of the files
void YtFilmFree(YtFilm *f); // after YtFilmWork has returned; removes the clusters from the card
void YtFilmStop(YtFilm *f); // YtFilmWork and YtFilmRead return soon after

// Fetches clusters until stopped or failed: for a thread of its own.
void YtFilmWork(YtFilm *f);

unsigned int YtFilmSize(YtFilm *f);
int YtFilmSeconds(YtFilm *f);
// Bytes at pos: > 0, 0 at the end, -1 when stopped or failed. Waits for what is not here yet.
int YtFilmRead(YtFilm *f, unsigned int pos, unsigned char *buf, int len);
int YtFilmHas(YtFilm *f, unsigned int pos); // 0 when YtFilmRead would wait there (its cluster is then fetched next)
int YtFilmReady(YtFilm *f);                 // seconds in a row ready on the card, from where the player reads
int YtFilmPart(YtFilm *f);                  // percent of the next piece after those
unsigned int YtFilmSpeed(YtFilm *f);        // bytes a second, lately; 0 = not known yet
int YtFilmSpeedSure(YtFilm *f);             // 1: measured over enough data to choose by (yt9)
unsigned int YtFilmNeeds(YtFilm *f);        // bytes a second the film uses on average
const char *YtFilmError(YtFilm *f);         // "" while all is well

#ifdef __cplusplus
}
#endif
#endif
