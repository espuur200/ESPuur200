#define _DEFAULT_SOURCE /* usleep */
#include "e200/speech.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "e200/chat.h"
#include "e200/complete.h"
#include "e200/net.h"
#include "e200/utf8.h"

/* The sound that waits to be played: some 43 s at 24 kHz, or 11 s where
 * there is no room for that (PSRAM on the device). */
#define RING_BYTES       (2u * 1024 * 1024)
#define RING_BYTES_SMALL (512u * 1024)
/* Sound in hand before it starts, and before it goes on after it ran dry. */
#define START_MS 400
#define AGAIN_MS 1000
#define PLAY_SAMPLES 480

/* A piece's length, by how long it takes to say: about 65 ms a Latin
 * letter and 150 ms a kana or kanji. */
#define PIECE_MS     25000
#define PIECE_MIN_MS 8000
#define LATIN_MS     65
#define WIDE_MS      150

#define CONNECT_TIMEOUT_MS 10000
#define WRITE_TIMEOUT_MS   10000
#define ANSWER_TIMEOUT_MS  30000 /* without a byte */
#define READ_SLICE_MS      200
#define SPEAKER_WAIT_MS    1500 /* for the reading or tone before to end */
#define RETRY_PAUSE_MS     1000

/* Smaller than the pthread default of a desktop is no gain there. */
#ifndef E200_SPEECH_STACK
#define E200_SPEECH_STACK 0
#endif

void (*e200_speech_stack_hint)(bool slow);

static pthread_mutex_t live_lock = PTHREAD_MUTEX_INITIALIZER;
static int live;

static void live_add(int d)
{
    pthread_mutex_lock(&live_lock);
    live += d;
    pthread_mutex_unlock(&live_lock);
}

int e200_speech_live(void)
{
    pthread_mutex_lock(&live_lock);
    int n = live;
    pthread_mutex_unlock(&live_lock);
    return n;
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void sleep_ms(int ms)
{
    usleep((useconds_t)ms * 1000u);
}

/* ---- Volume -------------------------------------------------------------- */

int e200_volume_gain(int level)
{
    static const int gain[E200_VOLUME_MAX + 1] = {0,    519,  823,   1305,  2067, 3277,
                                                  5193, 8231, 13045, 20675, 32768};
    return gain[level < 0 ? 0 : level > E200_VOLUME_MAX ? E200_VOLUME_MAX : level];
}

void e200_volume_tone(int16_t *buf, size_t n, int rate, int level)
{
    /* A 660 Hz sine, by the two-term recurrence: s' = 2 cos(w) s - s''. */
    const double w = 2 * 3.14159265358979 * 660 / rate;
    const double w2 = w * w;
    const double cosw = 1 - w2 / 2 * (1 - w2 / 12 * (1 - w2 / 30));
    const double sinw = w * (1 - w2 / 6 * (1 - w2 / 20));
    const double peak = 0.5 * e200_volume_gain(level);
    const size_t fade = n / 4 ? n / 4 : 1;
    double before = -sinw, s = 0;
    for (size_t i = 0; i < n; i++) {
        size_t edge = i < n - 1 - i ? i : n - 1 - i;
        double f = edge < fade ? (double)edge / (double)fade : 1;
        buf[i] = (int16_t)(s * peak * f);
        double next = 2 * cosw * s - before;
        before = s;
        s = next;
    }
}

/* ---- The text as it is heard --------------------------------------------- */

static bool starts(const char *s, size_t n, const char *what)
{
    size_t k = strlen(what);
    return n >= k && memcmp(s, what, k) == 0;
}

static bool word_byte(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (unsigned char)c >= 0x80;
}

/* A line of nothing but three or more of one of - * _ = (a rule, or a
 * heading's underline). */
static bool is_rule(const char *s, size_t n)
{
    char mark = 0;
    int count = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == ' ' || s[i] == '\t' || s[i] == '\r') continue;
        if (!strchr("-*_=", s[i]) || (mark && s[i] != mark)) return false;
        mark = s[i];
        count++;
    }
    return count >= 3;
}

