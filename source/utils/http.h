/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * http.h
 *
 * HTTP operations
 ***************************************************************************/

#ifndef _HTTP_H_
#define _HTTP_H_

u32 http_request (char *url, FILE *hfile, char *buffer, u32 maxsize, bool silent);

#ifdef __cplusplus
extern "C"
#endif
u32 http_post(const char *url, const char *body, char *buffer, u32 maxsize); // Tim's build: checked https POST
#ifdef __cplusplus
extern "C"
#endif
u32 http_post_headers(const char *url, const char *headers, const char *body, char *buffer, u32 maxsize); // tim46: http_post with request headers ("Name: value\r\n"...) in place of the Content-Type
#ifdef __cplusplus
extern "C"
#endif
const char *http_last_error(); // where the last request failed, "" if it didn't
#ifdef __cplusplus
extern "C"
#endif
int http_download_part(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort); // Tim's build: resumable download to a file
#ifdef __cplusplus
extern "C"
#endif
int http_tls_open(const char *host); // yt1: a secure connection (not certificate-checked), or -1
#ifdef __cplusplus
extern "C"
#endif
int http_download_part_live(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal); // tim57: with its progress
extern "C"
int http_download_part_style(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal, u32 rate, u32 window); // tim70: paced, or with a small receive window
extern "C"
int http_rcvbuf_result(); // tim70
#ifdef __cplusplus
extern "C" {
#endif
extern volatile int http_cancel;
#ifdef __cplusplus
}
#endif
// (tim57: non-zero stops connection attempts at once)
#ifdef __cplusplus
extern "C"
#endif
void http_net_check(char *out, int size); // Tim's build: one line on the state of the Wii's connection (for the log)
#ifdef __cplusplus
extern "C"
#endif
int http_probe_router(char *out, int size, float *secs); // Tim's build: 1 when the home router answered a connection

#endif
