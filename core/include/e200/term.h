/* Terminal emulator: the screen of a remote program, kept as a grid of
 * character cells, updated from the bytes the program sends.
 *
 * It understands UTF-8 and the subset of xterm's control sequences that
 * full-screen programs such as a shell, less, vim, tmux and top rely on:
 * cursor movement, erasing, insert and delete, scrolling regions, the
 * alternate screen, tab stops, the DEC line-drawing character set, and text
 * attributes. Colours cannot be shown on the 1-bit panel: they are dropped,
 * except that a light background colour shows as inverse, so that bars and
 * selections drawn with colour stay visible.
 *
 * Character widths follow the East Asian width rules a remote system
 * uses (wcwidth with ambiguous characters narrow), not the font: a CJK
 * character takes two cells and is never split, combining marks are
 * dropped. The emulator does no I/O and no drawing of its own apart from
 * e200_term_draw; the caller moves bytes between it and the connection. */
#ifndef E200_TERM_H
#define E200_TERM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/grid.h"
#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Longest window title kept, in bytes. */
#define E200_TERM_TITLE_MAX 64
/* Longest byte sequence e200_term_key produces. */
#define E200_TERM_KEY_MAX 16

/* Cell flags. */
#define E200_TERM_WIDE      0x01u /* first cell of a two-cell character */
#define E200_TERM_WIDE_TAIL 0x02u /* second cell of a two-cell character */

typedef struct {
    uint32_t cp;   /* code point, or ' ' for an empty cell */
    uint8_t attrs; /* E200_ATTR_* */
    uint8_t flags; /* E200_TERM_* */
} e200_term_cell;

typedef struct e200_term e200_term;

/* A terminal of cols x rows cells that keeps up to `scrollback` lines that
 * have scrolled off the top. All memory is taken here and on resize.
 * Returns NULL if the size is unusable (under 2 x 2) or memory runs out. */
e200_term *e200_term_new(int cols, int rows, int scrollback);
void e200_term_free(e200_term *t);

/* Change the size. Text keeps its place from the top left; if the cursor
 * would fall below the new last row, the screen moves up to keep it. The
 * scrollback is cleared. Returns false, leaving the terminal as it was, if
 * memory runs out. */
bool e200_term_resize(e200_term *t, int cols, int rows);

int e200_term_cols(const e200_term *t);
int e200_term_rows(const e200_term *t);

/* Process bytes from the remote program. Sequences may be split anywhere
 * between calls. */
void e200_term_feed(e200_term *t, const void *data, size_t n);

/* Take the answers the terminal owes the remote program (to a cursor
 * position or device attributes query). Copies up to cap bytes and
 * returns the count; call again until it returns 0. */
size_t e200_term_take_reply(e200_term *t, char *out, size_t cap);

/* The bytes a key press sends to the remote program, following xterm. They
 * depend on the modes the program has set (cursor keys in application
 * mode). Returns the count, or 0 for a key that sends nothing. */
size_t e200_term_key(const e200_term *t, const e200_key_event *ev,
                     char out[E200_TERM_KEY_MAX]);

/* Wrap pasted or settled text so the remote program can tell it from
 * typing, when it has asked for that (bracketed paste); otherwise the text
 * is copied as it is. Newlines become carriage returns. Returns the number
 * of bytes written, at most cap; text that does not fit is cut on a
 * character boundary. */
size_t e200_term_paste(const e200_term *t, const char *utf8, size_t n, char *out, size_t cap);

/* The cell at (col, row) of what is shown: the screen, or, while the view
 * is scrolled back, older lines. NULL outside the terminal. */
const e200_term_cell *e200_term_cell_at(const e200_term *t, int col, int row);

/* Cursor position on the screen, and whether the program wants it shown. */
void e200_term_cursor(const e200_term *t, int *col, int *row, bool *visible);

/* Window title set by the program, or "" if it set none. */
const char *e200_term_title(const e200_term *t);

/* True if the bell rang since the last call. */
bool e200_term_take_bell(e200_term *t);

/* True while the alternate screen (used by full-screen programs) is on. */
bool e200_term_alt_screen(const e200_term *t);

/* Scroll the view back into older lines (delta > 0) or towards the screen
 * (delta < 0). It stays within the scrollback. Returns the new number of
 * lines the view is scrolled back by; 0 shows the screen. New output does
 * not move the view, except that a reset or resize returns it to 0. */
int e200_term_scroll_view(e200_term *t, int delta);
int e200_term_view_offset(const e200_term *t);

/* Width in cells that a remote program gives a code point: 0, 1 or 2. */
int e200_term_width(uint32_t cp);

/* Draw the view at (col, row) of the grid, clipped to the grid. The cursor
 * is drawn as an inverse block when show_cursor is true, the program wants
 * it shown and the view is not scrolled back. */
void e200_term_draw(const e200_term *t, const e200_grid *g, int col, int row, bool show_cursor);

#ifdef __cplusplus
}
#endif

#endif
