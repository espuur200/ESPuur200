#include "e200/markdown.h"

#include <string.h>

#include "e200/grid.h"

static bool is_word_byte(char c)
{
    unsigned char u = (unsigned char)c;
    return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u >= 0x80;
}

static void mark(uint8_t *attrs, size_t from, size_t to, unsigned flag)
{
    for (size_t i = from; i < to; i++) attrs[i] |= (uint8_t)flag;
}

/* Index of the first byte c in [from, len), or len. */
static size_t find_byte(const char *line, size_t len, size_t from, char c)
{
    if (from >= len) return len;
    const char *p = memchr(line + from, c, len - from);
    return p ? (size_t)(p - line) : len;
}

bool e200_md_is_fence(const char *line, size_t len)
{
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') i++;
    if (i + 3 > len) return false;
    char c = line[i];
    return (c == '`' || c == '~') && line[i + 1] == c && line[i + 2] == c;
}

/* Parse a link that starts exactly at `at`, which must hold '['. */
static bool link_here(const char *line, size_t len, size_t at, e200_md_link *out)
{
    if (at + 1 < len && line[at + 1] == '[') {
        /* [[target#heading|shown]] */
        size_t inner = at + 2;
        size_t close = inner;
        for (;;) {
            close = find_byte(line, len, close, ']');
            if (close + 1 >= len) return false;
            if (line[close + 1] == ']') break;
            close++;
        }
        size_t t0 = inner, t1 = inner;
        while (t1 < close && line[t1] != '#' && line[t1] != '|') t1++;
        size_t f0 = t1, f1 = t1;
        if (t1 < close && line[t1] == '#') {
            f0 = f1 = t1 + 1;
            while (f1 < close && line[f1] != '|') f1++;
        }
        while (t0 < t1 && line[t0] == ' ') t0++;
        while (t1 > t0 && line[t1 - 1] == ' ') t1--;
        while (f0 < f1 && line[f0] == ' ') f0++;
        while (f1 > f0 && line[f1 - 1] == ' ') f1--;
        if (close == inner) return false; /* "[[]]" is not a link */
        out->kind = E200_MD_LINK_WIKI;
        out->start = at;
        out->end = close + 2;
        out->target = t0;
        out->target_len = t1 - t0;
        out->frag = f0;
        out->frag_len = f1 - f0;
        return true;
    }

    /* [text](destination "title") */
    size_t rb = find_byte(line, len, at + 1, ']');
    if (rb + 1 >= len || line[rb + 1] != '(') return false;
    size_t rp = find_byte(line, len, rb + 2, ')');
    if (rp >= len) return false;
    size_t t0 = rb + 2, t1 = rp;
    while (t0 < t1 && line[t0] == ' ') t0++;
    if (t0 < t1 && line[t0] == '<') {
        size_t gt = find_byte(line, t1, t0, '>');
        if (gt < t1) {
            t0++;
            t1 = gt;
        }
    } else {
        size_t sp = find_byte(line, t1, t0, ' ');
        t1 = sp; /* a title may follow the destination */
    }
    out->kind = E200_MD_LINK_INLINE;
    out->start = at;
    out->end = rp + 1;
    out->target = t0;
    out->target_len = t1 - t0;
    size_t hash = find_byte(line, t1, t0, '#');
    out->frag = hash < t1 ? hash + 1 : t1;
    out->frag_len = hash < t1 ? t1 - hash - 1 : 0;
    return true;
}

/* The first link starting at or after `from` when scanning from `scan`,
 * which must not lie inside a code span or a link. */
static bool next_link(const char *line, size_t len, size_t scan, size_t from, e200_md_link *out)
{
    size_t i = scan;
    while (i < len) {
        char c = line[i];
        if (c == '\\') {
            i += 2;
        } else if (c == '`') {
            size_t close = find_byte(line, len, i + 1, '`');
            i = close < len ? close + 1 : i + 1; /* links inside code do not count */
        } else if (c == '[') {
            e200_md_link link;
            if (link_here(line, len, i, &link)) {
                if (link.start >= from) {
                    *out = link;
                    return true;
                }
                i = link.end;
            } else {
                i++;
            }
        } else {
            i++;
        }
    }
    return false;
}

bool e200_md_next_link(const char *line, size_t len, size_t from, e200_md_link *out)
{
    /* From the start of the line, so that code spans are known. */
    return next_link(line, len, 0, from, out);
}

bool e200_md_link_at(const char *line, size_t len, size_t pos, e200_md_link *out)
{
    e200_md_link link;
    size_t scan = 0;
    while (next_link(line, len, scan, 0, &link)) {
        if (pos < link.start) return false;
        if (pos < link.end) {
            if (out) *out = link;
            return true;
        }
        scan = link.end;
    }
    return false;
}

