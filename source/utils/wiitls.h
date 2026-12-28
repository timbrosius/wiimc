/****************************************************************************
 * WiiMC (Tim's build)
 *
 * wiitls.h
 *
 * https support: TLS on top of the Wii's sockets, using BearSSL.
 *
 * A socket becomes a TLS socket with wiitls_attach(). After that, use
 * wiitls_send/wiitls_recv/wiitls_close on it; for any other socket these
 * functions pass straight through to net_send/net_recv/net_close, so they can
 * replace those calls everywhere.
 ***************************************************************************/

#ifndef _WIITLS_H_
#define _WIITLS_H_

#ifdef __cplusplus
extern "C" {
#endif

/* Runs the TLS handshake on a connected socket. host is sent as the server
 * name (SNI). timeout_ms limits waiting for data on non-blocking sockets.
 * Returns 0 on success, -1 on failure (see wiitls_last_error()). The socket
 * stays open on failure; the caller closes it. */
int wiitls_attach(int fd, const char *host, int timeout_ms);

/* Same, but the server's certificate is checked (trusted root, site name,
 * dates). Use for anything that sends a password. Needs the Wii's date set. */
int wiitls_attach_verified(int fd, const char *host, int timeout_ms);

/* 1 if fd is a TLS socket */
int wiitls_is_tls(int fd);

/* Drop-in replacements for net_send/net_recv/net_close. recv returns 0 at
 * end of data, -1 on error. */
int wiitls_send(int fd, const void *buf, int len, unsigned int flags);
int wiitls_recv(int fd, void *buf, int len, unsigned int flags);
int wiitls_close(int fd);

/* Replacement for net_socket(): forgets any stale TLS state for the new fd. */
int wiitls_socket(int domain, int type, int protocol);

/* Gives a connected socket (plain or TLS) a time limit: it becomes non-blocking,
 * and wiitls_send/wiitls_recv on it wait for the other side at most ms
 * milliseconds, then fail with -1 instead of waiting for ever.
 * Returns 0, or -1 if it could not be set up (the socket is then unchanged). */
int wiitls_set_timeout(int fd, int ms);

/* Looks up a host name (IPv4, network byte order). One lookup at a time, a few
 * tries, answers remembered for five minutes. Returns 0, or -1 if not found.
 * Use this instead of net_gethostbyname(), which is not safe to call from
 * two threads at once. */
int wiitls_resolve(const char *host, unsigned int *addr);
/* Forgets the remembered answer for host (call when connecting to it failed). */
void wiitls_resolve_forget(const char *host);

// Counters since start-up, for the stream log: bytes received by the player, bytes received
// over https by everything else, milliseconds the player waited for data, waits that timed out.
void wiitls_stats(unsigned *player_bytes, unsigned *other_bytes, unsigned *wait_ms, unsigned *timeouts);
// tim59: the player is being told to stop, or is closing a stream: its reads and connections end at once
extern volatile int wiitls_player_stop;
int wiitls_player_stopping(void);
int wiitls_timed_count(void); // player sockets open (or left over) right now

/* Short description of the last TLS failure, "" if none. */
const char *wiitls_last_error(void);
void wiitls_clear_error(void);

/* 1 if url starts with http:// or https:// (any case) */
int wiitls_is_http_url(const char *url);
/* 1 if url starts with https:// (any case) */
int wiitls_is_https_url(const char *url);

#ifdef __cplusplus
}
#endif

#endif
