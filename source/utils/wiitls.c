/****************************************************************************
 * WiiMC (Tim's build)
 *
 * wiitls.c
 *
 * https support: TLS on top of the Wii's sockets, using BearSSL
 * (source/bearssl, MIT licence).
 *
 * Two kinds of connection:
 * - wiitls_attach: encrypted, certificate not checked. Used for radio and
 *   media files, so a wrong Wii clock can't stop playback.
 * - wiitls_attach_verified: the server's certificate chain is checked
 *   against the Mozilla root set (wiitls_roots.c), its name and the Wii's
 *   date. Required for anything that sends a password (Pandora).
 ***************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <strings.h>

#include "bearssl.h"
#include "wiitls.h"
#include "wiitls_roots.h"

#ifdef GEKKO
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>
#include <fcntl.h>

#define PLAT_SEND(fd, b, l)		net_send(fd, b, l, 0)
#define PLAT_RECV(fd, b, l)		net_recv(fd, b, l, 0)
#define PLAT_CLOSE(fd)			net_close(fd)
#define PLAT_SOCKET(d, t, p)	net_socket(d, t, p)
#define PLAT_WOULDBLOCK(r)		((r) == -EAGAIN || (r) == -EWOULDBLOCK)
#define PLAT_NONBLOCK(fd)		net_fcntl(fd, F_SETFL, net_fcntl(fd, F_GETFL, 0) | 0x04) // IOS_O_NONBLOCK

static mutex_t tls_mutex = LWP_MUTEX_NULL;
static void lock(void)
{
	if(tls_mutex == LWP_MUTEX_NULL)
		LWP_MutexInit(&tls_mutex, false);
	LWP_MutexLock(tls_mutex);
}
static void unlock(void) { LWP_MutexUnlock(tls_mutex); }
static unsigned long long now_ticks(void) { return gettime(); }
static unsigned now_ms(void) { return (unsigned)ticks_to_millisecs(gettime()); }

#else /* host build, for testing on a PC */
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <fcntl.h>
#include <netdb.h>

static int plat_ret(int r) { return r < 0 ? -errno : r; }
#define PLAT_SEND(fd, b, l)		plat_ret((int)send(fd, b, l, 0))
#define PLAT_RECV(fd, b, l)		plat_ret((int)recv(fd, b, l, 0))
#define PLAT_CLOSE(fd)			close(fd)
#define PLAT_SOCKET(d, t, p)	socket(d, t, p)
#define PLAT_WOULDBLOCK(r)		((r) == -EAGAIN || (r) == -EWOULDBLOCK)
#define PLAT_NONBLOCK(fd)		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK)

static pthread_mutex_t tls_mutex = PTHREAD_MUTEX_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&tls_mutex); }
static void unlock(void) { pthread_mutex_unlock(&tls_mutex); }
static unsigned long long now_ticks(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (unsigned long long)tv.tv_sec * 1000000ULL + tv.tv_usec;
}
static unsigned now_ms(void) { return (unsigned)(now_ticks() / 1000); }
#endif

/****************************************************************************
 * Certificate handling without verification: take the server's public key
 * from the first certificate of the chain and accept it.
 ***************************************************************************/

typedef struct {
	const br_x509_class *vtable;
	br_x509_decoder_context dc;
	int in_first;
	int have_first;
} x509_noverify_context;

static void xnv_start_chain(const br_x509_class **ctx, const char *server_name)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	(void)server_name;
	xc->in_first = 0;
	xc->have_first = 0;
}

static void xnv_start_cert(const br_x509_class **ctx, uint32_t length)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	(void)length;
	if(!xc->have_first)
	{
		br_x509_decoder_init(&xc->dc, NULL, NULL);
		xc->in_first = 1;
	}
}

static void xnv_append(const br_x509_class **ctx, const unsigned char *buf, size_t len)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	if(xc->in_first)
		br_x509_decoder_push(&xc->dc, buf, len);
}

