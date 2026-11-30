/* Sending captures to the Hub (upload.h). */
#include "e200/upload.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/net.h"

#define UPLOAD_TIMEOUT_MS 15000
/* The worker's stack in bytes, or 0 for the platform's default. The device
 * sets it, for a Hub reached over https. */
#ifndef E200_UPLOAD_STACK
#define E200_UPLOAD_STACK 0
#endif

struct e200_upload {
    pthread_mutex_t lock;
    e200_capture_store store;
    e200_url url;
    char key[256];
    char ids[E200_UPLOAD_MAX][E200_CAPTURE_ID_SIZE];
    int n;
    bool ended, released, quit;
    e200_upload_result result;
};

int e200_upload_verdict(int http_status)
{
    switch (http_status) {
    case 200:
    case 201: return 1;
    case 400:
    case 409:
    case 413:
    case 422: return 2;
    default: return 0;
    }
}

/* The whole file, or NULL. */
static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 1024, n = 0;
    char *buf = malloc(cap);
    while (buf) {
        if (n == cap) {
            if (cap >= E200_CAPTURE_TEXT_MAX * 7) { /* escaped text, worst case */
                free(buf);
                buf = NULL;
                break;
            }
            char *p = realloc(buf, cap * 2);
            if (!p) {
                free(buf);
                buf = NULL;
                break;
            }
            buf = p;
            cap *= 2;
        }
        size_t r = fread(buf + n, 1, cap - n, f);
        if (r == 0) break;
        n += r;
    }
    if (buf && ferror(f)) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    *len = n;
    return buf;
}

/* One PUT; the answer's status, or 0 with `why` when none came. */
/* One PUT to BASE/v1/captures/ID plus `suffix`, its body either `body`
 * or, when `file` is given, `len` bytes read from it. The answer's status,
 * or 0 with `why` when none came. */
static int put_one(e200_upload *u, const char *id, const char *suffix, const char *ctype,
                   const char *body, FILE *file, uint64_t len, char *why, size_t why_cap)
{
    /* The URL's path is the Hub's base: "/" or "/hub/". */
    char path[384];
    size_t base = strlen(u->url.path);
    while (base > 0 && u->url.path[base - 1] == '/') base--;
    snprintf(path, sizeof path, "%.*s/v1/captures/%s%s", (int)base, u->url.path, id, suffix);

    e200_net_conn *c = e200_net_open(&u->url, UPLOAD_TIMEOUT_MS);
    if (!c) {
        snprintf(why, why_cap, "no connection");
        return 0;
    }
    char head[1024];
    int n = snprintf(head, sizeof head,
                     "PUT %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ESP200\r\n"
                     "Authorization: Bearer %s\r\nContent-Type: %s\r\n"
                     "Content-Length: %llu\r\nConnection: close\r\n\r\n",
                     path, u->url.host, u->key, ctype, (unsigned long long)len);
    bool ok = n > 0 && (size_t)n < sizeof head &&
              e200_net_write(c, head, (size_t)n, UPLOAD_TIMEOUT_MS);
    memset(head, 0, sizeof head); /* it held the key */
    if (ok && !file) {
        ok = e200_net_write(c, body, (size_t)len, UPLOAD_TIMEOUT_MS);
    } else if (ok) {
        /* A file in pieces, so that a long recording needs no room for
         * itself in memory. */
        char *chunk = malloc(4096);
        uint64_t left = len;
        ok = chunk != NULL;
        while (ok && left > 0) {
            size_t want = left < 4096 ? (size_t)left : 4096;
            size_t r = fread(chunk, 1, want, file);
            ok = r == want && e200_net_write(c, chunk, r, UPLOAD_TIMEOUT_MS);
            left -= r;
        }
        free(chunk);
    }
    if (!ok) {
        e200_net_close(c);
        snprintf(why, why_cap, "no connection");
        return 0;
    }
    /* Only the status line matters. The Hub has stored the capture before
     * it answers, so the rest need not be read. */
    char resp[256];
    size_t got = 0;
    resp[0] = '\0';
    while (got + 1 < sizeof resp && !strstr(resp, "\r\n")) {
        int r = e200_net_read(c, resp + got, sizeof resp - 1 - got, UPLOAD_TIMEOUT_MS);
        if (r <= 0) break; /* closed, or nothing in time */
        got += (size_t)r;
        resp[got] = '\0';
    }
    e200_net_close(c);
    if (got == 0) {
        snprintf(why, why_cap, "no answer");
        return 0;
    }
    int status = 0;
    if (sscanf(resp, "HTTP/%*s %d", &status) != 1 || status < 100) {
        snprintf(why, why_cap, "not HTTP");
        return 0;
    }
    return status;
}

