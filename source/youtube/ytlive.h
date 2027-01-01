/****************************************************************************
 * WiiMC - Tim's build
 * ytlive.h
 *
 * A live stream from YouTube, for the player.
 *
 * YouTube offers a live stream as a list that grows by one short piece (1 to 5
 * seconds of MPEG transport stream, picture and sound together) every few seconds.
 * This fetches the list again and again, and each new piece once; takes picture and
 * sound out of it and writes them to the card as one Matroska cluster, the kind of
 * film the player already gets for other videos (ytfilm.h). It has no end and no
 * index, so there is no jumping.
 *
 * Plain C with no Wii code in it.
 ***************************************************************************/
#ifndef _YTLIVE_H_
#define _YTLIVE_H_

#ifdef __cplusplus
extern "C" {
#endif

#define YT_LIVE_URL 3000

typedef struct YtLive YtLive;

typedef struct
{
	void *ctx;
	// Two connections: 0 for the lists, 1 for the pieces. get: 0 ok; else an HTTP status, or -1
	int (*get)(void *ctx, int which, const char *url);
	int (*read)(void *ctx, int which, unsigned char *buf, int len); // > 0, 0 at the end, -1 broken off
	void (*sleep)(int ms);
	unsigned int (*now)(void);                                      // milliseconds
	void (*lock)(void *ctx, int on);
	int (*refresh)(void *ctx, char *url, int size);                 // a new address for the same stream's list of versions; 0 ok
	void (*note)(const char *text);
	void (*pace)(int bytes);                                        // may be NULL
	volatile int *stop;
} YtLiveHost;

// url: the list of versions. lines: at most this many (360). speed: of the connection, 0 = not known.
// Fetches the first piece, and goes to a smaller version when that came in too slowly. NULL on failure.
YtLive *YtLiveOpen(const YtLiveHost *host, const char *url, const char *dir, int lines, unsigned int speed, char *err, int errSize);
void YtLiveWork(YtLive *f);   // fetches until stopped, failed, or the stream has ended
void YtLiveFree(YtLive *f);   // after YtLiveWork has returned; removes the pieces from the card
void YtLiveStop(YtLive *f);

int YtLiveRead(YtLive *f, unsigned int pos, unsigned char *buf, int len); // as YtFilmRead
int YtLiveHas(YtLive *f, unsigned int pos);
int YtLiveReady(YtLive *f);           // seconds on the card, from where the player reads
int YtLiveGoal(YtLive *f);            // seconds to have before it starts: what the list offers, 20 at the most
int YtLivePart(YtLive *f);            // percent of the way out of "Buffering"
unsigned int YtLiveSpeed(YtLive *f);  // bytes a second
unsigned int YtLiveNeeds(YtLive *f);
int YtLiveWidth(YtLive *f), YtLiveLines(YtLive *f);
const char *YtLiveError(YtLive *f);

#ifdef __cplusplus
}
#endif
#endif
