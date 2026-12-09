/* The editor's session file: see session.h for what it holds and its
 * format. */
#include "e200/session.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/safefile.h"

#define MAGIC "esp200-session 1"

static uint32_t fnv_add(uint32_t h, const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)p[i];
        h *= 16777619u;
    }
    return h;
}

#define FNV_START 2166136261u

static uint32_t buf_hash(const e200_buf *b)
{
    char chunk[1024];
    uint32_t h = FNV_START;
    size_t len = e200_buf_len(b);
    for (size_t pos = 0; pos < len;) {
        size_t n = e200_buf_copy(b, pos, sizeof chunk, chunk);
        if (n == 0) break;
        h = fnv_add(h, chunk, n);
        pos += n;
    }
    return h;
}

bool e200_session_write(const char *file, const char *note, size_t cursor, bool japanese,
                        int font_px, const e200_buf *text)
{
    if (!file || !note || strchr(note, '\n') || strlen(note) >= E200_PATH_MAX) return false;
    FILE *f = e200_safe_begin(file);
    if (!f) return false;
    bool ok = fprintf(f, MAGIC "\nnote %s\ncursor %zu\ninput %s\n", note, cursor,
                      japanese ? "ja" : "en") > 0;
    if (font_px > 0) ok = ok && fprintf(f, "size %d\n", font_px) > 0;
    if (!text) {
        ok = ok && fputs("text none\n", f) >= 0;
    } else {
        size_t len = e200_buf_len(text);
        ok = ok && fprintf(f, "text %zu %08" PRIx32 "\n", len, buf_hash(text)) > 0;
        char chunk[1024];
        for (size_t pos = 0; ok && pos < len;) {
            size_t n = e200_buf_copy(text, pos, sizeof chunk, chunk);
            if (n == 0) break;
            ok = fwrite(chunk, 1, n, f) == n;
            pos += n;
        }
    }
    return e200_safe_finish(f, file, ok);
}

/* Read one header line without its line end into `line`. A line that does
 * not fit is an error. */
static bool read_line(FILE *f, char *line, size_t cap)
{
    if (!fgets(line, (int)cap, f)) return false;
    size_t n = strlen(line);
    if (n == 0 || line[n - 1] != '\n') return false;
    line[n - 1] = '\0';
    return true;
}

static bool parse_size(const char *s, size_t *out, const char **end)
{
    char *e = NULL;
    if (*s < '0' || *s > '9') return false;
    unsigned long long v = strtoull(s, &e, 10);
    if (v > (unsigned long long)SIZE_MAX) return false;
    *out = (size_t)v;
    *end = e;
    return true;
}

e200_session_status e200_session_read(const char *file, e200_session *out)
{
    memset(out, 0, sizeof *out);
    if (!file) return E200_SESSION_NONE;
    if (!e200_safe_recover(file)) return E200_SESSION_BAD;
    FILE *f = fopen(file, "rb");
    if (!f) return e200_path_stat(file) == E200_PATH_MISSING ? E200_SESSION_NONE
                                                             : E200_SESSION_BAD;

    char line[E200_PATH_MAX + 16];
    const char *end;
    bool ok = read_line(f, line, sizeof line) && strcmp(line, MAGIC) == 0 &&
              read_line(f, line, sizeof line) && strncmp(line, "note ", 5) == 0 && line[5];
    if (ok) strcpy(out->note, line + 5);
    ok = ok && read_line(f, line, sizeof line) && strncmp(line, "cursor ", 7) == 0 &&
         parse_size(line + 7, &out->cursor, &end) && *end == '\0';
    ok = ok && read_line(f, line, sizeof line);
    if (ok && strncmp(line, "input ", 6) == 0) { /* missing in older files */
        ok = strcmp(line + 6, "ja") == 0 || strcmp(line + 6, "en") == 0;
        out->japanese = strcmp(line + 6, "ja") == 0;
        ok = ok && read_line(f, line, sizeof line);
    }
    if (ok && strncmp(line, "size ", 5) == 0) { /* missing in older files */
        size_t px;
        ok = parse_size(line + 5, &px, &end) && *end == '\0' && px > 0 && px <= 255;
        out->font_px = (int)px;
        ok = ok && read_line(f, line, sizeof line);
    }
    ok = ok && strncmp(line, "text ", 5) == 0;
    if (ok && strcmp(line + 5, "none") != 0) {
        size_t len;
        unsigned long hash = 0;
        char *e = NULL;
        ok = parse_size(line + 5, &len, &end) && *end == ' ' && len <= E200_BUF_MAX_FILE;
        if (ok) {
            hash = strtoul(end + 1, &e, 16);
            ok = e != end + 1 && *e == '\0';
        }
        if (ok) {
            out->text = malloc(len ? len : 1);
            ok = out->text && fread(out->text, 1, len, f) == len && fgetc(f) == EOF &&
                 fnv_add(FNV_START, out->text, len) == (uint32_t)hash;
            out->len = len;
        }
    }
    fclose(f);
    if (!ok) {
        e200_session_free(out);
        return E200_SESSION_BAD;
    }
    return E200_SESSION_OK;
}

void e200_session_free(e200_session *s)
{
    free(s->text);
    memset(s, 0, sizeof *s);
}