static void xnv_end_cert(const br_x509_class **ctx)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	if(xc->in_first)
	{
		xc->in_first = 0;
		xc->have_first = 1;
	}
}

static unsigned xnv_end_chain(const br_x509_class **ctx)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	int err;
	if(!xc->have_first)
		return BR_ERR_X509_EMPTY_CHAIN;
	err = br_x509_decoder_last_error(&xc->dc);
	if(err != 0)
		return err;
	if(br_x509_decoder_get_pkey(&xc->dc) == NULL)
		return BR_ERR_X509_UNSUPPORTED;
	return 0;
}

static const br_x509_pkey *xnv_get_pkey(const br_x509_class *const *ctx, unsigned *usages)
{
	x509_noverify_context *xc = (x509_noverify_context *)(void *)ctx;
	if(usages != NULL)
		*usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
	return br_x509_decoder_get_pkey(&xc->dc);
}

static const br_x509_class x509_noverify_vtable = {
	sizeof(x509_noverify_context),
	xnv_start_chain,
	xnv_start_cert,
	xnv_append,
	xnv_end_cert,
	xnv_end_chain,
	xnv_get_pkey
};

/****************************************************************************
 * Sessions
 ***************************************************************************/

#define MAX_SESSIONS 6

typedef struct {
	int fd;
	int busy;	// threads inside send/recv right now
	int dead;	// closed while busy: the last user frees it
	int timeout_ms;
	br_ssl_client_context cc;
	br_x509_minimal_context xm;	// set up by init_full; replaced by xc until certificates are checked
	x509_noverify_context xc;
	br_sslio_context ioc;
	unsigned char iobuf[BR_SSL_BUFSIZE_MONO];
} tls_session;

static tls_session *sessions[MAX_SESSIONS];
static char last_error[96] = "";

static tls_session *find(int fd)
{
	int i;
	if(fd < 0)
		return NULL;
	for(i = 0; i < MAX_SESSIONS; i++)
		if(sessions[i] && sessions[i]->fd == fd)
			return sessions[i];
	return NULL;
}

// Removes the session for fd from the table. Returns it if nobody is using it
// (the caller frees it); if another thread is inside send/recv, marks it dead
// so that thread frees it on the way out, and returns NULL.
static tls_session *take(int fd)
{
	int i;
	tls_session *s = NULL;
	lock();
	for(i = 0; i < MAX_SESSIONS; i++)
	{
		if(sessions[i] && sessions[i]->fd == fd)
		{
			s = sessions[i];
			sessions[i] = NULL;
			break;
		}
	}
	if(s && s->busy > 0)
	{
		s->dead = 1;
		s = NULL;
	}
	unlock();
	return s;
}

static tls_session *acquire(int fd)
{
	tls_session *s;
	lock();
	s = find(fd);
	if(s)
		s->busy++;
	unlock();
	return s;
}

static void release(tls_session *s)
{
	int dofree = 0;
	lock();
	s->busy--;
	if(s->dead && s->busy == 0)
		dofree = 1;
	unlock();
	if(dofree)
		free(s);
}

static void set_error(const char *msg, int code)
{
	if(code)
		snprintf(last_error, sizeof(last_error), "%s (%d)", msg, code);
	else
		snprintf(last_error, sizeof(last_error), "%s", msg);
}

