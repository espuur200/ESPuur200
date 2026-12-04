#include "e200/buf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/safefile.h"
#include "e200/utf8.h"

#define MIN_GROW 1024

void e200_buf_init(e200_buf *b)
{
    b->data = NULL;
    b->cap = 0;
    b->gap_start = 0;
    b->gap_end = 0;
}

void e200_buf_free(e200_buf *b)
{
    free(b->data);
    e200_buf_init(b);
}

size_t e200_buf_len(const e200_buf *b)
{
    return b->cap - (b->gap_end - b->gap_start);
}

char e200_buf_at(const e200_buf *b, size_t pos)
{
    if (pos >= e200_buf_len(b)) return 0;
    return pos < b->gap_start ? b->data[pos] : b->data[pos + (b->gap_end - b->gap_start)];
}

static void move_gap(e200_buf *b, size_t pos)
{
    if (pos < b->gap_start) {
        size_t n = b->gap_start - pos;
        memmove(b->data + b->gap_end - n, b->data + pos, n);
        b->gap_start -= n;
        b->gap_end -= n;
    } else if (pos > b->gap_start) {
        size_t n = pos - b->gap_start;
        memmove(b->data + b->gap_start, b->data + b->gap_end, n);
        b->gap_start += n;
        b->gap_end += n;
    }
}

/* Make the gap at least n bytes long. The gap keeps its position. */
static bool ensure_gap(e200_buf *b, size_t n)
{
    size_t gap = b->gap_end - b->gap_start;
    if (gap >= n) return true;
    size_t need = n - gap;
    size_t grow = b->cap > MIN_GROW ? b->cap : MIN_GROW;
    if (grow < need) grow = need;
    if (grow > SIZE_MAX - b->cap) return false;
    size_t new_cap = b->cap + grow;
    char *p = realloc(b->data, new_cap);
    if (!p) return false;
    size_t tail = b->cap - b->gap_end;
    memmove(p + new_cap - tail, p + b->gap_end, tail);
    b->data = p;
    b->gap_end = new_cap - tail;
    b->cap = new_cap;
    return true;
}

bool e200_buf_insert(e200_buf *b, size_t pos, const char *bytes, size_t n)
{
    if (pos > e200_buf_len(b)) return false;
    if (n == 0) return true;
    if (!ensure_gap(b, n)) return false;
    move_gap(b, pos);
    memcpy(b->data + b->gap_start, bytes, n);
    b->gap_start += n;
    return true;
}

void e200_buf_delete(e200_buf *b, size_t pos, size_t n)
{
    size_t len = e200_buf_len(b);
    if (pos >= len || n == 0) return;
    if (n > len - pos) n = len - pos;
    move_gap(b, pos);
    b->gap_end += n;
}

size_t e200_buf_copy(const e200_buf *b, size_t pos, size_t n, char *out)
{
    size_t len = e200_buf_len(b);
    if (pos >= len) return 0;
    if (n > len - pos) n = len - pos;
    size_t done = 0;
    if (pos < b->gap_start) {
        size_t first = b->gap_start - pos;
        if (first > n) first = n;
        memcpy(out, b->data + pos, first);
        done = first;
    }
    if (done < n) {
        size_t gap = b->gap_end - b->gap_start;
        memcpy(out + done, b->data + pos + done + gap, n - done);
    }
    return n;
}

uint32_t e200_buf_decode(const e200_buf *b, size_t pos, size_t *next)
{
    if (pos < e200_buf_len(b)) {
        unsigned char c = (unsigned char)e200_buf_at(b, pos);
        if (c < 0x80) { /* ASCII, the common case, without the copy */
            if (next) *next = pos + 1;
            return c;
        }
    }
    char tmp[4];
    size_t n = e200_buf_copy(b, pos, sizeof tmp, tmp);
    if (n == 0) {
        if (next) *next = pos;
        return 0;
    }
    const char *p = tmp;
    uint32_t cp = e200_utf8_next(&p, tmp + n);
    if (next) *next = pos + (size_t)(p - tmp);
    return cp;
}

size_t e200_buf_next(const e200_buf *b, size_t pos)
{
    size_t next = pos;
    e200_buf_decode(b, pos, &next);
    return next;
}

