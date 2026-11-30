#define _POSIX_C_SOURCE 200809L /* localtime_r */

#include "e200/chatlog.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "e200/safefile.h"

#define YOU "**You**"
#define HERMES "**Hermes**"
/* Largest saved conversation that is read back. */
#define LOAD_MAX (8u * 1024u * 1024u)

struct e200_chatlog {
    char conversation[64];
    char session[E200_CHAT_SESSION_SIZE];
    char title[E200_CHATLOG_TITLE_MAX + 1];
    char started[40]; /* ISO 8601 with the offset, or "" */
    int64_t started_at;
    char path[E200_CHATLOG_PATH_MAX];

    char *text; /* the transcript in memory */
    size_t len, cap;
    size_t dropped; /* bytes cut from the front */
    size_t saved;   /* bytes (counted from the very start) in the saved copy */
    size_t *turns;  /* where each turn in memory starts, counted the same way */
    size_t nturns, turns_cap;
    bool head_dirty; /* the head has changed since the last save */
    bool failed;     /* memory ran out while adding */
};

/* ---- Building the text ----------------------------------------------------- */

static bool add(e200_chatlog *log, const char *s, size_t n)
{
    if (log->len + n + 1 > log->cap) {
        size_t cap = log->cap ? log->cap * 2 : 4096;
        while (cap < log->len + n + 1) cap *= 2;
        char *p = realloc(log->text, cap);
        if (!p) {
            log->failed = true;
            return false;
        }
        log->text = p;
        log->cap = cap;
    }
    memcpy(log->text + log->len, s, n);
    log->len += n;
    log->text[log->len] = '\0';
    return true;
}

static bool add_str(e200_chatlog *log, const char *s)
{
    return add(log, s, strlen(s));
}

/* End what is there with a blank line, so that the next turn stands apart. */
static bool end_block(e200_chatlog *log)
{
    if (log->len == 0) return true;
    while (log->len < 2 || log->text[log->len - 1] != '\n' || log->text[log->len - 2] != '\n')
        if (!add(log, "\n", 1)) return false;
    return true;
}

static bool turn_start(e200_chatlog *log, const char *who, int64_t when)
{
    if (!end_block(log)) return false;
    if (log->nturns == log->turns_cap) {
        size_t cap = log->turns_cap ? log->turns_cap * 2 : 16;
        size_t *p = realloc(log->turns, cap * sizeof *p);
        if (!p) return false;
        log->turns = p;
        log->turns_cap = cap;
    }
    log->turns[log->nturns++] = log->dropped + log->len;
    char line[48];
    struct tm tm;
    time_t t = (time_t)when;
    if (when > 0 && localtime_r(&t, &tm))
        snprintf(line, sizeof line, "%s %02d:%02d\n\n", who, tm.tm_hour, tm.tm_min);
    else
        snprintf(line, sizeof line, "%s\n\n", who);
    return add_str(log, line);
}

/* Cut whole saved turns from the front while the transcript is too long. */
static void trim(e200_chatlog *log)
{
    while (log->len > E200_CHATLOG_SHOW_MAX && log->nturns > 1 && log->turns[1] <= log->saved) {
        size_t cut = log->turns[1] - log->dropped;
        memmove(log->text, log->text + cut, log->len - cut + 1);
        log->len -= cut;
        log->dropped += cut;
        memmove(log->turns, log->turns + 1, (log->nturns - 1) * sizeof *log->turns);
        log->nturns--;
    }
}

static bool is_turn_line(const char *p, const char *end)
{
    const char *who[] = {YOU, HERMES};
    for (int i = 0; i < 2; i++) {
        size_t n = strlen(who[i]);
        if ((size_t)(end - p) >= n && memcmp(p, who[i], n) == 0 &&
            (p + n == end || p[n] == '\n' || p[n] == '\r' || p[n] == ' '))
            return true;
    }
    return false;
}

/* ---- Titles ---------------------------------------------------------------- */