static const char *describe(int err)
{
	if(err >= BR_ERR_SEND_FATAL_ALERT)
		return "Secure connection refused by the Wii";
	if(err >= BR_ERR_RECV_FATAL_ALERT)
	{
		switch(err - BR_ERR_RECV_FATAL_ALERT)
		{
			case 40: return "Server rejected the secure connection (handshake failure)";
			case 70: return "Server requires a newer TLS version";
			case 71: return "Server requires stronger security than the Wii offers";
			case 112: return "Server did not recognise the site name";
			default: return "Server refused the secure connection";
		}
	}
	switch(err)
	{
		case BR_ERR_X509_EXPIRED: return "Certificate out of date - check the Wii's date and time in Wii Settings";
		case BR_ERR_X509_NOT_TRUSTED: return "Server's certificate is not from a trusted authority";
		case BR_ERR_X509_BAD_SERVER_NAME: return "Server's certificate is for a different site";
		case BR_ERR_X509_TIME_UNKNOWN: return "The Wii's clock is not set";
		case BR_ERR_IO: return "Secure connection dropped";
		case BR_ERR_UNSUPPORTED_VERSION:
		case BR_ERR_BAD_VERSION: return "Server requires a TLS version the Wii does not support";
		case BR_ERR_BAD_CIPHER_SUITE: return "No encryption method in common with the server";
		case BR_ERR_NO_RANDOM: return "No random seed for the secure connection";
		case BR_ERR_BAD_SIGNATURE:
		case BR_ERR_INVALID_ALGORITHM:
		case BR_ERR_WRONG_KEY_USAGE: return "Server's certificate could not be used";
		default: break;
	}
	if(err >= 32 && err < 64)
		return "Server's certificate could not be read";
	return "Secure connection failed";
}

/****************************************************************************
 * Sockets with a time limit. A blocking recv on the Wii waits for ever when a
 * server goes quiet, which hung the player and the "Loading..." screen with it.
 * A socket registered here is switched to non-blocking, and send/recv on it
 * wait for data themselves, but only for so long.
 ***************************************************************************/
// Counters for the stream log (streamlog.cpp). Plain adds from several threads: a rare
// lost update does not matter for a once-a-minute report.
static volatile unsigned stat_player_bytes = 0; // received on the player's sockets
static volatile unsigned stat_other_bytes = 0;  // received over https by everything else
static volatile unsigned stat_wait_ms = 0;      // time the player waited for data to arrive
static volatile unsigned stat_timeouts = 0;     // waits that ran into the time limit

void wiitls_stats(unsigned *player_bytes, unsigned *other_bytes, unsigned *wait_ms, unsigned *timeouts)
{
	if(player_bytes) *player_bytes = stat_player_bytes;
	if(other_bytes) *other_bytes = stat_other_bytes;
	if(wait_ms) *wait_ms = stat_wait_ms;
	if(timeouts) *timeouts = stat_timeouts;
}

#define MAX_TIMED 8
typedef struct { int used; int fd; int ms; unsigned gen; } timed_socket;
static timed_socket timed[MAX_TIMED];
static unsigned timed_gen = 0;

volatile int wiitls_player_stop = 0;
#ifndef WIITLS_NO_PLAYER
extern int controlledbygui; // 2 = the player is to stop (mplayer.c)
#endif
int wiitls_player_stopping(void)
{
#ifndef WIITLS_NO_PLAYER
	if(controlledbygui == 2)
		return 1;
#endif
	return wiitls_player_stop;
}

int wiitls_timed_count(void) // sockets with a time limit right now (stream log)
{
	int i, n = 0;
	for(i = 0; i < MAX_TIMED; i++)
		if(timed[i].used)
			n++;
	return n;
}

// time limit for fd in ms, 0 if it has none. *gen changes when the socket is closed or reused.
static int timed_get(int fd, unsigned *gen)
{
	int i, ms = 0;
	lock();
	for(i = 0; i < MAX_TIMED; i++)
		if(timed[i].used && timed[i].fd == fd)
		{
			ms = timed[i].ms;
			if(gen) *gen = timed[i].gen;
			break;
		}
	unlock();
	return ms;
}

static void timed_drop(int fd)
{
	int i;
	lock();
	for(i = 0; i < MAX_TIMED; i++)
		if(timed[i].used && timed[i].fd == fd)
			timed[i].used = 0;
	unlock();
}