/* The marks that open a line: indentation, quotes, a heading, a list item
 * (a number stays, as it is worth hearing), a checkbox. */
static size_t line_marks(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '>')) i++;
    size_t h = i;
    while (h < n && s[h] == '#') h++;
    if (h > i && h < n && s[h] == ' ') return h + 1;
    if (i + 1 < n && strchr("-*+", s[i]) && s[i + 1] == ' ') i += 2;
    if (i + 3 < n && s[i] == '[' && strchr(" xX", s[i + 1]) && s[i + 2] == ']' && s[i + 3] == ' ')
        i += 4;
    return i;
}

static size_t find(const char *s, size_t n, size_t from, const char *what)
{
    size_t k = strlen(what);
    for (size_t i = from; i + k <= n; i++)
        if (memcmp(s + i, what, k) == 0) return i;
    return n;
}

static size_t plain_line(const char *s, size_t n, char *out)
{
    size_t o = 0;
    for (size_t i = line_marks(s, n); i < n;) {
        char c = s[i];
        if (c == '\\' && i + 1 < n && s[i + 1] > ' ' && !word_byte(s[i + 1])) {
            out[o++] = s[i + 1];
            i += 2;
            continue;
        }
        if (c == '`' || starts(s + i, n - i, "**") || starts(s + i, n - i, "__") ||
            starts(s + i, n - i, "~~")) {
            i += c == '`' ? 1 : 2;
            continue;
        }
        if (c == '*' || c == '_') {
            /* Emphasis is at the edge of a word; within one (a name such
             * as file_name) or alone (3 * 4) the mark is text. */
            bool before = i > 0 && word_byte(s[i - 1]);
            bool after = i + 1 < n && word_byte(s[i + 1]);
            bool space_before = i == 0 || s[i - 1] == ' ';
            bool space_after = i + 1 == n || s[i + 1] == ' ';
            if (!(before && after && c == '_') && !(space_before && space_after)) {
                i++;
                continue;
            }
        }
        if (starts(s + i, n - i, "[[") || starts(s + i, n - i, "![[")) {
            size_t from = i + (c == '!' ? 3 : 2), to = find(s, n, from, "]]");
            if (to < n) {
                size_t bar = find(s, to, from, "|");
                if (bar < to) from = bar + 1;
                memcpy(out + o, s + from, to - from);
                o += to - from;
                i = to + 2;
                continue;
            }
        }
        if (c == '[' || (c == '!' && i + 1 < n && s[i + 1] == '[')) {
            size_t from = i + (c == '!' ? 2 : 1), mid = find(s, n, from, "](");
            size_t end = mid < n ? find(s, n, mid, ")") : n;
            if (end < n) {
                memcpy(out + o, s + from, mid - from);
                o += mid - from;
                i = end + 1;
                continue;
            }
        }
        if (starts(s + i, n - i, "https://") || starts(s + i, n - i, "http://")) {
            i += s[i + 4] == 's' ? 8 : 7;
            while (i < n && (word_byte(s[i]) || s[i] == '.' || s[i] == '-') &&
                   (unsigned char)s[i] < 0x80)
                out[o++] = s[i++];
            while (i < n && s[i] > ' ' && (unsigned char)s[i] < 0x80 && !strchr(")>]\"", s[i])) i++;
            continue;
        }
        if (c == '|') c = ',';
        if (c == '\t') c = ' ';
        if ((unsigned char)c >= 0x20 && c != 0x7F) out[o++] = c;
        i++;
    }
    return o;
}

