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
