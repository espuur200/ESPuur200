/* TLS for the simulator, on OpenSSL. Built only when OpenSSL is found;
 * without it the simulator has no https and completion cannot reach
 * OpenRouter. */
#define _POSIX_C_SOURCE 200809L

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <stdlib.h>
#include <time.h>

#include "sim.h"

typedef struct {
    SSL *ssl;
    int fd;
} session;

static SSL_CTX *ctx;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* After OpenSSL asked to wait for the socket: wait, at most until the
 * deadline. Returns false if the time is up or the error is a real one. */
static bool wait_for(const session *s, int ssl_error, long long deadline)
{
    short events;
    if (ssl_error == SSL_ERROR_WANT_READ)
        events = POLLIN;
    else if (ssl_error == SSL_ERROR_WANT_WRITE)
        events = POLLOUT;
    else
        return false;
    long long left = deadline - now_ms();
    if (left <= 0) return false;
    struct pollfd p = {s->fd, events, 0};
    return poll(&p, 1, (int)left) > 0;
}

static void tls_stop(void *session_ptr)
{
    session *s = session_ptr;
    if (!s) return;
    if (s->ssl) {
        SSL_shutdown(s->ssl); /* one attempt; the socket is closed next */
        SSL_free(s->ssl);
    }
    free(s);
}

static void *tls_start(int fd, const char *host, int timeout_ms)
{
    if (!ctx) {
        /* Called from the one network thread, so no lock is needed. */
        ctx = SSL_CTX_new(TLS_client_method());
        if (!ctx) return NULL;
        SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
        if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
            SSL_CTX_free(ctx);
            ctx = NULL;
            return NULL;
        }
    }
    session *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->fd = fd;
    s->ssl = SSL_new(ctx);
    /* The certificate must be valid and must be for this host. */
    if (!s->ssl || SSL_set_fd(s->ssl, fd) != 1 || SSL_set_tlsext_host_name(s->ssl, host) != 1 ||
        SSL_set1_host(s->ssl, host) != 1) {
        tls_stop(s);
        return NULL;
    }
    long long deadline = now_ms() + timeout_ms;
    for (;;) {
        int rc = SSL_connect(s->ssl);
        if (rc == 1) return s;
        if (!wait_for(s, SSL_get_error(s->ssl, rc), deadline)) break;
    }
    ERR_clear_error();
    SSL_free(s->ssl); /* no shutdown: the handshake did not finish */
    free(s);
    return NULL;
}

static int tls_read(void *session_ptr, void *buf, size_t cap, int timeout_ms)
{
    session *s = session_ptr;
    long long deadline = now_ms() + timeout_ms;
    for (;;) {
        int n = SSL_read(s->ssl, buf, cap > 16384 ? 16384 : (int)cap);
        if (n > 0) return n;
        int err = SSL_get_error(s->ssl, n);
        if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
            ERR_clear_error();
            return -1;
        }
        if (!wait_for(s, err, deadline)) return 0;
    }
}

static bool tls_write(void *session_ptr, const void *buf, size_t n, int timeout_ms)
{
    session *s = session_ptr;
    const char *p = buf;
    long long deadline = now_ms() + timeout_ms;
    while (n > 0) {
        int sent = SSL_write(s->ssl, p, n > 16384 ? 16384 : (int)n);
        if (sent > 0) {
            p += sent;
            n -= (size_t)sent;
        } else if (!wait_for(s, SSL_get_error(s->ssl, sent), deadline)) {
            ERR_clear_error();
            return false;
        }
    }
    return true;
}

const e200_tls_ops *sim_tls(void)
{
    static const e200_tls_ops ops = {tls_start, tls_read, tls_write, tls_stop};
    return &ops;
}
