#define _POSIX_C_SOURCE 200809L

#include "e200/complete.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/net.h"
#include "e200/utf8.h"

#define MAX_TOKENS 80
#define CONNECT_TIMEOUT_MS 8000
#define WRITE_TIMEOUT_MS 8000
#define ANSWER_TIMEOUT_MS 20000
#define READ_SLICE_MS 100
/* How long a newer request waits for an abandoned answer to finish, so that
 * the connection can be kept, before the connection is dropped instead. */
#define DRAIN_MS 1000
/* Longest line of the answer stream that is kept. Longer ones are skipped;
 * they carry reasoning data, not text. */
#define LINE_MAX_BYTES 65536u

static const char system_prompt[] =
    "You are the autocomplete of a note-taking editor. Each user message is the text of a "
    "note up to the cursor. Continue it exactly where it stops: finish the current word or "
    "sentence, or if the sentence is finished, write the next one. Write one sentence at "
    "most and stay on the current line. Begin your reply by repeating the last word of the "
    "note, even if that word is unfinished, and then go on from it, so that it is clear "
    "how your text joins the note; if the note ends with a space or a line break, repeat "
    "nothing. Keep the language and tone of the note, which may be English, Japanese or "
    "Markdown. In English use straight quotes and apostrophes. Never answer or comment on "
    "the note, and do not put quotation marks around your reply.";

/* Worked examples, sent as earlier turns of the conversation. A model keeps
 * to a form it has been shown far better than to one it has been told.
 * The repeated last word is how e200_complete_clean learns whether a space
 * belongs between the note and the suggestion. */
static const e200_chat_example examples[] = {
    {"I think that", "that it will work."},
    {"The meeting was resched", "rescheduled for Monday."},
    {"It was late. ", "We went home."},
    /* 今日は天気がいいので、散歩に -> 散歩に行きましょう。 */
    {"\xE4\xBB\x8A\xE6\x97\xA5\xE3\x81\xAF\xE5\xA4\xA9\xE6\xB0\x97\xE3\x81\x8C\xE3\x81\x84"
     "\xE3\x81\x84\xE3\x81\xAE\xE3\x81\xA7\xE3\x80\x81\xE6\x95\xA3\xE6\xAD\xA9\xE3\x81\xAB",
     "\xE6\x95\xA3\xE6\xAD\xA9\xE3\x81\xAB\xE8\xA1\x8C\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x97"
     "\xE3\x82\x87\xE3\x81\x86\xE3\x80\x82"},
};

/* ---- Request ------------------------------------------------------------ */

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

/* Add text as a JSON string. Bytes that are not valid UTF-8 become U+FFFD,
 * because the request must be valid even when the note is not. */
static void sb_json(strbuf *b, const char *s, size_t n)
{
    const char *p = s, *end = s + n;
    sb_add(b, "\"", 1);
    while (p < end) {
        uint32_t cp = e200_utf8_next(&p, end);
        char enc[8];
        if (cp == '"' || cp == '\\') {
            enc[0] = '\\';
            enc[1] = (char)cp;
            sb_add(b, enc, 2);
        } else if (cp == '\n') {
            sb_add(b, "\\n", 2);
        } else if (cp == '\t') {
            sb_add(b, "\\t", 2);
        } else if (cp < 0x20 || cp == 0x7F) {
            snprintf(enc, sizeof enc, "\\u%04x", (unsigned)cp);
            sb_add(b, enc, 6);
        } else {
            int len = e200_utf8_encode(cp, enc);
            sb_add(b, enc, (size_t)len);
        }
    }
    sb_add(b, "\"", 1);
}

char *e200_complete_chat_body(const e200_settings *s, int max_tokens, const char *system,
                              const e200_chat_example *ex, size_t n_ex, const char *text,
                              size_t len)
{
    strbuf b = {0};
    char num[32];
    sb_str(&b, "{\"model\":");
    sb_json(&b, s->model, strlen(s->model));
    snprintf(num, sizeof num, "%d", max_tokens);
    sb_str(&b, ",\"stream\":true,\"max_tokens\":");
    sb_str(&b, num);
    if (s->reasoning[0] && strcmp(s->reasoning, "off") != 0) {
        /* Without this a reasoning model spends the token limit on thinking
         * and the answer arrives late and cut short. */
        sb_str(&b, ",\"reasoning\":{\"effort\":");
        sb_json(&b, s->reasoning, strlen(s->reasoning));
        sb_str(&b, "}");
    }
    sb_str(&b, ",\"messages\":[{\"role\":\"system\",\"content\":");
    sb_json(&b, system, strlen(system));
    for (size_t i = 0; i < n_ex; i++) {
        sb_str(&b, "},{\"role\":\"user\",\"content\":");
        sb_json(&b, ex[i].user, strlen(ex[i].user));
        sb_str(&b, "},{\"role\":\"assistant\",\"content\":");
        sb_json(&b, ex[i].assistant, strlen(ex[i].assistant));
    }
    sb_str(&b, "},{\"role\":\"user\",\"content\":");
    sb_json(&b, text, len);
    sb_str(&b, "}]}");
    if (b.failed) {
        free(b.data);
        return NULL;
    }
    return b.data;
}