int wiitls_set_timeout(int fd, int ms)
{
	int i, slot = -1;
	tls_session *s;
	if(fd < 0 || ms <= 0)
		return -1;
	lock();
	for(i = 0; i < MAX_TIMED; i++)
		if(timed[i].used && timed[i].fd == fd)
			slot = i;
	for(i = 0; slot < 0 && i < MAX_TIMED; i++)
		if(!timed[i].used)
			slot = i;
	if(slot < 0)
	{
		// Table full. The player has one or two sockets open at a time, so the rest are
		// left-overs from sockets that were closed some other way: take the oldest. (Without
		// this the new socket would stay non-blocking with no time limit, and every read on
		// it would fail at once.)
		slot = 0;
		for(i = 1; i < MAX_TIMED; i++)
			if((int)(timed[i].gen - timed[slot].gen) < 0)
				slot = i;
	}
	if(slot >= 0)
	{
		timed[slot].used = 1;
		timed[slot].fd = fd;
		timed[slot].ms = ms;
		timed[slot].gen = ++timed_gen;
		s = find(fd);
		if(s)
			s->timeout_ms = ms;
	}
	unlock();
	if(slot < 0)
		return -1; // table full: the socket is left as it was
	PLAT_NONBLOCK(fd);
	return 0;
}

/****************************************************************************
 * Name lookups. net_gethostbyname() returns a shared static buffer, so two
 * threads looking up names at once (player, cache, downloads, covers) can get
 * each other's answer; it also fails now and then on the first try. One lookup
 * at a time here, a few tries, and a short memory of recent answers.
 ***************************************************************************/
#define DNS_SLOTS 8
#define DNS_KEEP_MS 300000
#define DNS_TRIES 3
typedef struct { int used; char host[100]; unsigned addr; unsigned when; } dns_entry;
static dns_entry dns_cache[DNS_SLOTS];
#ifdef GEKKO
static mutex_t dns_mutex = LWP_MUTEX_NULL;
static void dns_lock(void)
{
	lock(); // guards the creation of the mutex
	if(dns_mutex == LWP_MUTEX_NULL)
		LWP_MutexInit(&dns_mutex, false);
	unlock();
	LWP_MutexLock(dns_mutex);
}
static void dns_unlock(void) { LWP_MutexUnlock(dns_mutex); }
#else
static pthread_mutex_t dns_mutex = PTHREAD_MUTEX_INITIALIZER;
static void dns_lock(void) { pthread_mutex_lock(&dns_mutex); }
static void dns_unlock(void) { pthread_mutex_unlock(&dns_mutex); }
#endif

static int dns_query(const char *host, unsigned *addr)
{
#ifdef GEKKO
	struct hostent *hp = net_gethostbyname(host);
	if(!hp || hp->h_addrtype != PF_INET || hp->h_length != 4 || !hp->h_addr_list || !hp->h_addr_list[0])
		return -1;
#else
	struct hostent *hp = gethostbyname(host);
	if(!hp || hp->h_addrtype != AF_INET || hp->h_length != 4 || !hp->h_addr_list || !hp->h_addr_list[0])
		return -1;
#endif
	memcpy(addr, hp->h_addr_list[0], 4);
	return 0;
}

int wiitls_resolve(const char *host, unsigned int *addr)
{
	int i, t, slot = 0, found = -1;
	unsigned now, oldest = 0;

	if(!host || !host[0] || !addr || strlen(host) >= sizeof(dns_cache[0].host))
		return -1;

	dns_lock();
	now = now_ms();
	for(i = 0; i < DNS_SLOTS; i++)
	{
		if(dns_cache[i].used && now - dns_cache[i].when > DNS_KEEP_MS)
			dns_cache[i].used = 0;
		if(dns_cache[i].used && strcasecmp(dns_cache[i].host, host) == 0)
			found = i;
	}
	if(found >= 0)
	{
		*addr = dns_cache[found].addr;
		dns_unlock();
		return 0;
	}

	for(t = 0; t < DNS_TRIES; t++)
	{
		if(dns_query(host, addr) == 0)
			break;
		if(t + 1 < DNS_TRIES)
			usleep(500000);
	}
	if(t == DNS_TRIES)
	{
		dns_unlock();
		return -1;
	}

	now = now_ms();
	for(i = 0; i < DNS_SLOTS; i++) // a free slot, or else the oldest answer
	{
		if(!dns_cache[i].used) { slot = i; break; }
		if(now - dns_cache[i].when >= oldest) { oldest = now - dns_cache[i].when; slot = i; }
	}
	dns_cache[slot].used = 1;
	strcpy(dns_cache[slot].host, host);
	dns_cache[slot].addr = *addr;
	dns_cache[slot].when = now;
	dns_unlock();
	return 0;
}

