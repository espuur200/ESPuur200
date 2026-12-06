/* Currency rates from the net (fx.h). */
#include "e200/fx.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/net.h"

/* ---- Reading the rates -------------------------------------------------------- */

/* The value of attribute `name` (name='x' or name="x") from p on, before
 * `end`, into out. */
static bool attr(const char *p, const char *end, const char *name, char *out, size_t cap)
{
    size_t n = strlen(name);
    for (const char *q = p; q + n + 2 < end; q++) {
        if (strncmp(q, name, n) != 0 || q[n] != '=' || (q[n + 1] != '\'' && q[n + 1] != '"'))
            continue;
        if (q > p && q[-1] != ' ' && q[-1] != '\t' && q[-1] != '\n') continue;
        char quote = q[n + 1];
        const char *v = q + n + 2, *e = memchr(v, quote, (size_t)(end - v));
        if (!e || (size_t)(e - v) >= cap) return false;
        memcpy(out, v, (size_t)(e - v));
        out[e - v] = '\0';
        return true;
    }
    return false;
}

static bool is_date(const char *s)
{
    for (int i = 0; i < 10; i++) {
        bool dash = i == 4 || i == 7;
        if (dash ? s[i] != '-' : s[i] < '0' || s[i] > '9') return false;
    }
    return s[10] == '\0';
}

static bool is_code(const char *s)
{
    for (int i = 0; i < 3; i++)
        if (s[i] < 'A' || s[i] > 'Z') return false;
    return s[3] == '\0';
}

bool e200_fx_parse(const char *text, size_t len, e200_fx_table *out)
{
    e200_fx_table t;
    memset(&t, 0, sizeof t);
    const char *end = text + len;
    snprintf(t.r[0].code, sizeof t.r[0].code, "EUR");
    t.r[0].per_eur = e200_dec_from_int(1);
    t.n = 1;
    bool rates = false;
    for (const char *p = text; p < end && (p = memchr(p, '<', (size_t)(end - p))) != NULL; p++) {
        const char *close = memchr(p, '>', (size_t)(end - p));
        if (!close) break;
        if (strncmp(p, "<Cube", 5) != 0 || (p[5] != ' ' && p[5] != '\t' && p[5] != '\n')) continue;
        char v[40], code[8];
        if (attr(p + 5, close, "time", v, sizeof v)) {
            if (!is_date(v)) return false;
            memcpy(t.date, v, sizeof t.date);
        } else if (attr(p + 5, close, "currency", code, sizeof code)) {
            e200_dec r;
            if (!is_code(code) || !attr(p + 5, close, "rate", v, sizeof v) ||
                e200_dec_failed(e200_dec_parse(v, &r)) || r.neg || e200_dec_is_zero(r))
                return false;
            if (t.n < E200_FX_RATES_MAX && strcmp(code, "EUR") != 0) {
                memcpy(t.r[t.n].code, code, 4);
                t.r[t.n].per_eur = r;
                t.n++;
            }
            rates = true;
        }
    }
    if (!t.date[0] || !rates) return false;
    *out = t;
    return true;
}

/* The euro area's former currencies, fixed to the euro for good. */
static const struct {
    const char *code, *per_eur;
} legacy[] = {
    {"ATS", "13.7603"}, {"BEF", "40.3399"}, {"DEM", "1.95583"}, {"ESP", "166.386"},
    {"FIM", "5.94573"}, {"FRF", "6.55957"}, {"GRD", "340.75"},  {"IEP", "0.787564"},
    {"ITL", "1936.27"}, {"LUF", "40.3399"}, {"NLG", "2.20371"}, {"PTE", "200.482"},
};

bool e200_fx_per_eur(const e200_fx_table *t, const char *code, e200_dec *out)
{
    for (int i = 0; t && i < t->n; i++)
        if (strcmp(t->r[i].code, code) == 0) {
            *out = t->r[i].per_eur;
            return true;
        }
    for (size_t i = 0; i < sizeof legacy / sizeof legacy[0]; i++)
        if (strcmp(legacy[i].code, code) == 0) return !e200_dec_failed(e200_dec_parse(legacy[i].per_eur, out));
    if (strcmp(code, "EUR") == 0) {
        *out = e200_dec_from_int(1);
        return true;
    }
    return false;
}

/* ---- Fetching ------------------------------------------------------------------ */

#define FX_BODY_MAX (64 * 1024)
#define FX_TIMEOUT_MS 15000
/* The worker's stack in bytes, or 0 for the platform's default. The
 * device sets it: the ECB's handshake (ECDHE-ECDSA) took 6.5 KB of the
 * 8 KB default on the CoreS3-SE. */
#ifndef E200_FX_STACK
#define E200_FX_STACK 0
#endif

struct e200_fx {
    pthread_mutex_t lock;
    char url[512];
    int state;     /* 0 running, 1 done, -1 failed */
    bool released; /* the caller let it go */
    e200_fx_table table;
    char why[64];
};

/* The first n letters of a and b alike, case aside (0 when so). */
static int strncasecmp_portable(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y || !x) return x - y;
    }
    return 0;
}

/* One GET: the body into buf (NUL-ended), or false with `why`. A redirect
 * gives its Location in `loc`. */