void e200_chatlog_make_title(const char *text, size_t len, char *out, size_t cap)
{
    if (cap == 0) return;
    out[0] = '\0';
    const char *p = text, *end = text + len;
    /* The first line with something on it. */
    for (;;) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
        while (p < end && *p && strchr("#>-*+", *p)) p++; /* Markdown's marks */
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if (p >= end || *p != '\n') break;
    }
    size_t max = cap - 1 < E200_CHATLOG_TITLE_MAX ? cap - 1 : E200_CHATLOG_TITLE_MAX;
    size_t n = 0, last_space = 0;
    bool cut = false;
    for (; p < end && *p != '\n' && *p != '\r'; p++) {
        unsigned char c = (unsigned char)*p;
        char ch = (c < 0x20 || c == 0x7F || strchr("\\/:*?\"<>|", c)) ? ' ' : (char)c;
        if (ch == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
        if (n == max) {
            cut = true;
            break;
        }
        if (ch == ' ') last_space = n;
        out[n++] = ch;
    }
    if (cut) {
        /* Whole words where they leave enough; whole characters always. */
        if (last_space > max / 2) {
            n = last_space;
        } else if (((unsigned char)*p & 0xC0u) == 0x80u) {
            /* Back to the start of the character that was cut. */
            while (n > 0 && ((unsigned char)out[n - 1] & 0xC0u) == 0x80u) n--;
            if (n > 0) n--;
        }
    }
    /* No spaces or dots at the end (FAT drops them). */
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '.')) n--;
    out[n] = '\0';
}

/* ---- The conversation ------------------------------------------------------- */

static void iso_time(int64_t when, char *out, size_t cap)
{
    struct tm tm;
    time_t t = (time_t)when;
    out[0] = '\0';
    if (when <= 0 || !localtime_r(&t, &tm)) return;
    char z[8];
    strftime(out, cap, "%Y-%m-%dT%H:%M:%S", &tm);
    if (strftime(z, sizeof z, "%z", &tm) == 5) { /* +0900 as +09:00 */
        size_t n = strlen(out);
        snprintf(out + n, cap - n, "%.3s:%.2s", z, z + 3);
    }
}

e200_chatlog *e200_chatlog_new(const char *conversation, int64_t started)
{
    e200_chatlog *log = calloc(1, sizeof *log);
    if (!log) return NULL;
    snprintf(log->conversation, sizeof log->conversation, "%s", conversation ? conversation : "");
    log->started_at = started;
    iso_time(started, log->started, sizeof log->started);
    log->head_dirty = true;
    return log;
}

void e200_chatlog_free(e200_chatlog *log)
{
    if (!log) return;
    free(log->text);
    free(log->turns);
    free(log);
}

bool e200_chatlog_ask(e200_chatlog *log, int64_t when, const e200_chat_request *req)
{
    const char *q = req->question ? req->question : "";
    size_t q_len = req->question ? req->question_len : 0;
    if (!log->title[0]) {
        e200_chatlog_make_title(q, q_len, log->title, sizeof log->title);
        for (size_t i = 0; !log->title[0] && i < req->n_quotes; i++)
            if (req->quotes[i].text)
                e200_chatlog_make_title(req->quotes[i].text, req->quotes[i].len, log->title,
                                        sizeof log->title);
        if (log->title[0]) log->head_dirty = true;
    }
    if (!turn_start(log, YOU, when)) return false;
    for (size_t i = 0; i < req->n_quotes; i++) {
        const e200_chat_quote *qt = &req->quotes[i];
        if (!qt->text) continue;
        if (qt->path && qt->path[0]) {
            char head[E200_CHATLOG_PATH_MAX + 32];
            if (qt->line > 0)
                snprintf(head, sizeof head, "> %s:%d\n>\n", qt->path, qt->line);
            else
                snprintf(head, sizeof head, "> %s\n>\n", qt->path);
            add_str(log, head);
        }
        const char *p = qt->text, *end = qt->text + qt->len;
        while (end > p && (end[-1] == '\n' || end[-1] == '\r')) end--;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            const char *le = nl ? nl : end;
            size_t n = (size_t)(le - p);
            if (n > 0 && p[n - 1] == '\r') n--;
            add(log, n ? "> " : ">", n ? 2 : 1);
            add(log, p, n);
            add(log, "\n", 1);
            p = nl ? nl + 1 : end;
        }
        add(log, "\n", 1);
    }
    while (q_len > 0 && (q[q_len - 1] == '\n' || q[q_len - 1] == '\r' || q[q_len - 1] == ' '))
        q_len--;
    add(log, q, q_len);
    end_block(log);
    bool ok = !log->failed;
    log->failed = false;
    return ok;
}

