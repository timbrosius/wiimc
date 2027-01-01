/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * http.cpp
 *
 * HTTP operations
 * Written by dhewg/bushing, modified by Tantric
 ***************************************************************************/

#include <malloc.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <unistd.h>
#include <ogcsys.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <sys/types.h>
#include <sys/errno.h>
#include <fcntl.h>
#include <ctype.h>


#include "menu.h"
#include "http.h"
#include "wiimc.h"

//#define http_malloc malloc
//#define http_free free
//#define http_memalign memalign

#include "mem2_manager.h"
#define http_malloc(x) mem2_malloc(x, MEM2_OTHER)
#define http_free(x) mem2_free(x, MEM2_OTHER)
#define http_memalign(x,y) mem2_memalign(x,y, MEM2_OTHER)

#define MAX_SIZE (1024*1024*15)

extern "C" {
#include "mplayer/stream/url.h"
#include "wiitls.h"
}

#define TCP_CONNECT_TIMEOUT 	13  // 13 secs to make a connection
#define TCP_SEND_SIZE 			(32 * 1024)
#define TCP_RECV_SIZE 			(32 * 1024)
#define TCP_BLOCK_RECV_TIMEOUT 	15000 // 15 secs to receive
#define TCP_BLOCK_SEND_TIMEOUT 	15000 // 15 secs to send
#define TCP_BLOCK_SIZE 			2048
#define HTTP_TIMEOUT 			35000 // 35 secs to get an http response
#define IOS_O_NONBLOCK			0x04

static int _httoi(const char *value)
{
	struct CHexMap
	{
		char chr;
		int value;
	};
	const int HexMapL = 16;
	CHexMap HexMap[HexMapL] =
	{
		{'0', 0}, {'1', 1},
		{'2', 2}, {'3', 3},
		{'4', 4}, {'5', 5},
		{'6', 6}, {'7', 7},
		{'8', 8}, {'9', 9},
		{'A', 10}, {'B', 11},
		{'C', 12}, {'D', 13},
		{'E', 14}, {'F', 15}
	};

	char *s = (char *)value;
	int result = 0;
	if (*s == '0' && toupper(*(s + 1)) == 'X') s += 2;
	bool firsttime = true;
	while (*s != '\0')
	{
		bool found = false;
		for (int i = 0; i < HexMapL; i++)
		{
			if (toupper(*s) == HexMap[i].chr)
			{
				if (!firsttime) result <<= 4;
				result |= HexMap[i].value;
				found = true;
				break;
			}
		}
		if (!found) break;
		s++;
		firsttime = false;
	}

	return result;
}

bool NetworkIsReady(); // networkop.cpp

// Tim's build: where the last request failed, in plain words ("" if it didn't).
// There is no log to read on the Wii, so error prompts show this.
static char http_stage[96] = "";
// tim57: set while the user has cancelled a Pandora station that is starting: connection attempts stop at once
extern "C" { volatile int http_cancel = 0; }
static void Stage(const char *fmt, const char *a = "", int n = 0)
{
	snprintf(http_stage, sizeof(http_stage), fmt, a, n);
}
extern "C" const char *http_last_error()
{
	return http_stage;
}

// tim70: what the Wii's system software said when it was last asked for a small receive window (0 = done;
// -9999 = never asked)
#ifndef SOL_SOCKET
#define SOL_SOCKET 0xffff
#endif
#ifndef SO_RCVBUF
#define SO_RCVBUF 0x1002
#endif
static int rcvbuf_result = -9999;
extern "C" int http_rcvbuf_result() { return rcvbuf_result; }

static s32 tcp_socket(u32 rcvbuf = 0)
{
	s32 s, res;

	s = wiitls_socket(PF_INET, SOCK_STREAM, IPPROTO_IP);
	if (s < 0)
		return s;

	if(rcvbuf) // before it connects: the sender is never told of more room than this
	{
		u32 size = rcvbuf;
		rcvbuf_result = net_setsockopt(s, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
	}

	// Switch off Nagle with TCP_NODELAY
	u32 nodelay = 1;
	net_setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&nodelay,sizeof(nodelay));

	res = net_fcntl(s, F_GETFL, 0);
	if (res < 0)
	{
		net_close(s);
		return res;
	}

	res = net_fcntl(s, F_SETFL, res | IOS_O_NONBLOCK);
	if (res < 0)
	{
		net_close(s);
		return res;
	}

	return s;
}

