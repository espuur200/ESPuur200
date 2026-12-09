#include "e200/fb.h"

#include <stdbool.h>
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

/* ---- Colours ----------------------------------------------------------- */

int e200_color_shade(e200_color c)
{
    unsigned r = (c >> 16) & 0xFFu, g = (c >> 8) & 0xFFu, b = c & 0xFFu;
    unsigned y = (77u * r + 150u * g + 29u * b + 128u) >> 8;
    /* Half way between the shades' greys, 0x00, 0x86, 0xC1 and 0xFF. */
    if (y < 67u) return E200_SHADE_K;
    if (y < 164u) return E200_SHADE_D;
    if (y < 224u) return E200_SHADE_L;
    return E200_SHADE_W;
}

e200_color e200_shade_color(int shade)
{
    static const e200_color colors[4] = {E200_WHITE, E200_LIGHT, E200_DARK, E200_BLACK};
    return colors[shade & 3];
}

#if E200_FB_RGB565
static uint16_t to565(e200_color c)
{
    return (uint16_t)(((c >> 8) & 0xF800u) | ((c >> 5) & 0x07E0u) | ((c >> 3) & 0x001Fu));
}

static e200_color from565(uint16_t v)
{
    unsigned r = v >> 11, g = (v >> 5) & 0x3Fu, b = v & 0x1Fu;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (e200_color)((r << 16) | (g << 8) | b);
}

static uint16_t *rgb_row(const e200_fb *fb, int y)
{
    return fb->rgb + (size_t)y * fb->width;
}
#endif

/* ---- Set-up and the changed area --------------------------------------- */

size_t e200_fb_storage_size_format(e200_fb_format format, int width, int height)
{
    if (width <= 0 || height <= 0 || width > E200_FB_MAX_DIM || height > E200_FB_MAX_DIM) return 0;
    switch (format) {
#if E200_FB_GREY2
    case E200_FB_FORMAT_GREY2:
        return 2 * (size_t)((width + 7) / 8) * (size_t)height;
#endif
#if E200_FB_RGB565
    case E200_FB_FORMAT_RGB565:
        return 2 * (size_t)width * (size_t)height;
#endif
    default:
        return 0;
    }
}

static e200_fb_format format_in_use = E200_FB_FORMAT_DEFAULT;

int e200_fb_use_format(e200_fb_format format)
{
    if (e200_fb_storage_size_format(format, 1, 1) == 0) return -1;
    format_in_use = format;
    return 0;
}

e200_fb_format e200_fb_format_in_use(void)
{
    return format_in_use;
}

size_t e200_fb_storage_size(int width, int height)
{
    return e200_fb_storage_size_format(format_in_use, width, height);
}

int e200_fb_init_format(e200_fb *fb, e200_fb_format format, uint8_t *storage, size_t storage_len,
                        int width, int height)
{
    size_t need = e200_fb_storage_size_format(format, width, height);
    if (!fb || !storage || need == 0 || storage_len < need) return -1;
    if (format == E200_FB_FORMAT_RGB565 && ((uintptr_t)storage & 1u)) return -1;
    fb->width = (uint16_t)width;
    fb->height = (uint16_t)height;
    fb->format = (uint8_t)format;
    fb->hi = fb->lo = NULL;
    fb->rgb = NULL;
    if (format == E200_FB_FORMAT_GREY2) {
        fb->stride = (uint16_t)((width + 7) / 8);
        fb->hi = storage;
        fb->lo = storage + (size_t)fb->stride * (size_t)height;
    } else {
        fb->stride = (uint16_t)(2 * width);
        fb->rgb = (uint16_t *)(void *)storage;
    }
    e200_fb_clear(fb);
    return 0;
}

