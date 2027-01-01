/****************************************************************************
 * WiiMC - Tim's build
 * ytnet.h
 *
 * Parts of files from YouTube's video servers, over one connection that stays open
 * from request to request (opening a secure connection takes the Wii about a second).
 * Plain C; the four functions that touch the network come from the caller.
 ***************************************************************************/
#ifndef _YTNET_H_
#define _YTNET_H_

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	int (*open)(const char *host);                   // a secure connection; a socket, or -1
	int (*send)(int fd, const void *buf, int len);   // bytes sent; 0 = try again soon; < 0 = failed
	int (*recv)(int fd, void *buf, int len);         // bytes; 0 = closed; -2 = nothing here yet; other < 0 = failed
	void (*close)(int fd);
	void (*sleep)(int ms);
	unsigned int (*now)(void);                       // milliseconds
} YtSockets;

typedef struct
{
	const YtSockets *s;
	volatile int *stop;       // may be NULL; not 0: give up at once
	int fd;
	char host[128];
	int used;                 // requests answered on this connection
	int closing;              // the server closes it after this answer
	unsigned int left;        // of the answer being read
	int whole;                // yt17: that answer is a whole file (YtNetGet): 1 its length is known, 2 it comes in chunks, 3 until the server closes
	unsigned char buf[4096]; int bufPos, bufLen;
	char error[128];
	unsigned int opened;      // connections made so far
} YtNet;

void YtNetInit(YtNet *n, const YtSockets *s, volatile int *stop);
int YtNetAsk(YtNet *n, const char *url, unsigned int from, unsigned int len); // 0 ok; else an HTTP status, or -1
int YtNetRead(YtNet *n, unsigned char *buf, int len);                         // > 0, or -1
int YtNetGet(YtNet *n, const char *url);                                      // yt17: a whole file of unknown length. 0 ok; else an HTTP status, or -1
int YtNetBody(YtNet *n, unsigned char *buf, int len);                         // the same, then: > 0, 0 at its end, or -1
void YtNetClose(YtNet *n);

#ifdef __cplusplus
}
#endif
#endif