static s32 tcp_connect(char *host, const u16 port, u32 rcvbuf = 0)
{
	struct sockaddr_in sa;
	struct in_addr val;
	s32 s, res;
	u64 t1;

	s = tcp_socket(rcvbuf);
	if (s < 0)
	{
		Stage("the Wii's network isn't ready (code %s%d)", "", s);
		return s;
	}

	memset(&sa, 0, sizeof(struct sockaddr_in));
	sa.sin_family= PF_INET;
	sa.sin_len = sizeof(struct sockaddr_in);
	sa.sin_port= htons(port);

	if(strlen(host) < 16 && inet_aton(host, &val))
	{
		sa.sin_addr.s_addr = val.s_addr;
	}
	else
	{
		// one lookup at a time across all threads, with a few tries (see wiitls.c)
		unsigned int addr = 0;
		if (wiitls_resolve(host, &addr) < 0)
		{
			net_close(s); // was leaked, and errno could be 0 (a valid socket number)
			Stage("couldn't look up %.60s (DNS)", host);
			return -1;
		}
		sa.sin_addr.s_addr = addr;
	}

	t1=ticks_to_secs(gettime());
	do 
	{
		res = net_connect(s,(struct sockaddr*) &sa, sizeof (sa));
		if(ticks_to_secs(gettime())-t1 > TCP_CONNECT_TIMEOUT) break; 
		if(ExitRequested || http_cancel) break; // quitting, or cancelled: don't hold it up
		usleep(500);
	} while(res != -EISCONN);

	if(res != -EISCONN)
	{		
		net_close(s);
		wiitls_resolve_forget(host); // the remembered address may be the problem
		Stage("couldn't connect to %.60s (code %d)", host, res);
		return -1;
	}

	return s;
}

static int tcp_readln(const s32 s, char *buf, const u16 max_length)
{
	s32 res = -1;
	s32 ret;
	u64 start_time = gettime();
	u16 c = 0;

	while (c < max_length)
	{
		if (ticks_to_millisecs(diff_ticks(start_time, gettime())) > HTTP_TIMEOUT)
			break;

		// tim46: a line longer than the buffer (websites send some very long headers) is read
		// to its end and cut short; before, it was taken for a server that didn't answer
		if (c == max_length - 1)
		{
			buf[c-2] = buf[c-1];
			c--;
		}

		ret = wiitls_recv(s, &buf[c], 1, 0);

		if (ret == -EAGAIN)
		{
			usleep(20 * 1000);
			continue;
		}

		if (ret <= 0)
			break;

		if (c > 0 && buf[c - 1] == '\r' && buf[c] == '\n')
		{
			res = 0;
			buf[c-1] = 0;
			break;
		}
		c++;
		start_time = gettime();
		usleep(100);
	}
	return res;
}

static u32 tcp_read(const s32 s, u8 *buffer, const u32 length)
{
	char *p;
	u32 left, block, received, step=0;
	u64 t;
	s32 res;

	p = (char *)buffer;
	left = length;
	received = 0;

	t = gettime();
	while (left)
	{
		if (ticks_to_millisecs(diff_ticks(t, gettime()))
				> TCP_BLOCK_RECV_TIMEOUT)
		{
			break;
		}

		block = left;
		if (block > TCP_RECV_SIZE)
			block = TCP_RECV_SIZE;

		res = wiitls_recv(s, p, block, 0);

		if (res == -EAGAIN)
		{
			usleep(20 * 1000);
			continue;
		}

		if(res<=0) break; 

		received += res;
		left -= res;
		p += res;
		usleep(1000);

		if ((received / TCP_BLOCK_SIZE) > step)
		{
			t = gettime ();
			step++;
		}
	}
	return received;
}

