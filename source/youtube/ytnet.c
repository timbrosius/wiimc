/****************************************************************************
 * WiiMC - Tim's build
 * ytnet.c (see ytnet.h)
 ***************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ytnet.h"

#define WAIT_MS 12000   // without a byte
#define REQUEST_MAX 3400
#define URL_MAX 3100      // (yt17: the addresses of live streams are longer)

void YtNetInit(YtNet *n, const YtSockets *s, volatile int *stop)
{
	memset(n, 0, sizeof(*n));
	n->s = s; n->stop = stop; n->fd = -1;
}

void YtNetClose(YtNet *n)
{
	if(n->fd >= 0) n->s->close(n->fd);
	n->fd = -1; n->left = 0; n->bufPos = n->bufLen = 0; n->used = 0; n->closing = 0; n->whole = 0;
}

static int Stopped(YtNet *n) { return n->stop && *n->stop; }

static int SendAll(YtNet *n, const char *p, int len)
{
	unsigned int t = n->s->now();
	while(len > 0)
	{
		int r = n->s->send(n->fd, p, len);
		if(r < 0 || Stopped(n)) return -1;
		if(r == 0)
		{
			if(n->s->now() - t > WAIT_MS) return -1;
			n->s->sleep(10);
			continue;
		}
		p += r; len -= r; t = n->s->now();
	}
	return 0;
}

static int Recv(YtNet *n, void *buf, int len) // > 0, or -1
{
	unsigned int t = n->s->now();
	while(1)
	{
		int r;
		if(Stopped(n)) { snprintf(n->error, sizeof(n->error), "stopped"); return -1; }
		r = n->s->recv(n->fd, buf, len);
		if(r > 0) return r;
		if(r != -2) { snprintf(n->error, sizeof(n->error), "the server closed the connection (%d)", r); return -1; }
		if(n->s->now() - t > WAIT_MS) { snprintf(n->error, sizeof(n->error), "no data for %d s", WAIT_MS / 1000); return -1; }
		n->s->sleep(5);
	}
}

static int Line(YtNet *n, char *out, int size) // one header line; a long one is cut short. 0 ok
{
	int k = 0;
	while(1)
	{
		if(n->bufPos == n->bufLen)
		{
			int r = Recv(n, n->buf, sizeof(n->buf));
			if(r < 0) return -1;
			n->bufPos = 0; n->bufLen = r;
		}
		char c = n->buf[n->bufPos++];
		if(c == '\n') break;
		if(c != '\r' && k < size - 1) out[k++] = c;
	}
	out[k] = 0;
	return 0;
}

static int Split(const char *url, char *host, int size, const char **path) // https only
{
	const char *h, *p; int l;
	if(strncasecmp(url, "https://", 8) != 0) return -1;
	h = url + 8; p = strchr(h, '/');
	if(!p) return -1;
	l = p - h;
	if(l < 1 || l >= size) return -1;
	memcpy(host, h, l); host[l] = 0;
	*path = p;
	return 0;
}

// One request on one connection. *again: the connection had been open for a while and is dead; worth a new one.
static int Once(YtNet *n, const char *url, unsigned int from, unsigned int len, char *moved, int movedSize, int *again)
{
	static char line[URL_MAX], req[REQUEST_MAX]; // (one thread uses this)
	char host[128]; const char *path;
	int status = 0, i, l, chunked = 0, had; unsigned int length = 0; int known = 0;
	*again = 0; moved[0] = 0;
	if(Split(url, host, sizeof(host), &path)) { snprintf(n->error, sizeof(n->error), "bad address"); return -1; }

	// the rest of an answer that was not read to its end: a little is read away, more is not worth it
	if(n->fd >= 0 && n->whole > 0) YtNetClose(n); // (a whole file that was not read to its end)
	if(n->fd >= 0 && n->left > 0)
	{
		if(n->left > 16384) YtNetClose(n);
		while(n->fd >= 0 && n->left > 0) if(YtNetRead(n, (unsigned char *)req, sizeof(req)) < 0) YtNetClose(n);
	}
	if(n->fd >= 0 && (n->closing || strcmp(host, n->host) != 0)) YtNetClose(n);
	if(n->fd < 0)
	{
		n->error[0] = 0;
		n->bufPos = n->bufLen = 0;
		n->fd = n->s->open(host);
		if(n->fd < 0) { n->fd = -1; return -1; }
		snprintf(n->host, sizeof(n->host), "%s", host);
		n->used = 0; n->closing = 0; n->opened++;
	}
	had = n->used;
	if(len) l = snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nRange: bytes=%u-%u\r\nAccept: */*\r\n\r\n", path, host, from, from + len - 1);
	else l = snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nAccept: */*\r\nAccept-Encoding: identity\r\n\r\n", path, host);
	if(l >= (int)sizeof(req)) { snprintf(n->error, sizeof(n->error), "the address is too long"); return -1; }
	if(SendAll(n, req, l)) { YtNetClose(n); snprintf(n->error, sizeof(n->error), "couldn't send the request"); *again = had > 0; return -1; }
	for(i = 0; i < 100; i++)
	{
		if(Line(n, line, sizeof(line))) { YtNetClose(n); *again = had > 0 && i == 0; return -1; }
		if(i == 0) { if(sscanf(line, "HTTP/1.%*u %d", &status) != 1) { YtNetClose(n); snprintf(n->error, sizeof(n->error), "not a web answer"); return -1; } continue; }
		if(!line[0]) break;
		if(strncasecmp(line, "Content-Length:", 15) == 0) { length = strtoul(line + 15, NULL, 10); known = 1; }
		else if(strncasecmp(line, "Location:", 9) == 0) { const char *v = line + 9; while(*v == ' ') v++; snprintf(moved, movedSize, "%s", v); }
		else if(strncasecmp(line, "Transfer-Encoding:", 18) == 0) chunked = 1;
		else if(strncasecmp(line, "Connection:", 11) == 0 && (strstr(line, "close") || strstr(line, "Close"))) n->closing = 1;
	}
	n->used++;
	n->left = known ? length : 0;
	if(len == 0 && status == 200)
	{
		n->whole = chunked ? 2 : known ? 1 : 3;
		if(n->whole == 2) n->left = 0;
		return 0;
	}
	if(status == 206 || (status == 200 && from == 0))
	{
		if(!known || chunked || length == 0) { YtNetClose(n); snprintf(n->error, sizeof(n->error), "the server didn't say how much comes"); return -1; }
		return 0;
	}
	if(!known || chunked) YtNetClose(n);
	snprintf(n->error, sizeof(n->error), "HTTP error %d", status);
	return status == 200 ? -1 : status; // 200: the whole file, though a later part was asked for
}

static int Request(YtNet *n, const char *url, unsigned int from, unsigned int len)
{
	static char moved[URL_MAX], cur[URL_MAX]; int again, st, hops = 0, fresh = 0;
	if(strlen(url) >= sizeof(cur)) { snprintf(n->error, sizeof(n->error), "the address is too long"); return -1; }
	snprintf(cur, sizeof(cur), "%s", url);
	while(1)
	{
		st = Once(n, cur, from, len, moved, sizeof(moved), &again);
		if(st == -1 && again && !fresh && !Stopped(n)) { fresh = 1; continue; }
		if(st >= 301 && st <= 308 && moved[0] && hops < 4) { hops++; snprintf(cur, sizeof(cur), "%s", moved); continue; }
		return st;
	}
}

int YtNetAsk(YtNet *n, const char *url, unsigned int from, unsigned int len) { return len ? Request(n, url, from, len) : -1; }
int YtNetGet(YtNet *n, const char *url) { return Request(n, url, 0, 0); }

int YtNetRead(YtNet *n, unsigned char *buf, int len)
{
	int r;
	if(n->fd < 0 || n->left == 0 || len <= 0) return -1;
	if((unsigned int)len > n->left) len = n->left;
	if(n->bufPos < n->bufLen)
	{
		r = n->bufLen - n->bufPos;
		if(r > len) r = len;
		memcpy(buf, n->buf + n->bufPos, r);
		n->bufPos += r;
	}
	else
	{
		r = Recv(n, buf, len);
		if(r < 0) { YtNetClose(n); return -1; }
	}
	n->left -= r;
	return r;
}

int YtNetBody(YtNet *n, unsigned char *buf, int len)
{
	int r;
	if(n->whole == -1) return 0; // had come to its end
	if(n->fd < 0 || !n->whole) return -1;
	if(n->whole == 3) // no length given: until the server closes (can't be told from a broken connection)
	{
		if(n->bufPos < n->bufLen)
		{
			r = n->bufLen - n->bufPos; if(r > len) r = len;
			memcpy(buf, n->buf + n->bufPos, r); n->bufPos += r;
			return r;
		}
		r = Recv(n, buf, len);
		if(r > 0) return r;
		r = strstr(n->error, "closed") ? 0 : -1;
		YtNetClose(n);
		if(r == 0) n->whole = -1;
		return r;
	}
	if(n->left == 0)
	{
		char t[64];
		if(n->whole == 1) { if(n->closing) YtNetClose(n); n->whole = -1; return 0; }
		// the next chunk: its length on a line of its own
		if(Line(n, t, sizeof(t)) || (!t[0] && Line(n, t, sizeof(t)))) { YtNetClose(n); return -1; }
		n->left = strtoul(t, NULL, 16);
		if(n->left == 0) // the last one: then lines up to an empty one
		{
			do { if(Line(n, t, sizeof(t))) { YtNetClose(n); break; } } while(t[0]);
			if(n->closing) YtNetClose(n);
			n->whole = -1;
			return 0;
		}
	}
	r = YtNetRead(n, buf, len);
	return r > 0 ? r : -1;
}