int e200_fb_init(e200_fb *fb, uint8_t *storage, size_t storage_len, int width, int height)
{
    return e200_fb_init_format(fb, format_in_use, storage, storage_len, width, height);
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

/* ---- Pixels and fills -------------------------------------------------- */

#if E200_FB_GREY2
/* Set pixels x0..x1-1 of one plane's row to v (0x00 or 0xFF), or flip
 * them when flip is set. The caller has already clipped. */
static void plane_span(uint8_t *row, int x0, int x1, uint8_t v, bool flip)
{
    int b0 = x0 >> 3, b1 = (x1 - 1) >> 3;
    uint8_t first = (uint8_t)(0xFFu >> (x0 & 7));
    uint8_t last = (uint8_t)(0xFFu << (7 - ((x1 - 1) & 7)));
    if (flip) {
        for (int b = b0; b <= b1; b++) {
            uint8_t m = 0xFFu;
            if (b == b0) m &= first;
            if (b == b1) m &= last;
            row[b] ^= m;
        }
        return;
    }
    /* Whole bytes at once: a screen's fill is most of a frame's time on a
     * large panel otherwise. */
    if (b0 == b1) {
        uint8_t m = first & last;
        row[b0] = (uint8_t)((row[b0] & ~m) | (v & m));
        return;
    }
    row[b0] = (uint8_t)((row[b0] & ~first) | (v & first));
    if (b1 - b0 > 1) memset(row + b0 + 1, v, (size_t)(b1 - b0 - 1));
    row[b1] = (uint8_t)((row[b1] & ~last) | (v & last));
}
#endif

void e200_fb_clear(e200_fb *fb)
{
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2)
        memset(fb->hi, 0, 2 * (size_t)fb->stride * fb->height);
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565)
        for (size_t i = 0, n = (size_t)fb->width * fb->height; i < n; i++) fb->rgb[i] = 0xFFFFu;
#endif
    fb->dirty = (e200_rect){0, 0, (int16_t)fb->width, (int16_t)fb->height};
}

void e200_fb_set_pixel(e200_fb *fb, int x, int y, e200_color c)
{
    if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        size_t at = (size_t)y * fb->stride + (size_t)(x >> 3);
        uint8_t m = (uint8_t)(0x80u >> (x & 7));
        int s = e200_color_shade(c);
        fb->hi[at] = (uint8_t)((s & 2) ? fb->hi[at] | m : fb->hi[at] & ~m);
        fb->lo[at] = (uint8_t)((s & 1) ? fb->lo[at] | m : fb->lo[at] & ~m);
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) rgb_row(fb, y)[x] = to565(c);
#endif
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, 1, 1});
}

int e200_fb_get_shade(const e200_fb *fb, int x, int y)
{
    if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return E200_SHADE_W;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        size_t at = (size_t)y * fb->stride + (size_t)(x >> 3);
        int sh = 7 - (x & 7);
        return (((fb->hi[at] >> sh) & 1) << 1) | ((fb->lo[at] >> sh) & 1);
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) return e200_color_shade(from565(rgb_row(fb, y)[x]));
#endif
    return E200_SHADE_W;
}

e200_color e200_fb_get_pixel(const e200_fb *fb, int x, int y)
{
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return E200_WHITE;
        return from565(rgb_row(fb, y)[x]);
    }
#endif
    return e200_shade_color(e200_fb_get_shade(fb, x, y));
}

void e200_fb_fill_rect(e200_fb *fb, e200_rect r, e200_color c)
{
    if (!clip(fb, &r)) return;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        int s = e200_color_shade(c);
        uint8_t vh = (s & 2) ? 0xFFu : 0x00u, vl = (s & 1) ? 0xFFu : 0x00u;
        for (int y = r.y; y < r.y + r.h; y++) {
            plane_span(fb->hi + (size_t)y * fb->stride, r.x, r.x + r.w, vh, false);
            plane_span(fb->lo + (size_t)y * fb->stride, r.x, r.x + r.w, vl, false);
        }
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        uint16_t v = to565(c);
        for (int y = r.y; y < r.y + r.h; y++) {
            uint16_t *row = rgb_row(fb, y);
            for (int x = r.x; x < r.x + r.w; x++) row[x] = v;
        }
    }
