#include "e200/fb.h"

#include <string.h>

static int clip(const e200_fb *fb, e200_rect *r)
{
    int x0 = r->x, y0 = r->y;
    int x1 = (int)r->x + r->w, y1 = (int)r->y + r->h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x1 <= x0 || y1 <= y0) return 0;
    r->x = (int16_t)x0;
    r->y = (int16_t)y0;
    r->w = (int16_t)(x1 - x0);
    r->h = (int16_t)(y1 - y0);
    return 1;
}

size_t e200_fb_storage_size(int width, int height)
{
    if (width <= 0 || height <= 0 || width > E200_FB_MAX_DIM || height > E200_FB_MAX_DIM) return 0;
    return (size_t)((width + 7) / 8) * (size_t)height;
}

int e200_fb_init(e200_fb *fb, uint8_t *storage, size_t storage_len, int width, int height)
{
    size_t need = e200_fb_storage_size(width, height);
    if (!fb || !storage || need == 0 || storage_len < need) return -1;
    fb->width = (uint16_t)width;
    fb->height = (uint16_t)height;
    fb->stride = (uint16_t)((width + 7) / 8);
    fb->bits = storage;
    e200_fb_clear(fb);
    return 0;
}

void e200_fb_mark_dirty(e200_fb *fb, e200_rect r)
{
    if (!clip(fb, &r)) return;
    if (fb->dirty.w == 0 || fb->dirty.h == 0) {
        fb->dirty = r;
        return;
    }
    int x0 = fb->dirty.x < r.x ? fb->dirty.x : r.x;
    int y0 = fb->dirty.y < r.y ? fb->dirty.y : r.y;
    int ax1 = fb->dirty.x + fb->dirty.w, bx1 = r.x + r.w;
    int ay1 = fb->dirty.y + fb->dirty.h, by1 = r.y + r.h;
    int x1 = ax1 > bx1 ? ax1 : bx1;
    int y1 = ay1 > by1 ? ay1 : by1;
    fb->dirty.x = (int16_t)x0;
    fb->dirty.y = (int16_t)y0;
    fb->dirty.w = (int16_t)(x1 - x0);
    fb->dirty.h = (int16_t)(y1 - y0);
}

e200_rect e200_fb_take_dirty(e200_fb *fb)
{
    e200_rect r = fb->dirty;
    fb->dirty = (e200_rect){0, 0, 0, 0};
    return r;
}

void e200_fb_clear(e200_fb *fb)
{
    memset(fb->bits, 0, (size_t)fb->stride * fb->height);
    fb->dirty = (e200_rect){0, 0, (int16_t)fb->width, (int16_t)fb->height};
}

void e200_fb_set_pixel(e200_fb *fb, int x, int y, int ink)
{
    if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return;
    uint8_t *p = fb->bits + (size_t)y * fb->stride + (x >> 3);
    uint8_t m = (uint8_t)(0x80u >> (x & 7));
    if (ink)
        *p |= m;
    else
        *p &= (uint8_t)~m;
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, 1, 1});
}

int e200_fb_get_pixel(const e200_fb *fb, int x, int y)
{
    if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return 0;
    return (fb->bits[(size_t)y * fb->stride + (x >> 3)] >> (7 - (x & 7))) & 1;
}

/* Apply a fill to pixels x0..x1-1 of row y. The caller has already clipped. */
static void span(e200_fb *fb, int y, int x0, int x1, e200_fill fill)
{
    uint8_t *row = fb->bits + (size_t)y * fb->stride;
    int b0 = x0 >> 3, b1 = (x1 - 1) >> 3;
    uint8_t first = (uint8_t)(0xFFu >> (x0 & 7));
    uint8_t last = (uint8_t)(0xFFu << (7 - ((x1 - 1) & 7)));
    uint8_t pattern = (y & 1) ? 0x55u : 0xAAu;
    for (int b = b0; b <= b1; b++) {
        uint8_t m = 0xFFu;
        if (b == b0) m &= first;
        if (b == b1) m &= last;
        switch (fill) {
        case E200_FILL_PAPER: row[b] &= (uint8_t)~m; break;
        case E200_FILL_INK: row[b] |= m; break;
        case E200_FILL_INVERT: row[b] ^= m; break;
        case E200_FILL_DITHER: row[b] = (uint8_t)((row[b] & ~m) | (pattern & m)); break;
        }
    }
}

void e200_fb_fill_rect(e200_fb *fb, e200_rect r, e200_fill fill)
{
    if (!clip(fb, &r)) return;
    for (int y = r.y; y < r.y + r.h; y++) span(fb, y, r.x, r.x + r.w, fill);
    e200_fb_mark_dirty(fb, r);
}

void e200_fb_hline(e200_fb *fb, int x, int y, int w, int ink)
{
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, 1},
                      ink ? E200_FILL_INK : E200_FILL_PAPER);
}

void e200_fb_vline(e200_fb *fb, int x, int y, int h, int ink)
{
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)x, (int16_t)y, 1, (int16_t)h},
                      ink ? E200_FILL_INK : E200_FILL_PAPER);
}

void e200_fb_frame_rect(e200_fb *fb, e200_rect r)
{
    if (r.w <= 0 || r.h <= 0) return;
    e200_fb_hline(fb, r.x, r.y, r.w, 1);
    e200_fb_hline(fb, r.x, r.y + r.h - 1, r.w, 1);
    e200_fb_vline(fb, r.x, r.y, r.h, 1);
    e200_fb_vline(fb, r.x + r.w - 1, r.y, r.h, 1);
}

void e200_fb_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                  unsigned flags)
{
    if (!src || w <= 0 || h <= 0) return;
    for (int row = 0; row < h; row++) {
        int py = y + row;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *s = src + (size_t)row * (size_t)src_stride;
        uint8_t *d = fb->bits + (size_t)py * fb->stride;
        int prev = 0;
        for (int col = 0; col < w; col++) {
            int px = x + col;
            int bit = (s[col >> 3] >> (7 - (col & 7))) & 1;
            int ink = bit;
            if ((flags & E200_BLIT_BOLD) && prev) ink = 1;
            prev = bit;
            if ((flags & E200_BLIT_DIM) && ((px + py) % 3) == 0) ink = 0;
            if (flags & E200_BLIT_INVERSE) ink = !ink;
            if (px < 0 || px >= fb->width) continue;
            uint8_t m = (uint8_t)(0x80u >> (px & 7));
            if (ink)
                d[px >> 3] |= m;
            else
                d[px >> 3] &= (uint8_t)~m;
        }
    }
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}
