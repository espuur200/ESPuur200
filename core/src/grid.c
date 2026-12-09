#include "e200/grid.h"

#include <limits.h>
#include <stdbool.h>
#include <string.h>

#include "e200/utf8.h"

int e200_grid_init(e200_grid *g, e200_fb *fb, const e200_font *font)
{
    if (!g || !fb || !font || font->cell_w == 0 || font->cell_h == 0) return -1;
    g->fb = fb;
    g->font = font;
    g->cols = (uint16_t)(fb->width / font->cell_w);
    g->rows = (uint16_t)(fb->height / font->cell_h);
    g->origin_x = (int16_t)((fb->width - g->cols * font->cell_w) / 2);
    g->origin_y = (int16_t)((fb->height - g->rows * font->cell_h) / 2);
    return 0;
}

e200_rect e200_grid_rect(const e200_grid *g, int col, int row, int ncols, int nrows)
{
    e200_rect r;
    r.x = (int16_t)(g->origin_x + col * g->font->cell_w);
    r.y = (int16_t)(g->origin_y + row * g->font->cell_h);
    r.w = (int16_t)(ncols * g->font->cell_w);
    r.h = (int16_t)(nrows * g->font->cell_h);
    return r;
}

/* Clamp a block of cells to the grid. Returns 0 if nothing is left. */
static int clamp_cells(const e200_grid *g, int *col, int *row, int *ncols, int *nrows)
{
    int c0 = *col, r0 = *row, c1 = *col + *ncols, r1 = *row + *nrows;
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (c1 > g->cols) c1 = g->cols;
    if (r1 > g->rows) r1 = g->rows;
    if (c1 <= c0 || r1 <= r0) return 0;
    *col = c0;
    *row = r0;
    *ncols = c1 - c0;
    *nrows = r1 - r0;
    return 1;
}

void e200_grid_fill(const e200_grid *g, int col, int row, int ncols, int nrows, unsigned attrs)
{
    if (!clamp_cells(g, &col, &row, &ncols, &nrows)) return;
    e200_fb_fill_rect(g->fb, e200_grid_rect(g, col, row, ncols, nrows),
                      (attrs & E200_ATTR_INVERSE)  ? E200_BLACK
                      : (attrs & E200_ATTR_SHADED) ? E200_LIGHT
                                                   : E200_WHITE);
}

static const char *text_end(const char *s)
{
    return s + strlen(s);
}

int e200_text_cells(const e200_font *font, const char *utf8)
{
    if (!utf8) return 0;
    const char *p = utf8, *end = text_end(utf8);
    int total = 0;
    while (p < end) {
        uint32_t cp = e200_utf8_next(&p, end);
        if (cp == '\n') break;
        total += e200_font_cells(font, cp);
    }
    return total;
}

/* A hollow box for a character the font does not have. */
static void draw_missing(const e200_grid *g, e200_rect cell, unsigned attrs)
{
    int inverse = (attrs & E200_ATTR_INVERSE) != 0;
    e200_fb_fill_rect(g->fb, cell, inverse ? E200_BLACK : E200_WHITE);
    e200_rect box = {(int16_t)(cell.x + 1), (int16_t)(cell.y + 2), (int16_t)(cell.w - 2),
                     (int16_t)(cell.h - 4)};
    if (box.w < 2 || box.h < 2) return;
    e200_fb_frame_rect(g->fb, box, inverse ? E200_WHITE : E200_BLACK);
}

/* How text is drawn. */
typedef struct {
    e200_color fg, bg;
    unsigned blit; /* e200_fb_blit's flags */
} pen;

