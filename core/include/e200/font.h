/* Fixed-cell fonts. A half-width glyph fills one cell and a full-width
 * glyph fills two cells side by side. The bitmap fonts are compiled in;
 * the smoothed fonts (ADR-0007) are read from a fonts file. */
#ifndef E200_FONT_H
#define E200_FONT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct e200_glyph_cache e200_glyph_cache;

typedef struct {
    uint8_t cell_w, cell_h;    /* size of one half-width cell in pixels */
    uint32_t n_half, n_full;   /* glyph counts */
    const uint16_t *half_cp;   /* sorted code points, Basic Multilingual Plane only */
    const uint8_t *half_bits;  /* n_half glyphs of cell_h rows, 1 byte per row for cell_w <= 8 */
    const uint16_t *full_cp;
    const uint8_t *full_bits;  /* n_full glyphs of cell_h rows, 2 * cell_w pixels wide */
    /* A smoothed face of a fonts file (e200_fonts_load) has 2 bits a pixel
     * and no half_bits or full_bits: each glyph is deflated on its own in
     * data, from index[i] to index[i + 1], the half-width glyphs first. */
    uint8_t bpp;               /* 0 or 1 for a bitmap font, 2 for a smoothed one */
    uint8_t weight;            /* smoothed: 0 regular, 1 bold */
    const uint32_t *index;
    const uint8_t *data;
    e200_glyph_cache *cache;   /* its decoded glyphs */
} e200_font;

/* Built-in fonts generated at build time: Misaki (8-dot, 4 x 8 cells),
 * Naga10 (10-dot, 5 x 10 cells) and Shinonome (12, 14 and 16-dot). */
extern const e200_font e200_font_misaki8;
extern const e200_font e200_font_naga10;
extern const e200_font e200_font_shinonome12;
extern const e200_font e200_font_shinonome14;
extern const e200_font e200_font_shinonome16;

/* The font of a size (its cell height): the bitmap fonts at 8, 10, 12, 14
 * and 16 dots, the smoothed face at 16 when Setup chose it and the fonts
 * file has one (e200_font_set_smooth16), and the smoothed faces above 16
 * (e200_font_use). NULL for a size there is no font of. */
const e200_font *e200_font_by_px(int px);

/* The size F3 switches to after px: 16, 14, 12, 10, 8, then 16 again. Any other
 * value gives 16. */
int e200_font_next_px(int px);

/* Glyph bitmap for a code point, or NULL if the font lacks it or is
 * smoothed. On success *cells is 1 or 2 and *stride is the number of bytes
 * per bitmap row. */
const uint8_t *e200_font_glyph(const e200_font *font, uint32_t cp, int *cells, int *stride);

/* Number of cells a code point occupies: 0 for control characters, 1 or 2
 * otherwise. Code points missing from the font fall back to a table of
 * East Asian wide ranges. */
int e200_font_cells(const e200_font *font, uint32_t cp);

/* ---- Smoothed fonts (ADR-0007) --------------------------------------- */

#define E200_FONTS_MAX 16
/* e200_fonts_load's flags: check the file's CRC as well (a pass over all
 * of it). */
#define E200_FONTS_CHECK_CRC 0x01u

typedef struct e200_fonts_state e200_fonts_state;

/* The faces of a fonts file (tools/make_fonts.py), which point into it. */
typedef struct {
    int count;
    e200_font face[E200_FONTS_MAX];
    const char *notice;        /* the fonts' copyright and licence, UTF-8, */
    size_t notice_len;         /* not NUL-terminated */
    bool notice_z;             /* a 0 byte follows the notice (files from step E11f) */
    e200_fonts_state *state;   /* the inflater and the faces' caches */
} e200_fonts;

/* Read a fonts file held in memory, which must start on a 4-byte boundary
 * and stay there, unchanged, while its faces are in use. Checks the header
 * and that every table lies inside the file and is in order, so that any
 * glyph can be looked up safely; with E200_FONTS_CHECK_CRC also the CRC.
 * cache_bytes is the most each face's cache of decoded glyphs takes, made
 * when the face first draws; 0 for E200_FONTS_CACHE_DEFAULT. Returns 0, or
 * -1 for a file it refuses (or no memory), leaving *fonts empty. */
#define E200_FONTS_CACHE_DEFAULT (64u * 1024u)
int e200_fonts_load(e200_fonts *fonts, const void *blob, size_t len, unsigned flags,
                    size_t cache_bytes);

/* Free what e200_fonts_load allocated and empty *fonts. */
void e200_fonts_free(e200_fonts *fonts);

/* The face of cell height px and the weight (0 regular, 1 bold), or NULL. */
const e200_font *e200_fonts_face(const e200_fonts *fonts, int px, int weight);

/* A smoothed glyph's rows, 2 bits a pixel (the leftmost in the high bits,
 * 0 no ink to 3 full ink), or NULL if the font lacks the code point, is
 * not smoothed, or the glyph does not unpack. *cells and *stride as for
 * e200_font_glyph. The rows stay valid until the next call for the same
 * font: the cache is not locked, so one thread draws at a time, as with
 * the framebuffer. */
const uint8_t *e200_font_glyph2(const e200_font *font, uint32_t cp, int *cells, int *stride);

/* ---- The sizes offered ----------------------------------------------- */

/* The smoothed faces for e200_font_by_px: a loaded fonts file, or NULL
 * for the bitmap fonts only. Set at start, before anything draws; the
 * file stays loaded while in use. */
void e200_font_use(const e200_fonts *fonts);

/* Setup's 16-dot font (E200_FONT_SMOOTH): the smoothed face rather than
 * Shinonome, wherever text is 16 dots. Off by default. */
void e200_font_set_smooth16(bool on);
bool e200_font_smooth16(void);

/* Bold before Regular where the file has both, and the bitmap fonts drawn
 * bold all through, for comparing the weights on a board (the bench
 * command 0x1D P B, step E11e). Off by default. */
void e200_font_set_bold_first(bool on);
bool e200_font_bold_first(void);

/* The notice of the smoothed fonts in use (their copyright line, how the
 * file was made and the licence's text), NUL-terminated, for Help; NULL
 * with none in use or from a file made before step E11f, whose notice
 * has no 0 byte after it. */
const char *e200_font_notice(void);

/* The smoothed face of a cell height in use, or NULL: at 16 dots and
 * below Bold before Regular, above them Regular before Bold (Bold first
 * at every size with e200_font_set_bold_first). */
const e200_font *e200_font_smooth(int px);

/* The largest bitmap size. Above it a size is smoothed, and only the
 * note's text takes it (ADR-0007). */
#define E200_FONT_BITMAP_MAX 16

/* The sizes e200_font_by_px has a font for: the bitmap sizes from 16 down
 * to 8, then the smoothed ones above 16 from the smallest up, so that a
 * bitmap size keeps its place in Character Size with or without the
 * fonts file. At most max of them into px. Returns how many. */
#define E200_FONT_SIZES_MAX 12
int e200_font_sizes(int *px, int max);

#ifdef __cplusplus
}
#endif

#endif
