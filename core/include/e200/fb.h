/* 1-bit framebuffer. A set bit is ink (dark); a clear bit is paper (light).
 * Rows are stored top to bottom, most significant bit on the left. */
#ifndef E200_FB_H
#define E200_FB_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_FB_MAX_DIM 2048

typedef struct {
    int16_t x, y, w, h;
} e200_rect;

typedef enum {
    E200_FILL_PAPER,  /* clear to background */
    E200_FILL_INK,    /* solid foreground */
    E200_FILL_INVERT, /* flip every pixel */
    E200_FILL_DITHER  /* 50% checkerboard */
} e200_fill;

/* Flags for e200_fb_blit. They can be combined. */
#define E200_BLIT_INVERSE 0x01u /* paper glyph on an ink cell */
#define E200_BLIT_DIM     0x02u /* drop every third glyph pixel, on diagonals */
#define E200_BLIT_BOLD    0x04u /* thicken by one pixel to the right */

typedef struct {
    uint16_t width, height, stride;
    uint8_t *bits;
    e200_rect dirty; /* area changed since the last e200_fb_take_dirty */
} e200_fb;

/* Bytes of storage needed for a framebuffer of the given size, or 0 if the
 * size is not supported. */
size_t e200_fb_storage_size(int width, int height);

/* Attach caller-owned storage and clear it. Returns 0 on success, -1 if the
 * size is not supported or the storage is too small. */
int e200_fb_init(e200_fb *fb, uint8_t *storage, size_t storage_len, int width, int height);

void e200_fb_clear(e200_fb *fb);
void e200_fb_set_pixel(e200_fb *fb, int x, int y, int ink);
int e200_fb_get_pixel(const e200_fb *fb, int x, int y);

/* Drawing is clipped to the framebuffer. */
void e200_fb_fill_rect(e200_fb *fb, e200_rect r, e200_fill fill);
void e200_fb_frame_rect(e200_fb *fb, e200_rect r);
void e200_fb_hline(e200_fb *fb, int x, int y, int w, int ink);
void e200_fb_vline(e200_fb *fb, int x, int y, int h, int ink);

/* Copy a 1-bit source bitmap (same bit order as the framebuffer) to (x, y).
 * The whole w x h cell is overwritten. */
void e200_fb_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                  unsigned flags);

/* Return the changed area and reset it to empty (w == 0 and h == 0). */
e200_rect e200_fb_take_dirty(e200_fb *fb);
void e200_fb_mark_dirty(e200_fb *fb, e200_rect r);

#ifdef __cplusplus
}
#endif

#endif
