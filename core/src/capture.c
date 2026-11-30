#define _POSIX_C_SOURCE 200809L /* gmtime_r */
/* Captures kept on the card until the Hub has them (capture.h). */
#include "e200/capture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/safefile.h"
#include "e200/utf8.h"

bool e200_capture_store_init(e200_capture_store *st, const char *root)
{
    memset(st, 0, sizeof *st);
    if (!root) return false;
    int a = snprintf(st->pending, sizeof st->pending, "%s%s/pending", root, E200_CAPTURE_DIR);
    int b = snprintf(st->sent, sizeof st->sent, "%s%s/sent", root, E200_CAPTURE_DIR);
    int c = snprintf(st->rejected, sizeof st->rejected, "%s%s/rejected", root, E200_CAPTURE_DIR);
    /* Room for "/ID.json" and safefile's suffix after each. */
    size_t room = E200_CAPTURE_ID_SIZE + 16;
    if (a < 0 || b < 0 || c < 0 || (size_t)a + room >= sizeof st->pending ||
        (size_t)b + room >= sizeof st->sent || (size_t)c + room >= sizeof st->rejected) {
        memset(st, 0, sizeof *st);
        return false;
    }
    return true;
}

bool e200_capture_store_ready(const e200_capture_store *st)
{
    return st->pending[0] && e200_path_make_dirs(st->pending) &&
           e200_path_make_dirs(st->sent) && e200_path_make_dirs(st->rejected);
}

/* ---- IDs ------------------------------------------------------------------ */

void e200_capture_make_id(char out[E200_CAPTURE_ID_SIZE], int64_t unix_ms, const uint8_t rnd[10])
{
    uint8_t b[16];
    uint64_t ms = unix_ms > 0 ? (uint64_t)unix_ms : 0;
    for (int i = 0; i < 6; i++) b[i] = (uint8_t)(ms >> (40 - 8 * i));
    memcpy(b + 6, rnd, 10);
    b[6] = (uint8_t)(0x70 | (b[6] & 0x0F)); /* version 7 */
    b[8] = (uint8_t)(0x80 | (b[8] & 0x3F)); /* the RFC's variant */
    static const char hex[] = "0123456789abcdef";
    size_t o = 0;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[o++] = '-';
        out[o++] = hex[b[i] >> 4];
        out[o++] = hex[b[i] & 0x0F];
    }
    out[o] = '\0';
}

