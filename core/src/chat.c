#define _POSIX_C_SOURCE 200809L

#include "e200/chat.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/complete.h"
#include "e200/net.h"
#include "e200/upload.h"
#include "e200/utf8.h"

#define CONNECT_TIMEOUT_MS 8000
#define WRITE_TIMEOUT_MS 8000
#define FIRST_TIMEOUT_MS 120000u
#define GAP_TIMEOUT_MS 60000u
#define READ_SLICE_MS 100
/* Most bytes of a path, app or where that are sent (the Hub takes 512
 * characters). */
#define LABEL_MAX 255
#define KEY_MAX 256
/* The decoder's buffer: the text kept, a byte to tell a longer one, the NUL. */
#define ANSWER_CAP (E200_CHAT_TEXT_MAX + 2)

void (*e200_chat_trace_extra)(char *out, size_t cap);

/* ---- The request ---------------------------------------------------------- */

typedef struct {
    char *data;
    size_t len, cap;
    bool failed;
} strbuf;

static void sb_add(strbuf *b, const char *s, size_t n)
{
    if (b->failed) return;
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 1024;
        while (cap < b->len + n + 1) cap *= 2;
        char *p = realloc(b->data, cap);
        if (!p) {
            b->failed = true;
            return;
        }
        b->data = p;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void sb_str(strbuf *b, const char *s)
{
    sb_add(b, s, strlen(s));
}

/* How one character is written in a JSON string: into enc, returning its
 * length. Bytes that are not UTF-8 become U+FFFD; control characters other
 * than line ends and tabs are left out, so that no character grows to more
 * than twice its bytes (which keeps the Hub's limits simple to meet). */
static size_t json_char(uint32_t cp, char enc[4])
{
    if (cp == '"' || cp == '\\') {
        enc[0] = '\\';
        enc[1] = (char)cp;
        return 2;
    }
    if (cp == '\n' || cp == '\t') {
        enc[0] = '\\';
        enc[1] = cp == '\n' ? 'n' : 't';
        return 2;
    }
    if (cp < 0x20 || cp == 0x7F) return 0;
    int n = e200_utf8_encode(cp, enc);
    return n > 0 ? (size_t)n : 0;
}

/* The longest start of s[0..n), on a character boundary, whose JSON form
 * takes at most budget bytes. */
static size_t fits(const char *s, size_t n, size_t budget)
{
    const char *p = s, *end = s + n;
    size_t used = 0;
    while (p < end) {
        const char *at = p;
        char enc[4];
        size_t k = json_char(e200_utf8_next(&p, end), enc);
        if (used + k > budget) return (size_t)(at - s);
        used += k;
    }
    return n;
}

static void sb_json(strbuf *b, const char *s, size_t n)
{
    const char *p = s, *end = s + n;
    sb_add(b, "\"", 1);
    while (p < end) {
        char enc[4];
        size_t k = json_char(e200_utf8_next(&p, end), enc);
        sb_add(b, enc, k);
    }
    sb_add(b, "\"", 1);
}

static void sb_field(strbuf *b, const char *name, const char *value)
{
    sb_str(b, ",\"");
    sb_str(b, name);
    sb_str(b, "\":");
    size_t n = value ? strlen(value) : 0;
    sb_json(b, value ? value : "", fits(value ? value : "", n, LABEL_MAX));
}

char *e200_chat_body(const e200_chat_request *req)
{
    if (!req->conversation || !req->conversation[0]) return NULL;
    strbuf b = {0};
    sb_str(&b, "{\"conversation\":");
    sb_json(&b, req->conversation, fits(req->conversation, strlen(req->conversation), 64));
    sb_str(&b, ",\"session\":");
    if (req->session && req->session[0])
        sb_json(&b, req->session,
                fits(req->session, strlen(req->session), E200_CHAT_SESSION_SIZE - 1));
    else
        sb_str(&b, "null");
    sb_str(&b, ",\"question\":");
    const char *q = req->question ? req->question : "";
    size_t q_len = req->question ? req->question_len : 0;
    sb_json(&b, q, fits(q, q_len, E200_CHAT_QUESTION_MAX));
    sb_str(&b, ",\"quotes\":[");
    size_t n = req->n_quotes < E200_CHAT_QUOTES_MAX ? req->n_quotes : E200_CHAT_QUOTES_MAX;
    size_t budget = E200_CHAT_QUOTED_MAX;
    for (size_t i = 0; i < n; i++) {
        const e200_chat_quote *qt = &req->quotes[i];
        char num[24];
        sb_str(&b, i ? ",{\"text\":" : "{\"text\":");
        size_t len = fits(qt->text ? qt->text : "", qt->text ? qt->len : 0, budget);
        size_t before = b.len;
        sb_json(&b, qt->text ? qt->text : "", len);
        size_t used = b.len - before - 2;
        budget -= used < budget ? used : budget;
        sb_field(&b, "path", qt->path);
        snprintf(num, sizeof num, ",\"line\":%d}", qt->line > 0 ? qt->line : 0);
        sb_str(&b, num);
    }
    sb_str(&b, "]");
    sb_field(&b, "app", req->app);
    sb_field(&b, "where", req->where);
    sb_str(&b, "}");
    if (b.failed) {
        free(b.data);
        return NULL;
    }
    return b.data;
}

/* ---- The client ----------------------------------------------------------- */

struct e200_chat {
    e200_url url;
    char key[KEY_MAX];
    char path[sizeof ((e200_url *)0)->path + 8];

    pthread_mutex_t lock;
    pthread_cond_t wake;
    int refs; /* the owner and the worker */
    bool quit;
    unsigned first_ms, gap_ms;

    /* The question waiting for the worker. */
    char *job;
    unsigned job_gen;
    uint64_t job_since;

    /* The question the owner cares about, and what is known of it. */
    unsigned gen;
    e200_chat_status st;
    char *text; /* E200_CHAT_TEXT_MAX + 1 */

    /* Used by the worker only. */
    e200_chat_status w;    /* what this job has seen so far */
    bool ended;            /* esp200.end or esp200.error came */
    char *answer;          /* the stream's text, ANSWER_CAP */
    size_t lead;           /* leading blank lines of the answer, left out */
    bool lead_found;
    uint64_t t_queued, t_open, t_session, t_first, t_end;
    char head[1024];
    char io[2048];
};

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static void release(e200_chat *c)
{
    pthread_mutex_lock(&c->lock);
    bool last = --c->refs == 0;
    pthread_mutex_unlock(&c->lock);
    if (!last) return;
    free(c->job);
    free(c->text);
    free(c->answer);
    pthread_mutex_destroy(&c->lock);
    pthread_cond_destroy(&c->wake);
    /* The key should not linger in freed memory. */
    memset(c->key, 0, sizeof c->key);
    memset(c->head, 0, sizeof c->head);
    free(c);
}

/* True if the owner no longer wants the question being read. */
static bool abandoned(e200_chat *c, unsigned gen)
{
    pthread_mutex_lock(&c->lock);
    bool stop = c->quit || gen != c->gen;
    pthread_mutex_unlock(&c->lock);
    return stop;
}

/* The answer's text as shown: from the first line that is not blank. */
static size_t shown(e200_chat *c, const e200_stream *s)
{
    if (!c->lead_found) {
        size_t i = 0, line = 0;
        while (i < s->out_len && s->out[i] && strchr(" \t\r\n", s->out[i])) {
            if (s->out[i] == '\n') line = i + 1;
            i++;
        }
        if (i == s->out_len) return 0; /* nothing but blanks so far */
        c->lead = line;
        c->lead_found = true;
        if (!c->t_first) c->t_first = now_ms();
    }
    /* The buffer holds a byte more than is kept, to tell a cut answer. */
    size_t n = s->out_len - c->lead;
    if (n > E200_CHAT_TEXT_MAX) {
        n = E200_CHAT_TEXT_MAX;
        while (n > 0 && ((unsigned char)s->out[c->lead + n] & 0xC0u) == 0x80u) n--;
    }
    return n;
}

/* Publish what the job has, if the owner still wants it. */
static void publish(e200_chat *c, unsigned gen, const e200_stream *s, e200_chat_state state,
                    e200_chat_error error)
{
    size_t len = s ? shown(c, s) : 0;
    c->w.state = state;
    c->w.error = error;
    if (s) {
        c->w.http_status = s->http_status;
        c->w.cut = s->out_len - (c->lead_found ? c->lead : 0) > E200_CHAT_TEXT_MAX ||
                   s->out_cap != ANSWER_CAP;
    }
    pthread_mutex_lock(&c->lock);
    if (gen == c->gen && c->st.state == E200_CHAT_BUSY) {
        size_t had = c->st.text_len;
        if (s && len > had) {
            memcpy(c->text + had, s->out + c->lead + had, len - had);
            c->text[len] = '\0';
        } else {
            len = had;
        }
        c->st = c->w;
        c->st.text_len = len;
    }
    pthread_mutex_unlock(&c->lock);
}

/* A bool member of a flat JSON object. */
static bool json_true(const char *json, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ') p++;
    if (*p++ != ':') return false;
    while (*p == ' ') p++;
    return strncmp(p, "true", 4) == 0;
}

static void copy_field(char *out, size_t cap, const char *data, size_t len, const char *key)
{
    char *v = e200_json_string(data, len, key);
    if (!v) {
        out[0] = '\0';
        return;
    }
    size_t n = strlen(v);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)v[n] & 0xC0u) == 0x80u) n--; /* whole characters */
    }
    memcpy(out, v, n);
    out[n] = '\0';
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)out[i] < 0x20) out[i] = ' ';
    free(v);
}

