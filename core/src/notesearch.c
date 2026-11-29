#define _POSIX_C_SOURCE 200809L

#include "e200/notesearch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "e200/markdown.h"

/* Bytes of a line shown before a match, so that the match is in sight. */
#define LEAD 24

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool same_nocase(const char *a, const char *b)
{
    for (; *a && lower(*a) == lower(*b); a++, b++) {
    }
    return lower(*a) == lower(*b);
}

void e200_ns_init(e200_ns *s)
{
    memset(s, 0, sizeof *s);
    s->target_note = -1;
    s->given = -1;
    s->done = true;
}

static char *dup_n(const char *t, size_t n)
{
    char *p = malloc(n + 1);
    if (p) {
        memcpy(p, t, n);
        p[n] = '\0';
    }
    return p;
}

void e200_ns_free(e200_ns *s)
{
    for (size_t i = 0; i < s->count; i++) free(s->rows[i].text);
    free(s->rows);
    free(s->pat);
    free(s->target);
    e200_vault_index_free(&s->index);
    e200_ns_init(s);
}

void e200_ns_stop(e200_ns *s)
{
    s->done = true;
}

const char *e200_ns_path(const e200_ns *s, const e200_ns_row *row)
{
    return row->note >= 0 && (size_t)row->note < s->index.count ? s->index.paths[row->note] : "";
}

bool e200_ns_add(e200_ns *s, long note, unsigned long line, size_t col, size_t len, int level,
                 const char *text, size_t n)
{
    if (s->count >= E200_NS_MAX_ROWS) {
        s->truncated = true;
        s->done = true;
        return false;
    }
    if (s->count == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 32;
        e200_ns_row *p = realloc(s->rows, cap * sizeof *p);
        if (!p) {
            s->failed = s->done = true;
            return false;
        }
        s->rows = p;
        s->cap = cap;
    }
    if (n >= E200_NS_ROW_TEXT) {
        n = E200_NS_ROW_TEXT - 1;
        while (n > 0 && ((unsigned char)text[n] & 0xC0u) == 0x80u) n--;
    }
    char *copy = malloc(n + 1);
    if (!copy) {
        s->failed = s->done = true;
        return false;
    }
    memcpy(copy, text, n);
    copy[n] = '\0';
    s->rows[s->count++] = (e200_ns_row){note, line, col, len, level, copy, 0};
    return true;
}

static bool start(e200_ns *s, e200_ns_kind kind, const char *root)
{
    e200_ns_init(s);
    s->kind = kind;
    s->done = false;
    s->root = root;
    if (!e200_vault_scan(root, &s->index)) return false;
    s->truncated = s->index.truncated;
    return true;
}

bool e200_ns_start_text(e200_ns *s, const char *root, const char *pat, bool case_sensitive)
{
    size_t n = strlen(pat);
    if (n == 0 || n >= E200_NS_PAT_MAX || !start(s, E200_NS_TEXT, root) ||
        !(s->pat = dup_n(pat, n))) {
        e200_ns_free(s);
        return false;
    }
    s->pat_len = n;
    s->case_sensitive = case_sensitive;
    return true;
}

static long note_of(const e200_ns *s, const char *path)
{
    for (size_t i = 0; i < s->index.count; i++)
        if (same_nocase(s->index.paths[i], path)) return (long)i;
    return -1;
}

bool e200_ns_start_links(e200_ns *s, const char *root, const char *target)
{
    if (!start(s, E200_NS_LINKS, root) || !(s->target = dup_n(target, strlen(target)))) {
        e200_ns_free(s);
        return false;
    }
    s->target_note = note_of(s, target);
    return true;
}

/* ---- One note ----------------------------------------------------------- */