bool e200_capture_id_valid(const char *s)
{
    if (!s || strlen(s) != E200_CAPTURE_ID_SIZE - 1) return false;
    for (int i = 0; i < E200_CAPTURE_ID_SIZE - 1; i++) {
        char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return s[14] == '7' && (s[19] == '8' || s[19] == '9' || s[19] == 'a' || s[19] == 'b');
}

/* ---- The file --------------------------------------------------------------- */

typedef struct {
    char *data;
    size_t len, cap;
    bool failed;
} strbuf;

static void sb_add(strbuf *b, const char *s, size_t n)
{
    if (b->failed) return;
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 512;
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

/* Text as a JSON string; bytes that are not UTF-8 become U+FFFD. */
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

/* A time as a JSON value: a quoted ISO 8601 UTC string, or null. */
static void iso_ms(char *out, size_t cap, int64_t unix_ms)
{
    time_t t = (time_t)(unix_ms / 1000);
    struct tm tm;
    if (unix_ms > 0 && gmtime_r(&t, &tm))
        snprintf(out, cap, "\"%04d-%02d-%02dT%02d:%02d:%02d.%03dZ\"", tm.tm_year + 1900,
                 tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                 (int)(unix_ms % 1000));
    else
        snprintf(out, cap, "null");
}

static void sb_field(strbuf *b, const char *name, const char *value)
{
    sb_str(b, ",\"");
    sb_str(b, name);
    sb_str(b, "\":");
    sb_json(b, value ? value : "", value ? strlen(value) : 0);
}

char *e200_capture_json(const e200_capture *c, size_t *len)
{
    strbuf b = {0};
    char num[128];
    snprintf(num, sizeof num, "{\"schema\":%d,\"id\":", E200_CAPTURE_SCHEMA);
    sb_str(&b, num);
    sb_json(&b, c->id, strlen(c->id));
    sb_field(&b, "kind", c->kind ? c->kind : "text");
    sb_str(&b, ",\"captured_at\":");
    iso_ms(num, sizeof num, c->unix_ms);
    sb_str(&b, num);
    sb_field(&b, "tz", c->tz);
    snprintf(num, sizeof num, ",\"uptime_ms\":%llu", (unsigned long long)c->uptime_ms);
    sb_str(&b, num);
    sb_field(&b, "device", c->device);
    sb_field(&b, "app", c->app);
    sb_field(&b, "where", c->where);
    if (c->audio_bytes > 0) {
        snprintf(num, sizeof num, ",\"audio\":\"%s.wav\"", c->id);
        sb_str(&b, num);
        snprintf(num, sizeof num, ",\"audio_bytes\":%llu,\"duration_ms\":%lu,\"sample_rate\":%d",
                 (unsigned long long)c->audio_bytes, (unsigned long)c->duration_ms,
                 c->sample_rate);
        sb_str(&b, num);
        if (c->interrupted) sb_str(&b, ",\"interrupted\":true");
        if (c->use) sb_field(&b, "use", c->use);
    }
    if (c->segments > 0) {
        snprintf(num, sizeof num, ",\"audio_format\":\"ogg-opus\",\"bitrate\":%d", c->bitrate);
        sb_str(&b, num);
        snprintf(num, sizeof num, ",\"segment_ms\":%lu,\"duration_ms\":%lu",
                 (unsigned long)c->segment_ms, (unsigned long)c->duration_ms);
        sb_str(&b, num);
        sb_str(&b, ",\"segments\":[");
        for (int i = 0; i < c->segments; i++) {
            snprintf(num, sizeof num, "%s{\"file\":\"%s.%03d.opus\",\"bytes\":%llu}", i ? "," : "",
                     c->id, i, (unsigned long long)c->segment_bytes[i]);
            sb_str(&b, num);
        }
        sb_str(&b, "],\"bookmarks\":[");
        for (int i = 0; i < c->nbookmarks; i++) {
            char at[40];
            iso_ms(at, sizeof at, c->bookmarks[i].unix_ms);
            snprintf(num, sizeof num, "%s{\"at_ms\":%lu,\"at\":%s}", i ? "," : "",
                     (unsigned long)c->bookmarks[i].at_ms, at);
            sb_str(&b, num);
        }
        sb_str(&b, "]");
        if (c->interrupted) sb_str(&b, ",\"interrupted\":true");
    }
    sb_str(&b, ",\"text\":");
    sb_json(&b, c->text ? c->text : "", c->text ? c->text_len : 0);
    sb_str(&b, "}\n");
    if (b.failed) {
        free(b.data);
        return NULL;
    }
    if (len) *len = b.len;
    return b.data;
}

static bool file_in_ext(const char *dir, const char *id, const char *ext, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/%s%s", dir, id, ext);
    return n > 0 && (size_t)n < cap;
}

static bool file_in(const char *dir, const char *id, char *out, size_t cap)
{
    return file_in_ext(dir, id, ".json", out, cap);
}

bool e200_capture_audio_path(const e200_capture_store *st, const char *id, char *out, size_t cap)
{
    return e200_capture_id_valid(id) && file_in_ext(st->pending, id, ".wav", out, cap);
}

bool e200_capture_segment_path(const e200_capture_store *st, const char *id, int i, char *out,
                               size_t cap)
{
    char ext[16];
    snprintf(ext, sizeof ext, ".%03d.opus", i);
    return e200_capture_id_valid(id) && i >= 0 && i < 1000 &&
           file_in_ext(st->pending, id, ext, out, cap);
}

bool e200_capture_bookmarks_path(const e200_capture_store *st, const char *id, char *out,
                                 size_t cap)
{
    return e200_capture_id_valid(id) && file_in_ext(st->pending, id, ".bookmarks.jsonl", out, cap);
}

static bool move_file(const char *pending, const char *dir, const char *id, const char *ext);

/* Move (or with to NULL remove) a recording's segments and bookmarks. */
static bool move_recording(const char *from_dir, const char *to_dir, const char *id)
{
    bool ok = true;
    for (int i = 0; i < 1000; i++) {
        char ext[16], path[E200_PATH_MAX];
        snprintf(ext, sizeof ext, ".%03d.opus", i);
        if (!file_in_ext(from_dir, id, ext, path, sizeof path) ||
            e200_path_stat(path) != E200_PATH_FILE)
            break;
        if (to_dir) ok = move_file(from_dir, to_dir, id, ext) && ok;
        else remove(path);
    }
    char path[E200_PATH_MAX];
    if (to_dir) ok = move_file(from_dir, to_dir, id, ".bookmarks.jsonl") && ok;
    else if (file_in_ext(from_dir, id, ".bookmarks.jsonl", path, sizeof path)) remove(path);
    return ok;
}

/* Move pending/ID.EXT to DIR, if it is there. */
static bool move_file(const char *pending, const char *dir, const char *id, const char *ext)
{
    char from[E200_PATH_MAX], to[E200_PATH_MAX];
    if (!file_in_ext(pending, id, ext, from, sizeof from) || !file_in_ext(dir, id, ext, to, sizeof to))
        return false;
    if (e200_path_stat(from) != E200_PATH_FILE) return true;
    /* FAT will not rename over a file: one there (a send that was answered
     * twice) is the same capture. */
    if (e200_path_stat(to) == E200_PATH_FILE) return remove(from) == 0;
    return rename(from, to) == 0;
}

bool e200_capture_pending_path(const e200_capture_store *st, const char *id, char *out,
                               size_t cap)
{
    return e200_capture_id_valid(id) && file_in(st->pending, id, out, cap);
}

bool e200_capture_save(const e200_capture_store *st, const e200_capture *c)
{
    char path[E200_PATH_MAX];
    if (!e200_capture_store_ready(st) || !e200_capture_pending_path(st, c->id, path, sizeof path))
        return false;
    size_t len = 0;
    char *json = e200_capture_json(c, &len);
    if (!json) return false;
    FILE *f = e200_safe_begin(path);
    bool ok = f && fwrite(json, 1, len, f) == len;
    free(json);
    return f && e200_safe_finish(f, path, ok);
}

/* ---- The queue ---------------------------------------------------------------- */

/* The ID a file name in pending or sent stands for, or false. */
static bool id_of(const char *name, char id[E200_CAPTURE_ID_SIZE])
{
    size_t n = strlen(name);
    if (n != E200_CAPTURE_ID_SIZE - 1 + 5 || strcmp(name + n - 5, ".json") != 0) return false;
    memcpy(id, name, E200_CAPTURE_ID_SIZE - 1);
    id[E200_CAPTURE_ID_SIZE - 1] = '\0';
    return e200_capture_id_valid(id);
}

int e200_capture_pending(const e200_capture_store *st, char (*ids)[E200_CAPTURE_ID_SIZE], int max)
{
    e200_dir_list list;
    if (!st->pending[0] || !e200_dir_read(st->pending, &list)) return -1;
    /* e200_dir_read sorts by name, which for these IDs is by time. */
    int count = 0;
    for (size_t i = 0; i < list.count; i++) {
        char id[E200_CAPTURE_ID_SIZE];
        if (list.items[i].is_dir || !id_of(list.items[i].name, id)) continue;
        if (count < max) memcpy(ids[count], id, sizeof id);
        count++;
    }
    e200_dir_free(&list);
    return count;
}

bool e200_capture_done(const e200_capture_store *st, const char *id, bool rejected)
{
    char from[E200_PATH_MAX];
    if (!e200_capture_pending_path(st, id, from, sizeof from) ||
        e200_path_stat(from) != E200_PATH_FILE)
        return false;
    const char *dir = rejected ? st->rejected : st->sent;
    if (!e200_path_make_dirs(dir)) return false;
    /* The JSON first: once it has gone, the capture is no longer pending,
     * and audio left behind (a cut between the two) is moved at the next
     * start (e200_capture_recover). */
    return move_file(st->pending, dir, id, ".json") && move_file(st->pending, dir, id, ".wav") &&
           move_recording(st->pending, dir, id);
}

int e200_capture_tidy(const e200_capture_store *st, int keep)
{
    e200_dir_list list;
    if (!st->sent[0] || !e200_dir_read(st->sent, &list)) return 0;
    int files = 0, removed = 0;
    for (size_t i = 0; i < list.count; i++) {
        char id[E200_CAPTURE_ID_SIZE];
        if (!list.items[i].is_dir && id_of(list.items[i].name, id)) files++;
    }
    /* Oldest first: remove from the front until `keep` are left. */
    for (size_t i = 0; i < list.count && files - removed > keep; i++) {
        char id[E200_CAPTURE_ID_SIZE], path[E200_PATH_MAX];
        if (list.items[i].is_dir || !id_of(list.items[i].name, id)) continue;
        if (file_in_ext(st->sent, id, ".wav", path, sizeof path)) remove(path);
        move_recording(st->sent, NULL, id);
        if (file_in(st->sent, id, path, sizeof path) && remove(path) == 0) removed++;
        else break;
    }
    e200_dir_free(&list);
    return removed;
}
