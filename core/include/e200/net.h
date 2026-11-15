/* A byte stream to a server: plain TCP on BSD sockets, or TLS when the
 * target supplies it.
 *
 * TLS is the one part of networking that the C library and sockets do not
 * provide, so it comes from the hardware layer as a table of functions
 * (e200_tls_ops in hal.h). This module makes the TCP connection itself and
 * hands the socket to the target for the handshake. Without a TLS provider,
 * https URLs cannot be opened.
 *
 * Every call blocks for at most the given time, so this is meant for a
 * worker thread and not for the main loop. */
#ifndef E200_NET_H
#define E200_NET_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool tls;       /* https */
    char host[128];
    char port[8];
    char path[256]; /* starts with '/' */
} e200_url;

/* Split an http:// or https:// URL. Returns false if it is anything else
 * or a part does not fit. */
bool e200_url_parse(const char *url, e200_url *out);

/* The TLS implementation for https URLs, or NULL for none. Set once at
 * start, before any connection is opened. */
void e200_net_set_tls(const e200_tls_ops *ops);

/* Open a TCP connection and return the socket, set non-blocking, or -1 on
 * failure. The caller closes it. */
int e200_net_connect_tcp(const char *host, const char *port, int timeout_ms);

typedef struct e200_net_conn e200_net_conn;

/* Connect to the host of `url`. Returns NULL on failure. */
e200_net_conn *e200_net_open(const e200_url *url, int timeout_ms);

/* Read up to cap bytes. Returns the number read, 0 if nothing arrived in
 * time, or -1 if the connection is closed or broken. */
int e200_net_read(e200_net_conn *c, void *buf, size_t cap, int timeout_ms);

/* Write all n bytes. Returns false if the connection broke. */
bool e200_net_write(e200_net_conn *c, const void *buf, size_t n, int timeout_ms);

void e200_net_close(e200_net_conn *c);

#ifdef __cplusplus
}
#endif

#endif