/* The pen for attrs; attrs may gain an underline in place of bold. */
static pen pen_for(const e200_grid *g, unsigned *attrs)
{
    bool inverse = (*attrs & E200_ATTR_INVERSE) != 0;
    pen p = {inverse ? E200_WHITE : E200_BLACK, inverse ? E200_BLACK : E200_WHITE, 0};
    if (!inverse && (*attrs & E200_ATTR_SHADED)) p.bg = E200_LIGHT;
    /* Dimmed text is dark grey, or light grey on black, which is as far
     * from its background. In a font under 12 dots high it is drawn plain,
     * as it was when dimming took out every third pixel: how grey reads
     * there is still to be judged on the e-paper panel. */
    if ((*attrs & E200_ATTR_DIM) && g->font->cell_h >= 12) p.fg = inverse ? E200_LIGHT : E200_DARK;
    /* Bold inks each pixel's right neighbour, which fills in the glyphs of a
     * font with cells under 6 pixels wide: there bold text is underlined. */
    /* The bench's weight comparison (e200_font_set_bold_first): a bitmap
     * font, which has no Bold face, is drawn bold all through. */
    if (e200_font_bold_first() && g->font->bpp != 2) *attrs |= E200_ATTR_BOLD;
    if (*attrs & E200_ATTR_BOLD) {
        if (g->font->cell_w >= 6)
            p.blit |= E200_BLIT_BOLD;
        else
            *attrs |= E200_ATTR_UNDERLINE;
    }
    return p;
}

/* One character at (col, row) with `limit` cells left (at least 1).
 * Returns the cells used; *full is set when the character did not fit and
 * the cells left were blanked instead. */
static int put_one(const e200_grid *g, int col, int row, uint32_t cp, int limit, unsigned attrs,
                   const pen *p, bool *full)
{
    *full = false;
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    int cells = 0, stride = 0;
    bool smooth = g->font->bpp == 2;
    const uint8_t *bits = smooth ? e200_font_glyph2(g->font, cp, &cells, &stride)
                                 : e200_font_glyph(g->font, cp, &cells, &stride);
    if (!bits) cells = e200_font_cells(g->font, cp);
    if (cells > limit) {
        /* A full-width character with one cell left: blank the cell. */
        e200_grid_fill(g, col, row, limit, 1, attrs);
        *full = true;
        return limit;
    }
    e200_rect cell = e200_grid_rect(g, col, row, cells, 1);
    if (bits && smooth)
        e200_fb_blit2(g->fb, cell.x, cell.y, bits, cell.w, cell.h, stride, p->fg, p->bg, p->blit);
    else if (bits)
        e200_fb_blit(g->fb, cell.x, cell.y, bits, cell.w, cell.h, stride, p->fg, p->bg, p->blit);
    else
        draw_missing(g, cell, attrs);
    if (attrs & E200_ATTR_UNDERLINE)
        e200_fb_hline(g->fb, cell.x, cell.y + cell.h - 1, cell.w,
                      (attrs & E200_ATTR_INVERSE) ? E200_WHITE : E200_BLACK);
    return cells;
}

static int cells_left(const e200_grid *g, int col, int max_cells)
{
    int limit = g->cols - col;
    return max_cells >= 0 && max_cells < limit ? max_cells : limit;
}

int e200_grid_put(const e200_grid *g, int col, int row, const char *utf8, int max_cells,
                  unsigned attrs)
{
    if (!g || !utf8 || row < 0 || row >= g->rows || col < 0 || col >= g->cols) return 0;
    int limit = cells_left(g, col, max_cells);
    pen pn = pen_for(g, &attrs);

    const char *p = utf8, *end = text_end(utf8);
    int used = 0;
    while (p < end && used < limit) {
        uint32_t cp = e200_utf8_next(&p, end);
        if (cp == '\n') break;
        bool full;
        used += put_one(g, col + used, row, cp, limit - used, attrs, &pn, &full);
        if (full) break;
    }
    return used;
}

int e200_grid_put_char(const e200_grid *g, int col, int row, uint32_t cp, int max_cells,
                       unsigned attrs)
{
    if (!g || row < 0 || row >= g->rows || col < 0 || col >= g->cols || cp == '\n') return 0;
    int limit = cells_left(g, col, max_cells);
    if (limit <= 0) return 0;
    pen pn = pen_for(g, &attrs);
    bool full;
    return put_one(g, col, row, cp, limit, attrs, &pn, &full);
}

void e200_grid_put_field(const e200_grid *g, int col, int row, int width, const char *utf8,
                         unsigned attrs)
{
    if (!g || width <= 0) return;
    e200_grid_fill(g, col, row, width, 1, attrs);
    if (utf8) e200_grid_put(g, col, row, utf8, width, attrs);
}