bool e200_chatlog_answer_begin(e200_chatlog *log, int64_t when)
{
    return turn_start(log, HERMES, when);
}

bool e200_chatlog_answer_add(e200_chatlog *log, const char *text, size_t len)
{
    return add(log, text, len);
}

bool e200_chatlog_answer_end(e200_chatlog *log, bool failed, const char *why)
{
    if (failed) {
        /* A line of its own, after whatever text came. */
        if (log->len > 0 && log->text[log->len - 1] != '\n') add(log, "\n", 1);
        if (log->len > 0 && !(log->len >= 2 && log->text[log->len - 2] == '\n')) add(log, "\n", 1);
        add_str(log, "*(Stopped");
        if (why && why[0]) {
            add_str(log, ": ");
            add_str(log, why);
        }
        add_str(log, ")*\n");
    }
    end_block(log);
    bool ok = !log->failed;
    log->failed = false;
    return ok;
}

void e200_chatlog_set_session(e200_chatlog *log, const char *session)
{
    if (!session || strcmp(session, log->session) == 0) return;
    snprintf(log->session, sizeof log->session, "%s", session);
    log->head_dirty = true;
}

const char *e200_chatlog_text(const e200_chatlog *log, size_t *len, size_t *dropped)
{
    if (len) *len = log->len;
    if (dropped) *dropped = log->dropped;
    return log->text ? log->text : "";
}

const char *e200_chatlog_conversation(const e200_chatlog *log)
{
    return log->conversation;
}

const char *e200_chatlog_session(const e200_chatlog *log)
{
    return log->session;
}

const char *e200_chatlog_title(const e200_chatlog *log)
{
    return log->title;
}

const char *e200_chatlog_path(const e200_chatlog *log)
{
    return log->path;
}

bool e200_chatlog_dirty(const e200_chatlog *log)
{
    return log->head_dirty || log->saved < log->dropped + log->len;
}

/* ---- Saving and reading back ------------------------------------------------ */

/* The whole file, NUL-terminated, or NULL (missing, unreadable, too big). */
static char *read_file(const char *path, size_t *len)
{
    e200_safe_recover(path);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = NULL;
    size_t n = 0, cap = 0;
    for (;;) {
        if (n + 4096 + 1 > cap) {
            cap = cap ? cap * 2 : 16384;
            char *p = cap <= LOAD_MAX ? realloc(buf, cap) : NULL;
            if (!p) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = p;
        }
        size_t got = fread(buf + n, 1, cap - n - 1, f);
        n += got;
        if (got == 0) break;
    }
    bool err = ferror(f) != 0;
    fclose(f);
    if (err) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

/* Where the turns start in a saved conversation: the first turn line, or
 * the end. */
static size_t body_start(const char *text, size_t len)
{
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end;
        if (is_turn_line(p, le)) return (size_t)(p - text);
        p = nl ? nl + 1 : end;
    }
    return len;
}