char *e200_complete_request(const e200_settings *s, const char *text, size_t len)
{
    return e200_complete_request_linked(s, NULL, 0, text, len);
}

/* Said before the linked notes, after the system prompt. */
static const char linked_intro[] =
    "\n\nThe note links to the notes below. They are background only: use their facts, "
    "names and terms where they fit, but never continue or quote them.\n\n";

char *e200_complete_request_linked(const e200_settings *s, const char *linked,
                                   size_t linked_len, const char *text, size_t len)
{
    if (!linked || linked_len == 0)
        return e200_complete_chat_body(s, MAX_TOKENS, system_prompt, examples,
                                       sizeof examples / sizeof examples[0], text, len);
    if (linked_len > E200_COMPLETE_LINKED_MAX) {
        linked_len = E200_COMPLETE_LINKED_MAX;
        while (linked_len > 0 && ((unsigned char)linked[linked_len] & 0xC0u) == 0x80u)
            linked_len--;
    }
    size_t a = sizeof system_prompt - 1, b = sizeof linked_intro - 1;
    char *system = malloc(a + b + linked_len + 1);
    if (!system) return NULL;
    memcpy(system, system_prompt, a);
    memcpy(system + a, linked_intro, b);
    memcpy(system + a + b, linked, linked_len);
    system[a + b + linked_len] = '\0';
    char *body = e200_complete_chat_body(s, MAX_TOKENS, system, examples,
                                         sizeof examples / sizeof examples[0], text, len);
    free(system);
    return body;
}

/* ---- JSON, as much as the answer stream needs --------------------------- */

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

/* p is at an opening quote. Returns the position after the closing one. */
static const char *skip_string(const char *p, const char *end)
{
    for (p++; p < end; p++) {
        if (*p == '\\')
            p++;
        else if (*p == '"')
            return p + 1;
    }
    return NULL;
}

