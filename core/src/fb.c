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
    if (r.x >= fb->dirty.x && r.y >= fb->dirty.y && r.x + r.w <= fb->dirty.x + fb->dirty.w &&
        r.y + r.h <= fb->dirty.y + fb->dirty.h)
        return; /* already inside, as every cell is after a clear */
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
    if (fill == E200_FILL_PAPER || fill == E200_FILL_INK) {
        /* Whole bytes at once: a screen's fill is most of a frame's time
         * on a large panel otherwise. */
        uint8_t v = fill == E200_FILL_INK ? 0xFFu : 0x00u;
        if (b0 == b1) {
            uint8_t m = first & last;
            row[b0] = (uint8_t)((row[b0] & ~m) | (v & m));
            return;
        }
        row[b0] = (uint8_t)((row[b0] & ~first) | (v & first));
        if (b1 - b0 > 1) memset(row + b0 + 1, v, (size_t)(b1 - b0 - 1));
        row[b1] = (uint8_t)((row[b1] & ~last) | (v & last));
        return;
    }
    uint8_t pattern = (y & 1) ? 0x55u : 0xAAu;
    for (int b = b0; b <= b1; b++) {
        uint8_t m = 0xFFu;
        if (b == b0) m &= first;
        if (b == b1) m &= last;
        if (fill == E200_FILL_INVERT)
            row[b] ^= m;
        else
            row[b] = (uint8_t)((row[b] & ~m) | (pattern & m));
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

/* Up to 32 source pixels from bit `col` of a row (byte aligned: col is a
 * multiple of 32), first pixel in the top bit; `bytes` is how many bytes
 * the row's w pixels take, so nothing past them is read. */
static uint32_t src_bits(const uint8_t *s, int col, int bytes)
{
    uint32_t v = 0;
    int b = col >> 3;
    for (int k = 0; k < 4; k++, b++) v |= (uint32_t)(b < bytes ? s[b] : 0) << (24 - 8 * k);
    return v;
}

/* Replace n pixels (1-32) of a row from pixel px with the top n bits of v.
 * The caller has clipped them to the row. */
static void put_bits(uint8_t *row, int px, uint32_t v, int n)
{
    int off = px & 7;
    uint64_t bits = ((uint64_t)v << 32) >> off;
    uint64_t mask = (~0ull << (64 - n)) >> off;
    uint8_t *d = row + (px >> 3);
    for (int k = 0, nbytes = (off + n + 7) >> 3; k < nbytes; k++) {
        int shift = 56 - 8 * k;
        uint8_t m = (uint8_t)(mask >> shift), b = (uint8_t)(bits >> shift);
        d[k] = (uint8_t)((d[k] & ~m) | (b & m));
    }
}

void e200_fb_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                  unsigned flags)
{
    if (!src || w <= 0 || h <= 0) return;
    /* The pixels i of a run where (r + i) % 3 == 0, r being the run's
     * (px + py) % 3. */
    static const uint32_t thirds[3] = {0x92492492u, 0x24924924u, 0x49249249u};
    int bytes = (w + 7) / 8;
    if (!(flags & (E200_BLIT_BOLD | E200_BLIT_DIM)) && (x & 7) == 0 && (w & 7) == 0 && x >= 0 &&
        x + w <= fb->width) {
        /* Whole bytes, as with the 16-dot font's 8-pixel cells: a copy. */
        uint8_t flip = (flags & E200_BLIT_INVERSE) ? 0xFFu : 0x00u;
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint8_t *d = fb->bits + (size_t)py * fb->stride + (x >> 3);
            for (int k = 0; k < bytes; k++) d[k] = (uint8_t)(s[k] ^ flip);
        }
        e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
        return;
    }
    if (w <= 24 && x >= 0 && x + w <= fb->width) {
        /* A glyph inside the frame (every font's are at most 24 pixels
         * wide): each row in one 32-bit word, shifted to its place. */
        int off = x & 7, nbytes = (off + w + 7) >> 3;
        uint32_t keep = ~0u << (32 - w), mask = keep >> off;
        int phase = ((x + y) % 3 + 3) % 3;
        for (int row = 0; row < h; row++, phase = phase == 2 ? 0 : phase + 1) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint32_t bits = (uint32_t)s[0] << 24;
            if (bytes > 1) bits |= (uint32_t)s[1] << 16;
            if (bytes > 2) bits |= (uint32_t)s[2] << 8;
            bits &= keep;
            uint32_t ink = bits;
            if (flags & E200_BLIT_BOLD) ink |= bits >> 1;
            if (flags & E200_BLIT_DIM) ink &= ~thirds[phase];
            if (flags & E200_BLIT_INVERSE) ink = ~ink;
            ink = (ink & keep) >> off;
            uint8_t *d = fb->bits + (size_t)py * fb->stride + (x >> 3);
            for (int k = 0; k < nbytes; k++) {
                int shift = 24 - 8 * k;
                uint8_t m = (uint8_t)(mask >> shift), b = (uint8_t)(ink >> shift);
                d[k] = (uint8_t)((d[k] & ~m) | (b & m));
            }
        }
        e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
        return;
    }
    for (int row = 0; row < h; row++) {
        int py = y + row;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *s = src + (size_t)row * (size_t)src_stride;
        uint8_t *d = fb->bits + (size_t)py * fb->stride;
        uint32_t carry = 0; /* the last source pixel of the previous run */
        for (int col = 0; col < w; col += 32) {
            int n = w - col < 32 ? w - col : 32;
            uint32_t keep = ~0u << (32 - n);
            uint32_t bits = src_bits(s, col, bytes) & keep;
            uint32_t ink = bits;
            if (flags & E200_BLIT_BOLD) ink |= (bits >> 1) | (carry << 31);
            carry = (bits >> (32 - n)) & 1u;
            if (flags & E200_BLIT_DIM) ink &= ~thirds[((x + col + py) % 3 + 3) % 3];
            if (flags & E200_BLIT_INVERSE) ink = ~ink;
            ink &= keep;
            int px = x + col;
            if (px < 0) {
                if (px + n <= 0) continue;
                ink <<= -px;
                n += px;
                px = 0;
            }
            if (px + n > fb->width) n = fb->width - px;
            if (n > 0) put_bits(d, px, ink, n);
        }
    }
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}
