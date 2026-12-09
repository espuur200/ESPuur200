/* The framebuffer: the one image the core keeps (ADR-0006). Drawing calls
 * take colours. A 2-bit framebuffer keeps each pixel as the nearest of
 * four shades, black, dark grey, light grey and white; an RGB565 one keeps
 * the colour. A build compiles the formats it chooses: E200_FB_GREY2 and
 * E200_FB_RGB565, defined to 1 by the build; with neither, 2-bit only. */
#ifndef E200_FB_H
#define E200_FB_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(E200_FB_GREY2) && !defined(E200_FB_RGB565)
#define E200_FB_GREY2 1
#endif

#define E200_FB_MAX_DIM 2048

typedef struct {
    int16_t x, y, w, h;
} e200_rect;

/* A colour, 0xRRGGBB. The four shades are named colours: the greys are
 * those the LCD boards show for the e-paper's shades, about 56 and 78 L*. */
typedef uint32_t e200_color;
#define E200_BLACK 0x000000u
#define E200_DARK  0x868686u
#define E200_LIGHT 0xC1C1C1u
#define E200_WHITE 0xFFFFFFu

/* The shades as a 2-bit framebuffer keeps them: the darker, the higher. */
#define E200_SHADE_W 0
#define E200_SHADE_L 1
#define E200_SHADE_D 2
#define E200_SHADE_K 3

/* The nearest shade to a colour, by its luma against the shades' greys. */
int e200_color_shade(e200_color c);
e200_color e200_shade_color(int shade);

typedef enum {
    E200_FB_FORMAT_GREY2,  /* 2 bits a pixel, the four shades */
    E200_FB_FORMAT_RGB565  /* 16 bits a pixel, full colour */
} e200_fb_format;

/* The format e200_fb_init gives: 2-bit when the build has it. */
#if E200_FB_GREY2
#define E200_FB_FORMAT_DEFAULT E200_FB_FORMAT_GREY2
#else
#define E200_FB_FORMAT_DEFAULT E200_FB_FORMAT_RGB565
#endif

/* Bytes of storage for a framebuffer of a size, for static arrays. */
#define E200_FB_BYTES_GREY2(w, h) (2u * (((unsigned)(w) + 7u) / 8u) * (unsigned)(h))
#define E200_FB_BYTES_RGB565(w, h) (2u * (unsigned)(w) * (unsigned)(h))
#if E200_FB_GREY2
#define E200_FB_BYTES(w, h) E200_FB_BYTES_GREY2(w, h)
#else
#define E200_FB_BYTES(w, h) E200_FB_BYTES_RGB565(w, h)
#endif

/* Flags for e200_fb_blit. */
#define E200_BLIT_BOLD 0x04u /* thicken by one pixel to the right */

typedef struct {
    uint16_t width, height;
    uint16_t stride; /* bytes a row: of one plane (2-bit) or of pixels (RGB565) */
    uint8_t format;  /* e200_fb_format */
    /* 2-bit: two planes of 1 bit a pixel, rows top to bottom, the most
     * significant bit on the left. hi is set for dark grey and black, lo
     * for light grey and black, so a pixel's shade is hi * 2 + lo. */
    uint8_t *hi, *lo;
    uint16_t *rgb;   /* RGB565, a pixel a uint16_t, rows top to bottom */
    e200_rect dirty; /* area changed since the last e200_fb_take_dirty */
} e200_fb;

/* Bytes of storage needed for a framebuffer of the given format and size,
 * or 0 if the size or the format is not supported by this build. */
size_t e200_fb_storage_size_format(e200_fb_format format, int width, int height);
size_t e200_fb_storage_size(int width, int height); /* the format in use */

/* The format e200_fb_storage_size and e200_fb_init give, which the main
 * loops take: E200_FB_FORMAT_DEFAULT, unless another was chosen before
 * they started (the simulator's --colour). Returns -1 if this build does
 * not have the format. */