void wiitls_resolve_forget(const char *host)
{
	int i;
	if(!host)
		return;
	dns_lock();
	for(i = 0; i < DNS_SLOTS; i++)
		if(dns_cache[i].used && strcasecmp(dns_cache[i].host, host) == 0)
			dns_cache[i].used = 0;
	dns_unlock();
}

/****************************************************************************
 * Socket callbacks for BearSSL. They wait on non-blocking sockets (WiiMC's own
 * downloader uses those) so BearSSL always sees blocking behaviour.
 ***************************************************************************/

static int sock_read(void *ctx, unsigned char *buf, size_t len)
{
	tls_session *s = (tls_session *)ctx;
	unsigned start = now_ms();
	for(;;)
	{
		int r = PLAT_RECV(s->fd, buf, (int)len);
		if(r > 0)
			return r;
		if(PLAT_WOULDBLOCK(r) && !s->dead && now_ms() - start < (unsigned)s->timeout_ms
			&& !(wiitls_player_stopping() && timed_get(s->fd, NULL) > 0))
		{
			usleep(5000);
			continue;
		}
		return -1;
	}
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len)
{
	tls_session *s = (tls_session *)ctx;
	unsigned start = now_ms();
	for(;;)
	{
		int r = PLAT_SEND(s->fd, buf, (int)len);
		if(r > 0)
			return r;
		if((r == 0 || PLAT_WOULDBLOCK(r)) && !s->dead && now_ms() - start < (unsigned)s->timeout_ms)
		{
			usleep(5000);
			continue;
		}
		return -1;
	}
}

/****************************************************************************
 * Random seed. The Wii has no random number hardware that homebrew can use,
 * so this collects timing jitter from the CPU's time base while doing work
 * of varying length, plus the clock, and hashes it. Good enough to keep a
 * stream private; not meant for keys that must stay secret for years.
 ***************************************************************************/

static void gather_entropy(unsigned char out[32], int fd)
{
	br_sha256_context h;
	static unsigned counter = 0;
	unsigned long long t, prev;
	volatile unsigned acc = 0;
	int i, j;
	time_t wall = time(NULL);
	void *stackaddr = &h;

	br_sha256_init(&h);
	br_sha256_update(&h, &wall, sizeof(wall));
	br_sha256_update(&h, &stackaddr, sizeof(stackaddr));
	br_sha256_update(&h, &fd, sizeof(fd));
	counter++;
	br_sha256_update(&h, &counter, sizeof(counter));

	prev = now_ticks();
	for(i = 0; i < 256; i++)
	{
		int loops = 64 + (int)((prev ^ (prev >> 7)) & 0xff);
		for(j = 0; j < loops; j++)
			acc = acc * 1103515245u + 12345u + j;
		t = now_ticks();
		{
			unsigned d = (unsigned)(t - prev);
			br_sha256_update(&h, &d, sizeof(d));
		}
		prev = t;
	}
	br_sha256_update(&h, (const void *)&acc, sizeof(acc));
	br_sha256_update(&h, &prev, sizeof(prev));
	br_sha256_out(&h, out);
}

/****************************************************************************
 * Public functions
 ***************************************************************************/