static u32 tcp_write(const s32 s, const u8 *buffer, const u32 length)
{
	const u8 *p;
	u32 left, block, sent, step=0;
	s64 t;
	s32 res;

	p = buffer;
	left = length;
	sent = 0;

	t = gettime();
	while (left)
	{
		if (ticks_to_millisecs(diff_ticks(t, gettime()))
				> TCP_BLOCK_SEND_TIMEOUT)
		{
			break;
		}

		block = left;
		if (block > TCP_SEND_SIZE)
			block = TCP_SEND_SIZE;

		res = wiitls_send(s, p, block, 0);

		if ((res == 0) || (res == -56))
		{
			usleep(20 * 1000);
			continue;
		}

		if (res < 0)
			break;

		sent += res;
		left -= res;
		p += res;
		usleep(100);

		if ((sent / TCP_BLOCK_SIZE) > step)
		{
			t = gettime ();
			step++;
		}
	}

	return left == 0;
}

/****************************************************************************
 * IsLiveStream (Tim's build)
 * True when a response with no length is a radio or video stream rather than
 * a playlist or web page
 ***************************************************************************/
static bool IsLiveStream(const char *ctype, bool icy)
{
	static const char *playlists[] = {
		"audio/x-mpegurl", "audio/mpegurl", "application/vnd.apple.mpegurl",
		"application/x-mpegurl", "audio/x-scpls", "audio/scpls", "audio/x-ms-wax",
		"video/x-ms-asf", "video/x-ms-wvx", "video/x-ms-wmx", "audio/x-pn-realaudio",
		"application/xspf+xml", NULL };

	for(int i = 0; playlists[i]; i++)
		if(strcmp(ctype, playlists[i]) == 0)
			return false;

	if(icy)
		return true;
	return strncmp(ctype, "audio/", 6) == 0 || strncmp(ctype, "video/", 6) == 0
		|| strcmp(ctype, "application/ogg") == 0;
}

/****************************************************************************
 * http_request
 * Retrieves the specified URL, and stores it in the specified file or buffer
 ***************************************************************************/