/* A named event of the Hub's stream (on the worker, inside the decoder). */
static void on_event(void *ctx, const char *name, const char *data, size_t len)
{
    e200_chat *c = ctx;
    if (strcmp(name, "esp200.session") == 0) {
        copy_field(c->w.session, sizeof c->w.session, data, len, "session");
        c->w.new_session = json_true(data, "new");
        if (!c->t_session) c->t_session = now_ms();
    } else if (strcmp(name, "esp200.tool") == 0) {
        c->w.tools++;
        copy_field(c->w.tool, sizeof c->w.tool, data, len, "tool");
        copy_field(c->w.label, sizeof c->w.label, data, len, "label");
    } else if (strcmp(name, "esp200.end") == 0) {
        c->ended = true;
    } else if (strcmp(name, "esp200.error") == 0) {
        c->ended = true;
        copy_field(c->w.why, sizeof c->w.why, data, len, "error");
        if (!c->w.why[0]) snprintf(c->w.why, sizeof c->w.why, "Hermes failed");
    }
}

/* Run one question to its end, or until the owner lets go of it. */
static void run_job_once(e200_chat *c, const char *body, unsigned gen)
{
    size_t body_len = strlen(body);
    bool default_port = strcmp(c->url.port, c->url.tls ? "443" : "80") == 0;
    int head_len = snprintf(c->head, sizeof c->head,
                            "POST %s HTTP/1.1\r\n"
                            "Host: %s%s%s\r\n"
                            "Authorization: Bearer %s\r\n"
                            "Content-Type: application/json\r\n"
                            "Accept: text/event-stream\r\n"
                            "Connection: close\r\n"
                            "Content-Length: %lu\r\n\r\n",
                            c->path, c->url.host, default_port ? "" : ":",
                            default_port ? "" : c->url.port, c->key, (unsigned long)body_len);
    if (head_len < 0 || (size_t)head_len >= sizeof c->head) {
        publish(c, gen, NULL, E200_CHAT_FAILED, E200_CHAT_ERR_PROTOCOL);
        return;
    }

    e200_net_conn *conn = e200_net_open(&c->url, CONNECT_TIMEOUT_MS);
    c->t_open = now_ms();
    if (!conn || !e200_net_write(conn, c->head, (size_t)head_len, WRITE_TIMEOUT_MS) ||
        !e200_net_write(conn, body, body_len, WRITE_TIMEOUT_MS)) {
        e200_net_close(conn);
        if (!abandoned(c, gen)) publish(c, gen, NULL, E200_CHAT_FAILED, E200_CHAT_ERR_CONNECT);
        return;
    }

    pthread_mutex_lock(&c->lock);
    unsigned first_ms = c->first_ms, gap_ms = c->gap_ms;
    pthread_mutex_unlock(&c->lock);

    e200_stream s;
    e200_stream_init(&s, c->answer, ANSWER_CAP);
    s.on_event = on_event;
    s.event_ctx = c;
    uint64_t last = now_ms();
    bool got_bytes = false;
    for (;;) {
        int n = e200_net_read(conn, c->io, sizeof c->io, READ_SLICE_MS);
        /* Checked whatever came: keepalives can arrive faster than a read
         * times out. Hanging up stops Hermes. */
        if (abandoned(c, gen)) break;
        if (n == 0) {
            if (now_ms() - last > (got_bytes ? gap_ms : first_ms)) {
                publish(c, gen, &s, E200_CHAT_FAILED, E200_CHAT_ERR_TIMEOUT);
                break;
            }
            continue;
        }
        if (n > 0) {
            got_bytes = true;
            last = now_ms();
            e200_stream_status status = e200_stream_feed(&s, c->io, (size_t)n);
            if (status == E200_STREAM_FAILED) {
                publish(c, gen, &s, E200_CHAT_FAILED, E200_CHAT_ERR_PROTOCOL);
                break;
            }
            if (s.http_status != 0 && s.http_status != 200) {
                /* The Hub's status says enough; its page is not read. */
                publish(c, gen, &s, E200_CHAT_FAILED, E200_CHAT_ERR_HTTP);
                break;
            }
            if (c->ended || s.api_error) {
                bool ok = !c->w.why[0] && !s.api_error;
                if (s.api_error && !c->w.why[0])
                    snprintf(c->w.why, sizeof c->w.why, "the model failed");
                publish(c, gen, &s, ok ? E200_CHAT_DONE : E200_CHAT_FAILED,
                        ok ? E200_CHAT_OK : E200_CHAT_ERR_HERMES);
                break;
            }
            if (status != E200_STREAM_DONE) {
                publish(c, gen, &s, E200_CHAT_BUSY, E200_CHAT_OK);
                continue;
            }
        }
        /* The connection closed, or the response ended, before the end
         * event: the answer was cut off. */
        publish(c, gen, &s, E200_CHAT_FAILED,
                got_bytes ? E200_CHAT_ERR_PROTOCOL : E200_CHAT_ERR_CONNECT);
        break;
    }
    e200_stream_free(&s);
    e200_net_close(conn);
}