static int attach(int fd, const char *host, int timeout_ms, int verify)
{
	tls_session *s;
	tls_session *old;
	unsigned char seed[32];
	int i, slot = -1, err;

	if(fd < 0 || !host || !host[0])
	{
		set_error("Secure connection: bad address", 0);
		return -1;
	}

	old = take(fd); // a stale entry for a reused socket number
	free(old);

	s = (tls_session *)malloc(sizeof(tls_session));
	if(!s)
	{
		set_error("Not enough memory for a secure connection", 0);
		return -1;
	}
	memset(s, 0, sizeof(tls_session));
	s->fd = fd;
	s->timeout_ms = timeout_ms > 0 ? timeout_ms : 15000;

	if(verify)
	{
		// days since 1 Jan of year 0 (719528 up to 1970) and seconds into the day.
		// The Wii clock keeps local time, not UTC; a few hours off doesn't matter here.
		time_t now = time(NULL);
		br_ssl_client_init_full(&s->cc, &s->xm, wiitls_roots, wiitls_roots_num);
		if(now < 1700000000) // before Nov 2023: clock not set
		{
			set_error(describe(BR_ERR_X509_TIME_UNKNOWN), BR_ERR_X509_TIME_UNKNOWN);
			free(s);
			return -1;
		}
		br_x509_minimal_set_time(&s->xm, (uint32_t)(now / 86400) + 719528, (uint32_t)(now % 86400));
	}
	else
	{
		br_ssl_client_init_full(&s->cc, &s->xm, NULL, 0);
		s->xc.vtable = &x509_noverify_vtable;
		br_ssl_engine_set_x509(&s->cc.eng, &s->xc.vtable);
	}
	br_ssl_engine_set_buffer(&s->cc.eng, s->iobuf, sizeof(s->iobuf), 0);

	gather_entropy(seed, fd);
	br_ssl_engine_inject_entropy(&s->cc.eng, seed, sizeof(seed));

	if(!br_ssl_client_reset(&s->cc, host, 0))
	{
		err = br_ssl_engine_last_error(&s->cc.eng);
		set_error(describe(err), err);
		free(s);
		return -1;
	}

	br_sslio_init(&s->ioc, &s->cc.eng, sock_read, s, sock_write, s);

	// run the handshake now, so a failure is reported here and not on the first read
	if(br_sslio_flush(&s->ioc) < 0)
	{
		err = br_ssl_engine_last_error(&s->cc.eng);
		set_error(describe(err), err);
		free(s);
		return -1;
	}

	i = timed_get(fd, NULL); // a socket with a time limit keeps it for its data
	if(i > 0)
		s->timeout_ms = i;

	lock();
	for(i = 0; i < MAX_SESSIONS; i++)
	{
		if(!sessions[i])
		{
			sessions[i] = s;
			slot = i;
			break;
		}
	}
	unlock();

	if(slot < 0)
	{
		set_error("Too many secure connections open", 0);
		free(s);
		return -1;
	}
	return 0;
}

int wiitls_attach(int fd, const char *host, int timeout_ms)
{
	return attach(fd, host, timeout_ms, 0);
}

int wiitls_attach_verified(int fd, const char *host, int timeout_ms)
{
	return attach(fd, host, timeout_ms, 1);
}

int wiitls_is_tls(int fd)
{
	int r;
	lock();
	r = find(fd) != NULL;
	unlock();
	return r;
}

int wiitls_send(int fd, const void *buf, int len, unsigned int flags)
{
	tls_session *s;
	int err;

	s = acquire(fd);

	if(!s)
	{
		unsigned gen = 0, g2 = 0;
		int ms = timed_get(fd, &gen);
		if(ms > 0) // non-blocking socket with a time limit: send everything, waiting as needed
		{
			const unsigned char *p = (const unsigned char *)buf;
			int sent = 0, r;
			unsigned start = now_ms();
			while(sent < len)
			{
				r = PLAT_SEND(fd, p + sent, len - sent);
				if(r > 0)
				{
					sent += r;
					start = now_ms();
					continue;
				}
				if((r == 0 || PLAT_WOULDBLOCK(r)) && now_ms() - start < (unsigned)ms && !wiitls_player_stopping()
					&& timed_get(fd, &g2) > 0 && g2 == gen)
				{
					usleep(5000);
					continue;
				}
				return sent > 0 ? sent : -1;
			}
			return sent;
		}
#ifdef GEKKO
		return net_send(fd, buf, len, flags);
#else
		return plat_ret((int)send(fd, buf, len, flags));
#endif
	}

	if(len <= 0)
	{
		release(s);
		return 0;
	}

	if(br_sslio_write_all(&s->ioc, buf, (size_t)len) < 0 || br_sslio_flush(&s->ioc) < 0)
	{
		err = br_ssl_engine_last_error(&s->cc.eng);
		if(!s->dead)
			set_error(describe(err), err);
		release(s);
		return -1;
	}
	release(s);
	return len;
}

