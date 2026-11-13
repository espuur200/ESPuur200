/* Text buffer: UTF-8 bytes in a gap buffer.
 *
 * Positions are byte offsets into the text. Callers keep them on character
 * boundaries by moving only with e200_buf_next and e200_buf_prev. The buffer
 * stores whatever bytes it is given, so a file that is not valid UTF-8 loads
 * and saves unchanged; each malformed byte behaves as one character.
 *
 * Unlike the rest of the core, this module allocates memory. */
#ifndef E200_BUF_H
#define E200_BUF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *data;
    size_t cap;
    size_t gap_start, gap_end; /* the unused bytes are [gap_start, gap_end) */
} e200_buf;

void e200_buf_init(e200_buf *b);
void e200_buf_free(e200_buf *b);

size_t e200_buf_len(const e200_buf *b);

/* Byte at pos, or 0 when pos is at or past the end. */
char e200_buf_at(const e200_buf *b, size_t pos);

/* Insert n bytes at pos. Returns false, changing nothing, if memory runs out
 * or pos is past the end. */
bool e200_buf_insert(e200_buf *b, size_t pos, const char *bytes, size_t n);

/* Delete n bytes starting at pos. The range is clamped to the text. */
void e200_buf_delete(e200_buf *b, size_t pos, size_t n);

/* Copy n bytes starting at pos to out. The range is clamped; returns the
 * number of bytes copied. */
size_t e200_buf_copy(const e200_buf *b, size_t pos, size_t n, char *out);

/* Decode the character at pos. Returns its code point (U+FFFD for a
 * malformed byte) and stores the position after it in *next. At the end of
 * the text returns 0 and stores pos. */
uint32_t e200_buf_decode(const e200_buf *b, size_t pos, size_t *next);

/* Position of the character after or before pos. Both stop at the ends. */
size_t e200_buf_next(const e200_buf *b, size_t pos);
size_t e200_buf_prev(const e200_buf *b, size_t pos);

/* Position just after the nearest newline before pos, or 0. */
size_t e200_buf_line_start(const e200_buf *b, size_t pos);

/* Position of the next newline at or after pos, or the end of the text. */
size_t e200_buf_line_end(const e200_buf *b, size_t pos);

/* Number of bytes equal to ch in [from, to). The range is clamped. */
size_t e200_buf_count(const e200_buf *b, size_t from, size_t to, char ch);

typedef enum {
    E200_BUF_OK = 0,
    E200_BUF_NOT_FOUND, /* load only: no such file */
    E200_BUF_IO_ERROR,
    E200_BUF_NO_MEMORY,
    E200_BUF_TOO_LARGE
} e200_buf_status;

/* Largest file the buffer will load. */
#define E200_BUF_MAX_FILE (4u * 1024u * 1024u)

/* Replace the contents with a file. CR LF line ends are converted to LF and
 * *crlf reports whether any were found. On failure the buffer is left
 * empty. */
e200_buf_status e200_buf_load(e200_buf *b, const char *path, bool *crlf);

/* Write the contents to a file. The data goes to a temporary file beside
 * the target, which then replaces the target, so a failed save leaves the
 * previous file intact. With crlf set, LF is written as CR LF. */
e200_buf_status e200_buf_save(const e200_buf *b, const char *path, bool crlf);

#ifdef __cplusplus
}
#endif

#endif