static u32 http_request(char *url, FILE *hfile, char *buffer, u32 maxsize, bool silent, int total_redirects,
	const char *post = NULL, bool verify = false, const char *headers = NULL)
{
	u32 res = 0;
	char *http_host=NULL;
	char *http_path=NULL;
	u16 http_port;
	bool https;
	URL_t *tmpurl;

	u32 http_status = 404;
	u32 sizeread = 0, content_length = 0;
	http_stage[0] = 0;

	if(!NetworkIsReady()) // never touch sockets while the Wii is still starting its network
	{
		Stage("the Wii's network isn't ready%s", "");
		return 0;
	}

	int linecount;

	if(maxsize > MAX_SIZE)
		return 0;

	if (url == NULL || (hfile == NULL && buffer == NULL))
		return 0;

	tmpurl = url_new(url);

	if (tmpurl == NULL)
		return 0;

	if(strlen(tmpurl->hostname) >= 1024 || strlen(tmpurl->file) >= 1024)
	{
		url_free(tmpurl);
		return 0;
	}
	http_host = (char*) malloc(1024);
	http_path = (char*) malloc(1024);

	strcpy(http_host, tmpurl->hostname);
	strcpy(http_path, tmpurl->file);
	http_port = tmpurl->port;
	https = tmpurl->protocol && strcasecmp(tmpurl->protocol, "https") == 0;

	if(http_port == 0)
		http_port = https ? 443 : 80;

	url_free(tmpurl);

	int s = tcp_connect(http_host, http_port);

	if (s < 0)
	{
		free(http_path);
		free(http_host);
		return 0;
	}

	if (verify && !https) // a checked request must never fall back to plain http
	{
		wiitls_close(s);
		free(http_path);
		free(http_host);
		return 0;
	}

	if (https && (verify ? wiitls_attach_verified(s, http_host, TCP_BLOCK_RECV_TIMEOUT)
			: wiitls_attach(s, http_host, TCP_BLOCK_RECV_TIMEOUT)) < 0)
	{
		Stage("%.90s", wiitls_last_error());
		wiitls_close(s);
		free(http_path);
		free(http_host);
		return 0;
	}
	char *request = NULL;
	char *r;

	// tim52: as long as the address needs (it was a fixed 2560 bytes, and a longer address
	// would have run past the end)
	request = (char*) malloc(1024 + strlen(http_path) + strlen(http_host) + (headers ? strlen(headers) : 0));
	if(!request)
	{
		wiitls_close(s);
		free(http_path);
		free(http_host);
		return 0;
	}
	r = request;

	r += sprintf(r, "%s %s HTTP/1.1\r\n", post ? "POST" : "GET", http_path);
	r += sprintf(r, "Host: %s\r\n", http_host);
	if(!headers || !strstr(headers, "User-Agent:")) // (YouTube's client brings its own)
		r += sprintf(r, "User-Agent: %s/%s (IOS%d)\r\n", APPNAME, APPVERSION, IOS_GetVersion());
	if (post)
	{
		// text/plain, as pianobar sends: with a form type, Pandora's server reads the
		// body as form fields and answers "parameter missing" (error 9)
		if(headers)
			r += sprintf(r, "%s", headers); // tim46
		else
			r += sprintf(r, "Content-Type: text/plain\r\n");
		r += sprintf(r, "Content-Length: %d\r\n", (int)strlen(post));
		r += sprintf(r, "Connection: close\r\n");
	}
	r += sprintf(r, "Cache-Control: no-cache\r\n\r\n");

	res = tcp_write(s, (u8 *) request, strlen(request));
	if (res > 0 && post && post[0])
		res = tcp_write(s, (const u8 *) post, strlen(post));

	free(request);
	free(http_path);
	free(http_host);

	if(res == 0) // can't send request to server
	{
		Stage("couldn't send the request%s", "");
		wiitls_close(s);
		return 0;
	}

	char *line = NULL;
	char *redirect = NULL;
	char encoding[128] = { 0 };
	char ctype[64] = { 0 };
	bool icy = false;
	bool chunked = false;
	redirect = (char*) malloc(1024);
	line = (char*) malloc(1055);
	for (linecount = 0; linecount < 100; linecount++) // (was 32: websites send more)
	{
		memset(line,0,1055);
		if (tcp_readln(s, line, 1054) != 0)
		{
			http_status = 404;
			Stage("the server didn't answer%s", "");
			break;
		}
		if (strlen(line) < 1)
			break;

		sscanf(line, "HTTP/1.%*u %u", &http_status);
		// header names in any letter case (newer servers send them in lower case)
		if(strncasecmp(line, "Content-Length:", 15) == 0)
			sscanf(line + 15, " %u", &content_length);
		else if(strncasecmp(line, "Location:", 9) == 0)
			sscanf(line + 9, " %1023s", redirect);
		else if(strncasecmp(line, "Transfer-Encoding:", 18) == 0)
			sscanf(line + 18, " %127s", encoding);
		if(strncasecmp(line, "Content-Type:", 13) == 0)
		{
			const char *v = line + 13;
			while(*v == ' ') v++;
			int k = 0;
			while(v[k] && v[k] != ';' && v[k] != ' ' && k < (int)sizeof(ctype)-1) { ctype[k] = tolower(v[k]); k++; }
			ctype[k] = 0;
		}
		if(strncasecmp(line, "icy-", 4) == 0)
			icy = true;
	}

	if (http_status != 200)
	{
		free(line);
		wiitls_close(s);

		if((http_status == 301 || http_status == 302) && redirect[0] != 0 && total_redirects < 5)  //only 5 redirects allowed
		{
			// tim46: a request with headers of its own (a password or a sign-in token) goes only
			// to the site it was meant for
			u32 ret = headers ? 0 : http_request(redirect, hfile, buffer, maxsize, silent, total_redirects+1, post, verify);
			free(redirect);
			return ret; 
		}
		if(!http_stage[0])
			Stage("the server answered with HTTP error %s%d", "", (int)http_status);
		return 0;
	}
	free(redirect);

	// Tim's build: a live radio stream has no length and never ends. Reading it here
	// (for example to check whether a link is a playlist) only wastes time - up to the
	// whole buffer, about 20 seconds for a 512 KB check - so stop as soon as the headers
	// say it is audio or video.
	if(content_length == 0 && IsLiveStream(ctype, icy))
	{
		free(line);
		wiitls_close(s);
		return 0;
	}

	// length unknown - just read as much as we can
	if(content_length == 0)
	{
		content_length = maxsize;
	}
	else if (content_length > maxsize)
	{
		free(line);
		wiitls_close(s);
		return 0;
	}

	chunked = !(strcasecmp("chunked",encoding));
	if (buffer != NULL)
	{
		if(!silent)
			ShowAction("Downloading...");

		if(chunked)
		{
			u32 ret;
			do
			{
				if (tcp_readln(s, line, 1054) != 0) // read chunk size
				{
					http_status = 404;
					free(line);
					wiitls_close(s);
					return sizeread;
				}

				content_length = _httoi(line);

				if(content_length > 0)
				{
					if(sizeread+content_length > maxsize) 
						break;

					ret = tcp_read(s, (u8 *)buffer+sizeread, content_length);
					if(ret<=0) break;
					sizeread += ret;
				}
				if (tcp_readln(s, line, 1054) != 0)  // read \r\n (chunk boundary)
				{
					http_status = 404;
					free(line);
					wiitls_close(s);
					return sizeread;
				}
			} while(content_length > 0);
			content_length = sizeread;
		}
		else 
		{
			free(line);
			sizeread = tcp_read(s, (u8 *)buffer, content_length);
		}
		if(!silent)
			CancelAction();
	}
	else
	{
		// read into file
		u32 bufSize = (1024 * 32);
		u32 bytesLeft = content_length;
		u32 readSize;
		free(line);

		if(!silent)
			ShowProgress("Downloading...", 0, content_length);
		u8 * fbuffer = (u8 *) http_malloc(bufSize);
		if(fbuffer)
		{
			while (bytesLeft > 0)
			{
				if (bytesLeft < bufSize)
					readSize = bytesLeft;
				else
					readSize = bufSize;

				res = tcp_read(s, fbuffer, readSize);
				if (!res)
					break;

				sizeread += res;
				bytesLeft -= res;

				res = fwrite(fbuffer, 1, res, hfile);
				if (!res)
					break;

				if(!silent)
					ShowProgress("Downloading...", (content_length - bytesLeft), content_length);
			}
			http_free(fbuffer);
		}
		if(!silent)
			CancelAction();
	}

	wiitls_close(s);

	if (content_length < maxsize && sizeread != content_length)
	{
		return 0;
	}

	return sizeread;
}