/* With E200_CHAT_TRACE defined, one line per question: the times from it
 * being asked, how it ended and the sizes. Never the text or the key. */
static void run_job(e200_chat *c, const char *body, unsigned gen)
{
    memset(&c->w, 0, sizeof c->w);
    c->w.state = E200_CHAT_BUSY;
    c->ended = false;
    c->lead = 0;
    c->lead_found = false;
    c->t_open = c->t_session = c->t_first = c->t_end = 0;
    run_job_once(c, body, gen);
#ifdef E200_CHAT_TRACE
    uint64_t q = c->t_queued, end = now_ms();
    char session[16] = "-", first[16] = "-";
    if (c->t_session) snprintf(session, sizeof session, "%lu", (unsigned long)(c->t_session - q));
    if (c->t_first) snprintf(first, sizeof first, "%lu", (unsigned long)(c->t_first - q));
    static const char *const states[] = {"idle", "busy", "done", "failed"};
    unsigned st = (unsigned)c->w.state;
    bool cancelled = abandoned(c, gen);
    char extra[96] = "";
    if (e200_chat_trace_extra) {
        extra[0] = ';';
        extra[1] = ' ';
        e200_chat_trace_extra(extra + 2, sizeof extra - 2);
    }
    fprintf(stderr,
            "[e200-chat] connect %lu, session %s, first text %s, end %lu ms; %s%s error %d"
            " http %d, %s session, %u tools, %lu text bytes, %lu body bytes%s\n",
            (unsigned long)(c->t_open ? c->t_open - q : 0), session, first,
            (unsigned long)(end - q), cancelled ? "cancelled " : "", st < 4 ? states[st] : "?",
            (int)c->w.error, c->w.http_status, c->w.new_session ? "new" : "continued", c->w.tools,
            (unsigned long)(c->lead_found ? strlen(c->answer) - c->lead : 0),
            (unsigned long)strlen(body), extra);
#endif
}