#endif
    e200_fb_mark_dirty(fb, r);
}

void e200_fb_invert_rect(e200_fb *fb, e200_rect r)
{
    if (!clip(fb, &r)) return;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        for (int y = r.y; y < r.y + r.h; y++) {
            plane_span(fb->hi + (size_t)y * fb->stride, r.x, r.x + r.w, 0, true);
            plane_span(fb->lo + (size_t)y * fb->stride, r.x, r.x + r.w, 0, true);
        }
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        /* The shades swap as in 2 bits, so that a cursor on grey text
         * looks the same in both; any other colour flips its bits. */
        uint16_t sh[4];
        for (int s = 0; s < 4; s++) sh[s] = to565(e200_shade_color(s));
        for (int y = r.y; y < r.y + r.h; y++) {
            uint16_t *row = rgb_row(fb, y);
            for (int x = r.x; x < r.x + r.w; x++) {
                uint16_t v = row[x], w = (uint16_t)~v;
                for (int s = 0; s < 4; s++)
                    if (v == sh[s]) w = sh[3 - s];
                row[x] = w;
            }
        }
    }
#endif
    e200_fb_mark_dirty(fb, r);
}

void e200_fb_hline(e200_fb *fb, int x, int y, int w, e200_color c)
{
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, 1}, c);
}

void e200_fb_vline(e200_fb *fb, int x, int y, int h, e200_color c)
{
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)x, (int16_t)y, 1, (int16_t)h}, c);
}

void e200_fb_frame_rect(e200_fb *fb, e200_rect r, e200_color c)
{
    if (r.w <= 0 || r.h <= 0) return;
    e200_fb_hline(fb, r.x, r.y, r.w, c);
    e200_fb_hline(fb, r.x, r.y + r.h - 1, r.w, c);
    e200_fb_vline(fb, r.x, r.y, r.h, c);
    e200_fb_vline(fb, r.x + r.w - 1, r.y, r.h, c);
}

/* ---- Blits ------------------------------------------------------------- */

#if E200_FB_GREY2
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

/* One plane of a blit: where the source (thickened when bold) is set the
 * plane's bits become fgm's, elsewhere bgm's (each all ones or none). */
static void blit_plane(const e200_fb *fb, uint8_t *plane, int x, int y, const uint8_t *src, int w,
                       int h, int src_stride, bool bold, uint32_t fgm, uint32_t bgm)
{
    int bytes = (w + 7) / 8;
    if (!bold && (x & 7) == 0 && (w & 7) == 0 && x >= 0 && x + w <= fb->width) {
        /* Whole bytes, as with the 16-dot font's 8-pixel cells: a copy. */
        uint8_t f8 = (uint8_t)fgm, b8 = (uint8_t)bgm;
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint8_t *d = plane + (size_t)py * fb->stride + (x >> 3);
            for (int k = 0; k < bytes; k++) d[k] = (uint8_t)((s[k] & f8) | (~s[k] & b8));
        }
        return;
    }
    if (w <= 24 && x >= 0 && x + w <= fb->width) {
        /* A glyph inside the frame (every font's are at most 24 pixels
         * wide): each row in one 32-bit word, shifted to its place. */
        int off = x & 7, nbytes = (off + w + 7) >> 3;
        uint32_t keep = ~0u << (32 - w), mask = keep >> off;
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint32_t bits = (uint32_t)s[0] << 24;
            if (bytes > 1) bits |= (uint32_t)s[1] << 16;
            if (bytes > 2) bits |= (uint32_t)s[2] << 8;
            bits &= keep;
            uint32_t ink = bold ? bits | bits >> 1 : bits;
            uint32_t v = ((ink & fgm) | (~ink & bgm)) & keep;
            v >>= off;
            uint8_t *d = plane + (size_t)py * fb->stride + (x >> 3);
            for (int k = 0; k < nbytes; k++) {
                int shift = 24 - 8 * k;
                uint8_t m = (uint8_t)(mask >> shift), b = (uint8_t)(v >> shift);
                d[k] = (uint8_t)((d[k] & ~m) | (b & m));
            }
        }
        return;
    }
    for (int row = 0; row < h; row++) {
        int py = y + row;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *s = src + (size_t)row * (size_t)src_stride;
        uint8_t *d = plane + (size_t)py * fb->stride;
        uint32_t carry = 0; /* the last source pixel of the previous run */
        for (int col = 0; col < w; col += 32) {
            int n = w - col < 32 ? w - col : 32;
            uint32_t keep = ~0u << (32 - n);
            uint32_t bits = src_bits(s, col, bytes) & keep;
            uint32_t ink = bits;
            if (bold) ink |= (bits >> 1) | (carry << 31);
            carry = (bits >> (32 - n)) & 1u;
            uint32_t v = ((ink & fgm) | (~ink & bgm)) & keep;
            int px = x + col;
            if (px < 0) {
                if (px + n <= 0) continue;
                v <<= -px;
                n += px;
                px = 0;
            }
            if (px + n > fb->width) n = fb->width - px;
            if (n > 0) put_bits(d, px, v, n);
        }
    }
}
#endif