size_t e200_buf_prev(const e200_buf *b, size_t pos)
{
    size_t len = e200_buf_len(b);
    if (pos > len) pos = len;
    if (pos == 0) return 0;
    /* Try the longest sequence that could end exactly at pos. A candidate is
     * accepted only if decoding forward from it lands on pos, which keeps
     * backward and forward movement in agreement. A malformed byte always
     * advances by one, so a longer step means a well-formed character. */
    for (size_t back = 4; back >= 2; back--) {
        if (back > pos) continue;
        size_t next;
        e200_buf_decode(b, pos - back, &next);
        if (next == pos) return pos - back;
    }
    return pos - 1;
}

size_t e200_buf_line_start(const e200_buf *b, size_t pos)
{
    size_t len = e200_buf_len(b);
    if (pos > len) pos = len;
    while (pos > 0 && e200_buf_at(b, pos - 1) != '\n') pos--;
    return pos;
}

size_t e200_buf_line_end(const e200_buf *b, size_t pos)
{
    size_t len = e200_buf_len(b);
    while (pos < len && e200_buf_at(b, pos) != '\n') pos++;
    return pos < len ? pos : len;
}

static size_t count_span(const char *p, size_t n, char ch)
{
    size_t count = 0;
    const char *end = p + n;
    while (p < end && (p = memchr(p, ch, (size_t)(end - p))) != NULL) {
        count++;
        p++;
    }
    return count;
}

size_t e200_buf_count(const e200_buf *b, size_t from, size_t to, char ch)
{
    size_t len = e200_buf_len(b);
    if (to > len) to = len;
    if (from >= to) return 0;
    size_t gap = b->gap_end - b->gap_start;
    size_t count = 0;
    if (from < b->gap_start) {
        size_t stop = to < b->gap_start ? to : b->gap_start;
        count += count_span(b->data + from, stop - from, ch);
        from = stop;
    }
    if (from < to) count += count_span(b->data + from + gap, to - from, ch);
    return count;
}

e200_buf_status e200_buf_load(e200_buf *b, const char *path, bool *crlf)
{
    e200_buf_free(b);
    if (crlf) *crlf = false;

    /* An interrupted save leaves leftovers. If they cannot be put back,
     * the note is there but unreadable for now: not "not found", which
     * would let a new note be saved over it. */
    if (!e200_safe_recover(path)) return E200_BUF_IO_ERROR;
    FILE *f = fopen(path, "rb");
    if (!f) return errno == ENOENT ? E200_BUF_NOT_FOUND : E200_BUF_IO_ERROR;

    e200_buf_status status = E200_BUF_OK;
    char *data = NULL;
    size_t len = 0, cap = 0;
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
        if (len + n > E200_BUF_MAX_FILE) {
            status = E200_BUF_TOO_LARGE;
            break;
        }
        if (len + n > cap) {
            size_t new_cap = cap ? cap * 2 : 8192;
            while (new_cap < len + n) new_cap *= 2;
            char *p = realloc(data, new_cap);
            if (!p) {
                status = E200_BUF_NO_MEMORY;
                break;
            }
            data = p;
            cap = new_cap;
        }
        memcpy(data + len, chunk, n);
        len += n;
    }
    if (status == E200_BUF_OK && ferror(f)) status = E200_BUF_IO_ERROR;
    fclose(f);
    if (status != E200_BUF_OK) {
        free(data);
        return status;
    }

    /* Convert CR LF to LF in place. A lone CR is kept as it is. */
    size_t out = 0;
    bool found = false;
    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\r' && i + 1 < len && data[i + 1] == '\n') {
            found = true;
            continue;
        }
        data[out++] = data[i];
    }
    if (crlf) *crlf = found;

    /* Adopt the block: text first, then the gap. */
    b->data = data;
    b->cap = cap;
    b->gap_start = out;
    b->gap_end = cap;
    return E200_BUF_OK;
}

static bool write_span(FILE *f, const char *p, size_t n, bool crlf)
{
    if (!crlf) return fwrite(p, 1, n, f) == n;
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        if (p[i] != '\n') continue;
        if (fwrite(p + start, 1, i - start, f) != i - start) return false;
        if (fwrite("\r\n", 1, 2, f) != 2) return false;
        start = i + 1;
    }
    return fwrite(p + start, 1, n - start, f) == n - start;
}

e200_buf_status e200_buf_save(const e200_buf *b, const char *path, bool crlf)
{
    FILE *f = e200_safe_begin(path);
    if (!f) return E200_BUF_IO_ERROR;
    bool ok = true;
    if (b->data) {
        ok = write_span(f, b->data, b->gap_start, crlf) &&
             write_span(f, b->data + b->gap_end, b->cap - b->gap_end, crlf);
    }
    return e200_safe_finish(f, path, ok) ? E200_BUF_OK : E200_BUF_IO_ERROR;
}