static bool get(const char *url, char *buf, size_t cap, size_t *len, char *loc, size_t loc_cap,
                char *why, size_t why_cap)
{
    e200_url u;
    loc[0] = '\0';
    if (!e200_url_parse(url, &u)) {
        snprintf(why, why_cap, "not an http(s) URL");
        return false;
    }
    e200_net_conn *c = e200_net_open(&u, FX_TIMEOUT_MS);
    if (!c) {
        snprintf(why, why_cap, "no connection");
        return false;
    }
    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ESPuur200\r\nAccept: */*\r\n"
                     "Connection: close\r\n\r\n",
                     u.path, u.host);
    if (n < 0 || (size_t)n >= sizeof req || !e200_net_write(c, req, (size_t)n, FX_TIMEOUT_MS)) {
        e200_net_close(c);
        snprintf(why, why_cap, "no connection");
        return false;
    }
    size_t got = 0;
    for (;;) {
        if (got + 1 >= cap) break; /* too long: what came is judged */
        int r = e200_net_read(c, buf + got, cap - 1 - got, FX_TIMEOUT_MS);
        if (r < 0) break; /* closed: the end */
        if (r == 0) {
            e200_net_close(c);
            snprintf(why, why_cap, "no answer");
            return false;
        }
        got += (size_t)r;
    }
    e200_net_close(c);
    buf[got] = '\0';
    /* The status line and headers. */
    char *body = strstr(buf, "\r\n\r\n");
    int status = 0;
    if (!body || sscanf(buf, "HTTP/%*s %d", &status) != 1) {
        snprintf(why, why_cap, "not HTTP");
        return false;
    }
    *body = '\0';
    body += 4;
    bool chunked = false;
    for (char *h = strstr(buf, "\r\n"); h && *h; h = strstr(h + 2, "\r\n")) {
        char *line = h + 2;
        if (!strncasecmp_portable(line, "Location:", 9)) {
            const char *v = line + 9;
            while (*v == ' ') v++;
            size_t k = strcspn(v, "\r\n");
            if (k < loc_cap) {
                memcpy(loc, v, k);
                loc[k] = '\0';
            }
        } else if (!strncasecmp_portable(line, "Transfer-Encoding:", 18) && strstr(line, "chunked")) {
            chunked = true;
        }
    }
    if (status >= 300 && status < 400 && loc[0]) return false;
    if (status != 200) {
        snprintf(why, why_cap, "HTTP %d", status);
        return false;
    }
    /* The body, put together from its chunks. */
    size_t blen = got - (size_t)(body - buf);
    if (chunked) {
        char *src = body, *dst = buf, *stop = body + blen;
        for (;;) {
            unsigned long size = strtoul(src, &src, 16);
            char *crlf = strstr(src, "\r\n");
            if (!crlf || size == 0) break;
            src = crlf + 2;
            if (src + size > stop) size = (unsigned long)(stop - src);
            memmove(dst, src, size);
            dst += size;
            src += size + 2;
            if (src >= stop) break;
        }
        *len = (size_t)(dst - buf);
    } else {
        memmove(buf, body, blen);
        *len = blen;
    }
    buf[*len] = '\0';
    return true;
}

static void *worker(void *arg)
{
    e200_fx *f = arg;
    char *buf = malloc(FX_BODY_MAX + 1);
    char loc[512], why[64] = "no memory", url[512];
    e200_fx_table t;
    bool ok = false;
    snprintf(url, sizeof url, "%s", f->url);
    size_t len = 0;
    for (int hop = 0; buf && hop < 2; hop++) {
        if (get(url, buf, FX_BODY_MAX + 1, &len, loc, sizeof loc, why, sizeof why)) {
            ok = e200_fx_parse(buf, len, &t);
            if (!ok) snprintf(why, sizeof why, "not rates");
            break;
        }
        if (!loc[0]) break;
        snprintf(url, sizeof url, "%s", loc); /* one redirect */
        snprintf(why, sizeof why, "redirected too often");
    }
    free(buf);
    pthread_mutex_lock(&f->lock);
    if (ok) f->table = t;
    else snprintf(f->why, sizeof f->why, "%s", why);
    f->state = ok ? 1 : -1;
    bool gone = f->released;
    pthread_mutex_unlock(&f->lock);
    if (gone) {
        pthread_mutex_destroy(&f->lock);
        free(f);
    }
    return NULL;
}

e200_fx *e200_fx_start(const char *url)
{
    e200_url u;
    if (!url || !e200_url_parse(url, &u)) return NULL;
    e200_fx *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    snprintf(f->url, sizeof f->url, "%s", url);
    pthread_mutex_init(&f->lock, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_FX_STACK > 0) pthread_attr_setstacksize(&attr, E200_FX_STACK);
    pthread_t th;
    int rc = pthread_create(&th, &attr, worker, f);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_destroy(&f->lock);
        free(f);
        return NULL;
    }
    pthread_detach(th);
    return f;
}

int e200_fx_poll(e200_fx *f, e200_fx_table *out, char *why, size_t cap)
{
    pthread_mutex_lock(&f->lock);
    int s = f->state;
    if (s == 1 && out) *out = f->table;
    if (s == -1 && why) snprintf(why, cap, "%s", f->why);
    pthread_mutex_unlock(&f->lock);
    return s;
}

void e200_fx_free(e200_fx *f)
{
    if (!f) return;
    pthread_mutex_lock(&f->lock);
    bool ended = f->state != 0;
    f->released = true;
    pthread_mutex_unlock(&f->lock);
    if (ended) {
        pthread_mutex_destroy(&f->lock);
        free(f);
    }
}