void e200_fb_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                  e200_color fg, e200_color bg, unsigned flags)
{
    if (!src || w <= 0 || h <= 0) return;
    bool bold = (flags & E200_BLIT_BOLD) != 0;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        int fs = e200_color_shade(fg), bs = e200_color_shade(bg);
        blit_plane(fb, fb->hi, x, y, src, w, h, src_stride, bold, (fs & 2) ? ~0u : 0u,
                   (bs & 2) ? ~0u : 0u);
        blit_plane(fb, fb->lo, x, y, src, w, h, src_stride, bold, (fs & 1) ? ~0u : 0u,
                   (bs & 1) ? ~0u : 0u);
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        uint16_t f = to565(fg), b = to565(bg);
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint16_t *d = rgb_row(fb, py);
            int prev = 0;
            for (int col = 0; col < w; col++) {
                int bit = (s[col >> 3] >> (7 - (col & 7))) & 1;
                int on = bit || (bold && prev);
                prev = bit;
                int px = x + col;
                if (px >= 0 && px < fb->width) d[px] = on ? f : b;
            }
        }
    }
#endif
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}

/* a + (b - a) * level / 3, rounded to the nearest. */
static int third_way(int a, int b, int level)
{
    int d = (b - a) * level;
    return a + (d >= 0 ? (d + 1) / 3 : -((1 - d) / 3));
}

static bool is_shade(e200_color c)
{
    return e200_shade_color(e200_color_shade(c)) == c;
}

e200_color e200_level_color(e200_color fg, e200_color bg, int level)
{
    level &= 3;
    if (is_shade(fg) && is_shade(bg))
        return e200_shade_color(third_way(e200_color_shade(bg), e200_color_shade(fg), level));
    e200_color out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int a = (int)((bg >> sh) & 0xFFu), b = (int)((fg >> sh) & 0xFFu);
        out |= (e200_color)third_way(a, b, level) << sh;
    }
    return out;
}