size_t e200_speech_plain(const char *text, size_t n, char *out)
{
    size_t o = 0;
    bool fence = false;
    for (size_t at = 0; at < n;) {
        const char *nl = memchr(text + at, '\n', n - at);
        size_t len = nl ? (size_t)(nl - text) - at : n - at;
        const char *s = text + at;
        size_t lead = 0;
        while (lead < len && (s[lead] == ' ' || s[lead] == '\t')) lead++;
        bool mark = starts(s + lead, len - lead, "```") || starts(s + lead, len - lead, "~~~");
        if (mark) fence = !fence;
        if (!mark && (fence || !is_rule(s, len))) o += plain_line(s, len, out + o);
        if (nl) out[o++] = '\n';
        at += len + (nl ? 1u : 0u);
    }
    while (o > 0 && (out[o - 1] == '\n' || out[o - 1] == ' ')) o--;
    out[o] = '\0';
    return o;
}

size_t e200_speech_piece(const char *text, size_t n)
{
    size_t para = 0, sentence = 0, pause = 0, at = 0;
    int ms = 0;
    while (at < n) {
        const char *next = text + at;
        uint32_t cp = e200_utf8_next(&next, text + n);
        size_t k = (size_t)(next - (text + at));
        ms += cp >= 0x2E80 ? WIDE_MS : LATIN_MS;
        if (ms > PIECE_MS && at > 0) break;
        at += k;
        bool enough = ms >= PIECE_MIN_MS;
        bool gap = at >= n || text[at] == ' ' || text[at] == '\n';
        if (cp == '\n') {
            if (enough) para = at;
            sentence = at;
        } else if (cp == 0x3002 || cp == 0xFF01 || cp == 0xFF1F || /* 。！？ */
                   ((cp == '.' || cp == '!' || cp == '?') && gap)) {
            sentence = at;
        } else if (cp == ' ' || cp == 0x3001 || cp == 0xFF0C) { /* 、， */
            pause = at;
        }
    }
    if (at >= n) return n;
    return para ? para : sentence ? sentence : pause ? pause : at;
}

static bool sayable(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (word_byte(s[i])) return true;
    return false;
}

/* ---- One reading --------------------------------------------------------- */

typedef struct {
    /* What to read; only read once the threads run. */
    const e200_speaker_ops *spk;
    e200_url url;
    char key[E200_SETTING_MAX], model[E200_SETTING_MAX], voice[64];
    char *text;
    size_t len;

    /* The network thread's own. */
    e200_net_conn *conn;
    char head[1024];
    char io[2048];
    size_t piece_bytes; /* sound the piece at hand gave */

    pthread_mutex_t lock;
    pthread_cond_t change;
    int refs; /* the reader's and the two threads' */
    uint8_t *ring;
    size_t cap, rd, held; /* bytes */
    int rate;
    bool stop;     /* asked to, or the speaker was taken away */
    bool all_here; /* the network thread has ended */
    bool playing, ended;
    char why[24]; /* "" for no failure */

    /* For the trace. */
    uint64_t t_start, t_first, t_sound;
    unsigned long bytes;
    int pieces, dry;
} job;

struct e200_reader {
    const e200_speaker_ops *spk;
    e200_url url;
    bool url_ok;
    char key[E200_SETTING_MAX], model[E200_SETTING_MAX], voice[64];
    job *j; /* the reading, or NULL */
};

static void release(job *j)
{
    pthread_mutex_lock(&j->lock);
    int left = --j->refs;
    pthread_mutex_unlock(&j->lock);
    if (left > 0) return;
    pthread_mutex_destroy(&j->lock);
    pthread_cond_destroy(&j->change);
    memset(j->key, 0, sizeof j->key);
    memset(j->head, 0, sizeof j->head);
    free(j->ring);
    free(j->text);
    free(j);
    live_add(-1);
}

static bool stopping(job *j)
{
    pthread_mutex_lock(&j->lock);
    bool s = j->stop;
    pthread_mutex_unlock(&j->lock);
    return s;
}

static void fail(job *j, const char *why)
{
    pthread_mutex_lock(&j->lock);
    if (!j->why[0]) snprintf(j->why, sizeof j->why, "%s", why);
    pthread_mutex_unlock(&j->lock);
}

/* Sound from the network into the ring, waiting for room: a server that
 * is ahead of the voice is held up by TCP. */