u32 http_request(char *url, FILE *hfile, char *buffer, u32 maxsize, bool silent)
{
	return http_request(url, hfile, buffer, maxsize, silent, 0);
}

/****************************************************************************
 * http_post (Tim's build)
 * POSTs body to an https address over a certificate-checked connection and
 * reads the reply into buffer (NUL-terminated). Returns the reply length,
 * 0 on failure (wiitls_last_error() says why when the connection failed).
 ***************************************************************************/
extern "C" u32 http_post(const char *url, const char *body, char *buffer, u32 maxsize)
{
	if(!url || !buffer || maxsize < 2)
		return 0;
	char *u = strdup(url);
	if(!u)
		return 0;
	u32 n = http_request(u, NULL, buffer, maxsize - 1, true, 0, body ? body : "", true);
	free(u);
	buffer[n < maxsize ? n : maxsize - 1] = 0;
	return n;
}

// tim46: the same with request headers of the caller's (Pandora's website, pandoraweb.c)
extern "C" u32 http_post_headers(const char *url, const char *headers, const char *body, char *buffer, u32 maxsize)
{
	if(!url || !buffer || maxsize < 2)
		return 0;
	char *u = strdup(url);
	if(!u)
		return 0;
	u32 n = http_request(u, NULL, buffer, maxsize - 1, true, 0, body ? body : "", true, headers ? headers : "");
	free(u);
	buffer[n < maxsize ? n : maxsize - 1] = 0;
	return n;
}