void e200_fb_blit2(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int src_stride,
                   e200_color fg, e200_color bg, unsigned flags)
{
    if (!src || w <= 0 || h <= 0) return;
    bool bold = (flags & E200_BLIT_BOLD) != 0;
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        /* Each nibble of the source (two pixels) as two bits of each
         * plane, so that a run of 32 pixels takes 16 lookups. */
        uint8_t th[16], tl[16];
        for (int nib = 0; nib < 16; nib++) {
            int a = e200_color_shade(e200_level_color(fg, bg, nib >> 2));
            int b = e200_color_shade(e200_level_color(fg, bg, nib & 3));
            th[nib] = (uint8_t)((a >> 1) << 1 | b >> 1);
            tl[nib] = (uint8_t)((a & 1) << 1 | (b & 1));
        }
        int sbytes = (w + 3) / 4;
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint8_t *hrow = fb->hi + (size_t)py * fb->stride, *lrow = fb->lo + (size_t)py * fb->stride;
            int prev = 0; /* bold: the level left of the run */
            for (int col = 0; col < w; col += 32) {
                int n = w - col < 32 ? w - col : 32;
                uint8_t run[8] = {0};
                int from = col / 4, nb = (n + 3) / 4;
                memcpy(run, s + from, (size_t)(nb < sbytes - from ? nb : sbytes - from));
                if (bold)
                    for (int i = 0; i < n; i++) {
                        int sh = 6 - 2 * (i & 3), l = (run[i >> 2] >> sh) & 3;
                        if (prev > l) run[i >> 2] = (uint8_t)((run[i >> 2] & ~(3 << sh)) | prev << sh);
                        prev = l;
                    }
                uint32_t hv = 0, lv = 0;
                for (int k = 0; k < 8; k++) {
                    hv = hv << 4 | (uint32_t)th[run[k] >> 4] << 2 | th[run[k] & 15];
                    lv = lv << 4 | (uint32_t)tl[run[k] >> 4] << 2 | tl[run[k] & 15];
                }
                int px = x + col, m = n;
                if (px < 0) {
                    if (px + m <= 0) continue;
                    hv <<= -px;
                    lv <<= -px;
                    m += px;
                    px = 0;
                }
                if (px + m > fb->width) m = fb->width - px;
                if (m <= 0) continue;
                put_bits(hrow, px, hv, m);
                put_bits(lrow, px, lv, m);
            }
        }
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        /* The columns inside the framebuffer. */
        int c0 = x < 0 ? -x : 0, c1 = x + w > fb->width ? fb->width - x : w;
        uint16_t c[4];
        for (int l = 0; l < 4; l++) c[l] = to565(e200_level_color(fg, bg, l));
        for (int row = 0; row < h; row++) {
            int py = y + row;
            if (py < 0 || py >= fb->height) continue;
            const uint8_t *s = src + (size_t)row * (size_t)src_stride;
            uint16_t *d = rgb_row(fb, py);
            int prev = c0 > 0 ? (s[(c0 - 1) >> 2] >> (6 - 2 * ((c0 - 1) & 3))) & 3 : 0;
            for (int col = c0; col < c1; col++) {
                int l = (s[col >> 2] >> (6 - 2 * (col & 3))) & 3, on = l;
                if (bold && prev > on) on = prev;
                prev = l;
                d[x + col] = c[on];
            }
        }
    }