int e200_md_heading(const char *line, size_t len, size_t *text, size_t *text_len)
{
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') i++;
    size_t h = i;
    while (h < len && line[h] == '#') h++;
    if (h == i || h - i > 6 || (h < len && line[h] != ' ' && line[h] != '\t')) return 0;
    size_t t0 = h, t1 = len;
    while (t0 < t1 && (line[t0] == ' ' || line[t0] == '\t')) t0++;
    while (t1 > t0 && (line[t1 - 1] == ' ' || line[t1 - 1] == '\t' || line[t1 - 1] == '\r')) t1--;
    /* A closing run of '#' after a space is not part of the text. */
    size_t c = t1;
    while (c > t0 && line[c - 1] == '#') c--;
    if (c < t1 && (c == t0 || line[c - 1] == ' ' || line[c - 1] == '\t')) {
        t1 = c;
        while (t1 > t0 && (line[t1 - 1] == ' ' || line[t1 - 1] == '\t')) t1--;
    }
    if (text) *text = t0;
    if (text_len) *text_len = t1 - t0;
    return (int)(h - i);
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool e200_md_heading_matches(const char *heading, size_t len, const char *frag, size_t frag_len)
{
    while (frag_len > 0 && frag[0] == ' ') frag++, frag_len--;
    while (frag_len > 0 && frag[frag_len - 1] == ' ') frag_len--;
    if (frag_len == 0) return false;
    if (len == frag_len) {
        size_t k = 0;
        while (k < len && lower(heading[k]) == lower(frag[k])) k++;
        if (k == len) return true;
    }
    /* The anchor GitHub makes: letters, digits and anything not ASCII kept
     * (ASCII in lower case), spaces made '-', '-' and '_' kept, the rest of
     * ASCII dropped. */
    size_t f = 0;
    for (size_t k = 0; k < len; k++) {
        unsigned char u = (unsigned char)heading[k];
        char want;
        if (u == ' ') want = '-';
        else if (u >= 0x80 || (u >= '0' && u <= '9') || u == '-' || u == '_') want = (char)u;
        else if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z')) want = lower((char)u);
        else continue;
        if (f >= frag_len || lower(frag[f]) != want) return false;
        f++;
    }
    return f == frag_len;
}

bool e200_md_block_start(const char *line, size_t len, e200_md_block *out)
{
    memset(out, 0, sizeof *out);
    size_t i = 0;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;
    while (i < len && line[i] == '>') { /* block quote, possibly nested */
        out->quote = true;
        i++;
        if (i < len && line[i] == ' ') i++;
        while (i < len && line[i] == ' ') i++; /* "> - item" and "> > x" */
    }
    out->marker = i;
    size_t t = i;
    if (i + 1 < len && (line[i] == '-' || line[i] == '*' || line[i] == '+') && line[i + 1] == ' ') {
        t = i + 2;
    } else {
        size_t d = i;
        while (d < len && d - i < 9 && line[d] >= '0' && line[d] <= '9') d++;
        if (d > i && d + 1 < len && (line[d] == '.' || line[d] == ')') && line[d + 1] == ' ')
            t = d + 2;
    }
    if (t > i) {
        /* A rule ("- - -", "* * *") is not an item. */
        size_t k = i, marks = 0;
        for (; k < len && (line[k] == line[i] || line[k] == ' '); k++)
            if (line[k] == line[i]) marks++;
        if (k == len && marks >= 3 && (line[i] == '-' || line[i] == '*')) t = i;
    }
    out->item = t > i;
    if (out->item) {
        while (t < len && line[t] == ' ') t++;
        if (t + 2 < len && line[t] == '[' && line[t + 2] == ']' &&
            (t + 3 == len || line[t + 3] == ' ')) {
            char m = line[t + 1];
            if (m == ' ' || m == 'x' || m == 'X') {
                out->box = m == ' ' ? 1 : 2;
                out->box_at = t;
                t += 3;
                if (t < len) t++;
            }
        }
        i = t;
    }
    out->text = i;
    return out->quote || out->item;
}

/* Dim the markers at the start of a block and return where its text starts. */
static size_t style_block_start(const char *line, size_t len, uint8_t *attrs)
{
    size_t i = 0;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;

    while (i < len && line[i] == '>') { /* block quote, possibly nested */
        attrs[i] |= E200_ATTR_DIM;
        i++;
        if (i < len && line[i] == ' ') i++;
    }

    if (i + 1 < len && (line[i] == '-' || line[i] == '*' || line[i] == '+') &&
        line[i + 1] == ' ') {
        attrs[i] |= E200_ATTR_DIM;
        return i + 2;
    }
    size_t d = i;
    while (d < len && d - i < 9 && line[d] >= '0' && line[d] <= '9') d++;
    if (d > i && d + 1 < len && (line[d] == '.' || line[d] == ')') && line[d + 1] == ' ') {
        mark(attrs, i, d + 1, E200_ATTR_DIM);
        return d + 2;
    }
    return i;
}

/* Find the closing marker of emphasis opened at `open` with `n` copies of c. */
static size_t find_emphasis_close(const char *line, size_t len, size_t open, char c, size_t n)
{
    for (size_t k = open + n + 1; k + n <= len; k++) {
        if (line[k] == '\\') {
            k++;
            continue;
        }
        if (line[k] != c) continue;
        if (n == 2 && line[k + 1] != c) continue;
        if (n == 1 && k + 1 < len && line[k + 1] == c) {
            k++; /* part of a double marker: not ours */
            continue;
        }
        if (line[k - 1] == ' ') continue; /* closing marker must follow text */
        if (c == '_' && k + n < len && is_word_byte(line[k + n])) continue;
        return k;
    }
    return len;
}

void e200_md_style_line(const char *line, size_t len, bool in_code, uint8_t *attrs)
{
    memset(attrs, 0, len);
    if (in_code) {
        return; /* code, and the fence lines around it, are shown as typed */
    }

    /* Heading: up to three spaces, one to six '#', then a space or the end. */
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') i++;
    if (i < len && line[i] == '#') {
        size_t h = i;
        while (h < len && line[h] == '#') h++;
        if (h - i <= 6 && (h == len || line[h] == ' ')) {
            mark(attrs, i, h, E200_ATTR_DIM);
            mark(attrs, h, len, E200_ATTR_BOLD);
            return;
        }
    }

    /* Thematic break: three or more of the same -, * or _ and nothing else. */
    if (i < len && (line[i] == '-' || line[i] == '*' || line[i] == '_')) {
        size_t count = 0, k = i;
        while (k < len && (line[k] == line[i] || line[k] == ' ')) {
            if (line[k] == line[i]) count++;
            k++;
        }
        if (k == len && count >= 3) {
            mark(attrs, 0, len, E200_ATTR_DIM);
            return;
        }
    }

    size_t j = style_block_start(line, len, attrs);
    while (j < len) {
        char c = line[j];
        if (c == '\\') {
            j += 2;
        } else if (c == '`') {
            size_t close = find_byte(line, len, j + 1, '`');
            if (close < len) {
                attrs[j] |= E200_ATTR_DIM;
                attrs[close] |= E200_ATTR_DIM;
                j = close + 1;
            } else {
                j++;
            }
        } else if (c == '[') {
            e200_md_link link;
            if (!link_here(line, len, j, &link)) {
                j++;
                continue;
            }
            if (link.kind == E200_MD_LINK_WIKI) {
                mark(attrs, link.start, link.start + 2, E200_ATTR_DIM);
                mark(attrs, link.start + 2, link.end - 2, E200_ATTR_UNDERLINE);
                mark(attrs, link.end - 2, link.end, E200_ATTR_DIM);
            } else {
                size_t rb = find_byte(line, len, link.start + 1, ']');
                attrs[link.start] |= E200_ATTR_DIM;
                mark(attrs, link.start + 1, rb, E200_ATTR_UNDERLINE);
                /* Only the punctuation is dimmed: the target has to stay
                 * readable, and dimmed text is not at the smaller sizes. */
                mark(attrs, rb, rb + 2, E200_ATTR_DIM);
                attrs[link.end - 1] |= E200_ATTR_DIM;
            }
            j = link.end;
        } else if (c == '*' || c == '_') {
            size_t n = (j + 1 < len && line[j + 1] == c) ? 2 : 1;
            bool opens = j + n < len && line[j + n] != ' ' && line[j + n] != c;
            if (c == '_' && j > 0 && is_word_byte(line[j - 1])) opens = false; /* snake_case */
            size_t close = opens ? find_emphasis_close(line, len, j, c, n) : len;
            if (close < len) {
                mark(attrs, j, j + n, E200_ATTR_DIM);
                mark(attrs, j + n, close, n == 2 ? E200_ATTR_BOLD : E200_ATTR_UNDERLINE);
                mark(attrs, close, close + n, E200_ATTR_DIM);
                j = close + n;
            } else {
                j += n;
            }
        } else {
            j++;
        }
    }
}
