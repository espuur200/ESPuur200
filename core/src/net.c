#define _POSIX_C_SOURCE 200809L

#include "e200/net.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h> /* not <poll.h>: ESP-IDF has only this one */
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

struct e200_net_conn {
    int fd;
    void *session; /* TLS session, or NULL for plain TCP */
};

static const e200_tls_ops *tls_ops;

void e200_net_set_tls(const e200_tls_ops *ops)
{
    tls_ops = ops;
}

bool e200_url_parse(const char *url, e200_url *out)
{
    memset(out, 0, sizeof *out);
    const char *p;
    if (strncmp(url, "https://", 8) == 0) {
        out->tls = true;
        p = url + 8;
    } else if (strncmp(url, "http://", 7) == 0) {
        p = url + 7;
    } else {
        return false;
    }
    size_t authority = strcspn(p, "/");
    const char *path = p + authority;
    const char *colon = memchr(p, ':', authority);
    size_t host_len = colon ? (size_t)(colon - p) : authority;
    if (host_len == 0 || host_len >= sizeof out->host) return false;
    memcpy(out->host, p, host_len);

    if (colon) {
        size_t port_len = authority - host_len - 1;
        if (port_len == 0 || port_len >= sizeof out->port) return false;
        for (size_t i = 0; i < port_len; i++)
            if (colon[1 + i] < '0' || colon[1 + i] > '9') return false;
        memcpy(out->port, colon + 1, port_len);
    } else {
        strcpy(out->port, out->tls ? "443" : "80");
    }

    if (*path == '\0') path = "/";
    if (strlen(path) >= sizeof out->path) return false;
    strcpy(out->path, path);
    return true;
}

/* Wait until fd can be read or written. Returns false on timeout. */
static bool wait_fd(int fd, short events, int timeout_ms)
{
    struct pollfd p = {fd, events, 0};
    int rc;
    do {
        rc = poll(&p, 1, timeout_ms);
    } while (rc < 0 && errno == EINTR);
    return rc > 0;
}

int e200_net_connect_tcp(const char *host, const char *port, int timeout_ms)
{
    struct addrinfo hints = {0}, *list = NULL;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &list) != 0) return -1;

    int fd = -1;
    for (struct addrinfo *a = list; a && fd < 0; a = a->ai_next) {
        int s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s < 0) continue;
        int flags = fcntl(s, F_GETFL, 0);
        bool ok = flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
        if (ok && connect(s, a->ai_addr, a->ai_addrlen) != 0) {
            ok = errno == EINPROGRESS && wait_fd(s, POLLOUT, timeout_ms);
            int err = 0;
            socklen_t len = sizeof err;
            if (ok) ok = getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0;
        }
        if (ok)
            fd = s;
        else
            close(s);
    }
    freeaddrinfo(list);
#ifdef SO_NOSIGPIPE
    if (fd >= 0) {
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    }
#endif
    return fd;
}

e200_net_conn *e200_net_open(const e200_url *url, int timeout_ms)
{
    if (url->tls && !tls_ops) return NULL;
    e200_net_conn *c = malloc(sizeof *c);
    if (!c) return NULL;
    c->session = NULL;
    c->fd = e200_net_connect_tcp(url->host, url->port, timeout_ms);
    if (c->fd < 0) {
        free(c);
        return NULL;
    }
    if (url->tls) {
        c->session = tls_ops->start(c->fd, url->host, timeout_ms);
        if (!c->session) {
            close(c->fd);
            free(c);
            return NULL;
        }
    }
    return c;
}

int e200_net_read(e200_net_conn *c, void *buf, size_t cap, int timeout_ms)
{
    if (c->session) return tls_ops->read(c->session, buf, cap, timeout_ms);
    if (!wait_fd(c->fd, POLLIN, timeout_ms)) return 0;
    ssize_t n = recv(c->fd, buf, cap, 0);
    if (n > 0) return (int)n;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 0;
    return -1;
}

bool e200_net_write(e200_net_conn *c, const void *buf, size_t n, int timeout_ms)
{
    if (c->session) return tls_ops->write(c->session, buf, n, timeout_ms);
    const char *p = buf;
    while (n > 0) {
        ssize_t sent = send(c->fd, p, n, SEND_FLAGS);
        if (sent > 0) {
            p += sent;
            n -= (size_t)sent;
        } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            if (!wait_fd(c->fd, POLLOUT, timeout_ms)) return false;
        } else {
            return false;
        }
    }
    return true;
}

void e200_net_close(e200_net_conn *c)
{
    if (!c) return;
    if (c->session) tls_ops->stop(c->session);
    close(c->fd);
    free(c);
}