static void finish(e200_upload *u)
{
    pthread_mutex_lock(&u->lock);
    u->ended = true;
    bool gone = u->released;
    pthread_mutex_unlock(&u->lock);
    if (gone) {
        memset(u->key, 0, sizeof u->key);
        pthread_mutex_destroy(&u->lock);
        free(u);
    }
}

static void *worker(void *arg)
{
    e200_upload *u = arg;
    e200_upload_result r = {0};
    for (int i = 0; i < u->n; i++) {
        pthread_mutex_lock(&u->lock);
        bool quit = u->quit;
        pthread_mutex_unlock(&u->lock);
        if (quit) {
            r.stopped = true;
            snprintf(r.why, sizeof r.why, "stopped");
            break;
        }
        char path[E200_PATH_MAX];
        size_t len = 0;
        char *body = e200_capture_pending_path(&u->store, u->ids[i], path, sizeof path)
                         ? read_file(path, &len)
                         : NULL;
        if (!body) continue; /* gone meanwhile, or unreadable: next run */
        char why[48] = "";
        int status = 201;
        /* A voice memo's audio goes first: the Hub takes the capture only
         * once it has its audio. */
        char audio[E200_PATH_MAX];
        FILE *af = e200_capture_audio_path(&u->store, u->ids[i], audio, sizeof audio)
                       ? fopen(audio, "rb")
                       : NULL;
        if (af) {
            long alen = fseek(af, 0, SEEK_END) == 0 ? ftell(af) : -1;
            if (alen >= 0 && fseek(af, 0, SEEK_SET) == 0)
                status = put_one(u, u->ids[i], "/audio", "audio/wav", NULL, af, (uint64_t)alen, why,
                                 sizeof why);
            else
                status = 0;
            if (status == 0 && !why[0]) snprintf(why, sizeof why, "audio unreadable");
            fclose(af);
        }
        if (e200_upload_verdict(status) == 1)
            status = put_one(u, u->ids[i], "", "application/json", body, NULL, len, why,
                             sizeof why);
        free(body);
        r.http_status = status;
        int v = status ? e200_upload_verdict(status) : 0;
        if (v == 1 || v == 2) {
            if (e200_capture_done(&u->store, u->ids[i], v == 2)) {
                if (v == 1) r.sent++;
                else r.rejected++;
            }
            continue;
        }
        r.stopped = true;
        r.key_refused = status == 401 || status == 403;
        if (why[0]) snprintf(r.why, sizeof r.why, "%s", why);
        else if (r.key_refused) snprintf(r.why, sizeof r.why, "key refused");
        else snprintf(r.why, sizeof r.why, "HTTP %d", status);
        break;
    }
    pthread_mutex_lock(&u->lock);
    u->result = r;
    pthread_mutex_unlock(&u->lock);
    finish(u);
    return NULL;
}

e200_upload *e200_upload_start(const e200_capture_store *st, const char *hub_url,
                               const char *key, const char (*ids)[E200_CAPTURE_ID_SIZE], int n)
{
    e200_url url;
    if (!hub_url || !e200_url_parse(hub_url, &url)) return NULL;
    if (!key || strlen(key) >= sizeof ((e200_upload *)0)->key || strpbrk(key, "\r\n")) return NULL;
    e200_upload *u = calloc(1, sizeof *u);
    if (!u) return NULL;
    u->store = *st;
    u->url = url;
    snprintf(u->key, sizeof u->key, "%s", key);
    u->n = n < E200_UPLOAD_MAX ? (n > 0 ? n : 0) : E200_UPLOAD_MAX;
    for (int i = 0; i < u->n; i++) memcpy(u->ids[i], ids[i], E200_CAPTURE_ID_SIZE);
    pthread_mutex_init(&u->lock, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_UPLOAD_STACK > 0) pthread_attr_setstacksize(&attr, E200_UPLOAD_STACK);
    pthread_t th;
    int rc = pthread_create(&th, &attr, worker, u);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        memset(u->key, 0, sizeof u->key);
        pthread_mutex_destroy(&u->lock);
        free(u);
        return NULL;
    }
    pthread_detach(th);
    return u;
}

int e200_upload_poll(e200_upload *u, e200_upload_result *out)
{
    pthread_mutex_lock(&u->lock);
    bool ended = u->ended;
    if (ended && out) *out = u->result;
    pthread_mutex_unlock(&u->lock);
    return ended ? 1 : 0;
}

void e200_upload_free(e200_upload *u)
{
    if (!u) return;
    pthread_mutex_lock(&u->lock);
    bool ended = u->ended;
    u->released = true;
    u->quit = true;
    pthread_mutex_unlock(&u->lock);
    if (ended) {
        memset(u->key, 0, sizeof u->key);
        pthread_mutex_destroy(&u->lock);
        free(u);
    }
}