int e200_fb_use_format(e200_fb_format format);
e200_fb_format e200_fb_format_in_use(void);

/* Attach caller-owned storage and clear it to white. Returns 0 on
 * success, -1 if the size or format is not supported, or the storage is
 * too small (or, for RGB565, not aligned to 2 bytes). */
int e200_fb_init_format(e200_fb *fb, e200_fb_format format, uint8_t *storage, size_t storage_len,
                        int width, int height);
int e200_fb_init(e200_fb *fb, uint8_t *storage, size_t storage_len, int width,
                 int height); /* the format in use */

void e200_fb_clear(e200_fb *fb);
void e200_fb_set_pixel(e200_fb *fb, int x, int y, e200_color c);
/* The colour a pixel holds (for 2-bit, its shade's colour; for RGB565,
 * the colour widened back to 8 bits a channel), white outside. */
e200_color e200_fb_get_pixel(const e200_fb *fb, int x, int y);
/* The nearest shade to the pixel's colour, white outside. */
int e200_fb_get_shade(const e200_fb *fb, int x, int y);

/* Drawing is clipped to the framebuffer. */
void e200_fb_fill_rect(e200_fb *fb, e200_rect r, e200_color c);
/* Turn each pixel into its opposite: black and white swap, and so do the
 * two greys; in RGB565 any other colour flips every bit. */
void e200_fb_invert_rect(e200_fb *fb, e200_rect r);
void e200_fb_frame_rect(e200_fb *fb, e200_rect r, e200_color c);
void e200_fb_hline(e200_fb *fb, int x, int y, int w, e200_color c);
void e200_fb_vline(e200_fb *fb, int x, int y, int h, e200_color c);

/* Draw a 1-bit source bitmap (rows top to bottom, most significant bit on
 * the left) at (x, y): set pixels in fg, clear ones in bg. The whole w x h
 * cell is overwritten. */
void e200_fb_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                  e200_color fg, e200_color bg, unsigned flags);

/* Draw a 2-bit source (a smoothed glyph: rows top to bottom, four pixels a
 * byte, the leftmost in the high bits) at (x, y). Level 0 is bg and 3 is
 * fg; levels 1 and 2 lie a third and two thirds of the way from bg to fg
 * in shades (K on W gives W L D K, D on W gives W L L D, K on L gives
 * L D D K), the same in both formats; other colours than the four shades
 * are blended in RGB565. E200_BLIT_BOLD takes each pixel's level as the
 * larger of its own and its left neighbour's. The whole w x h area is
 * overwritten. */
void e200_fb_blit2(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                   e200_color fg, e200_color bg, unsigned flags);

/* The colour e200_fb_blit2 gives a level (0-3) between bg and fg. */
e200_color e200_level_color(e200_color fg, e200_color bg, int level);

/* Row y as 1 bit a pixel (set for ink, most significant bit on the left,
 * (width + 7) / 8 bytes), for a board or a file that shows only black and
 * white: black is ink, white paper, dark grey ink but for every third
 * pixel on the diagonals, light grey a checkerboard; the patterns the core
 * drew before it had grey. */
void e200_fb_mono_row(const e200_fb *fb, int y, uint8_t *out);

/* Keep an area's pixels and put them back, for the editor's row cache.
 * e200_fb_area_bytes says how many bytes an area of w x h pixels from
 * column x takes; rows outside the framebuffer are skipped both ways. The
 * area must lie inside the framebuffer's width. */
size_t e200_fb_area_bytes(const e200_fb *fb, int x, int w, int h);
void e200_fb_save(const e200_fb *fb, e200_rect r, uint8_t *out);
void e200_fb_restore(e200_fb *fb, e200_rect r, const uint8_t *in);

/* Return the changed area and reset it to empty (w == 0 and h == 0). */
e200_rect e200_fb_take_dirty(e200_fb *fb);
void e200_fb_mark_dirty(e200_fb *fb, e200_rect r);

#ifdef __cplusplus
}
#endif

#endif