// A secure connection for youtube/ytnet.c: a socket, or -1 (http_last_error() says why)
extern "C" int http_tls_open(const char *host)
{
	char h[256];
	http_stage[0] = 0;
	if(!NetworkIsReady())
	{
		Stage("the Wii's network isn't ready%s", "");
		return -1;
	}
	snprintf(h, sizeof(h), "%s", host);
	int s = tcp_connect(h, 443);
	if(s < 0)
		return -1;
	if(wiitls_attach(s, h, TCP_BLOCK_RECV_TIMEOUT) < 0)
	{
		Stage("%.90s", wiitls_last_error());
		wiitls_close(s);
		return -1;
	}
	return s;
}

/****************************************************************************
 * http_download_part (Tim's build, tim33)
 * Fetches url into the open file f, starting at byte 'from' (the rest is asked
 * for with a Range header when from > 0, so a broken download carries on where
 * it stopped). *total is set to the whole file's size. Returns how many bytes
 * of the file are now on the card (from + what this call wrote), or -1 when
 * the server could not be reached or refused. Gives up after 15 s with no
 * data, or as soon as *abort becomes non-zero. http_last_error() says why it
 * stopped.
 ***************************************************************************/
extern "C" int http_download_part_live(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal);
extern "C" int http_download_part_style(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal, u32 rate, u32 window);
extern "C" int http_download_part(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort)
{
	return http_download_part_live(url, f, from, total, abort, NULL, NULL);
}
// tim57: the same, and while it runs *liveHave is how much of the file is on the card and *liveTotal its size
// (either may be NULL), for a progress bar
extern "C" int http_download_part_live(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal)
{
	return http_download_part_style(url, f, from, total, abort, liveHave, liveTotal, 0, 0);
}
// tim70: the same, gentler on the connection. rate: no faster than this many bytes a second (0 = as fast as it
// comes); what is not read waits in the Wii's system software, and the sender holds back. window: the sender is
// told of no more room than this many bytes (0 = the usual), so less is on its way at any moment.
extern "C" int http_download_part_style(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *liveHave, volatile u32 *liveTotal, u32 rate, u32 window)
{
	char cur[1024];
	snprintf(cur, sizeof(cur), "%s", url);
	http_stage[0] = 0;
	*total = 0;

	if(!NetworkIsReady())
	{
		Stage("the Wii's network isn't ready%s", "");
		return -1;
	}

	for(int redirects = 0; redirects < 5; redirects++)
	{
		URL_t *u = url_new(cur);
		if(!u)
			return -1;
		char host[256], path[1024];
		snprintf(host, sizeof(host), "%s", u->hostname ? u->hostname : "");
		snprintf(path, sizeof(path), "%s", u->file ? u->file : "/");
		u16 port = u->port;
		bool https = u->protocol && strcasecmp(u->protocol, "https") == 0;
		url_free(u);
		if(port == 0)
			port = https ? 443 : 80;

		int s = tcp_connect(host, port, window);
		if(s < 0)
			return -1;
		if(https && wiitls_attach(s, host, TCP_BLOCK_RECV_TIMEOUT) < 0)
		{
			Stage("%.90s", wiitls_last_error());
			wiitls_close(s);
			return -1;
		}

		char request[1400];
		int n = snprintf(request, sizeof(request), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s/%s (IOS%d)\r\n",
			path, host, APPNAME, APPVERSION, IOS_GetVersion());
		if(from > 0)
			n += snprintf(request + n, sizeof(request) - n, "Range: bytes=%u-\r\n", from);
		snprintf(request + n, sizeof(request) - n, "Connection: close\r\n\r\n");
		if(tcp_write(s, (u8 *)request, strlen(request)) == 0)
		{
			Stage("couldn't send the request%s", "");
			wiitls_close(s);
			return -1;
		}

		u32 status = 0, length = 0, rangeTotal = 0;
		bool chunked = false;
		char location[1024] = "";
		char line[1100];
		bool headersOk = false;
		for(int i = 0; i < 40; i++)
		{
			if(tcp_readln(s, line, sizeof(line) - 1) != 0)
				break;
			if(!line[0]) { headersOk = true; break; }
			if(i == 0)
				sscanf(line, "HTTP/1.%*u %u", &status);
			else if(strncasecmp(line, "Content-Length:", 15) == 0)
				sscanf(line + 15, " %u", &length);
			else if(strncasecmp(line, "Content-Range:", 14) == 0)
			{
				const char *slash = strrchr(line, '/');
				if(slash) sscanf(slash + 1, "%u", &rangeTotal);
			}
			else if(strncasecmp(line, "Location:", 9) == 0)
				sscanf(line + 9, " %1023s", location);
			else if(strncasecmp(line, "Transfer-Encoding:", 18) == 0)
			{
				for(char *c = line + 18; *c; c++) *c = tolower(*c);
				chunked = strstr(line + 18, "chunked") != NULL;
			}
		}
		if(!headersOk)
		{
			Stage("the server didn't answer%s", "");
			wiitls_close(s);
			return -1;
		}

		if((status == 301 || status == 302 || status == 303 || status == 307) && location[0])
		{
			wiitls_close(s);
			snprintf(cur, sizeof(cur), "%s", location);
			continue;
		}
		if(status == 416 && from > 0) // asked for bytes past the end: the file is already whole
		{
			wiitls_close(s);
			*total = rangeTotal ? rangeTotal : from;
			return from;
		}
		if(status == 200)
		{
			if(from > 0) // the server sent the whole file again: start over
			{
				from = 0;
				fseek(f, 0, SEEK_SET);
			}
			*total = length;
		}
		else if(status == 206)
			*total = rangeTotal ? rangeTotal : from + length;
		else
		{
			Stage("the server answered with HTTP error %s%d", "", (int)status);
			wiitls_close(s);
			return -1;
		}
		if(chunked || *total == 0)
		{
			Stage("the server didn't say how long the file is%s", "");
			wiitls_close(s);
			return -1;
		}

		if(liveTotal) *liveTotal = *total;
		if(liveHave) *liveHave = from;
		fseek(f, from, SEEK_SET);
		const u32 bufSize = 32 * 1024;
		u8 *buf = (u8 *)http_malloc(bufSize);
		if(!buf)
		{
			Stage("no memory for the download%s", "");
			wiitls_close(s);
			return -1;
		}
		u32 got = from;
		u64 lastData = gettime();
		const u32 piece = rate ? 4096 : bufSize; // (paced: in small pieces)
		const u32 paceFrom = got;
		const u64 paceStart = gettime();
		while(got < *total)
		{
			if((abort && *abort) || ExitRequested)
			{
				Stage("stopped%s", "");
				break;
			}
			u32 want = *total - got;
			if(want > piece) want = piece;
			s32 r = wiitls_recv(s, buf, want, 0);
			if(r == -EAGAIN)
			{
				if(ticks_to_millisecs(diff_ticks(lastData, gettime())) > TCP_BLOCK_RECV_TIMEOUT)
				{
					Stage("no data for 15 s%s", "");
					break;
				}
				usleep(20 * 1000);
				continue;
			}
			if(r <= 0)
			{
				Stage("the connection closed (code %s%d)", "", (int)r);
				break;
			}
			if(fwrite(buf, 1, r, f) != (size_t)r)
			{
				Stage("couldn't write to the card%s", "");
				break;
			}
			got += r;
			if(liveHave) *liveHave = got;
			lastData = gettime();
			if(rate) // ahead of the pace (with 8 kB to spare): wait
			{
				while(!(abort && *abort) && !ExitRequested &&
					(u64)(got - paceFrom) * 1000 > (u64)rate * ticks_to_millisecs(diff_ticks(paceStart, gettime())) + 8192ULL * 1000)
					usleep(20 * 1000);
				lastData = gettime();
			}
		}
		http_free(buf);
		wiitls_close(s);
		return (int)got;
	}
	Stage("too many redirects%s", "");
	return -1;
}