int wiitls_recv(int fd, void *buf, int len, unsigned int flags)
{
	tls_session *s;
	int r, err;

	if(fd < 0)
		return -1;
	s = acquire(fd);

	if(!s)
	{
		unsigned gen = 0, g2 = 0;
		int ms = timed_get(fd, &gen);
		if(ms > 0) // non-blocking socket with a time limit: wait for data, but not for ever
		{
			unsigned start = now_ms();
			for(;;)
			{
				r = PLAT_RECV(fd, buf, len);
				if(!PLAT_WOULDBLOCK(r))
				{
					if(r > 0)
						stat_player_bytes += r;
					stat_wait_ms += now_ms() - start;
					return r;
				}
				if(now_ms() - start >= (unsigned)ms)
				{
					stat_wait_ms += now_ms() - start;
					stat_timeouts++;
					set_error("The server stopped sending data", 0);
					return -1;
				}
				if(timed_get(fd, &g2) <= 0 || g2 != gen)
					return -1; // closed by another thread while waiting
				if(wiitls_player_stopping())
					return -1; // (only the player's connections have a time limit)
				usleep(10000);
			}
		}
#ifdef GEKKO
		return net_recv(fd, buf, len, flags);
#else
		return plat_ret((int)recv(fd, buf, len, flags));
#endif
	}

	if(len <= 0)
	{
		release(s);
		return 0;
	}

	{
		unsigned start = now_ms();
		int player = timed_get(fd, NULL) > 0; // the player's sockets have a time limit set
		r = br_sslio_read(&s->ioc, buf, (size_t)len);
		if(player)
			stat_wait_ms += now_ms() - start; // includes decrypting, which is small next to waiting
		if(r > 0)
		{
			if(player)
				stat_player_bytes += r;
			else
				stat_other_bytes += r;
			release(s);
			return r;
		}
	}

	// The engine has stopped. A server that simply closes the connection at
	// the end of a file shows up as BR_ERR_IO; treat that as the end of data.
	err = br_ssl_engine_last_error(&s->cc.eng);
	if(s->dead || err == BR_ERR_OK || err == BR_ERR_IO)
		r = 0;
	else
	{
		set_error(describe(err), err);
		r = -1;
	}
	release(s);
	return r;
}

int wiitls_close(int fd)
{
	// no close_notify exchange: it would wait on the server
	tls_session *s = take(fd);
	int r;
	timed_drop(fd);
	r = PLAT_CLOSE(fd); // also wakes up a thread blocked in recv on this socket
	free(s);
	return r;
}

int wiitls_socket(int domain, int type, int protocol)
{
	int fd = PLAT_SOCKET(domain, type, protocol);
	if(fd >= 0)
	{
		tls_session *s = take(fd);
		free(s);
		timed_drop(fd); // a new socket: forget a time limit left by an old one with this number
	}
	return fd;
}

const char *wiitls_last_error(void)
{
	return last_error;
}

void wiitls_clear_error(void)
{
	last_error[0] = 0;
}

int wiitls_is_http_url(const char *url)
{
	return url && (strncasecmp(url, "http://", 7) == 0 || strncasecmp(url, "https://", 8) == 0);
}

int wiitls_is_https_url(const char *url)
{
	return url && strncasecmp(url, "https://", 8) == 0;
}