static void on_sound(void *ctx, const char *data, size_t n)
{
    job *j = ctx;
    pthread_mutex_lock(&j->lock);
    if (!j->t_first) j->t_first = now_ms();
    j->bytes += n;
    j->piece_bytes += n;
    while (n > 0 && !j->stop) {
        if (j->held == j->cap) {
            pthread_cond_wait(&j->change, &j->lock);
            continue;
        }
        size_t at = (j->rd + j->held) % j->cap;
        size_t k = j->cap - j->held;
        if (k > j->cap - at) k = j->cap - at;
        if (k > n) k = n;
        memcpy(j->ring + at, data, k);
        j->held += k;
        data += k;
        n -= k;
        pthread_cond_broadcast(&j->change);
    }
    pthread_mutex_unlock(&j->lock);
}

static size_t json_text(char *out, const char *s, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c < 0x20) {
            o += (size_t)sprintf(out + o, "\\u%04x", c);
        } else {
            out[o++] = (char)c;
        }
    }
    return o;
}

static char *make_body(const job *j, const char *text, size_t n)
{
    char *b = malloc(6 * (n + strlen(j->model) + strlen(j->voice)) + 128);
    if (!b) return NULL;
    size_t o = (size_t)sprintf(b, "{\"model\":\"");
    o += json_text(b + o, j->model, strlen(j->model));
    o += (size_t)sprintf(b + o, "\",\"voice\":\"");
    o += json_text(b + o, j->voice, strlen(j->voice));
    o += (size_t)sprintf(b + o, "\",\"response_format\":\"pcm\",\"input\":\"");
    o += json_text(b + o, text, n);
    sprintf(b + o, "\"}");
    return b;
}

static void drop_conn(job *j)
{
    if (j->conn) e200_net_close(j->conn);
    j->conn = NULL;
}

/* How a request ended: worth another try, or not. AGAIN carries the HTTP
 * status, when there was one, above its low four bits. */
enum { GOT = 0, AGAIN, GIVE_UP };

static int ask(job *j, const char *body)
{
    size_t body_len = strlen(body);
    bool default_port = strcmp(j->url.port, j->url.tls ? "443" : "80") == 0;
    int head_len = snprintf(j->head, sizeof j->head,
                            "POST %s HTTP/1.1\r\n"
                            "Host: %s%s%s\r\n"
                            "Authorization: Bearer %s\r\n"
                            "Content-Type: application/json\r\n"
                            "X-Title: ESPuur200\r\n"
                            "Content-Length: %lu\r\n\r\n",
                            j->url.path, j->url.host, default_port ? "" : ":",
                            default_port ? "" : j->url.port, j->key, (unsigned long)body_len);
    if (head_len < 0 || (size_t)head_len >= sizeof j->head) {
        fail(j, "Bad settings");
        return GIVE_UP;
    }
    if (!j->conn) j->conn = e200_net_open(&j->url, CONNECT_TIMEOUT_MS);
    if (!j->conn || !e200_net_write(j->conn, j->head, (size_t)head_len, WRITE_TIMEOUT_MS) ||
        !e200_net_write(j->conn, body, body_len, WRITE_TIMEOUT_MS)) {
        drop_conn(j);
        return AGAIN;
    }

    e200_stream st;
    e200_stream_init(&st, NULL, 0);
    st.on_raw = on_sound;
    st.event_ctx = j;
    j->piece_bytes = 0;
    uint64_t heard = now_ms();
    int result = AGAIN;
    for (;;) {
        int n = e200_net_read(j->conn, j->io, sizeof j->io, READ_SLICE_MS);
        if (stopping(j)) {
            drop_conn(j);
            result = GIVE_UP;
            break;
        }
        if (n == 0) {
            if (now_ms() - heard <= ANSWER_TIMEOUT_MS) continue;
            drop_conn(j);
            break;
        }
        if (n < 0) {
            drop_conn(j);
            if (st.until_close && st.http_status == 200) result = GOT;
            break;
        }
        e200_stream_status status = e200_stream_feed(&st, j->io, (size_t)n);
        heard = now_ms(); /* after the wait for room in the ring */
        if (st.audio_rate > 0 && st.http_status != 0) {
            pthread_mutex_lock(&j->lock);
            if (!j->rate) j->rate = st.audio_rate;
            pthread_mutex_unlock(&j->lock);
        }
        if (status == E200_STREAM_FAILED) {
            drop_conn(j);
            break;
        }
        if (status == E200_STREAM_DONE) {
            if (!st.keep_alive) drop_conn(j);
            result = GOT;
            break;
        }
    }
    int http = st.http_status;
    bool pcm = st.audio_pcm;
    e200_stream_free(&st);
    if (result != GIVE_UP && http != 200 && http != 0) {
        char why[24];
        if (http == 401) snprintf(why, sizeof why, "Key refused");
        else if (http == 402) snprintf(why, sizeof why, "No credit left");
        else snprintf(why, sizeof why, "Not read (%d)", http % 1000);
        if (http == 429 || http >= 500) return AGAIN + (http << 4);
        fail(j, why);
        return GIVE_UP;
    }
    if (result == GOT && !pcm) {
        fail(j, "Not PCM sound");
        return GIVE_UP;
    }
    if (result == GOT && j->piece_bytes == 0) return AGAIN + (200 << 4);
    return result;
}