#endif
    e200_fb_mark_dirty(fb, (e200_rect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}

/* ---- Views and copies -------------------------------------------------- */

void e200_fb_mono_row(const e200_fb *fb, int y, uint8_t *out)
{
    int bytes = (fb->width + 7) / 8;
    if (y < 0 || y >= fb->height) {
        memset(out, 0, (size_t)bytes);
        return;
    }
    /* Light grey inks pixels where x + y is even; dark grey leaves out
     * those where x + y is a multiple of 3, by the phase of a byte's first
     * pixel. */
    uint8_t half = (y & 1) ? 0x55u : 0xAAu;
    static const uint8_t thirds[3] = {0x92u, 0x24u, 0x49u};
#if E200_FB_GREY2
    if (fb->format == E200_FB_FORMAT_GREY2) {
        const uint8_t *h = fb->hi + (size_t)y * fb->stride, *l = fb->lo + (size_t)y * fb->stride;
        int phase = y % 3;
        for (int b = 0; b < bytes; b++, phase = (phase + 2) % 3) {
            uint8_t hb = h[b], lb = l[b];
            out[b] = (uint8_t)((hb & lb) | (hb & ~lb & ~thirds[phase]) | (~hb & lb & half));
        }
        return;
    }
#endif
#if E200_FB_RGB565
    if (fb->format == E200_FB_FORMAT_RGB565) {
        memset(out, 0, (size_t)bytes);
        const uint16_t *row = rgb_row(fb, y);
        for (int x = 0; x < fb->width; x++) {
            int s = e200_color_shade(from565(row[x]));
            uint8_t m = (uint8_t)(0x80u >> (x & 7));
            bool ink = s == E200_SHADE_K || (s == E200_SHADE_D && (x + y) % 3 != 0) ||
                       (s == E200_SHADE_L && (half & m));
            if (ink) out[x >> 3] |= m;
        }
        return;
    }
#endif
    (void)half;
    (void)thirds;
    memset(out, 0, (size_t)bytes);
}

size_t e200_fb_area_bytes(const e200_fb *fb, int x, int w, int h)
{
    if (w <= 0 || h <= 0) return 0;
    if (fb->format == E200_FB_FORMAT_RGB565) return 2 * (size_t)w * (size_t)h;
    size_t row = (size_t)(((x + w - 1) >> 3) - (x >> 3) + 1);
    return 2 * row * (size_t)h;
}

void e200_fb_save(const e200_fb *fb, e200_rect r, uint8_t *out)
{
    size_t n = e200_fb_area_bytes(fb, r.x, r.w, 1);
    for (int k = 0; k < r.h; k++) {
        int y = r.y + k;
        uint8_t *o = out + (size_t)k * n;
        if (y < 0 || y >= fb->height) continue;
#if E200_FB_GREY2
        if (fb->format == E200_FB_FORMAT_GREY2) {
            size_t at = (size_t)y * fb->stride + (size_t)(r.x >> 3);
            memcpy(o, fb->hi + at, n / 2);
            memcpy(o + n / 2, fb->lo + at, n / 2);
        }
#endif
#if E200_FB_RGB565
        if (fb->format == E200_FB_FORMAT_RGB565) memcpy(o, rgb_row(fb, y) + r.x, n);
#endif
    }
}

#if E200_FB_GREY2
/* Put n bytes of one plane's row back, keeping the pixels outside
 * x0..x1-1 in the first and last bytes. */
static void put_row(uint8_t *d, const uint8_t *s, size_t n, int x0, int x1)
{
    uint8_t first = (uint8_t)(0xFFu >> (x0 & 7));
    uint8_t last = (uint8_t)(0xFFu << (7 - ((x1 - 1) & 7)));
    if (n == 1) first = last = (uint8_t)(first & last);
    d[0] = (uint8_t)((d[0] & ~first) | (s[0] & first));
    if (n > 2) memcpy(d + 1, s + 1, n - 2);
    if (n > 1) d[n - 1] = (uint8_t)((d[n - 1] & ~last) | (s[n - 1] & last));
}
#endif

void e200_fb_restore(e200_fb *fb, e200_rect r, const uint8_t *in)
{
    size_t n = e200_fb_area_bytes(fb, r.x, r.w, 1);
    for (int k = 0; k < r.h; k++) {
        int y = r.y + k;
        const uint8_t *s = in + (size_t)k * n;
        if (y < 0 || y >= fb->height) continue;
#if E200_FB_GREY2
        if (fb->format == E200_FB_FORMAT_GREY2) {
            size_t at = (size_t)y * fb->stride + (size_t)(r.x >> 3);
            put_row(fb->hi + at, s, n / 2, r.x, r.x + r.w);
            put_row(fb->lo + at, s + n / 2, n / 2, r.x, r.x + r.w);
        }
#endif
#if E200_FB_RGB565
        if (fb->format == E200_FB_FORMAT_RGB565) memcpy(rgb_row(fb, y) + r.x, s, n);
#endif
    }
    e200_fb_mark_dirty(fb, r);
}