static const char *skip_value(const char *p, const char *end)
{
    if (p >= end) return NULL;
    if (*p == '"') return skip_string(p, end);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < end) {
            if (*p == '"') {
                p = skip_string(p, end);
                if (!p) return NULL;
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            if ((*p == '}' || *p == ']') && --depth == 0) return p + 1;
            p++;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n') p++;
    return p;
}

/* p is at the '{' of an object. Returns the start of the value of `key`. */
static const char *find_key(const char *p, const char *end, const char *key)
{
    size_t key_len = strlen(key);
    if (p >= end || *p != '{') return NULL;
    p++;
    for (;;) {
        p = skip_ws(p, end);
        if (p >= end || *p != '"') return NULL;
        const char *name = p + 1;
        const char *after = skip_string(p, end);
        if (!after) return NULL;
        bool match = (size_t)(after - 1 - name) == key_len && memcmp(name, key, key_len) == 0;
        p = skip_ws(after, end);
        if (p >= end || *p != ':') return NULL;
        p = skip_ws(p + 1, end);
        if (match) return p < end ? p : NULL;
        p = skip_value(p, end);
        if (!p) return NULL;
        p = skip_ws(p, end);
        if (p < end && *p == ',') p++;
    }
}

static int hex4(const char *p, const char *end)
{
    if (end - p < 4) return -1;
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d = (c >= '0' && c <= '9')   ? c - '0'
                : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                                         : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

static void out_add(e200_stream *st, const char *s, size_t n)
{
    if (st->out_len + n + 1 > st->out_cap) {
        st->out_cap = st->out_len + 1; /* full: nothing after this is kept */
        return;
    }
    memcpy(st->out + st->out_len, s, n);
    st->out_len += n;
    st->out[st->out_len] = '\0';
}

static void out_cp(e200_stream *st, uint32_t cp)
{
    char enc[4];
    int n = e200_utf8_encode(cp, enc);
    if (n <= 0) n = e200_utf8_encode(E200_REPLACEMENT_CHAR, enc);
    out_add(st, enc, (size_t)n);
}

/* Decode the JSON string at p (an opening quote) onto the answer. */
static void out_json_string(e200_stream *st, const char *p, const char *end)
{
    for (p++; p < end && *p != '"'; p++) {
        if (*p != '\\') {
            out_add(st, p, 1);
            continue;
        }
        if (++p >= end) return;
        switch (*p) {
        case 'n': out_add(st, "\n", 1); break;
        case 't': out_add(st, "\t", 1); break;
        case 'r': out_add(st, "\r", 1); break;
        case 'b':
        case 'f': break;
        case 'u': {
            int hi = hex4(p + 1, end);
            if (hi < 0) return;
            p += 4;
            uint32_t cp = (uint32_t)hi;
            if (hi >= 0xD800 && hi <= 0xDBFF && end - p > 6 && p[1] == '\\' && p[2] == 'u') {
                int lo = hex4(p + 3, end);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000u + (((uint32_t)hi - 0xD800u) << 10) + ((uint32_t)lo - 0xDC00u);
                    p += 6;
                }
            }
            out_cp(st, cp); /* a lone surrogate comes out as U+FFFD */
            break;
        }
        default: out_add(st, p, 1); break; /* \" \\ \/ */
        }
    }
}

/* One "data:" payload of the stream. */
static void on_data(e200_stream *st, const char *p, const char *end)
{
    const char *v = find_key(p, end, "error");
    if (v && *v == '{') {
        st->api_error = true;
        const char *code = find_key(v, end, "code");
        if (code && *code >= '1' && *code <= '9') {
            long n = strtol(code, NULL, 10); /* the line is NUL-terminated */
            if (n >= 400 && n <= 599) st->http_status = (int)n;
        }
        return;
    }
    v = find_key(p, end, "choices");
    if (!v || *v != '[') return;
    v = skip_ws(v + 1, end);
    v = find_key(v, end, "delta");
    if (!v) return;
    v = find_key(v, end, "content");
    if (v && *v == '"') out_json_string(st, v, end);
}

/* ---- Response stream ---------------------------------------------------- */

enum { PH_STATUS, PH_HEADERS, PH_BODY, PH_DONE, PH_FAILED };
enum { CH_SIZE, CH_DATA, CH_DATA_END, CH_TRAILER };

void e200_stream_init(e200_stream *st, char *out, size_t cap)
{
    memset(st, 0, sizeof *st);
    st->out = out;
    st->out_cap = cap;
    if (cap) out[0] = '\0';
}

void e200_stream_free(e200_stream *st)
{
    free(st->line);
    st->line = NULL;
    st->line_cap = st->line_len = 0;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* If the header line starts with `name` (lower case, with its colon),
 * return its value. */
static const char *header_value(const char *line, const char *name)
{
    size_t n = strlen(name);
    for (size_t i = 0; i < n; i++)
        if (lower(line[i]) != name[i]) return NULL;
    line += n;
    while (*line == ' ' || *line == '\t') line++;
    return line;
}

static bool contains_nocase(const char *s, const char *word)
{
    size_t n = strlen(word);
    for (; *s; s++) {
        size_t i = 0;
        while (i < n && lower(s[i]) == word[i]) i++;
        if (i == n) return true;
    }
    return false;
}

/* One complete line of the body's event stream. */
static void on_line(e200_stream *st)
{
    char *line = st->line;
    size_t len = st->line_len;
    if (len > 0 && line[len - 1] == '\r') len--;
    line[len] = '\0';
    if (len == 0) { /* the end of an event */
        st->event[0] = '\0';
        return;
    }
    if (len > 6 && memcmp(line, "event:", 6) == 0) {
        const char *name = line + 6;
        while (*name == ' ') name++;
        snprintf(st->event, sizeof st->event, "%s", name);
        return;
    }
    if (len < 5 || memcmp(line, "data:", 5) != 0) return; /* a comment */
    const char *p = line + 5, *end = line + len;
    while (p < end && *p == ' ') p++;
    if (st->event[0]) {
        if (st->on_event) st->on_event(st->event_ctx, st->event, p, (size_t)(end - p));
    } else if (strcmp(p, "[DONE]") == 0)
        st->text_done = true;
    else if (*p == '{')
        on_data(st, p, end);
}

static void on_body(e200_stream *st, const char *data, size_t n)
{
    if (st->http_status != 200) return; /* an error page: the status says enough */
    if (st->on_raw) {
        if (st->audio_pcm) st->on_raw(st->event_ctx, data, n);
        return;
    }
    for (size_t i = 0; i < n; i++) {
        if (data[i] == '\n') {
            if (!st->skip_line && st->line) on_line(st);
            st->line_len = 0;
            st->skip_line = false;
            continue;
        }
        if (st->skip_line) continue;
        if (st->line_len + 2 > st->line_cap) {
            size_t cap = st->line_cap ? st->line_cap * 2 : 1024;
            char *p = cap <= LINE_MAX_BYTES ? realloc(st->line, cap) : NULL;
            if (!p) {
                st->skip_line = true;
                continue;
            }
            st->line = p;
            st->line_cap = cap;
        }
        st->line[st->line_len++] = data[i];
    }
}

/* Collect a line of the head into st->head. Returns true when it is
 * complete, with *used set to the bytes consumed. */
static bool head_line(e200_stream *st, const char *data, size_t n, size_t *used)
{
    for (size_t i = 0; i < n; i++) {
        if (data[i] == '\n') {
            if (st->head_len > 0 && st->head[st->head_len - 1] == '\r') st->head_len--;
            st->head[st->head_len] = '\0';
            st->head_len = 0;
            *used = i + 1;
            return true;
        }
        if (st->head_len < sizeof st->head - 1) st->head[st->head_len++] = data[i];
    }
    *used = n;
    return false;
}

static void on_header(e200_stream *st, const char *line)
{
    const char *v;
    if ((v = header_value(line, "transfer-encoding:")) != NULL) {
        if (contains_nocase(v, "chunked")) st->chunked = true;
    } else if ((v = header_value(line, "content-length:")) != NULL) {
        st->remaining = (size_t)strtoul(v, NULL, 10);
        st->until_close = false;
    } else if ((v = header_value(line, "connection:")) != NULL) {
        if (contains_nocase(v, "close")) st->keep_alive = false;
    } else if ((v = header_value(line, "content-type:")) != NULL) {
        st->audio_pcm = contains_nocase(v, "audio/pcm");
        const char *rate = strstr(v, "rate=");
        long n = rate ? strtol(rate + 5, NULL, 10) : 0;
        if (n >= 8000 && n <= 48000) st->audio_rate = (int)n;
    }
}

e200_stream_status e200_stream_feed(e200_stream *st, const char *data, size_t n)
{
    while (n > 0 && st->phase != PH_DONE && st->phase != PH_FAILED) {
        size_t used = 0;
        switch (st->phase) {
        case PH_STATUS:
            if (!head_line(st, data, n, &used)) break;
            if (strncmp(st->head, "HTTP/1.", 7) != 0 || strlen(st->head) < 12) {
                st->phase = PH_FAILED;
                break;
            }
            st->http_status = atoi(st->head + 9);
            st->keep_alive = st->head[7] != '0';
            st->until_close = true; /* until a header gives the length */
            st->phase = st->http_status >= 100 ? PH_HEADERS : PH_FAILED;
            break;
        case PH_HEADERS:
            if (!head_line(st, data, n, &used)) break;
            if (st->head[0] != '\0') {
                on_header(st, st->head);
                break;
            }
            /* The blank line: the body follows. */
            if (st->chunked) {
                st->until_close = false;
                st->chunk_phase = CH_SIZE;
                st->phase = PH_BODY;
            } else if (st->until_close) {
                st->keep_alive = false;
                st->phase = PH_BODY;
            } else {
                st->phase = st->remaining > 0 ? PH_BODY : PH_DONE;
            }
            break;
        default: /* PH_BODY */
            if (!st->chunked) {
                used = (st->until_close || n < st->remaining) ? n : st->remaining;
                on_body(st, data, used);
                if (!st->until_close) {
                    st->remaining -= used;
                    if (st->remaining == 0) st->phase = PH_DONE;
                }
                break;
            }
            switch (st->chunk_phase) {
            case CH_SIZE: {
                if (!head_line(st, data, n, &used)) break;
                char *stop = NULL;
                unsigned long size = strtoul(st->head, &stop, 16);
                if (stop == st->head) {
                    st->phase = PH_FAILED;
                    break;
                }
                st->remaining = (size_t)size;
                st->chunk_phase = size ? CH_DATA : CH_TRAILER;
                break;
            }
            case CH_DATA:
                used = n < st->remaining ? n : st->remaining;
                on_body(st, data, used);
                st->remaining -= used;
                if (st->remaining == 0) st->chunk_phase = CH_DATA_END;
                break;
            case CH_DATA_END:
                if (head_line(st, data, n, &used)) st->chunk_phase = CH_SIZE;
                break;
            default: /* CH_TRAILER: lines up to a blank one */
                if (head_line(st, data, n, &used) && st->head[0] == '\0') st->phase = PH_DONE;
                break;
            }
            break;
        }
        data += used;
        n -= used;
    }
    return st->phase == PH_DONE     ? E200_STREAM_DONE
           : st->phase == PH_FAILED ? E200_STREAM_FAILED
                                    : E200_STREAM_MORE;
}

/* ---- Cleaning the answer ------------------------------------------------ */

static bool is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static bool is_alnum(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* Length of a Markdown list marker ("- ", "* ", "+ ", "12. ") at s, or 0. */
static size_t list_marker(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i] == ' ') i++;
    size_t start = i;
    if (i < n && (s[i] == '-' || s[i] == '*' || s[i] == '+')) {
        i++;
    } else {
        while (i < n && s[i] >= '0' && s[i] <= '9') i++;
        if (i == start || i >= n || s[i] != '.') return 0;
        i++;
    }
    return (i < n && s[i] == ' ') ? i + 1 : 0;
}

/* How many bytes at the start of the reply repeat the end of the note. The
 * model is asked to begin with the note's last word; it may repeat more,
 * or nothing. A repeat counts only if it starts at the start of a word in
 * the note, so that "a" + "and so on" is not taken for one. */
static size_t repeated(const char *tail, size_t tail_len, const char *r, size_t r_len)
{
    size_t best = 0;
    size_t max = tail_len < r_len ? tail_len : r_len;
    for (size_t k = 1; k <= max; k++) {
        if (k < r_len && ((unsigned char)r[k] & 0xC0u) == 0x80u) continue; /* inside a character */
        size_t start = tail_len - k;
        if (memcmp(tail + start, r, k) != 0) continue;
        if (start == 0 || !is_alnum(tail[start - 1]) || !is_alnum(r[0])) best = k;
    }
    return best;
}

size_t e200_complete_clean(const char *raw, size_t len, const char *tail, size_t tail_len,
                           bool final, char *out, size_t cap)
{
    const char *p = raw, *end = raw + len;
    size_t n = 0;
    if (cap == 0) return 0;
    out[0] = '\0';

    bool after_blank = tail_len == 0 || is_blank(tail[tail_len - 1]);
    bool led_with_space = false;
    while (p < end && (*p == ' ' || *p == '\t')) {
        led_with_space = true;
        p++;
    }

    /* Take off what the reply repeats of the note. A reply that is, so far,
     * nothing but a repeat shows nothing. */
    size_t trimmed = tail_len;
    while (trimmed > 0 && is_blank(tail[trimmed - 1])) trimmed--;
    size_t r_len = (size_t)(end - p);
    size_t k = repeated(tail, tail_len, p, r_len);
    if (k == 0 && r_len <= trimmed && memcmp(tail + trimmed - r_len, p, r_len) == 0 &&
        (trimmed == r_len || !is_alnum(tail[trimmed - r_len - 1])))
        k = r_len;
    if (k == r_len) return 0;
    if (k == 0 && !final) {
        /* The start of a repeat may be all that has arrived so far. */
        /* Only near the end: the model repeats a word or two, and words
         * from further back turn up in a reply by chance. */
        for (size_t start = tail_len > 32 ? tail_len - 32 : 0; start + r_len < tail_len;
             start++) {
            bool word_start = start == 0 || !is_alnum(tail[start - 1]) || !is_alnum(p[0]);
            if (word_start && memcmp(tail + start, p, r_len) == 0) return 0;
        }
    }
    p += k;

    bool add_space = false;
    if (k > 0 || after_blank) {
        /* What follows a repeat is spaced as the model meant it. */
        while (after_blank && p < end && (*p == ' ' || *p == '\t')) p++;
    } else if (led_with_space) {
        add_space = true;
    } else {
        /* No repeat and no space. After a word or a closing sign, a reply
         * that starts with a word is a new word. */
        char last = tail[tail_len - 1];
        bool opens = strchr("([{<\"'`/-_#*@$~=+\\|^", last) != NULL;
        add_space = last > 0x20 && last < 0x7F && !opens && is_alnum(*p);
        /* On a list item, a reply that starts another item belongs on the
         * next line, which is not offered. */
        const char *line = tail + tail_len;
        while (line > tail && line[-1] != '\n') line--;
        if (list_marker(line, (size_t)(tail + tail_len - line)) > 0 &&
            list_marker(p, (size_t)(end - p)) > 0)
            return 0;
    }

    /* The suggestion is one line, for the line the cursor is on. A reply
     * that starts with a line end says that this line is complete. */
    if (add_space && p < end && *p != '\n' && *p != '\r' && cap > 1) out[n++] = ' ';
    while (p < end) {
        const char *at = p;
        uint32_t cp = e200_utf8_next(&p, end);
        if (cp == '\n' || cp == '\r') break;
        if (cp == '\t') cp = ' ';
        if (cp == E200_REPLACEMENT_CHAR && p - at == 1) {
            /* A malformed byte. At the very end of an answer that is still
             * arriving it is the start of a character: wait for the rest. */
            if (!final && end - at < 4) break;
            continue;
        }
        if (cp < 0x20 || cp == 0x7F) continue;
        size_t bytes = (size_t)(p - at);
        if (n + bytes + 1 > cap) break;
        memcpy(out + n, at, bytes);
        if (cp == ' ') out[n] = ' '; /* a tab is shown as a space */
        n += bytes;
    }
    if (final)
        while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = '\0';
    return n;
}

/* ---- Worker ------------------------------------------------------------- */

struct e200_complete {
    e200_settings settings;
    e200_url url;

    pthread_mutex_t lock;
    pthread_cond_t wake;
    int refs;          /* the owner and the worker */
    bool quit;

    /* The request waiting for the worker. */
    char *job;
    unsigned job_gen;
    uint64_t job_since;

    /* The request the owner cares about, and what is known of its answer. */
    unsigned gen;
    e200_complete_state state;
    e200_complete_error error;
    int http_status;
    char text[E200_COMPLETE_TEXT_MAX];
    size_t text_len;

    /* Used by the worker only. */
    e200_net_conn *conn;
    /* What happened to the current job, for the trace: the last state
     * published, and when (0: never) the connection was opened, the first
     * text and the whole text arrived. */
    e200_complete_state trace_state;
    e200_complete_error trace_error;
    uint64_t trace_opening, trace_opened, trace_first, trace_done;
    char answer[E200_COMPLETE_TEXT_MAX];
    char head[E200_SETTING_MAX * 2 + 512];
    char io[1024];
};

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static void release(e200_complete *c)
{
    pthread_mutex_lock(&c->lock);
    bool last = --c->refs == 0;
    pthread_mutex_unlock(&c->lock);
    if (!last) return;
    free(c->job);
    pthread_mutex_destroy(&c->lock);
    pthread_cond_destroy(&c->wake);
    /* The key should not linger in freed memory. */
    memset(&c->settings, 0, sizeof c->settings);
    memset(c->head, 0, sizeof c->head);
    free(c);
}

static void drop_conn(e200_complete *c)
{
    e200_net_close(c->conn);
    c->conn = NULL;
}

/* Publish the answer so far, if the owner still wants this request. */
static void publish(e200_complete *c, unsigned gen, const e200_stream *st,
                    e200_complete_state state, e200_complete_error error)
{
    c->trace_state = state;
    c->trace_error = error;
    if (st && st->out_len > 0 && !c->trace_first) c->trace_first = now_ms();
    if (state == E200_COMPLETE_DONE && !c->trace_done) c->trace_done = now_ms();
    pthread_mutex_lock(&c->lock);
    if (gen == c->gen && c->state == E200_COMPLETE_BUSY) {
        if (st) {
            memcpy(c->text, st->out, st->out_len + 1);
            c->text_len = st->out_len;
            c->http_status = st->http_status;
        }
        c->state = state;
        c->error = error;
    }
    pthread_mutex_unlock(&c->lock);
}

/* True if the worker should give up on the answer it is reading. */
static bool should_abandon(e200_complete *c, unsigned gen)
{
    pthread_mutex_lock(&c->lock);
    bool stop = c->quit;
    /* A newer request is waiting. Give this answer a moment to finish, so
     * the connection can be reused; a new handshake costs more. */
    if (c->job && gen != c->gen && now_ms() - c->job_since > DRAIN_MS) stop = true;
    pthread_mutex_unlock(&c->lock);
    return stop;
}

static void run_job_once(e200_complete *c, const char *body, unsigned gen)
{
    size_t body_len = strlen(body);
    bool default_port = strcmp(c->url.port, c->url.tls ? "443" : "80") == 0;
    int head_len = snprintf(c->head, sizeof c->head,
                            "POST %s HTTP/1.1\r\n"
                            "Host: %s%s%s\r\n"
                            "Authorization: Bearer %s\r\n"
                            "Content-Type: application/json\r\n"
                            "Accept: text/event-stream\r\n"
                            "X-Title: ESPuur200\r\n"
                            "Content-Length: %lu\r\n\r\n",
                            c->url.path, c->url.host, default_port ? "" : ":",
                            default_port ? "" : c->url.port, c->settings.api_key,
                            (unsigned long)body_len);
    if (head_len < 0 || (size_t)head_len >= sizeof c->head) {
        publish(c, gen, NULL, E200_COMPLETE_FAILED, E200_COMPLETE_ERR_PROTOCOL);
        return;
    }

    for (int attempt = 0; attempt < 2; attempt++) {
        /* A kept connection may have been closed by the server while it sat
         * idle. That shows as a failure before any byte of the answer, and
         * is worth one more try on a fresh connection. */
        bool reused = c->conn != NULL;
        if (!c->conn) {
            c->trace_opening = now_ms();
            c->conn = e200_net_open(&c->url, CONNECT_TIMEOUT_MS);
            c->trace_opened = now_ms();
        }
        if (!c->conn) break;
        if (!e200_net_write(c->conn, c->head, (size_t)head_len, WRITE_TIMEOUT_MS) ||
            !e200_net_write(c->conn, body, body_len, WRITE_TIMEOUT_MS)) {
            drop_conn(c);
            if (reused) continue;
            break;
        }

        e200_stream st;
        e200_stream_init(&st, c->answer, sizeof c->answer);
        uint64_t start = now_ms();
        bool got_bytes = false, retry = false;
        for (;;) {
            int n = e200_net_read(c->conn, c->io, sizeof c->io, READ_SLICE_MS);
            if (n == 0) {
                if (should_abandon(c, gen)) {
                    drop_conn(c);
                    break;
                }
                if (now_ms() - start > ANSWER_TIMEOUT_MS) {
                    drop_conn(c);
                    publish(c, gen, NULL, E200_COMPLETE_FAILED, E200_COMPLETE_ERR_TIMEOUT);
                    break;
                }
                continue;
            }
            if (n < 0) {
                drop_conn(c);
                if (st.until_close && st.http_status == 200)
                    publish(c, gen, &st, E200_COMPLETE_DONE, E200_COMPLETE_OK);
                else if (!got_bytes && reused)
                    retry = true;
                else
                    publish(c, gen, NULL, E200_COMPLETE_FAILED,
                            got_bytes ? E200_COMPLETE_ERR_PROTOCOL : E200_COMPLETE_ERR_CONNECT);
                break;
            }
            got_bytes = true;
            e200_stream_status status = e200_stream_feed(&st, c->io, (size_t)n);
            if (status == E200_STREAM_FAILED) {
                drop_conn(c);
                publish(c, gen, NULL, E200_COMPLETE_FAILED, E200_COMPLETE_ERR_PROTOCOL);
                break;
            }
            bool failed = st.api_error || (st.http_status != 200 && st.http_status != 0);
            if (status == E200_STREAM_DONE) {
                if (!st.keep_alive) drop_conn(c);
                publish(c, gen, &st, failed ? E200_COMPLETE_FAILED : E200_COMPLETE_DONE,
                        failed ? E200_COMPLETE_ERR_HTTP : E200_COMPLETE_OK);
                break;
            }
            if (failed && st.api_error) {
                /* An error in the middle of the stream: nothing more comes. */
                drop_conn(c);
                publish(c, gen, &st, E200_COMPLETE_FAILED, E200_COMPLETE_ERR_HTTP);
                break;
            }
            /* The text is complete once the server says so; the last bytes
             * of the response are still read, to keep the connection. */
            if (!failed)
                publish(c, gen, &st, st.text_done ? E200_COMPLETE_DONE : E200_COMPLETE_BUSY,
                        E200_COMPLETE_OK);
        }
        e200_stream_free(&st);
        if (!retry) return;
    }
    publish(c, gen, NULL, E200_COMPLETE_FAILED, E200_COMPLETE_ERR_CONNECT);
}

/* Run one job. With E200_COMPLETE_TRACE defined, write one line to stderr
 * per job: the times from the request being queued (the end of the pause,
 * or Space for a conversion), and how it ended. Never the text or the key. */
static void run_job(e200_complete *c, const char *body, unsigned gen, uint64_t queued)
{
    c->trace_state = E200_COMPLETE_IDLE;
    c->trace_error = E200_COMPLETE_OK;
    c->trace_opening = c->trace_opened = c->trace_first = c->trace_done = 0;
    uint64_t start = now_ms();
    run_job_once(c, body, gen);
#ifdef E200_COMPLETE_TRACE
    uint64_t end = now_ms();
    char open[48] = "kept";
    if (c->trace_opening)
        snprintf(open, sizeof open, "%lu (connect and TLS)",
                 (unsigned long)(c->trace_opened - c->trace_opening));
    char first[16] = "-", done[16] = "-";
    if (c->trace_first) snprintf(first, sizeof first, "%lu", (unsigned long)(c->trace_first - queued));
    if (c->trace_done) snprintf(done, sizeof done, "%lu", (unsigned long)(c->trace_done - queued));
    static const char *const states[] = {"idle", "busy", "done", "failed"};
    unsigned st = (unsigned)c->trace_state;
    fprintf(stderr,
            "[e200-complete] wait %lu, connection %s, first text %s, text done %s, end %lu ms;"
            " %s error %d, %lu body bytes\n",
            (unsigned long)(start - queued), open, first, done, (unsigned long)(end - queued),
            st < 4 ? states[st] : "?", (int)c->trace_error, (unsigned long)strlen(body));
#else
    (void)queued;
    (void)start;
#endif
}

static void *worker(void *arg)
{
    e200_complete *c = arg;
    pthread_mutex_lock(&c->lock);
    for (;;) {
        while (!c->quit && !c->job) pthread_cond_wait(&c->wake, &c->lock);
        if (c->quit) break;
        char *body = c->job;
        unsigned gen = c->job_gen;
        uint64_t queued = c->job_since;
        c->job = NULL;
        pthread_mutex_unlock(&c->lock);
        run_job(c, body, gen, queued);
        free(body);
        pthread_mutex_lock(&c->lock);
    }
    pthread_mutex_unlock(&c->lock);
    drop_conn(c);
    release(c);
    return NULL;
}

e200_complete *e200_complete_new(const e200_settings *s)
{
    e200_url url;
    if (s->api_key[0] == '\0' || !e200_url_parse(s->api_url, &url)) return NULL;
    /* The key goes into a header line, so it must not be able to end one. */
    if (strpbrk(s->api_key, "\r\n")) return NULL;
    e200_complete *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->settings = *s;
    c->url = url;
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

void e200_complete_free(e200_complete *c)
{
    if (!c) return;
    pthread_mutex_lock(&c->lock);
    c->quit = true;
    c->gen++;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    /* The worker may be in the middle of a connection attempt. It is not
     * waited for: it lets go of its share when it notices. */
    release(c);
}

bool e200_complete_start(e200_complete *c, const char *text, size_t len)
{
    return e200_complete_start_linked(c, NULL, 0, text, len);
}

bool e200_complete_start_linked(e200_complete *c, const char *linked, size_t linked_len,
                                const char *text, size_t len)
{
    if (len > E200_COMPLETE_CONTEXT_MAX) {
        text += len - E200_COMPLETE_CONTEXT_MAX;
        len = E200_COMPLETE_CONTEXT_MAX;
        /* Start on a character boundary. */
        while (len > 0 && ((unsigned char)*text & 0xC0u) == 0x80u) {
            text++;
            len--;
        }
    }
    char *body = e200_complete_request_linked(&c->settings, linked, linked_len, text, len);
    if (!body) return false;
    e200_complete_send(c, body);
    return true;
}

void e200_complete_send(e200_complete *c, char *body)
{
    pthread_mutex_lock(&c->lock);
    free(c->job);
    c->job = body;
    c->job_gen = ++c->gen;
    c->job_since = now_ms();
    c->state = E200_COMPLETE_BUSY;
    c->error = E200_COMPLETE_OK;
    c->http_status = 0;
    c->text_len = 0;
    c->text[0] = '\0';
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
}

const e200_settings *e200_complete_settings(const e200_complete *c)
{
    return &c->settings;
}

void e200_complete_cancel(e200_complete *c)
{
    pthread_mutex_lock(&c->lock);
    c->gen++;
    free(c->job);
    c->job = NULL;
    c->state = E200_COMPLETE_IDLE;
    c->text_len = 0;
    c->text[0] = '\0';
    pthread_mutex_unlock(&c->lock);
}

e200_complete_state e200_complete_poll(e200_complete *c, char *out, size_t cap, size_t *len,
                                       e200_complete_error *err, int *http_status)
{
    pthread_mutex_lock(&c->lock);
    e200_complete_state state = c->state;
    size_t n = 0;
    if (out && cap > 0) {
        n = c->text_len < cap - 1 ? c->text_len : cap - 1;
        memcpy(out, c->text, n);
        out[n] = '\0';
    }
    if (len) *len = n;
    if (err) *err = c->error;
    if (http_status) *http_status = c->http_status;
    pthread_mutex_unlock(&c->lock);
    return state;
}