static bool fetch_piece(job *j, const char *text, size_t n)
{
    char *body = make_body(j, text, n);
    if (!body) {
        fail(j, "Out of memory");
        return false;
    }
    int r, tries = 0;
    for (;;) {
        bool kept = j->conn != NULL;
        r = ask(j, body);
        /* Once part of it has been heard, starting over would say it
         * twice. */
        if ((r & 15) != AGAIN || j->piece_bytes > 0 || stopping(j)) break;
        /* A kept connection that the server had closed costs no try. */
        if (kept && !j->conn && !(r >> 4)) continue;
        if (tries++) break;
        for (int i = 0; i < RETRY_PAUSE_MS / 100 && !stopping(j); i++) sleep_ms(100);
    }
    free(body);
    if (r == GOT) return true;
    if (r >> 4 == 200) {
        fail(j, "No sound came");
    } else if (r >> 4) {
        char why[24];
        snprintf(why, sizeof why, "Not read (%d)", (r >> 4) % 1000);
        fail(j, why);
    } else if (!stopping(j)) {
        fail(j, j->piece_bytes ? "Broke off" : "No connection");
    }
    return false;
}

static void trace(const char *who)
{
#ifdef E200_SPEECH_TRACE
    char extra[96] = "";
    if (e200_chat_trace_extra) e200_chat_trace_extra(extra, sizeof extra);
    fprintf(stderr, "[e200-speech %s ended; %s]\n", who, extra);
#else
    (void)who;
#endif
}

static void *net_thread(void *arg)
{
    job *j = arg;
    for (size_t at = 0; at < j->len && !stopping(j);) {
        size_t n = e200_speech_piece(j->text + at, j->len - at);
        if (sayable(j->text + at, n)) {
            pthread_mutex_lock(&j->lock);
            j->pieces++;
            pthread_mutex_unlock(&j->lock);
            if (!fetch_piece(j, j->text + at, n)) break;
            /* Whole samples only, or the next piece would be noise. */
            if (j->piece_bytes % 2) on_sound(j, "", 1);
        }
        at += n;
    }
    drop_conn(j);
    trace("network");
    pthread_mutex_lock(&j->lock);
    j->all_here = true;
    pthread_cond_broadcast(&j->change);
    pthread_mutex_unlock(&j->lock);
    release(j);
    return NULL;
}

/* Wait until `ms` of sound is in hand, or all there will be. False when
 * nothing is left to play. */
static bool wait_sound(job *j, int ms)
{
    pthread_mutex_lock(&j->lock);
    for (;;) {
        size_t want = (size_t)(j->rate ? j->rate : 24000) * 2u * (size_t)ms / 1000u;
        if (want > j->cap / 2) want = j->cap / 2;
        if (j->stop || j->all_here || j->held >= want) break;
        pthread_cond_wait(&j->change, &j->lock);
    }
    bool some = !j->stop && j->held >= 2;
    pthread_mutex_unlock(&j->lock);
    return some;
}