/****************************************************************************
 * http_net_check (Tim's build, tim34; the router since tim35)
 * For the stream log when something fails: can the Wii open a connection to
 * the home router (taken to be at .1 of the Wii's own network), and to a
 * fixed internet address (8.8.8.8, Google's public DNS server), neither of
 * which needs a name lookup? Writes one line into out. Takes up to 12 s when
 * nothing answers.
 * "connected" or "refused" both mean the other end answered, so the path to
 * it works; "no answer" means nothing came back in the time allowed.
 ***************************************************************************/
extern "C" void CheckMplayerNetwork(); // networkop.cpp: starts the network again when the Wii has no address

// returns 1 when the other end answered (connected or refused), 0 when not
static int Probe(u32 addr, u16 port, int limitMs, char *out, int size)
{
	int answered = 0;
	s32 s = tcp_socket();
	if(s < 0)
	{
		snprintf(out, size, "no socket (code %d)", (int)s);
		return 0;
	}
	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = PF_INET;
	sa.sin_len = sizeof(sa);
	sa.sin_port = htons(port);
	sa.sin_addr.s_addr = addr;
	u64 t0 = gettime();
	s32 res;
	while(1)
	{
		res = net_connect(s, (struct sockaddr *)&sa, sizeof(sa));
		if(res == -EISCONN || res >= 0)
		{
			snprintf(out, size, "connected in %.1f s", diff_msec(t0, gettime()) / 1000.0f);
			answered = 1;
			break;
		}
		if(res != -EINPROGRESS && res != -EALREADY && res != -EAGAIN)
		{
			if(res == -ECONNREFUSED)
			{
				snprintf(out, size, "refused in %.1f s (so it answered)", diff_msec(t0, gettime()) / 1000.0f);
				answered = 1;
			}
			else
				snprintf(out, size, "error %d after %.1f s", (int)res, diff_msec(t0, gettime()) / 1000.0f);
			break;
		}
		if((int)diff_msec(t0, gettime()) > limitMs || ExitRequested)
		{
			snprintf(out, size, "NO ANSWER in %.1f s", diff_msec(t0, gettime()) / 1000.0f);
			break;
		}
		usleep(20 * 1000);
	}
	net_close(s);
	return answered;
}