static bool write_head(FILE *f, const e200_chatlog *log)
{
    int n = fprintf(f, "---\ntype: " E200_CHATLOG_TYPE "\nconversation: %s\nhermes_session:%s%s\n"
                       "started:%s%s\n---\n\n# %s\n\n",
                    log->conversation, log->session[0] ? " " : "", log->session,
                    log->started[0] ? " " : "", log->started,
                    log->title[0] ? log->title : "Conversation");
    if (n < 0) return false;
    if (log->session[0] &&
        fprintf(f, "Continue on Discord: `/resume --all %s`\n\n", log->session) < 0)
        return false;
    return true;
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* A name for the first save: ROOT/chat/STAMP TITLE.md, numbered if taken. */
static bool choose_path(e200_chatlog *log, const char *root)
{
    char dir[E200_CHATLOG_PATH_MAX];
    if (snprintf(dir, sizeof dir, "%s/" E200_CHATLOG_DIR, root) >= (int)sizeof dir) return false;
    if (mkdir(dir, 0777) != 0 && errno != EEXIST) return false;
    char stamp[32];
    struct tm tm;
    time_t t = (time_t)log->started_at;
    if (log->started_at > 0 && localtime_r(&t, &tm))
        strftime(stamp, sizeof stamp, "%Y-%m-%d %H%M", &tm);
    else
        snprintf(stamp, sizeof stamp, "%.8s", log->conversation[0] ? log->conversation : "chat");
    for (int i = 1; i < 100; i++) {
        char num[8] = "";
        if (i > 1) snprintf(num, sizeof num, " %d", i);
        int n = snprintf(log->path, sizeof log->path, "%s/%s%s%s%s.md", dir, stamp,
                         log->title[0] ? " " : "", log->title, num);
        if (n < 0 || (size_t)n >= sizeof log->path) break;
        if (!exists(log->path)) return true;
    }
    log->path[0] = '\0';
    return false;
}

bool e200_chatlog_save(e200_chatlog *log, const char *root)
{
    bool first = !log->path[0];
    if (first && !choose_path(log, root)) return false;
    size_t old_len = 0;
    char *old = first ? NULL : read_file(log->path, &old_len);

    FILE *f = e200_safe_begin(log->path);
    if (!f) {
        free(old);
        if (first) log->path[0] = '\0';
        return false;
    }
    bool ok = write_head(f, log);
    if (old) {
        size_t b = body_start(old, old_len);
        ok = ok && fwrite(old + b, 1, old_len - b, f) == old_len - b;
        free(old);
    }
    size_t from = log->saved > log->dropped ? log->saved - log->dropped : 0;
    if (!old && !first) from = 0; /* the copy went: write all there is */
    ok = ok && fwrite(log->text + from, 1, log->len - from, f) == log->len - from;
    if (!e200_safe_finish(f, log->path, ok)) {
        if (first) log->path[0] = '\0';
        return false;
    }
    log->saved = log->dropped + log->len;
    log->head_dirty = false;
    trim(log);
    return true;
}

/* The value of `key: value` in the frontmatter lines [p, end), unquoted. */
static void fm_value(const char *p, const char *end, const char *key, char *out, size_t cap)
{
    size_t k = strlen(key);
    if (cap) out[0] = '\0';
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end;
        if ((size_t)(le - p) > k && memcmp(p, key, k) == 0 && p[k] == ':') {
            const char *v = p + k + 1;
            while (v < le && (*v == ' ' || *v == '\t')) v++;
            const char *ve = le;
            while (ve > v && (ve[-1] == ' ' || ve[-1] == '\r' || ve[-1] == '\t')) ve--;
            if (ve - v >= 2 && (*v == '"' || *v == '\'') && ve[-1] == *v) {
                v++;
                ve--;
            }
            if (cap) snprintf(out, cap, "%.*s", (int)(ve - v), v);
            return;
        }
        p = nl ? nl + 1 : end;
    }
}

/* The frontmatter's lines, between its two "---" lines. */
static bool frontmatter(const char *text, size_t len, const char **start, const char **end)
{
    if (len < 4 || memcmp(text, "---", 3) != 0 || (text[3] != '\n' && text[3] != '\r'))
        return false;
    const char *p = memchr(text, '\n', len);
    if (!p) return false;
    p++;
    const char *stop = text + len;
    *start = p;
    while (p < stop) {
        const char *nl = memchr(p, '\n', (size_t)(stop - p));
        const char *le = nl ? nl : stop;
        size_t n = (size_t)(le - p);
        if (n > 0 && p[n - 1] == '\r') n--;
        if (n == 3 && memcmp(p, "---", 3) == 0) {
            *end = p;
            return true;
        }
        p = nl ? nl + 1 : stop;
    }
    return false;
}