/* Play until the sound ends, breaks off or is stopped. */
static void play(job *j)
{
    int16_t buf[PLAY_SAMPLES];
    if (!wait_sound(j, START_MS)) return;
    pthread_mutex_lock(&j->lock);
    int rate = j->rate ? j->rate : 24000;
    pthread_mutex_unlock(&j->lock);
    uint64_t until = now_ms() + SPEAKER_WAIT_MS;
    while (!j->spk->start(rate)) {
        if (stopping(j)) return;
        if (now_ms() > until) {
            fail(j, "Speaker busy");
            return;
        }
        sleep_ms(50);
    }
    pthread_mutex_lock(&j->lock);
    j->playing = true;
    j->t_sound = now_ms();
    bool stopped = j->stop;
    while (!stopped) {
        if (j->held < 2) {
            if (j->all_here) break;
            j->playing = false;
            j->dry++;
            pthread_mutex_unlock(&j->lock);
            bool more = wait_sound(j, AGAIN_MS);
            pthread_mutex_lock(&j->lock);
            if (!more) break;
            j->playing = true;
            continue;
        }
        size_t k = sizeof buf;
        if (k > j->held) k = j->held & ~(size_t)1;
        if (k > j->cap - j->rd) k = j->cap - j->rd;
        memcpy(buf, j->ring + j->rd, k);
        j->rd = (j->rd + k) % j->cap;
        j->held -= k;
        pthread_cond_broadcast(&j->change);
        pthread_mutex_unlock(&j->lock);
        bool taken = false;
        for (size_t done = 0; done < k / 2;) {
            int w = j->spk->write(buf + done, k / 2 - done, 100);
            if (w < 0) {
                taken = true; /* the microphone has it now */
                break;
            }
            done += (size_t)w;
            if (stopping(j)) break;
        }
        pthread_mutex_lock(&j->lock);
        if (taken) j->stop = true;
        stopped = j->stop;
    }
    pthread_mutex_unlock(&j->lock);
    j->spk->stop(!stopped);
}

static void *play_thread(void *arg)
{
    job *j = arg;
    play(j);
    pthread_mutex_lock(&j->lock);
    j->playing = false;
#ifdef E200_SPEECH_TRACE
    bool whole = j->all_here && !j->stop;
#endif
    /* Nothing plays any more: whatever still comes is not wanted. */
    j->stop = true;
    pthread_cond_broadcast(&j->change);
    j->ended = true;
#ifdef E200_SPEECH_TRACE
    /* Never the text or the key. */
    fprintf(stderr,
            "[e200-speech %d pieces of %lu bytes, %lu B of sound at %d Hz; first byte %ld ms, "
            "sound %ld ms, end %lu ms; ran dry %d times; %s]\n",
            j->pieces, (unsigned long)j->len, j->bytes, j->rate,
            j->t_first ? (long)(j->t_first - j->t_start) : -1L,
            j->t_sound ? (long)(j->t_sound - j->t_start) : -1L,
            (unsigned long)(now_ms() - j->t_start), j->dry,
            j->why[0] ? j->why : whole ? "whole" : "stopped");
#endif
    pthread_mutex_unlock(&j->lock);
    trace("player");
    release(j);
    return NULL;
}

/* ---- The reader ---------------------------------------------------------- */

e200_reader *e200_reader_new(const e200_settings *s, const e200_speaker_ops *spk)
{
    if (!spk) return NULL;
    e200_reader *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->spk = spk;
    r->url_ok = e200_url_parse(s->tts_url, &r->url);
    snprintf(r->key, sizeof r->key, "%s", s->api_key);
    snprintf(r->model, sizeof r->model, "%s", s->tts_model);
    snprintf(r->voice, sizeof r->voice, "%s", s->tts_voice);
    return r;
}