// Tim's build (tim39), for the link watch: one connection to the router (taken to be at .1 of
// the Wii's network, port 53), 3 s at most. Returns 1 when the router answered; *secs = how long
// it took; out = what happened, in words.
extern "C" int http_probe_router(char *out, int size, float *secs)
{
	*secs = 0;
	if(!NetworkIsReady())
	{
		snprintf(out, size, "the Wii's network is restarting");
		return 0;
	}
	struct in_addr ip;
	ip.s_addr = net_gethostip();
	if(!ip.s_addr)
	{
		snprintf(out, size, "the Wii has no network address");
		return 0;
	}
	u64 t0 = gettime();
	int answered = Probe(htonl((ntohl(ip.s_addr) & 0xFFFFFF00) | 1), 53, 3000, out, size);
	*secs = diff_msec(t0, gettime()) / 1000.0f;
	return answered;
}

extern "C" void http_net_check(char *out, int size)
{
	if(!NetworkIsReady()) // never touch sockets while the Wii's network is being started
	{
		snprintf(out, size, "the Wii's network is restarting");
		return;
	}
	struct in_addr ip;
	ip.s_addr = net_gethostip();
	if(!ip.s_addr)
	{
		// tim36: the Wii has dropped off the home network (seen after 2 h 11 min of Pandora; it
		// never came back by itself). Start its network again, as WiiMC does for radio streams.
		snprintf(out, size, "the Wii has no network address: restarting its network");
		CheckMplayerNetwork();
		return;
	}
	char router[48], internet[48];
	u32 host = ntohl(ip.s_addr);
	Probe(htonl((host & 0xFFFFFF00) | 1), 53, 4000, router, sizeof(router));
	Probe(htonl(0x08080808), 53, 8000, internet, sizeof(internet));
	snprintf(out, size, "router: %s; internet: %s", router, internet);
}
