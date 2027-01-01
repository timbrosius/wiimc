/****************************************************************************
 * WiiMC - Tim's build
 * ytclient.h
 *
 * Questions to YouTube: search, and where a video's files are. No account is used.
 * YouTube changes now and then what it accepts from whom; the names this app gives
 * can be replaced from a text file on the card (YtClientSettings), without a new build.
 ***************************************************************************/
#ifndef _YTCLIENT_H_
#define _YTCLIENT_H_

#include "ytfilm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YT_QUALITIES 4

typedef struct
{
	char id[16];
	char title[160];   // UTF-8, without pictures and symbols the Wii has no letters for
	char channel[80];
	int seconds;
	int qualities;     // how many in video[], best first
	YtSource video[YT_QUALITIES];
	int height[YT_QUALITIES], width[YT_QUALITIES], fps[YT_QUALITIES];
	YtSource audio;
	int live;          // yt17: a live stream: only hls counts then
	char hls[3000];    // where its list of versions is (ytlive.h)
} YtVideo;

typedef struct
{
	char id[16];
	char title[160];
	char channel[80];
	char length[16];   // "12:34"; "" for a live stream
} YtHit;

// POST over https: the answer's length, 0 = failed (http_post_headers on the Wii)
typedef unsigned (*YtPostFn)(const char *url, const char *headers, const char *body, char *buffer, unsigned max);
void YtClientInit(YtPostFn post, const char *(*postError)(void), void (*note)(const char *text));

// Lines "name = value" of youtube.txt: name, version, number, agent, device (more of the "client"
// object, as JSON), webversion, lines (yt13: 480 = always take the 480-line version). Whatever is missing keeps its built-in value.
void YtClientSettings(const char *text);

int YtClientVideo(const char *id, YtVideo *v);                    // 0 ok, -1 failed (YtClientError)
int YtClientSearch(const char *words, YtHit *hits, int max);      // how many, -1 failed
const char *YtClientError(void);
void YtClientForget(void);                                        // a new visitor number next time
void YtClientTurn(int other);                                     // yt13: ask first as the usual app (0) or as the other one (1)
int YtClientLines(void);                                          // yt13: "lines" of youtube.txt, 0 = not given

#ifdef __cplusplus
}
#endif
#endif
