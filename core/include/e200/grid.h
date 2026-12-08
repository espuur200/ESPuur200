/* Character-cell grid on top of a framebuffer. Layout code works in cells
 * (one half-width character each) and never in pixels. */
#ifndef E200_GRID_H
#define E200_GRID_H

#include "e200/fb.h"
#include "e200/font.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Text attributes. They can be combined. */
#define E200_ATTR_NORMAL    0x00u
#define E200_ATTR_INVERSE   0x01u
#define E200_ATTR_DIM       0x02u
#define E200_ATTR_BOLD      0x04u
#define E200_ATTR_UNDERLINE 0x08u
/* Light grey behind the text, which stays black: the editor's selection.
 * Inverse wins over it. */
#define E200_ATTR_SHADED    0x10u

/* Smallest grid the UI is expected to work on. */
#define E200_GRID_MIN_COLS 40
#define E200_GRID_MIN_ROWS 10

typedef struct {
    e200_fb *fb;
    const e200_font *font;
    int16_t origin_x, origin_y; /* top-left pixel of cell (0, 0) */
    uint16_t cols, rows;
} e200_grid;

/* Fit as many whole cells as possible and centre the grid in the
 * framebuffer. Returns 0 on success, -1 on bad arguments. */
int e200_grid_init(e200_grid *g, e200_fb *fb, const e200_font *font);

/* Pixel rectangle covered by a block of cells. Not clipped. */
e200_rect e200_grid_rect(const e200_grid *g, int col, int row, int ncols, int nrows);

/* Fill a block of cells with paper, or with ink if attrs has INVERSE. */
void e200_grid_fill(const e200_grid *g, int col, int row, int ncols, int nrows, unsigned attrs);

/* Draw UTF-8 text starting at (col, row). At most max_cells cells are used
 * (negative means up to the right edge). A full-width character is never
 * split: if only one cell remains it is left blank. Drawing stops at a
 * newline or the end of the string. Returns the number of cells used. */
int e200_grid_put(const e200_grid *g, int col, int row, const char *utf8, int max_cells,
                  unsigned attrs);

/* Draw one character, as e200_grid_put would: the same for a string of it,
 * without encoding it first. Returns the number of cells used (0 for a
 * control character). */
int e200_grid_put_char(const e200_grid *g, int col, int row, uint32_t cp, int max_cells,
                       unsigned attrs);

/* Fill a field of `width` cells, then draw text into it. */
void e200_grid_put_field(const e200_grid *g, int col, int row, int width, const char *utf8,
                         unsigned attrs);

/* Width of UTF-8 text in cells, up to a newline or the end of the string. */
int e200_text_cells(const e200_font *font, const char *utf8);

#ifdef __cplusplus
}
#endif

#endif