/* The first match of the pattern in the line, or len. */
static size_t find_in(const e200_ns *s, const char *line, size_t len)
{
    size_t n = s->pat_len;
    if (n > len) return len;
    for (size_t i = 0; i + n <= len; i++) {
        size_t k = 0;
        if (s->case_sensitive)
            while (k < n && line[i + k] == s->pat[k]) k++;
        else
            while (k < n && lower(line[i + k]) == lower(s->pat[k])) k++;
        if (k == n) return i;
    }
    return len;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Whether an inline link's destination, in the note at `from`, leads to
 * the target. */
static bool inline_leads(const e200_ns *s, const char *from, const char *dest, size_t n)
{
    char d[E200_PATH_MAX];
    size_t o = 0;
    for (size_t i = 0; i < n && dest[i] != '#'; i++) {
        int hi, lo;
        if (o + 1 >= sizeof d) return false;
        if (dest[i] == '%' && i + 2 < n && (hi = hex_value(dest[i + 1])) >= 0 &&
            (lo = hex_value(dest[i + 2])) >= 0 && (hi || lo)) {
            d[o++] = (char)(hi * 16 + lo);
            i += 2;
        } else {
            d[o++] = dest[i];
        }
    }
    d[o] = '\0';
    if (o == 0 || strstr(d, "://") || strncmp(d, "mailto:", 7) == 0) return false;
    char dir[E200_PATH_MAX], path[E200_PATH_MAX];
    if (d[0] == '/') {
        if (!e200_path_join(path, sizeof path, ".", d + 1)) return false;
    } else {
        e200_path_dir(from, dir, sizeof dir);
        if (!e200_path_join(path, sizeof path, dir, d)) return false;
    }
    return e200_path_normalize(path) && same_nocase(path, s->target);
}

/* The first link in the line that leads to the target, or false. */
static bool link_to_target(const e200_ns *s, const char *from, const char *line, size_t len,
                           e200_md_link *out)
{
    if (!memchr(line, '[', len)) return false;
    size_t p = 0;
    e200_md_link link;
    while (e200_md_next_link(line, len, p, &link)) {
        p = link.end;
        if (link.kind == E200_MD_LINK_WIKI) {
            if (link.target_len > 0 && s->target_note >= 0 &&
                e200_vault_find(&s->index, line + link.target, link.target_len) ==
                    s->target_note) {
                *out = link;
                return true;
            }
        } else if (inline_leads(s, from, line + link.target, link.target_len)) {
            *out = link;
            return true;
        }
    }
    return false;
}

/* The row for a line found: the line from a little before the match, its
 * leading blanks left out and its tabs made spaces. */
static bool add_hit(e200_ns *s, long note, unsigned long line_no, const char *line, size_t len,
                    size_t col, size_t n)
{
    size_t first = 0;
    while (first < len && (line[first] == ' ' || line[first] == '\t')) first++;
    size_t from = col > first + LEAD ? col - LEAD : first;
    while (from > first && ((unsigned char)line[from] & 0xC0u) == 0x80u) from--;
    char text[E200_NS_ROW_TEXT + 4];
    size_t o = 0;
    if (from > first) {
        memcpy(text, "...", 3);
        o = 3;
    }
    size_t mark = o + (col - from);
    for (size_t i = from; i < len && o < E200_NS_ROW_TEXT; i++)
        text[o++] = line[i] == '\t' ? ' ' : line[i];
    if (!e200_ns_add(s, note, line_no, col, n, 0, text, o)) return false;
    s->rows[s->count - 1].mark = mark;
    return true;
}

bool e200_ns_scan(e200_ns *s, long note, const char *text, size_t len)
{
    const char *from = note >= 0 ? s->index.paths[note] : "";
    if (s->kind == E200_NS_LINKS && note == s->target_note) return true;
    bool named = false, fenced = false;
    unsigned long line_no = 1;
    size_t ls = 0;
    while (ls <= len && !s->done) {
        const char *nl = memchr(text + ls, '\n', len - ls);
        size_t le = nl ? (size_t)(nl - text) : len;
        size_t ll = le - ls;
        if (ll > 0 && text[ls + ll - 1] == '\r') ll--;
        const char *line = text + ls;
        size_t at = ll, n = 0;
        if (s->kind == E200_NS_TEXT) {
            at = find_in(s, line, ll);
            n = s->pat_len;
        } else if (e200_md_is_fence(line, ll)) {
            fenced = !fenced;
        } else if (!fenced) {
            e200_md_link link;
            if (link_to_target(s, from, line, ll, &link)) {
                at = link.start;
                n = link.end - link.start;
            }
        }
        if (at < ll) {
            if (!named) {
                if (!e200_ns_add(s, note, 0, 0, 0, 0, from, strlen(from))) return false;
                s->notes++;
                named = true;
            }
            if (!add_hit(s, note, line_no, line, ll, at, n)) return false;
            s->hits++;
        }
        if (!nl) break;
        ls = le + 1;
        line_no++;
    }
    return !s->failed;
}

void e200_ns_give(e200_ns *s, const char *path, const char *text, size_t len)
{
    long note = note_of(s, path);
    if (note < 0 || s->done) return;
    s->given = note;
    e200_ns_scan(s, note, text, len);
}

/* Read a note whole. Returns NULL if it cannot be read or is too large. */
static char *read_note(const char *path, size_t *len)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || (unsigned long long)st.st_size > E200_NS_FILE_MAX)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = (size_t)st.st_size;
    char *buf = malloc(cap ? cap : 1);
    size_t n = buf ? fread(buf, 1, cap, f) : 0;
    fclose(f);
    *len = n;
    return buf;
}

bool e200_ns_step(e200_ns *s, size_t budget)
{
    if (s->done) return false;
    size_t before = s->count, read = 0;
    while (s->next < s->index.count && !s->done) {
        size_t i = s->next++;
        if ((long)i == s->given) continue;
        if (s->kind == E200_NS_LINKS && (long)i == s->target_note) continue;
        char path[E200_PATH_MAX];
        if (!e200_path_join(path, sizeof path, s->root, s->index.paths[i])) continue;
        size_t len = 0;
        char *text = read_note(path, &len);
        if (!text) continue; /* unreadable or too large: passed over */
        e200_ns_scan(s, (long)i, text, len);
        free(text);
        read += len + 1024; /* opening a file costs something, however small */
        if (read >= budget) break;
    }
    if (s->next >= s->index.count) s->done = true;
    return s->count != before || s->done;
}