static void *worker(void *arg)
{
    e200_chat *c = arg;
    pthread_mutex_lock(&c->lock);
    for (;;) {
        while (!c->quit && !c->job) pthread_cond_wait(&c->wake, &c->lock);
        if (c->quit) break;
        char *body = c->job;
        unsigned gen = c->job_gen;
        c->t_queued = c->job_since;
        c->job = NULL;
        pthread_mutex_unlock(&c->lock);
        run_job(c, body, gen);
        free(body);
        pthread_mutex_lock(&c->lock);
    }
    pthread_mutex_unlock(&c->lock);
    release(c);
    return NULL;
}

e200_chat *e200_chat_new(const char *hub_url, const char *key)
{
    e200_url url;
    if (!hub_url || !key || !key[0] || strlen(key) >= KEY_MAX || !e200_url_parse(hub_url, &url))
        return NULL;
    /* The key goes into a header line, so it must not be able to end one. */
    if (strpbrk(key, "\r\n")) return NULL;
    e200_chat *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->text = malloc(E200_CHAT_TEXT_MAX + 1);
    c->answer = malloc(ANSWER_CAP);
    if (!c->text || !c->answer) {
        free(c->text);
        free(c->answer);
        free(c);
        return NULL;
    }
    c->text[0] = '\0';
    c->url = url;
    snprintf(c->key, sizeof c->key, "%s", key);
    /* The Hub's base URL, with or without a path, then /v1/chat. */
    size_t base = strlen(url.path);
    while (base > 0 && url.path[base - 1] == '/') base--;
    snprintf(c->path, sizeof c->path, "%.*s/v1/chat", (int)base, url.path);
    c->first_ms = FIRST_TIMEOUT_MS;
    c->gap_ms = GAP_TIMEOUT_MS;
    c->refs = 2;
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->wake, NULL);

    pthread_t thread;
    if (pthread_create(&thread, NULL, worker, c) != 0) {
        c->refs = 1;
        release(c);
        return NULL;
    }
    pthread_detach(thread);
    return c;
}

