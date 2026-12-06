#define _DEFAULT_SOURCE /* usleep */
/* Sending captures to the Hub (upload.h). */
#include "e200/upload.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
                     "PUT %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ESPuur200\r\n"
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
        /* A long recording's segments, in order, the same way. */
        for (int k = 0; k < 1000 && e200_upload_verdict(status) == 1; k++) {
            char seg[E200_PATH_MAX];
            FILE *sf = e200_capture_segment_path(&u->store, u->ids[i], k, seg, sizeof seg)
                           ? fopen(seg, "rb")
                           : NULL;
            if (!sf) break;
            long slen = fseek(sf, 0, SEEK_END) == 0 ? ftell(sf) : -1;
            char suffix[16];
            snprintf(suffix, sizeof suffix, "/audio/%03d", k);
            if (slen >= 0 && fseek(sf, 0, SEEK_SET) == 0)
                status = put_one(u, u->ids[i], suffix, "audio/ogg", NULL, sf, (uint64_t)slen, why,
                                 sizeof why);
            else
                status = 0;
            if (status == 0 && !why[0]) snprintf(why, sizeof why, "audio unreadable");
            fclose(sf);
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

/* ---- JSON strings ------------------------------------------------------------ */

static const char *ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

static int hex4(const char *p, const char *end)
{
    if (end - p < 4) return -1;
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

/* The string at p (just after its opening quote): its end (after the
 * closing quote), and when out is given its text unescaped into it (as
 * much room as the raw string has suffices). NULL when not a string. */
static const char *json_str(const char *p, const char *end, char *out, size_t *out_len)
{
    size_t o = 0;
    while (p < end && *p != '"') {
        char c = *p++;
        if (c != '\\') {
            if (out) out[o] = c;
            o++;
            continue;
        }
        if (p >= end) return NULL;
        c = *p++;
        uint32_t cp;
        switch (c) {
        case 'n': cp = '\n'; break;
        case 't': cp = '\t'; break;
        case 'r': cp = '\r'; break;
        case 'b': cp = '\b'; break;
        case 'f': cp = '\f'; break;
        case 'u': {
            int v = hex4(p, end);
            if (v < 0) return NULL;
            p += 4;
            cp = (uint32_t)v;
            if (cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                int lo = hex4(p + 2, end);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + ((uint32_t)lo - 0xDC00u);
                    p += 6;
                }
            }
            if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
            break;
        }
        default: cp = (unsigned char)c; break; /* " \ / */
        }
        char enc[4];
        int n = cp < 0x80 ? (enc[0] = (char)cp, 1)
                : cp < 0x800 ? (enc[0] = (char)(0xC0 | cp >> 6), enc[1] = (char)(0x80 | (cp & 0x3F)), 2)
                : cp < 0x10000 ? (enc[0] = (char)(0xE0 | cp >> 12),
                                  enc[1] = (char)(0x80 | ((cp >> 6) & 0x3F)),
                                  enc[2] = (char)(0x80 | (cp & 0x3F)), 3)
                               : (enc[0] = (char)(0xF0 | cp >> 18),
                                  enc[1] = (char)(0x80 | ((cp >> 12) & 0x3F)),
                                  enc[2] = (char)(0x80 | ((cp >> 6) & 0x3F)),
                                  enc[3] = (char)(0x80 | (cp & 0x3F)), 4);
        if (out) memcpy(out + o, enc, (size_t)n);
        o += (size_t)n;
    }
    if (p >= end) return NULL;
    if (out_len) *out_len = o;
    return p + 1;
}

/* Past one JSON value, or NULL. */
static const char *skip_value(const char *p, const char *end)
{
    p = ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return json_str(p + 1, end, NULL, NULL);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < end) {
            if (*p == '"') {
                p = json_str(p + 1, end, NULL, NULL);
                if (!p) return NULL;
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            if (*p == '}' || *p == ']') {
                if (--depth == 0) return p + 1;
            }
            p++;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

char *e200_json_string(const char *json, size_t len, const char *key)
{
    const char *p = json, *end = json + len;
    p = ws(p, end);
    if (p >= end || *p != '{') return NULL;
    p++;
    size_t klen = strlen(key);
    for (;;) {
        p = ws(p, end);
        if (p >= end || *p != '"') return NULL;
        const char *kstart = p + 1;
        const char *kend = json_str(kstart, end, NULL, NULL);
        if (!kend) return NULL;
        bool match = (size_t)(kend - 1 - kstart) == klen && memcmp(kstart, key, klen) == 0;
        p = ws(kend, end);
        if (p >= end || *p != ':') return NULL;
        p = ws(p + 1, end);
        if (match) {
            if (p >= end || *p != '"') return NULL;
            const char *s = p + 1;
            const char *e = json_str(s, end, NULL, NULL);
            if (!e) return NULL;
            char *out = malloc((size_t)(e - s) + 1);
            size_t n = 0;
            if (!out || !json_str(s, end, out, &n)) {
                free(out);
                return NULL;
            }
            out[n] = '\0';
            return out;
        }
        p = skip_value(p, end);
        if (!p) return NULL;
        p = ws(p, end);
        if (p < end && *p == ',') {
            p++;
            continue;
        }
        return NULL;
    }
}

/* ---- The transcript ------------------------------------------------------------- */

struct e200_transcript {
    pthread_mutex_t lock;
    e200_url url;
    char key[256];
    char id[E200_CAPTURE_ID_SIZE];
    uint32_t timeout_ms;
    int state; /* 0, 1, -1 */
    bool released;
    char *text;
    char why[48];
};

/* One GET: the status, and the body (malloc'd) for a 200. */
static int get_once(struct e200_transcript *t, char **body, char *why, size_t why_cap)
{
    char path[384];
    size_t base = strlen(t->url.path);
    while (base > 0 && t->url.path[base - 1] == '/') base--;
    snprintf(path, sizeof path, "%.*s/v1/captures/%s/transcript", (int)base, t->url.path, t->id);
    e200_net_conn *c = e200_net_open(&t->url, UPLOAD_TIMEOUT_MS);
    if (!c) {
        snprintf(why, why_cap, "no connection");
        return 0;
    }
    char head[768];
    int n = snprintf(head, sizeof head,
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ESPuur200\r\n"
                     "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                     path, t->url.host, t->key);
    bool ok = n > 0 && (size_t)n < sizeof head && e200_net_write(c, head, (size_t)n, UPLOAD_TIMEOUT_MS);
    memset(head, 0, sizeof head);
    size_t cap = 4096, got = 0;
    char *buf = ok ? malloc(cap) : NULL;
    while (buf) {
        if (got + 1 >= cap) {
            if (cap >= 256 * 1024) break; /* a long transcript is cut, not refused */
            char *p = realloc(buf, cap * 2);
            if (!p) break;
            buf = p;
            cap *= 2;
        }
        int r = e200_net_read(c, buf + got, cap - 1 - got, UPLOAD_TIMEOUT_MS);
        if (r <= 0) break;
        got += (size_t)r;
    }
    e200_net_close(c);
    int status = 0;
    if (buf) {
        buf[got] = '\0';
        if (sscanf(buf, "HTTP/%*s %d", &status) != 1) status = 0;
        char *b = strstr(buf, "\r\n\r\n");
        if (status == 200 && b) {
            memmove(buf, b + 4, got - (size_t)(b + 4 - buf) + 1);
            *body = buf;
            buf = NULL;
        }
    }
    free(buf);
    if (!status) snprintf(why, why_cap, "%s", ok ? "no answer" : "no connection");
    return status;
}

static void transcript_end(struct e200_transcript *t, int state, char *text, const char *why)
{
    pthread_mutex_lock(&t->lock);
    t->state = state;
    t->text = text;
    if (why) snprintf(t->why, sizeof t->why, "%s", why);
    bool gone = t->released;
    pthread_mutex_unlock(&t->lock);
    if (gone) {
        free(t->text);
        memset(t->key, 0, sizeof t->key);
        pthread_mutex_destroy(&t->lock);
        free(t);
    }
}

static void *transcript_worker(void *arg)
{
    struct e200_transcript *t = arg;
    uint64_t waited = 0;
    char why[48] = "no answer";
    for (;;) {
        pthread_mutex_lock(&t->lock);
        bool gone = t->released;
        pthread_mutex_unlock(&t->lock);
        if (gone) {
            transcript_end(t, -1, NULL, "stopped");
            return NULL;
        }
        char *body = NULL;
        int status = get_once(t, &body, why, sizeof why);
        if (status == 200) {
            char *text = body ? e200_json_string(body, strlen(body), "text") : NULL;
            free(body);
            transcript_end(t, text ? 1 : -1, text, text ? NULL : "no text in the answer");
            return NULL;
        }
        if (status != 0 && status != 202 && status != 404) {
            snprintf(why, sizeof why, status == 401 ? "key refused" : "HTTP %d", status);
            transcript_end(t, -1, NULL, why);
            return NULL;
        }
        if (status == 202) snprintf(why, sizeof why, "still transcribing");
        if (status == 404) snprintf(why, sizeof why, "not at the Hub");
        if (waited >= t->timeout_ms) {
            transcript_end(t, -1, NULL, why);
            return NULL;
        }
        usleep(1000 * 1000);
        waited += 1000;
    }
}

e200_transcript *e200_transcript_start(const char *hub_url, const char *key, const char *id,
                                       uint32_t timeout_ms)
{
    e200_url url;
    if (!hub_url || !e200_url_parse(hub_url, &url) || !e200_capture_id_valid(id)) return NULL;
    if (!key || strlen(key) >= sizeof ((struct e200_transcript *)0)->key || strpbrk(key, "\r\n"))
        return NULL;
    struct e200_transcript *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->url = url;
    snprintf(t->key, sizeof t->key, "%s", key);
    snprintf(t->id, sizeof t->id, "%s", id);
    t->timeout_ms = timeout_ms;
    pthread_mutex_init(&t->lock, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_UPLOAD_STACK > 0) pthread_attr_setstacksize(&attr, E200_UPLOAD_STACK);
    pthread_t th;
    int rc = pthread_create(&th, &attr, transcript_worker, t);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_destroy(&t->lock);
        free(t);
        return NULL;
    }
    pthread_detach(th);
    return t;
}

int e200_transcript_poll(e200_transcript *t, char **text, char *why, size_t why_cap)
{
    pthread_mutex_lock(&t->lock);
    int s = t->state;
    if (s == 1 && text) {
        *text = t->text;
        t->text = NULL;
    }
    if (s == -1 && why) snprintf(why, why_cap, "%s", t->why);
    pthread_mutex_unlock(&t->lock);
    return s;
}

void e200_transcript_free(e200_transcript *t)
{
    if (!t) return;
    pthread_mutex_lock(&t->lock);
    bool ended = t->state != 0;
    t->released = true;
    pthread_mutex_unlock(&t->lock);
    if (ended) {
        free(t->text);
        memset(t->key, 0, sizeof t->key);
        pthread_mutex_destroy(&t->lock);
        free(t);
    }
}
