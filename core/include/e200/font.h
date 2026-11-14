/* Fixed-cell bitmap fonts. A half-width glyph fills one cell and a
 * full-width glyph fills two cells side by side. */
#ifndef E200_FONT_H
#define E200_FONT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t cell_w, cell_h;    /* size of one half-width cell in pixels */
    uint32_t n_half, n_full;   /* glyph counts */
    const uint16_t *half_cp;   /* sorted code points, Basic Multilingual Plane only */
    const uint8_t *half_bits;  /* n_half glyphs of cell_h rows, 1 byte per row for cell_w <= 8 */
    const uint16_t *full_cp;
    const uint8_t *full_bits;  /* n_full glyphs of cell_h rows, 2 * cell_w pixels wide */
} e200_font;

/* Built-in fonts generated at build time: Misaki (8-dot, 4 x 8 cells),
 * Naga10 (10-dot, 5 x 10 cells) and Shinonome (12, 14 and 16-dot). */
extern const e200_font e200_font_misaki8;
extern const e200_font e200_font_naga10;
extern const e200_font e200_font_shinonome12;
extern const e200_font e200_font_shinonome14;
extern const e200_font e200_font_shinonome16;

/* Built-in font with the given cell height (8, 10, 12, 14 or 16), or NULL. */
const e200_font *e200_font_by_px(int px);

/* The size F3 switches to after px: 16, 14, 12, 10, 8, then 16 again. Any other
 * value gives 16. */
int e200_font_next_px(int px);

/* Glyph bitmap for a code point, or NULL if the font lacks it. On success
 * *cells is 1 or 2 and *stride is the number of bytes per bitmap row. */
const uint8_t *e200_font_glyph(const e200_font *font, uint32_t cp, int *cells, int *stride);

/* Number of cells a code point occupies: 0 for control characters, 1 or 2
 * otherwise. Code points missing from the font fall back to a table of
 * East Asian wide ranges. */
int e200_font_cells(const e200_font *font, uint32_t cp);

#ifdef __cplusplus
}
#endif

#endif