void e200_reader_stop(e200_reader *r)
{
    if (!r || !r->j) return;
    job *j = r->j;
    r->j = NULL;
    pthread_mutex_lock(&j->lock);
    j->stop = true;
    pthread_cond_broadcast(&j->change);
    pthread_mutex_unlock(&j->lock);
    release(j);
}

void e200_reader_free(e200_reader *r)
{
    if (!r) return;
    e200_reader_stop(r);
    memset(r->key, 0, sizeof r->key);
    free(r);
}

static bool spawn(void *(*fn)(void *), job *j)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (E200_SPEECH_STACK > 0) pthread_attr_setstacksize(&attr, E200_SPEECH_STACK);
    int rc = pthread_create(&t, &attr, fn, j);
    pthread_attr_destroy(&attr);
    return rc == 0;
}

bool e200_reader_start(e200_reader *r, const char *text, size_t n, char *why, size_t why_cap)
{
    e200_reader_stop(r);
    const char *no = NULL;
    if (!r->key[0]) no = "No API key";
    else if (!r->url_ok) no = "Bad TTS URL";
    else if (e200_speech_live() > 2) no = "Still stopping";
    if (no) {
        snprintf(why, why_cap, "%s", no);
        return false;
    }
    job *j = calloc(1, sizeof *j);
    char *plain = malloc(n + 1);
    uint8_t *ring = malloc(RING_BYTES);
    size_t cap = RING_BYTES;
    if (!ring) {
        cap = RING_BYTES_SMALL;
        ring = malloc(cap);
    }
    if (!j || !plain || !ring) {
        free(j);
        free(plain);
        free(ring);
        snprintf(why, why_cap, "Out of memory");
        return false;
    }
    size_t len = e200_speech_plain(text, n, plain);
    if (!sayable(plain, len)) {
        free(j);
        free(plain);
        free(ring);
        snprintf(why, why_cap, "Nothing to read");
        return false;
    }
    j->spk = r->spk;
    j->url = r->url;
    memcpy(j->key, r->key, sizeof j->key);
    memcpy(j->model, r->model, sizeof j->model);
    memcpy(j->voice, r->voice, sizeof j->voice);
    j->text = plain;
    j->len = len;
    j->ring = ring;
    j->cap = cap;
    j->refs = 3;
    j->t_start = now_ms();
    pthread_mutex_init(&j->lock, NULL);
    pthread_cond_init(&j->change, NULL);
    live_add(1);
    r->j = j;
    if (e200_speech_stack_hint) e200_speech_stack_hint(true);
    bool net = spawn(net_thread, j);
    bool player = net && spawn(play_thread, j);
    if (e200_speech_stack_hint) e200_speech_stack_hint(false);
    if (player) return true;
    /* The references of the threads that are not there. */
    if (!net) release(j);
    release(j);
    e200_reader_stop(r);
    snprintf(why, why_cap, "Cannot start");
    return false;
}

static e200_reader_state state_of(job *j, char *why, size_t why_cap)
{
    pthread_mutex_lock(&j->lock);
    e200_reader_state s = E200_READER_LOADING;
    if (j->ended) s = j->why[0] ? E200_READER_FAILED : E200_READER_DONE;
    else if (j->playing) s = E200_READER_PLAYING;
    if (s == E200_READER_FAILED && why) snprintf(why, why_cap, "%s", j->why);
    pthread_mutex_unlock(&j->lock);
    return s;
}

bool e200_reader_busy(const e200_reader *r)
{
    if (!r || !r->j) return false;
    e200_reader_state s = state_of(r->j, NULL, 0);
    return s == E200_READER_LOADING || s == E200_READER_PLAYING;
}

e200_reader_state e200_reader_poll(e200_reader *r, char *why, size_t why_cap)
{
    if (!r || !r->j) return E200_READER_IDLE;
    e200_reader_state s = state_of(r->j, why, why_cap);
    if (s == E200_READER_DONE || s == E200_READER_FAILED) e200_reader_stop(r);
    return s;
}