bool e200_chatlog_detect(const char *text, size_t len, char *conversation, size_t conv_cap,
                         char *session, size_t session_cap)
{
    const char *a, *b;
    if (conversation && conv_cap) conversation[0] = '\0';
    if (session && session_cap) session[0] = '\0';
    if (!frontmatter(text, len, &a, &b)) return false;
    char type[32];
    fm_value(a, b, "type", type, sizeof type);
    if (strcmp(type, E200_CHATLOG_TYPE) != 0) return false;
    if (conversation) fm_value(a, b, "conversation", conversation, conv_cap);
    if (session) fm_value(a, b, "hermes_session", session, session_cap);
    return true;
}

e200_chatlog *e200_chatlog_load(const char *path, char *why, size_t why_cap)
{
    size_t len = 0;
    char *text = read_file(path, &len);
    if (!text) {
        snprintf(why, why_cap, "cannot read it");
        return NULL;
    }
    char conv[64], session[E200_CHAT_SESSION_SIZE];
    const char *a = NULL, *b = NULL;
    if (!e200_chatlog_detect(text, len, conv, sizeof conv, session, sizeof session) || !conv[0] ||
        !frontmatter(text, len, &a, &b)) {
        free(text);
        snprintf(why, why_cap, "not a conversation");
        return NULL;
    }
    e200_chatlog *log = e200_chatlog_new(conv, 0);
    if (!log) {
        free(text);
        snprintf(why, why_cap, "out of memory");
        return NULL;
    }
    snprintf(log->session, sizeof log->session, "%s", session);
    fm_value(a, b, "started", log->started, sizeof log->started);
    snprintf(log->path, sizeof log->path, "%s", path);

    /* The title: the first heading after the frontmatter. */
    size_t body = body_start(text, len);
    const char *p = memchr(b, '\n', (size_t)(text + len - b));
    p = p ? p + 1 : text + len;
    while (p < text + body) {
        const char *nl = memchr(p, '\n', (size_t)(text + body - p));
        const char *le = nl ? nl : text + body;
        if (le - p > 2 && p[0] == '#' && p[1] == ' ') {
            const char *te = le;
            if (te > p && te[-1] == '\r') te--;
            snprintf(log->title, sizeof log->title, "%.*s", (int)(te - p - 2), p + 2);
            break;
        }
        p = nl ? nl + 1 : text + body;
    }

    /* The last turns that fit, from a turn line on; the last turn whole
     * even if it alone is longer. */
    size_t from = len, last = len;
    for (size_t at = body; at < len;) {
        const char *s = text + at, *nl = memchr(s, '\n', len - at);
        if (is_turn_line(s, nl ? nl : text + len)) {
            last = at;
            if (len - at <= E200_CHATLOG_SHOW_MAX) {
                from = at;
                break;
            }
        }
        at = nl ? (size_t)(nl + 1 - text) : len;
    }
    if (from == len) from = last;
    log->dropped = from - body;
    bool ok = add(log, text + from, len - from);
    for (size_t at = from; ok && at < len;) {
        const char *s = text + at, *nl = memchr(s, '\n', len - at);
        const char *le = nl ? nl : text + len;
        if (is_turn_line(s, le)) {
            if (log->nturns == log->turns_cap) {
                size_t cap = log->turns_cap ? log->turns_cap * 2 : 16;
                size_t *t = realloc(log->turns, cap * sizeof *t);
                if (!t) {
                    ok = false;
                    break;
                }
                log->turns = t;
                log->turns_cap = cap;
            }
            log->turns[log->nturns++] = at - body;
        }
        at = nl ? (size_t)(nl + 1 - text) : len;
    }
    free(text);
    if (!ok && len > from) {
        e200_chatlog_free(log);
        snprintf(why, why_cap, "out of memory");
        return NULL;
    }
    log->saved = log->dropped + log->len;
    log->head_dirty = false;
    return log;
}