void e200_chat_free(e200_chat *c)
{
    if (!c) return;
    pthread_mutex_lock(&c->lock);
    c->quit = true;
    c->gen++;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    /* The worker is not waited for: it lets go of its share when it
     * notices, within a read slice or a connection attempt. */
    release(c);
}

static void reset_status(e200_chat *c, e200_chat_state state)
{
    memset(&c->st, 0, sizeof c->st);
    c->st.state = state;
    c->text[0] = '\0';
}

bool e200_chat_ask(e200_chat *c, const e200_chat_request *req)
{
    char *body = e200_chat_body(req);
    if (!body) return false;
    pthread_mutex_lock(&c->lock);
    free(c->job);
    c->job = body;
    c->job_gen = ++c->gen;
    c->job_since = now_ms();
    reset_status(c, E200_CHAT_BUSY);
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    return true;
}

void e200_chat_cancel(e200_chat *c)
{
    pthread_mutex_lock(&c->lock);
    c->gen++;
    free(c->job);
    c->job = NULL;
    reset_status(c, E200_CHAT_IDLE);
    pthread_mutex_unlock(&c->lock);
}

e200_chat_state e200_chat_poll(e200_chat *c, e200_chat_status *st, size_t from, char *out,
                               size_t cap, size_t *len)
{
    pthread_mutex_lock(&c->lock);
    e200_chat_state state = c->st.state;
    if (st) *st = c->st;
    size_t n = 0;
    if (out && cap > 0) {
        if (from < c->st.text_len) {
            n = c->st.text_len - from;
            if (n > cap - 1) n = cap - 1;
            memcpy(out, c->text + from, n);
        }
        out[n] = '\0';
    }
    if (len) *len = n;
    pthread_mutex_unlock(&c->lock);
    return state;
}

bool e200_chat_busy(e200_chat *c)
{
    pthread_mutex_lock(&c->lock);
    bool busy = c->st.state == E200_CHAT_BUSY;
    pthread_mutex_unlock(&c->lock);
    return busy;
}

void e200_chat_set_timeouts(e200_chat *c, unsigned first_ms, unsigned gap_ms)
{
    pthread_mutex_lock(&c->lock);
    c->first_ms = first_ms;
    c->gap_ms = gap_ms;
    pthread_mutex_unlock(&c->lock);
}
