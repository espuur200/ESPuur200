#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "png.h"
#include "e200/demo.h"
#include "e200/dialog.h"
#include "e200/fb.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/help.h"
#include "e200/hidkbd.h"
#include "e200/indicator.h"
#include "e200/tab5kbd.h"
#include "e200/keyseq.h"
#include "e200/menu.h"
#include "e200/layout.h"
#include "e200/profile.h"
#include "e200/term.h"
#include "e200/utf8.h"

static uint32_t decode1(const char *s, size_t len, size_t *used)
{
    const char *p = s;
    uint32_t cp = e200_utf8_next(&p, s + len);
    if (used) *used = (size_t)(p - s);
    return cp;
}

static void test_utf8(void)
{
    size_t used;
    CHECK_EQ(decode1("A", 1, &used), 'A');
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xC3\xA9", 2, &used), 0xE9); /* e acute */
    CHECK_EQ(used, 2);
    CHECK_EQ(decode1("\xE3\x81\x82", 3, &used), 0x3042); /* hiragana a */
    CHECK_EQ(used, 3);
    CHECK_EQ(decode1("\xF0\x9F\x98\x80", 4, &used), 0x1F600);
    CHECK_EQ(used, 4);
    CHECK_EQ(decode1("", 0, &used), 0);
    CHECK_EQ(used, 0);

    /* Malformed input yields U+FFFD and advances exactly one byte. */
    CHECK_EQ(decode1("\x80", 1, &used), E200_REPLACEMENT_CHAR); /* stray continuation */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xC0\xAF", 2, &used), E200_REPLACEMENT_CHAR); /* overlong '/' */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xE0\x80\xAF", 3, &used), E200_REPLACEMENT_CHAR); /* overlong */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xED\xA0\x80", 3, &used), E200_REPLACEMENT_CHAR); /* surrogate */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xF4\x90\x80\x80", 4, &used), E200_REPLACEMENT_CHAR); /* > U+10FFFF */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xE3\x81", 2, &used), E200_REPLACEMENT_CHAR); /* truncated */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xE3\x41\x42", 3, &used), E200_REPLACEMENT_CHAR); /* bad continuation */
    CHECK_EQ(used, 1);
    CHECK_EQ(decode1("\xFF", 1, &used), E200_REPLACEMENT_CHAR);
    CHECK_EQ(used, 1);

    /* Encode and decode round trip. */
    static const uint32_t cps[] = {0x24, 0x7F, 0x80, 0x7FF, 0x800, 0x3042, 0xFFFF, 0x10000, 0x10FFFF};
    for (size_t i = 0; i < sizeof cps / sizeof cps[0]; i++) {
        char buf[4];
        int n = e200_utf8_encode(cps[i], buf);
        CHECK(n >= 1 && n <= 4);
        CHECK_EQ(decode1(buf, (size_t)n, &used), cps[i]);
        CHECK_EQ(used, (size_t)n);
    }
    char buf[4];
    CHECK_EQ(e200_utf8_encode(0xD800, buf), 0);
    CHECK_EQ(e200_utf8_encode(0x110000, buf), 0);
}

/* 1 where a pixel is black, 0 elsewhere. */
static int ink_at(const e200_fb *fb, int x, int y)
{
    return e200_fb_get_shade(fb, x, y) == E200_SHADE_K;
}

static int count_shade(const e200_fb *fb, int shade)
{
    int n = 0;
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++) n += e200_fb_get_shade(fb, x, y) == shade;
    return n;
}

static int count_ink(const e200_fb *fb)
{
    return count_shade(fb, E200_SHADE_K);
}

/* A blit a pixel at a time: the reference for the word-wide one. */
static void ref_blit(e200_fb *fb, int x, int y, const uint8_t *src, int w, int h, int stride,
                     e200_color fg, e200_color bg, unsigned flags)
{
    for (int row = 0; row < h; row++) {
        const uint8_t *s = src + (size_t)row * (size_t)stride;
        int prev = 0;
        for (int col = 0; col < w; col++) {
            int bit = (s[col >> 3] >> (7 - (col & 7))) & 1;
            int ink = bit || ((flags & E200_BLIT_BOLD) && prev);
            prev = bit;
            e200_fb_set_pixel(fb, x + col, y + row, ink ? fg : bg);
        }
    }
}

static uint32_t next_rand(uint32_t *seed)
{
    *seed = *seed * 1103515245u + 12345u;
    return *seed;
}

/* Random blits of every width up to 70 pixels, at every offset, clipped at
 * every edge, bold or not, in random colours, against the reference, in
 * both formats. */
static void test_blit_against_reference(void)
{
    enum { W = 77, H = 9, STRIDE = 10 };
    static uint16_t a_px[W * H], b_px[W * H]; /* room for either format */
    uint8_t src[STRIDE * 4];
    static const e200_color colors[] = {E200_BLACK, E200_DARK, E200_LIGHT, E200_WHITE,
                                        0xFF0000u, 0x00A0FFu, 0x123456u};
    for (int f = 0; f < 2; f++) {
        e200_fb_format format = f ? E200_FB_FORMAT_RGB565 : E200_FB_FORMAT_GREY2;
        size_t bytes = e200_fb_storage_size_format(format, W, H);
        e200_fb a, b;
        CHECK_EQ(e200_fb_init_format(&a, format, (uint8_t *)a_px, sizeof a_px, W, H), 0);
        CHECK_EQ(e200_fb_init_format(&b, format, (uint8_t *)b_px, sizeof b_px, W, H), 0);
        uint32_t seed = 12345;
        int mismatches = 0;
        for (int i = 0; i < 20000; i++) {
            for (size_t k = 0; k < bytes; k++)
                ((uint8_t *)a_px)[k] = ((uint8_t *)b_px)[k] = (uint8_t)(next_rand(&seed) >> 16);
            for (size_t k = 0; k < sizeof src; k++) src[k] = (uint8_t)(next_rand(&seed) >> 16);
            next_rand(&seed);
            int w = 1 + (int)((seed >> 8) % 70);
            int x = (int)((seed >> 16) % 110) - 20;
            if (i % 4 == 0) { /* byte aligned, as with 8-pixel cells */
                w = 8 * (1 + w % 8);
                x &= ~7;
            }
            next_rand(&seed);
            int y = (int)((seed >> 8) % 14) - 4;
            unsigned flags = (seed >> 16) & 1u ? E200_BLIT_BOLD : 0u;
            e200_color fg = colors[(seed >> 20) % 7], bg = colors[(seed >> 24) % 7];
            e200_fb_blit(&a, x, y, src, w, 4, STRIDE, fg, bg, flags);
            ref_blit(&b, x, y, src, w, 4, STRIDE, fg, bg, flags);
            if (memcmp(a_px, b_px, bytes) != 0) mismatches++;
        }
        CHECK_EQ(mismatches, 0);
    }
}

/* The black-and-white view: dark grey leaves out the pixels where x + y is
 * a multiple of 3, light grey inks those where it is even. */
static void check_mono(e200_fb *fb)
{
    static const e200_color shades[] = {E200_WHITE, E200_LIGHT, E200_DARK, E200_BLACK};
    for (int s = 0; s < 4; s++) {
        e200_fb_fill_rect(fb, (e200_rect){0, 0, fb->width, fb->height}, shades[s]);
        int bad = 0;
        for (int y = 0; y < fb->height; y++) {
            uint8_t row[8] = {0};
            e200_fb_mono_row(fb, y, row);
            for (int x = 0; x < fb->width; x++) {
                int want = s == E200_SHADE_K || (s == E200_SHADE_D && (x + y) % 3 != 0) ||
                           (s == E200_SHADE_L && (x + y) % 2 == 0);
                bad += ((row[x >> 3] >> (7 - (x & 7))) & 1) != want;
            }
            for (int x = fb->width; x < 8 * ((fb->width + 7) / 8); x++)
                bad += (row[x >> 3] >> (7 - (x & 7))) & 1; /* the bits past the edge */
        }
        CHECK_EQ(bad, 0);
    }
}

/* Keep an area, change the frame, and put the area back. */
static void check_save_restore(e200_fb *fb)
{
    e200_fb_clear(fb);
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++)
            e200_fb_set_pixel(fb, x, y, e200_shade_color((x * 7 + y * 3) % 4));
    e200_rect r = {3, -1, 11, 5}; /* a row above the frame, skipped both ways */
    uint8_t keep[256];
    CHECK(e200_fb_area_bytes(fb, r.x, r.w, r.h) <= sizeof keep);
    e200_fb_save(fb, r, keep);
    e200_fb_fill_rect(fb, (e200_rect){0, 0, fb->width, fb->height}, E200_WHITE);
    e200_fb_take_dirty(fb);
    e200_fb_restore(fb, r, keep);
    e200_rect d = e200_fb_take_dirty(fb);
    CHECK(d.x == 3 && d.y == 0 && d.w == 11 && d.h == 4);
    int bad = 0;
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++) {
            bool in = x >= 3 && x < 14 && y < 4;
            int want = in ? (x * 7 + y * 3) % 4 : E200_SHADE_W;
            bad += e200_fb_get_shade(fb, x, y) != want;
        }
    CHECK_EQ(bad, 0);
}

static void test_fb(void)
{
    uint8_t storage[64];
    e200_fb fb;

    CHECK_EQ(e200_fb_storage_size(20, 10), 60); /* two planes of 3 bytes a row */
    CHECK_EQ(e200_fb_storage_size_format(E200_FB_FORMAT_RGB565, 20, 10), 400);
    CHECK_EQ(e200_fb_storage_size(0, 10), 0);
    CHECK_EQ(e200_fb_storage_size(10, E200_FB_MAX_DIM + 1), 0);
    CHECK_EQ(e200_fb_init(&fb, storage, 59, 20, 10), -1); /* storage too small */
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 20, 10), 0);
    CHECK_EQ(fb.stride, 3);
    CHECK_EQ(count_shade(&fb, E200_SHADE_W), 200);

    /* Init reports the whole surface as changed. */
    e200_rect d = e200_fb_take_dirty(&fb);
    CHECK(d.x == 0 && d.y == 0 && d.w == 20 && d.h == 10);
    d = e200_fb_take_dirty(&fb);
    CHECK(d.w == 0 && d.h == 0);

    e200_fb_set_pixel(&fb, 19, 9, E200_BLACK);
    CHECK_EQ(e200_fb_get_pixel(&fb, 19, 9), E200_BLACK);
    CHECK_EQ(count_ink(&fb), 1);
    e200_fb_set_pixel(&fb, 20, 9, E200_BLACK); /* out of range: ignored */
    e200_fb_set_pixel(&fb, -1, 0, E200_BLACK);
    CHECK_EQ(count_ink(&fb), 1);
    d = e200_fb_take_dirty(&fb);
    CHECK(d.x == 19 && d.y == 9 && d.w == 1 && d.h == 1);
    e200_fb_set_pixel(&fb, 3, 3, 0x999999u); /* the nearest shade */
    CHECK_EQ(e200_fb_get_pixel(&fb, 3, 3), E200_DARK);

    /* A fill that crosses byte boundaries, and clipping at the edges. */
    e200_fb_clear(&fb);
    e200_fb_fill_rect(&fb, (e200_rect){5, 2, 9, 3}, E200_BLACK);
    CHECK_EQ(count_ink(&fb), 27);
    CHECK_EQ(ink_at(&fb, 4, 2), 0);
    CHECK_EQ(ink_at(&fb, 5, 2), 1);
    CHECK_EQ(ink_at(&fb, 13, 4), 1);
    CHECK_EQ(ink_at(&fb, 14, 4), 0);
    e200_fb_invert_rect(&fb, (e200_rect){-5, -5, 100, 100});
    CHECK_EQ(count_ink(&fb), 200 - 27);
    CHECK_EQ(count_shade(&fb, E200_SHADE_W), 27);
    e200_fb_fill_rect(&fb, (e200_rect){0, 0, 20, 10}, E200_DARK);
    CHECK_EQ(count_shade(&fb, E200_SHADE_D), 200);
    e200_fb_invert_rect(&fb, (e200_rect){0, 0, 10, 10}); /* the greys swap */
    CHECK_EQ(count_shade(&fb, E200_SHADE_L), 100);
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 0), E200_LIGHT);
    e200_fb_fill_rect(&fb, (e200_rect){30, 30, 5, 5}, E200_BLACK); /* fully outside */
    CHECK_EQ(count_shade(&fb, E200_SHADE_D), 100);

    /* The padding bits right of the last column stay clear. */
    e200_fb_fill_rect(&fb, (e200_rect){0, 0, 20, 10}, E200_BLACK);
    for (int y = 0; y < 10; y++) {
        CHECK_EQ(fb.hi[y * 3 + 2] & 0x0F, 0);
        CHECK_EQ(fb.lo[y * 3 + 2] & 0x0F, 0);
    }

    /* Frame: perimeter of a 6x4 box is 16 pixels. */
    e200_fb_clear(&fb);
    e200_fb_frame_rect(&fb, (e200_rect){2, 2, 6, 4}, E200_BLACK);
    CHECK_EQ(count_ink(&fb), 16);

    /* Blit a 3x2 bitmap "101 / 010", then its variants. */
    static const uint8_t bmp[] = {0xA0, 0x40};
    e200_fb_clear(&fb);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_BLACK, E200_WHITE, 0);
    CHECK_EQ(count_ink(&fb), 3);
    CHECK_EQ(ink_at(&fb, 4, 4), 1);
    CHECK_EQ(ink_at(&fb, 5, 4), 0);
    CHECK_EQ(ink_at(&fb, 5, 5), 1);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_WHITE, E200_BLACK, 0); /* inverse */
    CHECK_EQ(count_ink(&fb), 3);
    CHECK_EQ(ink_at(&fb, 5, 4), 1);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_BLACK, E200_WHITE, E200_BLIT_BOLD);
    CHECK_EQ(count_ink(&fb), 5); /* each pixel also inks its right neighbour: "111 / 011" */
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_DARK, E200_LIGHT, 0);
    CHECK_EQ(count_shade(&fb, E200_SHADE_D), 3);
    CHECK_EQ(count_shade(&fb, E200_SHADE_L), 3);
    CHECK_EQ(e200_fb_get_shade(&fb, 5, 4), E200_SHADE_L);
    e200_fb_clear(&fb);
    e200_fb_blit(&fb, 18, 9, bmp, 3, 2, 1, E200_BLACK, E200_WHITE, 0); /* clipped at the corner */
    CHECK_EQ(count_ink(&fb), 1);

    check_mono(&fb);
    check_save_restore(&fb);
}

/* Colours to shades, and the RGB565 framebuffer. */
static void test_fb_rgb565(void)
{
    CHECK_EQ(e200_color_shade(E200_BLACK), E200_SHADE_K);
    CHECK_EQ(e200_color_shade(E200_DARK), E200_SHADE_D);
    CHECK_EQ(e200_color_shade(E200_LIGHT), E200_SHADE_L);
    CHECK_EQ(e200_color_shade(E200_WHITE), E200_SHADE_W);
    CHECK_EQ(e200_color_shade(0x404040u), E200_SHADE_K);
    CHECK_EQ(e200_color_shade(0xA0A0A0u), E200_SHADE_D);
    CHECK_EQ(e200_color_shade(0xB0B0B0u), E200_SHADE_L);
    CHECK_EQ(e200_color_shade(0xE0E0E0u), E200_SHADE_W);
    CHECK_EQ(e200_color_shade(0xFF0000u), E200_SHADE_D); /* red reads as dark grey */
    CHECK_EQ(e200_color_shade(0xFFFF00u), E200_SHADE_W); /* yellow as white */
    for (int s = 0; s < 4; s++) CHECK_EQ(e200_color_shade(e200_shade_color(s)), s);

    static uint16_t px[20 * 10];
    e200_fb fb;
    CHECK_EQ(e200_fb_init_format(&fb, E200_FB_FORMAT_RGB565, (uint8_t *)px + 1, sizeof px - 1, 20,
                                 10),
             -1); /* not aligned */
    CHECK_EQ(e200_fb_init_format(&fb, E200_FB_FORMAT_RGB565, (uint8_t *)px, sizeof px, 20, 10), 0);
    CHECK_EQ(fb.stride, 40);
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 0), E200_WHITE);
    e200_fb_set_pixel(&fb, 2, 3, 0x123456u);
    CHECK_EQ(e200_fb_get_pixel(&fb, 2, 3), 0x103452u); /* 5, 6 and 5 bits, widened back */
    CHECK_EQ(px[3 * 20 + 2], 0x11AAu);
    e200_fb_fill_rect(&fb, (e200_rect){-1, -1, 5, 5}, E200_BLACK);
    CHECK_EQ(count_ink(&fb), 16);
    e200_fb_invert_rect(&fb, (e200_rect){0, 0, 20, 10});
    CHECK_EQ(count_ink(&fb), 200 - 16);
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 0), E200_WHITE);
    /* The greys swap as in 2 bits; other colours flip their bits. */
    e200_fb_set_pixel(&fb, 0, 0, E200_DARK);
    e200_fb_set_pixel(&fb, 1, 0, E200_LIGHT);
    e200_fb_set_pixel(&fb, 2, 0, 0xFF0000u);
    e200_fb_invert_rect(&fb, (e200_rect){0, 0, 3, 1});
    CHECK_EQ(e200_fb_get_shade(&fb, 0, 0), E200_SHADE_L);
    CHECK_EQ(e200_fb_get_shade(&fb, 1, 0), E200_SHADE_D);
    CHECK_EQ(e200_fb_get_pixel(&fb, 2, 0), 0x00FFFFu);
    e200_fb_clear(&fb);
    static const uint8_t bmp[] = {0xA0, 0x40};
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, 0xFF0000u, 0x0000FFu, 0);
    CHECK_EQ(e200_fb_get_pixel(&fb, 4, 4), 0xFF0000u);
    CHECK_EQ(e200_fb_get_pixel(&fb, 5, 4), 0x0000FFu);
    CHECK_EQ(e200_fb_get_pixel(&fb, 7, 4), E200_WHITE);
    check_mono(&fb);
    check_save_restore(&fb);
}

/* A framebuffer written as PNG reads back as the same pixels, in either
 * format. */
static void test_fb_png(void)
{
    static uint16_t px[37 * 11];
    for (int f = 0; f < 2; f++) {
        e200_fb_format format = f ? E200_FB_FORMAT_RGB565 : E200_FB_FORMAT_GREY2;
        e200_fb fb;
        CHECK_EQ(e200_fb_init_format(&fb, format, (uint8_t *)px, sizeof px, 37, 11), 0);
        for (int y = 0; y < 11; y++)
            for (int x = 0; x < 37; x++)
                e200_fb_set_pixel(&fb, x, y, f ? (e200_color)(x * 0x070301u + y * 0x0B1700u)
                                               : e200_shade_color((x + 2 * y) % 4));
        char path[64];
        snprintf(path, sizeof path, "test_fb_png_%d.png", f);
        CHECK_EQ(e200_png_write(&fb, path), 0);
        int w = 0, h = 0;
        uint8_t *got = NULL;
        CHECK_EQ(e200_png_read_rgb(path, &w, &h, &got), 0);
        CHECK(w == 37 && h == 11);
        static uint8_t want[37 * 11 * 3];
        e200_png_fb_rgb(&fb, want);
        CHECK(got && memcmp(got, want, sizeof want) == 0);
        free(got);
        remove(path);
    }
}

/* The 10-dot font is made from glyphs 11 rows high (tools/bdf2c.py,
 * --height): the letters keep their baseline and their descenders. */
static void test_font10(void)
{
    const e200_font *f = e200_font_by_px(10);
    CHECK_EQ(f->cell_w, 5);
    CHECK_EQ(f->cell_h, 10);
    const uint8_t *a = e200_font_glyph(f, 'a', NULL, NULL);
    const uint8_t *g = e200_font_glyph(f, 'g', NULL, NULL);
    const uint8_t *w = e200_font_glyph(f, 'w', NULL, NULL);
    if (a && g && w) {
        CHECK(a[8] != 0 && a[9] == 0);
        CHECK(g[8] != 0 && g[9] != 0);
        CHECK_EQ(w[4], 0xA8);                     /* five dots wide: #.#.# */
    } else {
        CHECK(false);
    }
    CHECK(e200_font_glyph(f, 0x51DC, NULL, NULL) != NULL);  /* the last two kanji of */
    CHECK(e200_font_glyph(f, 0x7199, NULL, NULL) != NULL);  /* JIS X 0208, row 84 */
}

static void test_font(void)
{
    CHECK(e200_font_by_px(13) == NULL);
    CHECK(e200_font_by_px(9) == NULL);
    CHECK_EQ(e200_font_next_px(8), 16);
    CHECK_EQ(e200_font_next_px(12), 10);
    CHECK_EQ(e200_font_next_px(10), 8);
    CHECK_EQ(e200_font_next_px(16), 14);
    CHECK_EQ(e200_font_next_px(14), 12);
    CHECK_EQ(e200_font_next_px(99), 16);
    static const int sizes[] = {8, 10, 12, 14, 16};
    for (size_t i = 0; i < 5; i++) {
        const e200_font *f = e200_font_by_px(sizes[i]);
        CHECK(f != NULL);
        if (!f) continue;
        CHECK_EQ(f->cell_h, sizes[i]);
        CHECK_EQ(f->cell_w, sizes[i] / 2);

        int cells = 0, stride = 0;
        CHECK(e200_font_glyph(f, 'A', &cells, &stride) != NULL);
        CHECK_EQ(cells, 1);
        CHECK_EQ(stride, 1);
        CHECK(e200_font_glyph(f, 0x3042, &cells, &stride) != NULL); /* hiragana a */
        CHECK_EQ(cells, 2);
        CHECK_EQ(stride, (sizes[i] + 7) / 8); /* a full-width glyph is cell_h pixels wide */
        CHECK(e200_font_glyph(f, 0x6F22, &cells, NULL) != NULL); /* kanji "kan" */
        CHECK_EQ(cells, 2);
        CHECK(e200_font_glyph(f, 0xFF76, &cells, NULL) != NULL); /* half-width katakana ka */
        CHECK_EQ(cells, 1);
        CHECK(e200_font_glyph(f, 0xFF5E, &cells, NULL) != NULL); /* alias of wave dash */
        CHECK_EQ(cells, 2);
        CHECK(e200_font_glyph(f, 0x1F600, NULL, NULL) == NULL);
        CHECK(e200_font_glyph(f, 0x0001, NULL, NULL) == NULL);

        /* Every table is sorted, as the binary search requires. */
        for (uint32_t k = 1; k < f->n_half; k++) CHECK(f->half_cp[k - 1] < f->half_cp[k]);
        int sorted = 1;
        for (uint32_t k = 1; k < f->n_full; k++)
            if (f->full_cp[k - 1] >= f->full_cp[k]) sorted = 0;
        CHECK(sorted);
        CHECK(f->n_full > 6000);

        CHECK_EQ(e200_font_cells(f, '\n'), 0);
        CHECK_EQ(e200_font_cells(f, 'x'), 1);
        CHECK_EQ(e200_font_cells(f, 0x65E5), 2);  /* kanji "day" */
        CHECK_EQ(e200_font_cells(f, 0xAC00), 2);  /* Hangul: missing, wide by range */
        CHECK_EQ(e200_font_cells(f, 0x0416), 2);  /* Cyrillic is full-width in JIS X 0208 */
        CHECK_EQ(e200_font_cells(f, 0x0E01), 1);  /* Thai: missing, narrow by default */

        CHECK_EQ(e200_text_cells(f, "abc"), 3);
        CHECK_EQ(e200_text_cells(f, "\xE6\x97\xA5\xE6\x9C\xAC" "x"), 5); /* two kanji + x */
        CHECK_EQ(e200_text_cells(f, "ab\ncd"), 2);
        CHECK_EQ(e200_text_cells(f, NULL), 0);
    }

    /* The space glyph is blank and 'A' is not. */
    const e200_font *f16 = e200_font_by_px(16);
    const uint8_t *sp = e200_font_glyph(f16, ' ', NULL, NULL);
    const uint8_t *a = e200_font_glyph(f16, 'A', NULL, NULL);
    int sp_bits = 0, a_bits = 0;
    for (int r = 0; r < 16; r++) {
        sp_bits |= sp[r];
        a_bits |= a[r];
    }
    CHECK_EQ(sp_bits, 0);
    CHECK(a_bits != 0);
}

/* A tiny font made by hand, with 8 x 8 cells: it checks that nothing in the
 * grid or the layout assumes the built-in fonts' sizes. */
static void test_small_font(void)
{
    static const uint16_t half_cp[] = {'A'};
    static const uint8_t half_bits[8] = {0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};
    static const uint16_t full_cp[] = {0x3042};
    static const uint8_t full_bits[16] = {0xFF, 0xFF, 0x80, 0x01, 0x80, 0x01, 0x80, 0x01,
                                          0x80, 0x01, 0x80, 0x01, 0xFF, 0xFF, 0x00, 0x00};
    static const e200_font tiny = {.cell_w = 8, .cell_h = 8, .n_half = 1, .n_full = 1,
                                   .half_cp = half_cp, .half_bits = half_bits,
                                   .full_cp = full_cp, .full_bits = full_bits};

    static uint8_t storage[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    e200_grid g;
    e200_layout l;
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 640, 200), 0);
    CHECK_EQ(e200_grid_init(&g, &fb, &tiny), 0);
    CHECK_EQ(g.cols, 80);
    CHECK_EQ(g.rows, 25);
    CHECK(e200_layout_compute(&g, &l));
    CHECK_EQ(l.status.rows, 1);
    CHECK_EQ(l.keys.rows, 1);
    CHECK_EQ(l.status.rows + l.content.rows + l.keys.rows, 25);

    /* 'A' then a full-width character: the diagonal, then a 16-pixel box. */
    e200_fb_clear(&fb);
    int used = e200_grid_put(&g, 0, 0, "A\xE3\x81\x82", -1, E200_ATTR_NORMAL);
    CHECK_EQ(used, 3);
    CHECK_EQ(ink_at(&fb, 0, 0), 1);
    CHECK_EQ(ink_at(&fb, 7, 7), 1);
    CHECK_EQ(ink_at(&fb, 1, 0), 0);
    CHECK_EQ(ink_at(&fb, 8, 0), 1);   /* top edge of the full-width glyph */
    CHECK_EQ(ink_at(&fb, 23, 0), 1);
    CHECK_EQ(ink_at(&fb, 8, 3), 1);   /* left edge */
    CHECK_EQ(ink_at(&fb, 12, 3), 0);  /* inside */
    CHECK_EQ(ink_at(&fb, 12, 7), 0);  /* blank last row */
    /* Dimmed text is drawn plain in a font this small. */
    static uint8_t plain[E200_FB_BYTES(640, 200)];
    memcpy(plain, storage, sizeof plain);
    e200_fb_clear(&fb);
    e200_grid_put(&g, 0, 0, "A\xE3\x81\x82", -1, E200_ATTR_DIM);
    CHECK(memcmp(plain, storage, sizeof plain) == 0);
    CHECK_EQ(e200_font_cells(&tiny, 'B'), 1); /* missing: narrow */
    CHECK_EQ(e200_font_cells(&tiny, 0x3042), 2);
}

static void test_grid_and_layout(void)
{
    static uint8_t storage[E200_FB_BYTES(1024, 768)];
    static const struct {
        int w, h, px, cols, rows, status_rows, key_rows, key_px, info;
    } cases[] = {
        {640, 200, 16, 80, 12, 0, 1, 48, 16},
        {640, 200, 12, 106, 16, 1, 1, 61, 0},
        {640, 200, 10, 128, 20, 1, 1, 61, 0},
        {640, 200, 8, 160, 25, 1, 1, 61, 0},
        {400, 300, 8, 100, 37, 1, 1, 37, 0},
        {640, 480, 16, 80, 30, 1, 1, 61, 0},
        {792, 272, 16, 99, 17, 1, 1, 76, 0},
        {640, 172, 14, 91, 12, 0, 1, 49, 16},
        {400, 300, 16, 50, 18, 1, 2, 77, 0},
        {320, 240, 16, 40, 15, 1, 2, 61, 0},
        {320, 240, 8, 80, 30, 1, 1, 29, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        e200_fb fb;
        e200_grid g;
        e200_layout l;
        CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, cases[i].w, cases[i].h), 0);
        CHECK_EQ(e200_grid_init(&g, &fb, e200_font_by_px(cases[i].px)), 0);
        CHECK_EQ(g.cols, cases[i].cols);
        CHECK_EQ(g.rows, cases[i].rows);
        CHECK(e200_layout_compute(&g, &l));
        CHECK_EQ(l.status.rows, cases[i].status_rows);
        CHECK_EQ(l.keys.rows, cases[i].key_rows);
        CHECK_EQ(l.key_px, cases[i].key_px);
        CHECK_EQ(l.info_cells, cases[i].info);
        /* The three regions tile the grid exactly. */
        CHECK_EQ(l.status.rows + l.content.rows + l.keys.rows, g.rows);
        CHECK_EQ(l.content.row, l.status.rows);
        CHECK_EQ(l.keys.row, l.content.row + l.content.rows);
        /* Every box is on the bar, and 6 pixels clear of the info field. */
        int left = g.origin_x, right = g.origin_x + (g.cols - l.info_cells) * g.font->cell_w;
        if (l.info_cells) right -= 6;
        for (int k = 0; k < E200_KEYBAR_MAX_KEYS; k++) {
            CHECK(l.key_row[k] >= l.keys.row && l.key_row[k] < l.keys.row + l.keys.rows);
            CHECK(l.key_x[k] >= left && l.key_x[k] + l.key_px <= right);
        }
        CHECK_EQ(l.key_x[0], left);
        /* Two pixels between the keys of a group, at least 6 between groups. */
        int kg = E200_KEYBAR_KEY_GAP;
        if (l.keys.rows == 2) {
            for (int r = 0; r < 2; r++) {
                int first = r * 4, last = 8 + r; /* F1-F4 then F9; F5-F8 then F10 */
                for (int k = first; k < first + 3; k++) {
                    CHECK_EQ(l.key_row[k + 1], l.key_row[first]);
                    CHECK_EQ(l.key_x[k + 1], l.key_x[k] + l.key_px + kg);
                }
                CHECK_EQ(l.key_row[last], l.key_row[first]);
                CHECK(l.key_x[last] >= l.key_x[first + 3] + l.key_px + 6);
                CHECK_EQ(l.key_x[last] + l.key_px, right); /* at the right edge */
            }
        } else {
            for (int k = 0; k + 1 < E200_KEYBAR_MAX_KEYS; k++) {
                int gap = l.key_x[k + 1] - (l.key_x[k] + l.key_px);
                if (k == 3 || k == 7) CHECK(gap >= 6);
                else CHECK_EQ(gap, kg);
            }
            /* The leftover goes to the group gaps: the bar ends at the edge. */
            CHECK(right - (l.key_x[9] + l.key_px) <= 1);
        }
        /* Without a key bar the status row is always there. */
        CHECK(e200_layout_compute_no_keys(&g, &l));
        CHECK_EQ(l.status.rows, 1);
        CHECK_EQ(l.keys.rows, 0);
        CHECK_EQ(l.content.rows, g.rows - 1);
    }

    e200_fb fb;
    e200_grid g;
    e200_layout l;
    const e200_font *f = e200_font_by_px(16);

    /* Too small for the UI. */
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 300, 200), 0);
    CHECK_EQ(e200_grid_init(&g, &fb, f), 0);
    CHECK(!e200_layout_compute(&g, &l));

    /* The grid is centred: 200 px high with 16 px rows leaves 4 px above. */
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 640, 200), 0);
    CHECK_EQ(e200_grid_init(&g, &fb, f), 0);
    CHECK_EQ(g.origin_x, 0);
    CHECK_EQ(g.origin_y, 4);
    e200_rect r = e200_grid_rect(&g, 2, 1, 3, 2);
    CHECK(r.x == 16 && r.y == 20 && r.w == 24 && r.h == 32);

    /* Text placement and clipping. */
    CHECK_EQ(e200_grid_put(&g, 0, 0, "abc", -1, 0), 3);
    CHECK_EQ(e200_grid_put(&g, 78, 0, "abc", -1, 0), 2);  /* clipped at the right edge */
    CHECK_EQ(e200_grid_put(&g, 0, 0, "abcdef", 4, 0), 4); /* clipped by max_cells */
    CHECK_EQ(e200_grid_put(&g, 80, 0, "a", -1, 0), 0);    /* outside */
    CHECK_EQ(e200_grid_put(&g, 0, 12, "a", -1, 0), 0);
    CHECK_EQ(e200_grid_put(&g, -1, 0, "a", -1, 0), 0);
    CHECK_EQ(e200_grid_put(&g, 0, 0, "a\nb", -1, 0), 1);  /* stops at a newline */

    /* A full-width character is not split: with one cell left it is blanked. */
    const char *kanji = "\xE6\x97\xA5"; /* U+65E5 */
    e200_fb_clear(&fb);
    CHECK_EQ(e200_grid_put(&g, 79, 0, kanji, -1, 0), 1);
    CHECK_EQ(count_ink(&fb), 0);
    CHECK_EQ(e200_grid_put(&g, 78, 0, kanji, -1, 0), 2);
    CHECK(count_ink(&fb) > 0);

    /* Inverse fills the cell with ink; a missing glyph draws a box. */
    e200_fb_clear(&fb);
    e200_grid_put(&g, 0, 0, " ", -1, E200_ATTR_INVERSE);
    CHECK_EQ(count_ink(&fb), 8 * 16);
    e200_fb_clear(&fb);
    CHECK_EQ(e200_grid_put(&g, 0, 0, "\xEA\xB0\x80", -1, 0), 2); /* Hangul U+AC00 */
    CHECK(count_ink(&fb) > 0);

    /* Underline adds the bottom row of the cell. */
    e200_fb_clear(&fb);
    e200_grid_put(&g, 0, 0, " ", -1, E200_ATTR_UNDERLINE);
    CHECK_EQ(count_ink(&fb), 8);
    CHECK_EQ(ink_at(&fb, 0, 4 + 15), 1);
}

static void test_profiles(void)
{
    e200_display_profile p;
    CHECK(e200_profile_count() >= 6);
    CHECK(e200_profile_find("640x200") != NULL);
    CHECK(e200_profile_find("nope") == NULL);
    CHECK(e200_profile_parse("792x272", &p));
    CHECK(p.flags & E200_DISPLAY_SLOW_REFRESH);
    CHECK(e200_profile_find("800x480") != NULL);
    CHECK(e200_profile_parse("800x480", &p));
    CHECK(p.width == 800 && p.height == 480 && p.default_font_px == 16 && p.flags == 0);
    CHECK(strcmp(p.name, "800x480") == 0);
    CHECK(e200_profile_parse("320x240", &p));
    CHECK(strcmp(p.name, "320x240") == 0 && p.default_font_px == 16 && p.flags == 0);
    CHECK(e200_profile_parse("1024x600", &p));
    CHECK(p.width == 1024 && p.height == 600 && p.default_font_px == 16 && p.flags == 0);
    CHECK(strcmp(p.name, "custom") == 0);
    CHECK(!e200_profile_parse("800", &p));
    CHECK(!e200_profile_parse("800x", &p));
    CHECK(!e200_profile_parse("x480", &p));
    CHECK(!e200_profile_parse("800x480x2", &p));
    CHECK(!e200_profile_parse("0x480", &p));
    CHECK(!e200_profile_parse("99999x480", &p));
    CHECK(!e200_profile_parse("", &p));
    for (size_t i = 0; i < e200_profile_count(); i++)
        CHECK(e200_font_by_px(e200_profile_at(i)->default_font_px) != NULL);
}

static void key(e200_demo_state *st, e200_key k, uint32_t ch, uint8_t mods, bool expect)
{
    e200_key_event ev = {k, ch, mods};
    CHECK_EQ(e200_demo_handle_key(st, &ev), expect);
}

static void test_demo_keys(void)
{
    e200_demo_state st;
    e200_demo_state_init(&st, e200_profile_find("640x172"));
    CHECK_EQ(st.font_px, 14);
    e200_demo_state_init(&st, NULL);
    CHECK_EQ(st.font_px, 16);

    key(&st, E200_KEY_CHAR, 'a', 0, true);
    key(&st, E200_KEY_CHAR, 0x3042, 0, true);
    key(&st, E200_KEY_CHAR, 'b', 0, true);
    CHECK(strcmp(st.typed, "a\xE3\x81\x82" "b") == 0);
    key(&st, E200_KEY_BACKSPACE, 0, 0, true);
    key(&st, E200_KEY_BACKSPACE, 0, 0, true); /* removes the whole 3-byte character */
    CHECK(strcmp(st.typed, "a") == 0);
    key(&st, E200_KEY_BACKSPACE, 0, 0, true);
    key(&st, E200_KEY_BACKSPACE, 0, 0, true); /* empty: no effect */
    CHECK_EQ(st.typed_len, 0);

    /* The buffer never overflows. */
    for (int i = 0; i < 1000; i++) key(&st, E200_KEY_CHAR, 0x3042, 0, true);
    CHECK(st.typed_len < sizeof st.typed);
    CHECK_EQ(st.typed[st.typed_len], '\0');
    CHECK_EQ(st.typed_len % 3, 0);
    key(&st, E200_KEY_ENTER, 0, 0, true);
    CHECK_EQ(st.typed_len, 0);

    key(&st, E200_KEY_F2, 0, 0, true);
    CHECK_EQ(st.font_px, 14);
    key(&st, E200_KEY_F2, 0, 0, true);
    CHECK_EQ(st.font_px, 12);
    key(&st, E200_KEY_F2, 0, 0, true);
    CHECK_EQ(st.font_px, 10);
    key(&st, E200_KEY_F2, 0, 0, true);
    CHECK_EQ(st.font_px, 8);
    key(&st, E200_KEY_F2, 0, 0, true);
    CHECK_EQ(st.font_px, 16);

    key(&st, E200_KEY_CHAR, 'x', E200_MOD_CTRL, true); /* other chords are ignored */
    CHECK_EQ(st.typed_len, 0);
    key(&st, E200_KEY_CHAR, 'q', E200_MOD_CTRL, false);
    key(&st, E200_KEY_F8, 0, 0, false);
    key(&st, E200_KEY_QUIT, 0, 0, false);
}

/* Feed n bytes, then flush as a caller does when nothing more arrives.
 * Returns the number of keys, up to max. */
static size_t keys_from(const char *bytes, size_t n, e200_key_event *out, size_t max)
{
    e200_keyseq ks;
    e200_keyseq_init(&ks);
    size_t count = 0;
    e200_key_event ev;
    for (size_t i = 0; i < n; i++)
        if (e200_keyseq_feed(&ks, (uint8_t)bytes[i], &ev) && count < max) out[count++] = ev;
    if (e200_keyseq_flush(&ks, &ev) && count < max) out[count++] = ev;
    CHECK(!e200_keyseq_pending(&ks));
    return count;
}

/* The bytes in s give exactly the one key described. */
static bool gives(const char *s, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev[4];
    size_t n = keys_from(s, strlen(s), ev, 4);
    bool ok = n == 1 && ev[0].key == key && ev[0].ch == ch && ev[0].mods == mods;
    if (!ok) fprintf(stderr, "  keys from \"%s\": %zu, first %d '%c' mods %u\n", s, n,
                     n ? (int)ev[0].key : -1, n ? (int)ev[0].ch : ' ', n ? ev[0].mods : 0u);
    return ok;
}

static void test_keyseq(void)
{
    const uint8_t C = E200_MOD_CTRL, S = E200_MOD_SHIFT, A = E200_MOD_ALT;

    /* Text, Enter in its three forms, and the control characters. */
    CHECK(gives("a", E200_KEY_CHAR, 'a', 0));
    CHECK(gives("A", E200_KEY_CHAR, 'A', 0));
    CHECK(gives("~", E200_KEY_CHAR, '~', 0));
    CHECK(gives("\xE3\x81\x82", E200_KEY_CHAR, 0x3042, 0));
    CHECK(gives("\xC3\xA9", E200_KEY_CHAR, 0xE9, 0));
    CHECK(gives("\xF0\x9F\x98\x80", E200_KEY_CHAR, 0x1F600, 0));
    CHECK(gives("\r", E200_KEY_ENTER, 0, 0));
    CHECK(gives("\n", E200_KEY_ENTER, 0, 0));
    CHECK(gives("\r\n", E200_KEY_ENTER, 0, 0));
    CHECK(gives("\t", E200_KEY_TAB, 0, 0));
    CHECK(gives("\x7f", E200_KEY_BACKSPACE, 0, 0));
    CHECK(gives("\b", E200_KEY_BACKSPACE, 0, 0));
    CHECK(gives("\x13", E200_KEY_CHAR, 's', C));
    CHECK(gives("\x01", E200_KEY_CHAR, 'a', C));
    CHECK(gives("\x1a", E200_KEY_CHAR, 'z', C));
    CHECK(gives("\x1c", E200_KEY_CHAR, '\\', C)); /* Japanese input on and off */
    CHECK(gives(" ", E200_KEY_CHAR, ' ', 0));
    e200_key_event ev[8];
    CHECK_EQ(keys_from("\0", 1, ev, 8), 1);
    CHECK(ev[0].key == E200_KEY_CHAR && ev[0].ch == ' ' && ev[0].mods == C);

    /* Esc alone, and Alt. */
    CHECK(gives("\x1b", E200_KEY_ESC, 0, 0));
    CHECK(gives("\x1b" "x", E200_KEY_CHAR, 'x', A));
    CHECK(gives("\x1b" "X", E200_KEY_CHAR, 'x', A | S));
    CHECK(gives("\x1b\x13", E200_KEY_CHAR, 's', A | C));
    CHECK(gives("\x1b\x7f", E200_KEY_BACKSPACE, 0, A));
    CHECK(gives("\x1b[", E200_KEY_CHAR, '[', A));
    CHECK(gives("\x1bO", E200_KEY_CHAR, 'o', A | S));
    CHECK_EQ(keys_from("\x1b\x1b", 2, ev, 8), 2);
    CHECK(ev[0].key == E200_KEY_ESC && ev[1].key == E200_KEY_ESC);
    CHECK_EQ(keys_from("\x1b\xE3\x81\x82", 4, ev, 8), 2);
    CHECK(ev[0].key == E200_KEY_ESC && ev[1].key == E200_KEY_CHAR && ev[1].ch == 0x3042);

    /* Cursor and function keys in the forms terminals send. */
    CHECK(gives("\x1b[A", E200_KEY_UP, 0, 0));
    CHECK(gives("\x1bOB", E200_KEY_DOWN, 0, 0));
    CHECK(gives("\x1b[C", E200_KEY_RIGHT, 0, 0));
    CHECK(gives("\x1b[D", E200_KEY_LEFT, 0, 0));
    CHECK(gives("\x1b[H", E200_KEY_HOME, 0, 0));
    CHECK(gives("\x1b[1~", E200_KEY_HOME, 0, 0));
    CHECK(gives("\x1bOF", E200_KEY_END, 0, 0));
    CHECK(gives("\x1b[4~", E200_KEY_END, 0, 0));
    CHECK(gives("\x1b[2~", E200_KEY_INSERT, 0, 0));
    CHECK(gives("\x1b[3~", E200_KEY_DELETE, 0, 0));
    CHECK(gives("\x1b[5~", E200_KEY_PAGE_UP, 0, 0));
    CHECK(gives("\x1b[6~", E200_KEY_PAGE_DOWN, 0, 0));
    CHECK(gives("\x1bOP", E200_KEY_F1, 0, 0));
    CHECK(gives("\x1bOS", E200_KEY_F4, 0, 0));
    CHECK(gives("\x1b[11~", E200_KEY_F1, 0, 0));
    /* F13-F19 are the app keys and F20 the launcher. */
    CHECK(gives("\x1b[25~", E200_KEY_APP1, 0, 0));
    CHECK(gives("\x1b[33~", E200_KEY_APP7, 0, 0));
    CHECK(gives("\x1b[34~", E200_KEY_APPS, 0, 0));
    CHECK(gives("\x1b[[A", E200_KEY_F1, 0, 0));
    CHECK(gives("\x1b[[E", E200_KEY_F5, 0, 0));
    CHECK(gives("\x1b[15~", E200_KEY_F5, 0, 0));
    CHECK(gives("\x1b[20~", E200_KEY_F9, 0, 0));
    CHECK(gives("\x1b[21~", E200_KEY_F10, 0, 0));
    CHECK(gives("\x1bOM", E200_KEY_ENTER, 0, 0));
    CHECK(gives("\x1b[Z", E200_KEY_TAB, 0, S));
    CHECK(gives("\x1b[1;2D", E200_KEY_LEFT, 0, S));
    CHECK(gives("\x1b[1;5F", E200_KEY_END, 0, C));
    CHECK(gives("\x1b[1;3D", E200_KEY_LEFT, 0, A));
    CHECK(gives("\x1b[1;6A", E200_KEY_UP, 0, S | C));
    CHECK(gives("\x1b[5;2~", E200_KEY_PAGE_UP, 0, S));
    CHECK(gives("\x1b[1;5R", E200_KEY_F3, 0, C));
    CHECK(gives("\x1bO2P", E200_KEY_F1, 0, S));
    CHECK(gives("\x1b[57363u", E200_KEY_MENU, 0, 0)); /* kitty's Menu key */
    CHECK(gives("\x1b[57384u", E200_KEY_CAPTURE, 0, 0)); /* kitty's F21 */
    CHECK(gives("\x1b[57385u", E200_KEY_MEMO, 0, 0));    /* kitty's F22 */
    CHECK(gives("\x1b[57386u", E200_KEY_REC_ON, 0, 0));  /* F23 */
    CHECK(gives("\x1b[57387u", E200_KEY_REC_OFF, 0, 0)); /* F24 */

    /* CSI u: chords that have no byte of their own. */
    CHECK(gives("\x1b[61;7u", E200_KEY_CHAR, '=', C | A)); /* brighter */
    CHECK(gives("\x1b[45;7u", E200_KEY_CHAR, '-', C | A)); /* dimmer */
    CHECK(gives("\x1b[13;5u", E200_KEY_ENTER, 0, C));
    CHECK(gives("\x1b[13;2u", E200_KEY_ENTER, 0, S));
    CHECK(gives("\x1b[127;5u", E200_KEY_BACKSPACE, 0, C));
    CHECK(gives("\x1b[9;5u", E200_KEY_TAB, 0, C));
    CHECK(gives("\x1b[27u", E200_KEY_ESC, 0, 0));
    CHECK(gives("\x1b[93;5u", E200_KEY_CHAR, ']', C));
    CHECK(gives("\x1b[104;5u", E200_KEY_CHAR, 'h', C));
    CHECK(gives("\x1b[72;5u", E200_KEY_CHAR, 'h', C | S));
    CHECK(gives("\x1b[97;2u", E200_KEY_CHAR, 'A', S));
    CHECK(gives("\x1b[12354u", E200_KEY_CHAR, 0x3042, 0));
    CHECK_EQ(keys_from("\x1b[1;5u", 6, ev, 8), 0);       /* a control code */
    CHECK_EQ(keys_from("\x1b[55296;5u", 10, ev, 8), 0);  /* a surrogate */
    CHECK_EQ(keys_from("\x1b[9999999u", 10, ev, 8), 0);  /* past Unicode */

    /* Sequences with no key here make nothing, and nothing of them is
     * typed: F11, F12, mouse and focus reports, a bracketed paste mark. */
    CHECK_EQ(keys_from("\x1b[23~", 5, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[24;5~", 7, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[I\x1b[O", 6, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[<0;10;5M", 10, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[200~", 6, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[1;2;3;4;5;6;7;8;9;0A", 22, ev, 8), 0);
    CHECK_EQ(keys_from("\x1b[99Xb", 6, ev, 8), 1);
    CHECK(ev[0].key == E200_KEY_CHAR && ev[0].ch == 'b');

    /* A control byte cuts a sequence off and is a key itself. */
    CHECK_EQ(keys_from("\x1b[1\x13", 4, ev, 8), 1);
    CHECK(ev[0].ch == 's' && ev[0].mods == C);

    /* Broken UTF-8 is dropped without losing what follows. */
    CHECK_EQ(keys_from("\xE3\x81" "a", 3, ev, 8), 1);
    CHECK(ev[0].ch == 'a');
    CHECK_EQ(keys_from("\x80\xBF\xFF\xC0\xAF" "b", 6, ev, 8), 1);
    CHECK(ev[0].ch == 'b');
    CHECK_EQ(keys_from("\xED\xA0\x80" "c", 4, ev, 8), 1); /* a surrogate */
    CHECK(ev[0].ch == 'c');
    CHECK_EQ(keys_from("\xE3", 1, ev, 8), 0);

    /* Typing runs together, and only an LF straight after a CR is dropped. */
    const char typed[] = "hi\r\nyo\n\n\r\r\x1b[Ax";
    CHECK_EQ(keys_from(typed, sizeof typed - 1, ev, 8), 8);
    CHECK(ev[0].ch == 'h' && ev[1].ch == 'i' && ev[2].key == E200_KEY_ENTER);
    CHECK(ev[3].ch == 'y' && ev[4].ch == 'o');

    /* What the terminal app sends for a key, read back, is that key. */
    e200_term *t = e200_term_new(40, 10, 0);
    CHECK(t != NULL);
    static const e200_key named[] = {
        E200_KEY_UP, E200_KEY_DOWN, E200_KEY_LEFT, E200_KEY_RIGHT, E200_KEY_HOME,
        E200_KEY_END, E200_KEY_INSERT, E200_KEY_DELETE, E200_KEY_PAGE_UP,
        E200_KEY_PAGE_DOWN, E200_KEY_F1, E200_KEY_F2, E200_KEY_F3, E200_KEY_F4,
        E200_KEY_F5, E200_KEY_F6, E200_KEY_F7, E200_KEY_F8, E200_KEY_F9, E200_KEY_F10};
    for (size_t i = 0; t && i < sizeof named / sizeof named[0]; i++) {
        for (uint8_t m = 0; m < 8; m++) {
            e200_key_event in = {named[i], 0, m}, got[2];
            char bytes[E200_TERM_KEY_MAX];
            size_t n = e200_term_key(t, &in, bytes);
            CHECK(n > 0);
            CHECK_EQ(keys_from(bytes, n, got, 2), 1);
            CHECK(got[0].key == in.key && got[0].mods == in.mods);
        }
    }
    for (uint32_t ch = 0x20; t && ch < 0x7F; ch++) {
        e200_key_event in = {E200_KEY_CHAR, ch, 0}, got[2];
        char bytes[E200_TERM_KEY_MAX];
        size_t n = e200_term_key(t, &in, bytes);
        CHECK_EQ(keys_from(bytes, n, got, 2), 1);
        CHECK(got[0].key == E200_KEY_CHAR && got[0].ch == ch && got[0].mods == 0);
        if (ch >= 'a' && ch <= 'z') {
            in.mods = C;
            n = e200_term_key(t, &in, bytes);
            if (ch == 'h' || ch == 'i' || ch == 'j' || ch == 'm') continue; /* BS, Tab, LF, CR */
            CHECK_EQ(keys_from(bytes, n, got, 2), 1);
            CHECK(got[0].key == E200_KEY_CHAR && got[0].ch == ch && got[0].mods == C);
            in.mods = A;
            n = e200_term_key(t, &in, bytes);
            CHECK_EQ(keys_from(bytes, n, got, 2), 1);
            CHECK(got[0].key == E200_KEY_CHAR && got[0].ch == ch && got[0].mods == A);
        }
    }
    e200_term_free(t);

    /* Random bytes: never more than one key per byte, every key a real one,
     * and nothing left waiting after a flush. */
    uint32_t seed = 12345;
    for (int round = 0; round < 2000; round++) {
        e200_keyseq ks;
        e200_keyseq_init(&ks);
        for (int i = 0; i < 64; i++) {
            seed = seed * 1103515245u + 12345u;
            uint8_t b = (uint8_t)(seed >> 16);
            if ((seed >> 8) & 1u) b = (uint8_t)("\x1b[O;1~A\r\n\xE3\x81"[(seed >> 24) % 11]);
            e200_key_event k = {E200_KEY_NONE, 0, 0};
            if (e200_keyseq_feed(&ks, b, &k)) {
                CHECK(k.key != E200_KEY_NONE && k.key != E200_KEY_QUIT);
                CHECK(k.key != E200_KEY_CHAR || (k.ch > 0 && k.ch <= 0x10FFFF));
            }
            CHECK(ks.len <= sizeof ks.buf);
        }
        e200_key_event k;
        e200_keyseq_flush(&ks, &k);
        CHECK(!e200_keyseq_pending(&ks));
    }
}

/* A boot keyboard report: the modifier byte and up to six usages. */
static void report(e200_hidkbd *k, uint8_t mods, const char *usages, uint64_t now)
{
    uint8_t r[8] = {mods, 0, 0, 0, 0, 0, 0, 0};
    for (size_t i = 0; usages[i] && i < 6; i++) r[2 + i] = (uint8_t)usages[i];
    CHECK(e200_hidkbd_report(k, r, sizeof r, now));
}

static bool next_is(e200_hidkbd *k, uint64_t now, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev;
    if (!e200_hidkbd_next(k, &ev, now)) {
        fprintf(stderr, "  hidkbd: no key at %llu\n", (unsigned long long)now);
        return false;
    }
    bool ok = ev.key == key && ev.ch == ch && ev.mods == mods;
    if (!ok) fprintf(stderr, "  hidkbd: key %d ch %u mods %u\n", (int)ev.key, ev.ch, ev.mods);
    return ok;
}

static bool hid_gives(e200_hid_layout layout, uint8_t usage, uint8_t mods, e200_key key,
                      uint32_t ch, uint8_t emods)
{
    e200_key_event ev;
    if (!e200_hidkbd_key(layout, usage, mods, false, &ev)) return key == E200_KEY_NONE;
    bool ok = ev.key == key && ev.ch == ch && ev.mods == emods;
    if (!ok) fprintf(stderr, "  usage 0x%02x mods 0x%02x: key %d ch %u mods %u\n", usage, mods,
                     (int)ev.key, ev.ch, ev.mods);
    return ok;
}

static void test_hidkbd(void)
{
    const e200_hid_layout US = E200_HID_LAYOUT_US, JIS = E200_HID_LAYOUT_JIS;
    const uint8_t C = E200_MOD_CTRL, S = E200_MOD_SHIFT, A = E200_MOD_ALT;
    const uint8_t LSHIFT = 0x02, RSHIFT = 0x20, LCTRL = 0x01, RALT = 0x40, LGUI = 0x08;

    e200_hid_layout l;
    CHECK(e200_hid_layout_parse("jis", &l) && l == JIS);
    CHECK(e200_hid_layout_parse("us", &l) && l == US);
    CHECK(!e200_hid_layout_parse("de", &l));

    /* Letters, digits and Shift. */
    CHECK(hid_gives(US, 0x04, 0, E200_KEY_CHAR, 'a', 0));
    CHECK(hid_gives(US, 0x1D, LSHIFT, E200_KEY_CHAR, 'Z', 0));
    CHECK(hid_gives(US, 0x1E, 0, E200_KEY_CHAR, '1', 0));
    CHECK(hid_gives(US, 0x1F, RSHIFT, E200_KEY_CHAR, '@', 0));
    CHECK(hid_gives(US, 0x2C, LSHIFT, E200_KEY_CHAR, ' ', 0));
    CHECK(hid_gives(US, 0x34, LSHIFT, E200_KEY_CHAR, '"', 0));
    CHECK(hid_gives(US, 0x35, 0, E200_KEY_CHAR, '`', 0));
    /* The same keys on a JIS keyboard. */
    CHECK(hid_gives(JIS, 0x1F, LSHIFT, E200_KEY_CHAR, '"', 0));
    CHECK(hid_gives(JIS, 0x2F, 0, E200_KEY_CHAR, '@', 0));
    CHECK(hid_gives(JIS, 0x34, 0, E200_KEY_CHAR, ':', 0));
    CHECK(hid_gives(JIS, 0x34, LSHIFT, E200_KEY_CHAR, '*', 0));
    CHECK(hid_gives(JIS, 0x2E, LSHIFT, E200_KEY_CHAR, '~', 0));
    CHECK(hid_gives(JIS, 0x31, 0, E200_KEY_CHAR, ']', 0));
    CHECK(hid_gives(JIS, 0x32, LSHIFT, E200_KEY_CHAR, '}', 0));
    CHECK(hid_gives(JIS, 0x27, LSHIFT, E200_KEY_NONE, 0, 0)); /* Shift+0 */
    CHECK(hid_gives(JIS, 0x87, 0, E200_KEY_CHAR, '\\', 0));
    CHECK(hid_gives(JIS, 0x87, LSHIFT, E200_KEY_CHAR, '_', 0));
    CHECK(hid_gives(JIS, 0x89, LSHIFT, E200_KEY_CHAR, '|', 0));
    /* Switching input: Hankaku/Zenkaku, Katakana/Hiragana, Kana on a Mac. */
    CHECK(hid_gives(JIS, 0x35, 0, E200_KEY_KANA, 0, 0));
    CHECK(hid_gives(JIS, 0x88, 0, E200_KEY_KANA, 0, 0));
    CHECK(hid_gives(US, 0x90, 0, E200_KEY_KANA, 0, 0));
    /* Chords name the unshifted key and keep Shift; Ctrl+\ from the yen key. */
    CHECK(hid_gives(US, 0x16, LCTRL, E200_KEY_CHAR, 's', C));
    CHECK(hid_gives(US, 0x16, LCTRL | LSHIFT, E200_KEY_CHAR, 's', C | S));
    CHECK(hid_gives(US, 0x1F, LCTRL | LSHIFT, E200_KEY_CHAR, '2', C | S));
    CHECK(hid_gives(US, 0x31, LCTRL, E200_KEY_CHAR, '\\', C));
    CHECK(hid_gives(JIS, 0x89, LCTRL, E200_KEY_CHAR, '\\', C));
    CHECK(hid_gives(US, 0x04, RALT, E200_KEY_CHAR, 'a', A));
    CHECK(hid_gives(US, 0x04, LGUI, E200_KEY_NONE, 0, 0));
    /* Other keys keep every modifier. */
    CHECK(hid_gives(US, 0x52, LSHIFT, E200_KEY_UP, 0, S));
    CHECK(hid_gives(US, 0x4F, LCTRL | LSHIFT, E200_KEY_RIGHT, 0, C | S));
    CHECK(hid_gives(US, 0x3A, 0, E200_KEY_F1, 0, 0));
    CHECK(hid_gives(US, 0x43, 0, E200_KEY_F10, 0, 0));
    CHECK(hid_gives(US, 0x44, 0, E200_KEY_NONE, 0, 0)); /* F11 */
    CHECK(hid_gives(US, 0x28, 0, E200_KEY_ENTER, 0, 0));
    CHECK(hid_gives(US, 0x58, 0, E200_KEY_ENTER, 0, 0));
    CHECK(hid_gives(US, 0x29, 0, E200_KEY_ESC, 0, 0));
    CHECK(hid_gives(US, 0x2A, 0, E200_KEY_BACKSPACE, 0, 0));
    CHECK(hid_gives(US, 0x2B, LSHIFT, E200_KEY_TAB, 0, S));
    CHECK(hid_gives(US, 0x4C, 0, E200_KEY_DELETE, 0, 0));
    CHECK(hid_gives(US, 0x65, 0, E200_KEY_MENU, 0, 0));
    CHECK(hid_gives(US, 0x66, 0, E200_KEY_SCREEN_OFF, 0, 0)); /* Keyboard Power */
    CHECK(hid_gives(US, 0xA5, 0, E200_KEY_STANDBY, 0, 0));    /* reserved: the ON key */
    CHECK(hid_gives(JIS, 0xA5, 0, E200_KEY_STANDBY, 0, 0));
    CHECK(hid_gives(US, 0x68, 0, E200_KEY_APP1, 0, 0)); /* F13 */
    CHECK(hid_gives(US, 0x6E, 0, E200_KEY_APP7, 0, 0)); /* F19 */
    CHECK(hid_gives(US, 0x6F, 0, E200_KEY_APPS, 0, 0)); /* F20 */
    CHECK(hid_gives(US, 0x70, 0, E200_KEY_CAPTURE, 0, 0)); /* F21 */
    CHECK(hid_gives(US, 0x71, 0, E200_KEY_MEMO, 0, 0));    /* F22 */
    CHECK(hid_gives(US, 0x72, 0, E200_KEY_REC_ON, 0, 0));  /* F23 */
    CHECK(hid_gives(US, 0x73, 0, E200_KEY_REC_OFF, 0, 0)); /* F24 */
    CHECK(hid_gives(US, 0x74, 0, E200_KEY_NONE, 0, 0));    /* F25 */
    CHECK(hid_gives(US, 0x59, 0, E200_KEY_CHAR, '1', 0));
    CHECK(hid_gives(US, 0x62, 0, E200_KEY_CHAR, '0', 0));
    CHECK(hid_gives(US, 0x63, 0, E200_KEY_CHAR, '.', 0));
    CHECK(hid_gives(US, 0x54, 0, E200_KEY_CHAR, '/', 0));
    CHECK(hid_gives(US, 0xE1, 0, E200_KEY_NONE, 0, 0)); /* a modifier as a usage */

    /* Reports: only keys newly down give events, in report order. */
    e200_hidkbd k;
    e200_hidkbd_init(&k, US);
    e200_key_event ev;
    CHECK(!e200_hidkbd_next(&k, &ev, 0));
    CHECK_EQ(e200_hidkbd_wait_ms(&k, 0), -1);
    report(&k, 0, "\x0b", 0); /* h */
    CHECK(next_is(&k, 0, E200_KEY_CHAR, 'h', 0));
    CHECK(!e200_hidkbd_next(&k, &ev, 10));
    report(&k, 0, "\x0b\x0c", 20); /* h held, i pressed: rollover */
    CHECK(next_is(&k, 20, E200_KEY_CHAR, 'i', 0));
    report(&k, 0, "\x0c", 30);
    report(&k, 0, "", 40);
    CHECK(!e200_hidkbd_next(&k, &ev, 40));
    CHECK_EQ(e200_hidkbd_wait_ms(&k, 40), -1);
    report(&k, 0, "\x04\x05", 50); /* two in one report */
    CHECK_EQ(e200_hidkbd_wait_ms(&k, 50), 0);
    CHECK(next_is(&k, 50, E200_KEY_CHAR, 'a', 0));
    CHECK(next_is(&k, 50, E200_KEY_CHAR, 'b', 0));
    /* Phantom state changes nothing: no key, and a and b are still down. */
    report(&k, 0, "\x01\x01\x01\x01\x01\x01", 60);
    CHECK(!e200_hidkbd_next(&k, &ev, 60));
    report(&k, 0, "\x04\x05", 70);
    CHECK(!e200_hidkbd_next(&k, &ev, 70));
    report(&k, 0, "", 80);
    uint8_t short_report[4] = {0};
    CHECK(!e200_hidkbd_report(&k, short_report, sizeof short_report, 80));

    /* Alt alone, pressed and let go, is the menu key; Alt with anything
     * else between is not. */
    report(&k, 0x04, "", 90);
    CHECK(!e200_hidkbd_next(&k, &ev, 90));
    report(&k, 0, "", 91);
    CHECK(next_is(&k, 91, E200_KEY_MENU, 0, 0));
    report(&k, 0x40, "", 92); /* right Alt */
    report(&k, 0, "", 93);
    CHECK(next_is(&k, 93, E200_KEY_MENU, 0, 0));
    report(&k, 0x04, "", 94);
    report(&k, 0x04, "\x09", 95); /* Alt+F */
    CHECK(next_is(&k, 95, E200_KEY_CHAR, 'f', E200_MOD_ALT));
    report(&k, 0x04, "", 96);
    report(&k, 0, "", 97);
    CHECK(!e200_hidkbd_next(&k, &ev, 97));
    report(&k, 0x04, "", 98);
    report(&k, 0x05, "", 99); /* Ctrl joins: Ctrl+Alt, not the menu */
    report(&k, 0x04, "", 100);
    report(&k, 0, "", 101);
    CHECK(!e200_hidkbd_next(&k, &ev, 101));
    report(&k, 0x01, "", 102); /* Ctrl first, then Alt */
    report(&k, 0x05, "", 103);
    report(&k, 0x01, "", 104);
    report(&k, 0, "", 105);
    CHECK(!e200_hidkbd_next(&k, &ev, 105));
    report(&k, 0, "\x04", 106); /* a held when Alt goes down */
    report(&k, 0x04, "\x04", 107);
    report(&k, 0x04, "", 108);
    report(&k, 0, "", 109);
    CHECK(next_is(&k, 106, E200_KEY_CHAR, 'a', 0));
    CHECK(!e200_hidkbd_next(&k, &ev, 109));

    /* Caps Lock: letters only, and Shift undoes it. */
    report(&k, 0, "\x39", 100);
    report(&k, 0, "", 110);
    report(&k, 0, "\x04", 120);
    report(&k, LSHIFT, "\x04\x05", 130);
    report(&k, 0, "\x1e", 140);
    report(&k, LCTRL, "\x1e\x16", 150);
    CHECK(next_is(&k, 150, E200_KEY_CHAR, 'A', 0));
    CHECK(next_is(&k, 150, E200_KEY_CHAR, 'b', 0));
    CHECK(next_is(&k, 150, E200_KEY_CHAR, '1', 0));
    CHECK(next_is(&k, 150, E200_KEY_CHAR, 's', C));
    report(&k, 0, "\x39", 160);
    report(&k, 0, "\x04", 170);
    CHECK(next_is(&k, 170, E200_KEY_CHAR, 'a', 0));
    report(&k, 0, "", 180);

    /* Repeat: the last key pressed, after the delay, at the rate, until it
     * is let go; a slow caller gets one repeat, not a burst. */
    const uint64_t t0 = 1000, D = E200_HIDKBD_REPEAT_DELAY_MS, R = E200_HIDKBD_REPEAT_RATE_MS;
    report(&k, 0, "\x51", t0); /* Down */
    CHECK(next_is(&k, t0, E200_KEY_DOWN, 0, 0));
    CHECK_EQ(e200_hidkbd_wait_ms(&k, t0), (int)D);
    CHECK(!e200_hidkbd_next(&k, &ev, t0 + D - 1));
    CHECK(next_is(&k, t0 + D, E200_KEY_DOWN, 0, 0));
    CHECK_EQ(e200_hidkbd_wait_ms(&k, t0 + D), (int)R);
    CHECK(next_is(&k, t0 + D + R, E200_KEY_DOWN, 0, 0));
    CHECK(next_is(&k, t0 + D + 10 * R, E200_KEY_DOWN, 0, 0));
    CHECK(!e200_hidkbd_next(&k, &ev, t0 + D + 10 * R));
    report(&k, 0, "\x51\x52", t0 + 2000); /* Up pressed too: it repeats */
    CHECK(next_is(&k, t0 + 2000, E200_KEY_UP, 0, 0));
    CHECK(next_is(&k, t0 + 2000 + D, E200_KEY_UP, 0, 0));
    report(&k, 0, "\x51", t0 + 3000); /* Up let go: nothing repeats */
    CHECK(!e200_hidkbd_next(&k, &ev, t0 + 4000));
    report(&k, 0, "\x51\x88", t0 + 5000); /* Kana does not repeat */
    CHECK(next_is(&k, t0 + 5000, E200_KEY_KANA, 0, 0));
    CHECK(!e200_hidkbd_next(&k, &ev, t0 + 6000));
    report(&k, 0, "\x04", t0 + 7000);
    CHECK(next_is(&k, t0 + 7000, E200_KEY_CHAR, 'a', 0));
    e200_hidkbd_release(&k); /* the keyboard went away */
    CHECK_EQ(e200_hidkbd_wait_ms(&k, t0 + 7000), -1);
    CHECK(!e200_hidkbd_next(&k, &ev, t0 + 9000));
    report(&k, 0, "\x04", t0 + 9000); /* down again after it came back */
    CHECK(next_is(&k, t0 + 9000, E200_KEY_CHAR, 'a', 0));
}

/* A Tab5 Keyboard event, pressed or released, through the map and the HID
 * decoder. */
static void tab5(e200_tab5kbd *t, e200_hidkbd *h, int row, int col, bool down, uint64_t now)
{
    uint8_t out[2][8];
    int n = e200_tab5kbd_event(t, (uint8_t)((down ? 0x80 : 0) | row << 4 | col), out);
    for (int i = 0; i < n; i++) CHECK(e200_hidkbd_report(h, out[i], 8, now));
}

static void tab5_tap(e200_tab5kbd *t, e200_hidkbd *h, int row, int col, uint64_t now)
{
    tab5(t, h, row, col, true, now);
    tab5(t, h, row, col, false, now);
}

static void test_tab5kbd(void)
{
    const uint8_t C = E200_MOD_CTRL, S = E200_MOD_SHIFT, A = E200_MOD_ALT;
    enum { SYM_R = 3, SYM_C = 0, AA_R = 3, AA_C = 1, CTRL_R = 4, CTRL_C = 0, ALT_R = 4, ALT_C = 1 };
    e200_tab5kbd t;
    e200_hidkbd h;
    e200_key_event ev;
    e200_tab5kbd_init(&t);
    e200_hidkbd_init(&h, E200_HID_LAYOUT_US);

    /* Letters, digits, printed symbols with their own Shift. */
    tab5_tap(&t, &h, 2, 1, 0); /* q */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, 'q', 0));
    tab5_tap(&t, &h, 0, 1, 0); /* 1 */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, '1', 0));
    tab5_tap(&t, &h, 0, 12, 0); /* + */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, '+', 0));
    tab5_tap(&t, &h, 1, 1, 0); /* ! */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, '!', 0));
    tab5_tap(&t, &h, 3, 12, 0); /* _ */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, '_', 0));
    tab5_tap(&t, &h, 4, 9, 0); /* . */
    CHECK(next_is(&h, 0, E200_KEY_CHAR, '.', 0));
    tab5_tap(&t, &h, 4, 13, 0);
    CHECK(next_is(&h, 0, E200_KEY_CHAR, ' ', 0));
    tab5_tap(&t, &h, 3, 13, 0);
    CHECK(next_is(&h, 0, E200_KEY_ENTER, 0, 0));
    tab5_tap(&t, &h, 2, 13, 0);
    CHECK(next_is(&h, 0, E200_KEY_BACKSPACE, 0, 0));
    tab5_tap(&t, &h, 0, 13, 0);
    CHECK(next_is(&h, 0, E200_KEY_DELETE, 0, 0));
    CHECK(!e200_hidkbd_next(&h, &ev, 0));

    /* Sym: the second symbols, F-keys, page and line keys, the screen off,
     * Insert. */
    tab5(&t, &h, SYM_R, SYM_C, true, 10);
    tab5_tap(&t, &h, 1, 1, 10);   /* ? */
    tab5_tap(&t, &h, 1, 8, 10);   /* / */
    tab5_tap(&t, &h, 1, 9, 10);   /* < */
    tab5_tap(&t, &h, 2, 11, 10);  /* : */
    tab5_tap(&t, &h, 3, 12, 10);  /* = */
    tab5_tap(&t, &h, 4, 9, 10);   /* , */
    tab5_tap(&t, &h, 1, 0, 10);   /* ~ */
    CHECK(next_is(&h, 10, E200_KEY_CHAR, '?', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, '/', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, '<', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, ':', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, '=', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, ',', 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, '~', 0));
    tab5_tap(&t, &h, 0, 1, 10);   /* F1 */
    tab5_tap(&t, &h, 0, 10, 10);  /* F10 */
    tab5_tap(&t, &h, 3, 11, 10);  /* Page Up */
    tab5_tap(&t, &h, 4, 10, 10);  /* Home */
    tab5_tap(&t, &h, 4, 12, 10);  /* End */
    tab5_tap(&t, &h, 0, 13, 10);  /* Del: the screen off */
    CHECK(next_is(&h, 10, E200_KEY_F1, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_F10, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_PAGE_UP, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_HOME, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_END, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_SCREEN_OFF, 0, 0));
    tab5_tap(&t, &h, 2, 13, 10);  /* Backspace: Insert */
    tab5_tap(&t, &h, 1, 7, 10);   /* &: the launcher */
    tab5_tap(&t, &h, 2, 1, 10);   /* q: as without Sym */
    tab5(&t, &h, SYM_R, SYM_C, false, 10);
    CHECK(next_is(&h, 10, E200_KEY_INSERT, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_APPS, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_CHAR, 'q', 0));
    /* Sym+C: the capture key. */
    tab5(&t, &h, SYM_R, SYM_C, true, 10);
    tab5_tap(&t, &h, 4, 4, 10);
    tab5_tap(&t, &h, 4, 5, 10); /* Sym+V: the memo key */
    tab5_tap(&t, &h, 1, 5, 10); /* Sym+%: the conversation (App5) */
    tab5(&t, &h, SYM_R, SYM_C, false, 10);
    CHECK(next_is(&h, 10, E200_KEY_CAPTURE, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_MEMO, 0, 0));
    CHECK(next_is(&h, 10, E200_KEY_APP5, 0, 0));

    /* Aa held is Shift, also with arrows; Ctrl and Alt are themselves. */
    tab5(&t, &h, AA_R, AA_C, true, 20);
    tab5_tap(&t, &h, 2, 1, 20);
    tab5_tap(&t, &h, 4, 12, 20); /* Shift+Right */
    tab5(&t, &h, AA_R, AA_C, false, 20);
    CHECK(next_is(&h, 20, E200_KEY_CHAR, 'Q', 0));
    CHECK(next_is(&h, 20, E200_KEY_RIGHT, 0, S));
    tab5(&t, &h, CTRL_R, CTRL_C, true, 30);
    tab5_tap(&t, &h, 3, 3, 30); /* Ctrl+s */
    tab5_tap(&t, &h, 1, 13, 30); /* Ctrl+\ */
    tab5(&t, &h, CTRL_R, CTRL_C, false, 30);
    tab5(&t, &h, ALT_R, ALT_C, true, 30);
    tab5_tap(&t, &h, 2, 1, 30);
    tab5(&t, &h, ALT_R, ALT_C, false, 30);
    CHECK(next_is(&h, 30, E200_KEY_CHAR, 's', C));
    CHECK(next_is(&h, 30, E200_KEY_CHAR, '\\', C));
    CHECK(next_is(&h, 30, E200_KEY_CHAR, 'q', A));
    /* Used as Shift, Aa leaves nothing behind. */
    tab5_tap(&t, &h, 2, 1, 30);
    CHECK(next_is(&h, 30, E200_KEY_CHAR, 'q', 0));

    /* Aa tapped alone shifts the next key only. */
    tab5_tap(&t, &h, AA_R, AA_C, 40);
    tab5_tap(&t, &h, 2, 1, 40);
    tab5_tap(&t, &h, 2, 2, 40);
    CHECK(next_is(&h, 40, E200_KEY_CHAR, 'Q', 0));
    CHECK(next_is(&h, 40, E200_KEY_CHAR, 'w', 0));
    /* Twice: Caps Lock, until the next tap. */
    tab5_tap(&t, &h, AA_R, AA_C, 50);
    tab5_tap(&t, &h, AA_R, AA_C, 50);
    tab5_tap(&t, &h, 2, 1, 50);
    tab5_tap(&t, &h, 2, 2, 50);
    tab5_tap(&t, &h, 0, 1, 50);
    tab5_tap(&t, &h, AA_R, AA_C, 50);
    tab5_tap(&t, &h, 2, 1, 50);
    CHECK(next_is(&h, 50, E200_KEY_CHAR, 'Q', 0));
    CHECK(next_is(&h, 50, E200_KEY_CHAR, 'W', 0));
    CHECK(next_is(&h, 50, E200_KEY_CHAR, '1', 0));
    CHECK(next_is(&h, 50, E200_KEY_CHAR, 'q', 0));
    CHECK(!e200_hidkbd_next(&h, &ev, 50));

    /* A key keeps the meaning it had when pressed. */
    tab5(&t, &h, SYM_R, SYM_C, true, 60);
    tab5(&t, &h, 0, 1, true, 60); /* F1 */
    tab5(&t, &h, SYM_R, SYM_C, false, 60);
    tab5(&t, &h, 2, 1, true, 60); /* q, F1 still held */
    tab5(&t, &h, 0, 1, false, 60);
    tab5(&t, &h, 2, 1, false, 60);
    CHECK(next_is(&h, 60, E200_KEY_F1, 0, 0));
    CHECK(next_is(&h, 60, E200_KEY_CHAR, 'q', 0));
    CHECK(!e200_hidkbd_next(&h, &ev, 60));

    /* Held keys repeat; the empty queue's 0xFF and positions off the
     * matrix give nothing. */
    tab5(&t, &h, 3, 11, true, 1000); /* Up */
    CHECK(next_is(&h, 1000, E200_KEY_UP, 0, 0));
    CHECK(next_is(&h, 1000 + E200_HIDKBD_REPEAT_DELAY_MS, E200_KEY_UP, 0, 0));
    uint8_t out[2][8];
    CHECK_EQ(e200_tab5kbd_event(&t, 0xFF, out), 0);
    CHECK_EQ(e200_tab5kbd_event(&t, 0x80 | 5 << 4 | 0, out), 0);
    CHECK_EQ(e200_tab5kbd_event(&t, 0x80 | 0 << 4 | 14, out), 0);
    e200_tab5kbd_release_all(&t);
    CHECK_EQ(e200_tab5kbd_event(&t, 0x80 | 2 << 4 | 1, out), 1);
    CHECK(out[0][0] == 0 && out[0][2] == 0x14 && out[0][3] == 0);
}

/* The network icons: signal bars with their margin, when the icons need
 * drawing again, and the room they take in the status row. */
static void test_indicator(void)
{
    CHECK_EQ(e200_indicator_bars(-50, 0), 3);
    CHECK_EQ(e200_indicator_bars(-65, 0), 2);
    CHECK_EQ(e200_indicator_bars(-85, 0), 1);
    /* Near -60 the bars stay where they were until 3 dB past it. */
    CHECK_EQ(e200_indicator_bars(-61, 3), 3);
    CHECK_EQ(e200_indicator_bars(-63, 3), 3);
    CHECK_EQ(e200_indicator_bars(-64, 3), 2);
    CHECK_EQ(e200_indicator_bars(-59, 2), 2);
    CHECK_EQ(e200_indicator_bars(-57, 2), 3);
    CHECK_EQ(e200_indicator_bars(-90, 3), 1);

    e200_indicator_update(NULL, 0);
    CHECK_EQ(e200_indicator_cells(), 0);
    e200_net_status n = {E200_WIFI_UP, -50, E200_TAILNET_NONE};
    CHECK(e200_indicator_update(&n, 0));
    CHECK(!e200_indicator_update(&n, 1000));
    CHECK_EQ(e200_indicator_cells(), 3);
    n.rssi = -52; /* the same bars: nothing to draw */
    CHECK(!e200_indicator_update(&n, 2000));
    n.rssi = -75;
    CHECK(e200_indicator_update(&n, 3000));
    n.tailnet = E200_TAILNET_JOINING;
    CHECK(e200_indicator_update(&n, 4000));
    CHECK_EQ(e200_indicator_cells(), 6);
    /* Joining moves on a step every 400 ms. */
    n.wifi = E200_WIFI_CONNECTING;
    CHECK(e200_indicator_update(&n, 0));
    CHECK(!e200_indicator_update(&n, 399));
    CHECK(e200_indicator_update(&n, 400));
    n.wifi = E200_WIFI_NONE;
    n.tailnet = E200_TAILNET_NONE;
    CHECK(e200_indicator_update(&n, 0));
    CHECK_EQ(e200_indicator_cells(), 0);
    CHECK(e200_indicator_update(NULL, 0));
    CHECK(!e200_indicator_update(NULL, 0));

    char text[64];
    n = (e200_net_status){E200_WIFI_UP, -62, E200_TAILNET_UP};
    e200_indicator_text(&n, text, sizeof text);
    CHECK(strcmp(text, "Wi-Fi -62 dBm  Tailnet up") == 0);
    n = (e200_net_status){E200_WIFI_LOST, 0, E200_TAILNET_NONE};
    e200_indicator_text(&n, text, sizeof text);
    CHECK(strcmp(text, "Wi-Fi lost") == 0);
    n = (e200_net_status){E200_WIFI_NONE, 0, E200_TAILNET_NONE};
    e200_indicator_text(&n, text, sizeof text);
    CHECK(text[0] == '\0');

    /* In the status row the icons come first, then the info; the title is
     * cut and keeps its mark for unsaved changes. */
    static uint8_t bits[E200_FB_BYTES(320, 240)];
    e200_fb fb;
    e200_grid g;
    e200_layout l;
    CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, 320, 240), 0);
    CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
    CHECK(e200_layout_compute(&g, &l));
    n = (e200_net_status){E200_WIFI_UP, -50, E200_TAILNET_UP};
    e200_indicator_update(&n, 0);
    e200_status_draw(&g, &l, "a-very-long-file-name-indeed.md *", "Ln 3 Col 55");
    /* 40 cells: icons in 33-38, info "Ln 3 Col 55" in 21-31, the title in
     * 1-19 ending with " *". The star is drawn in paper on ink. */
    e200_rect star = e200_grid_rect(&g, 19, 0, 1, 1);
    bool star_ink = false;
    for (int y = star.y; y < star.y + star.h; y++)
        for (int x = star.x; x < star.x + star.w; x++) star_ink |= ink_at(&fb, x, y) == 0;
    CHECK(star_ink);
    e200_rect gap = e200_grid_rect(&g, 32, 0, 1, 1);
    bool gap_all_ink = true;
    for (int y = gap.y; y < gap.y + gap.h; y++)
        for (int x = gap.x; x < gap.x + gap.w; x++) gap_all_ink &= ink_at(&fb, x, y) == 1;
    CHECK(gap_all_ink);
    e200_indicator_update(NULL, 0);
}


/* ---- Menus ----------------------------------------------------------------- */

static unsigned menu_test_flags(const void *ctx, int cmd)
{
    (void)ctx;
    return cmd == 3 ? E200_MENU_DISABLED : cmd == 2 ? E200_MENU_CHECKED : 0u;
}

static int menu_press(const e200_menu_bar *bar, e200_menu_state *s, e200_key key, uint32_t ch)
{
    e200_key_event ev = {key, ch, 0};
    return e200_menu_key(bar, s, &ev);
}

static void test_menu(void)
{
    static const e200_menu_item a_items[] = {
        {"&One", "F2", 1}, {NULL, NULL, 0}, {"&Two", NULL, 2}, {"T&hree", NULL, 3}, {"&Four", NULL, 4},
    };
    static const e200_menu_item b_items[] = {{"&Five", NULL, 5}};
    static const e200_menu menus[] = {
        {"&Alpha", a_items, 5, 0}, {"&Beta", b_items, 1, 0}, {"&Quit", NULL, 0, 9},
    };
    e200_menu_bar bar = {menus, 3, menu_test_flags, NULL};
    e200_menu_state s;

    /* The bar first, then Down drops the menu on its first item. */
    e200_menu_open(&s);
    CHECK(s.open && !s.down && s.menu == 0);
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_DOWN, 0), 0);
    CHECK(s.down);
    CHECK_EQ(s.item, 0);
    /* Down skips the separator, Up wraps past the disabled item. */
    menu_press(&bar, &s, E200_KEY_DOWN, 0);
    CHECK_EQ(s.item, 2);
    menu_press(&bar, &s, E200_KEY_DOWN, 0);
    CHECK_EQ(s.item, 4);
    menu_press(&bar, &s, E200_KEY_DOWN, 0);
    CHECK_EQ(s.item, 0);
    menu_press(&bar, &s, E200_KEY_UP, 0);
    CHECK_EQ(s.item, 4);
    /* A disabled item's letter does nothing; another letter chooses. */
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_CHAR, 'h'), 0);
    CHECK(s.open);
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_CHAR, 'T'), 2);
    CHECK(!s.open);

    /* Right moves along the bar and keeps the menu down; Esc closes the
     * menu, then the bar. */
    e200_menu_open(&s);
    menu_press(&bar, &s, E200_KEY_ENTER, 0);
    CHECK(s.down);
    menu_press(&bar, &s, E200_KEY_RIGHT, 0);
    CHECK(s.menu == 1 && s.down && s.item == 0);
    menu_press(&bar, &s, E200_KEY_LEFT, 0);
    menu_press(&bar, &s, E200_KEY_LEFT, 0);
    CHECK_EQ(s.menu, 2);
    menu_press(&bar, &s, E200_KEY_ESC, 0);
    CHECK(s.open && !s.down);
    menu_press(&bar, &s, E200_KEY_ESC, 0);
    CHECK(!s.open);

    /* A title with no menu is a command; Menu closes everything. */
    e200_menu_open(&s);
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_CHAR, 'q'), 9);
    e200_menu_open(&s);
    menu_press(&bar, &s, E200_KEY_CHAR, 'b');
    CHECK(s.down && s.menu == 1);
    menu_press(&bar, &s, E200_KEY_MENU, 0);
    CHECK(!s.open);
    e200_menu_open(&s);
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_CHAR, 'b'), 0);
    CHECK_EQ(menu_press(&bar, &s, E200_KEY_F10, 0), 5);

    /* Alt and a letter open that menu, dropped; not the Quit title. */
    CHECK(e200_menu_open_letter(&bar, &s, 'A'));
    CHECK(s.open && s.down && s.menu == 0 && s.item == 0);
    s.open = false;
    CHECK(!e200_menu_open_letter(&bar, &s, 'q'));
    CHECK(!e200_menu_open_letter(&bar, &s, 'z'));
    CHECK(!s.open);

    /* Drawn on the smallest grid and on a wide one without going outside
     * the framebuffer: the menus are wider than 40 cells together. */
    static uint8_t bits[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, 320, 160), 0);
    e200_grid g;
    CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
    e200_menu_open(&s);
    for (int m = 0; m < 3; m++) {
        s.menu = m;
        s.down = true;
        s.item = 0;
        e200_menu_draw(&bar, &s, &g, 0, g.rows - 1);
    }
    size_t ink = 0;
    for (size_t i = 0; i < sizeof bits; i++) ink += bits[i] != 0;
    CHECK(ink > 0);

    /* Touch: a title drops its menu, an item chooses, elsewhere closes. */
    e200_rect cell = e200_grid_rect(&g, 0, 0, 1, 1);
    e200_menu_frame();
    CHECK_EQ(e200_menu_touch_targets(), 0);
    e200_menu_open(&s);
    e200_menu_draw(&bar, &s, &g, 0, g.rows - 1);
    CHECK(e200_menu_touch_targets() >= 3);
    e200_key_event tap = {E200_KEY_POINTER, (uint32_t)(cell.w * 3) | ((uint32_t)(cell.h / 2) << 16), 0};
    CHECK_EQ(e200_menu_key(&bar, &s, &tap), 0);
    CHECK(s.open && s.down && s.menu == 0);
    /* A tap low on the bar's rows or past the last title keeps the bar. */
    tap.ch = (uint32_t)(cell.w * 3) | (26u << 16);
    CHECK_EQ(e200_menu_key(&bar, &s, &tap), 0);
    CHECK(s.open && s.menu == 0);
    tap.ch = (uint32_t)(cell.w * 38) | ((uint32_t)(cell.h / 2) << 16);
    CHECK_EQ(e200_menu_key(&bar, &s, &tap), 0);
    CHECK(s.open);
    tap.ch = (uint32_t)(cell.w * 3) | ((uint32_t)(cell.h / 2) << 16);
    e200_menu_frame();
    e200_menu_draw(&bar, &s, &g, 0, g.rows - 1);
    /* The third row below the bar is item 'Two' (a separator comes between). */
    tap.ch = (uint32_t)(cell.w * 3) | ((uint32_t)(cell.h * 3 + cell.h / 2) << 16);
    CHECK_EQ(e200_menu_key(&bar, &s, &tap), 2);
    CHECK(!s.open);
    e200_menu_open(&s);
    e200_menu_frame();
    e200_menu_draw(&bar, &s, &g, 0, g.rows - 1);
    tap.ch = (uint32_t)(cell.w * 3) | ((uint32_t)(cell.h * 12) << 16);
    CHECK_EQ(e200_menu_key(&bar, &s, &tap), 0);
    CHECK(!s.open);
}


/* ---- Dialogs --------------------------------------------------------------- */

static int dlg_press(e200_dialog *d, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    return e200_dialog_key(d, &ev);
}

static void test_dialog(void)
{
    static const e200_dlg_control controls[] = {
        {E200_DLG_FIELD, "&Name", E200_KEY_NONE, 0},
        {E200_DLG_CHECK, "&Exact", E200_KEY_NONE, 0},
        {E200_DLG_TEXT, "A line", E200_KEY_NONE, 0},
        {E200_DLG_BUTTON, "&Go", E200_KEY_F4, 7},
        {E200_DLG_BUTTON, "&Skip", E200_KEY_F5, 8},
        {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    };
    static const e200_dlg_spec spec = {"Test", controls, 6, 7, false};
    static e200_dialog d;
    e200_dialog_open(&d, &spec);
    CHECK_EQ(d.focus, 0);
    CHECK(e200_dialog_typing(&d));

    /* The text starts selected whole: typing replaces it. */
    e200_dialog_set_text(&d, 0, "old");
    CHECK(d.whole[0]);
    dlg_press(&d, E200_KEY_CHAR, 'a', 0);
    dlg_press(&d, E200_KEY_CHAR, 0x65E5, 0); /* 日 */
    dlg_press(&d, E200_KEY_CHAR, 'c', 0);
    CHECK(strcmp(e200_dialog_text(&d, 0), "a\xE6\x97\xA5" "c") == 0);
    dlg_press(&d, E200_KEY_LEFT, 0, 0);
    dlg_press(&d, E200_KEY_BACKSPACE, 0, 0); /* the whole of 日 */
    CHECK(strcmp(e200_dialog_text(&d, 0), "ac") == 0);
    dlg_press(&d, E200_KEY_HOME, 0, 0);
    dlg_press(&d, E200_KEY_DELETE, 0, 0);
    CHECK(strcmp(e200_dialog_text(&d, 0), "c") == 0);
    dlg_press(&d, E200_KEY_END, 0, 0);
    e200_dialog_insert(&d, "\xE3\x81\x82", 3); /* あ, from an input method */
    CHECK(strcmp(e200_dialog_text(&d, 0), "c\xE3\x81\x82") == 0);
    /* Letters type in a field; with Alt they go to a control. */
    CHECK_EQ(dlg_press(&d, E200_KEY_CHAR, 'e', E200_MOD_ALT), 0);
    CHECK(d.checked[1] && d.focus == 1);
    CHECK(!e200_dialog_typing(&d));
    CHECK_EQ(dlg_press(&d, E200_KEY_CHAR, ' ', 0), 0); /* Space ticks it */
    CHECK(!d.checked[1]);
    CHECK_EQ(dlg_press(&d, E200_KEY_CHAR, 'e', 0), 0); /* its letter, alone */
    CHECK(d.checked[1]);
    /* Tab skips the text; Shift+Tab goes back; the focus wraps. */
    dlg_press(&d, E200_KEY_TAB, 0, 0);
    CHECK_EQ(d.focus, 3);
    dlg_press(&d, E200_KEY_TAB, 0, E200_MOD_SHIFT);
    CHECK_EQ(d.focus, 1);
    dlg_press(&d, E200_KEY_UP, 0, 0);
    dlg_press(&d, E200_KEY_UP, 0, 0);
    CHECK_EQ(d.focus, 5);
    /* Buttons: Enter on one, its key, its letter; a disabled one gives
     * nothing; F10 and Enter elsewhere give the default; Esc cancels. */
    CHECK_EQ(dlg_press(&d, E200_KEY_ENTER, 0, 0), E200_DLG_CANCEL);
    CHECK_EQ(dlg_press(&d, E200_KEY_F5, 0, 0), 8);
    CHECK_EQ(dlg_press(&d, E200_KEY_CHAR, 's', 0), 8);
    d.disabled[4] = true;
    CHECK_EQ(dlg_press(&d, E200_KEY_F5, 0, 0), 0);
    dlg_press(&d, E200_KEY_TAB, 0, 0);
    CHECK(d.focus != 4);
    CHECK_EQ(dlg_press(&d, E200_KEY_F10, 0, 0), 7);
    CHECK_EQ(dlg_press(&d, E200_KEY_F10, 0, E200_MOD_CTRL), 0); /* the host's */
    CHECK_EQ(dlg_press(&d, E200_KEY_F9, 0, 0), E200_DLG_CANCEL);
    CHECK_EQ(dlg_press(&d, E200_KEY_ESC, 0, 0), E200_DLG_CANCEL);

    /* A text longer than the field fits, cut at a character. */
    char big[300];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    e200_dialog_set_text(&d, 0, big);
    CHECK_EQ(strlen(e200_dialog_text(&d, 0)), E200_DLG_TEXT_MAX - 1);

    /* More controls than fields have room for: a run of ten choices and
     * two buttons; a field past the eighth control ends the dialog. */
    static e200_dlg_control many[E200_DLG_MAX_CONTROLS + 1];
    for (int i = 0; i < 10; i++) many[i] = (e200_dlg_control){E200_DLG_RADIO, "Size", E200_KEY_NONE, 0};
    many[10] = (e200_dlg_control){E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL};
    many[11] = (e200_dlg_control){E200_DLG_BUTTON, "&OK", E200_KEY_NONE, 3};
    many[12] = (e200_dlg_control){E200_DLG_BUTTON, "&Lost", E200_KEY_NONE, 4};
    static const e200_dlg_spec many_spec = {"Many", many, E200_DLG_MAX_CONTROLS + 1, 3, false};
    static e200_dialog dm;
    e200_dialog_open(&dm, &many_spec);
    CHECK_EQ(dm.focus, 0);
    dlg_press(&dm, E200_KEY_UP, 0, 0);
    CHECK_EQ(dm.focus, 11); /* the thirteenth is past the most a dialog has */
    CHECK_EQ(dlg_press(&dm, E200_KEY_CHAR, 'l', 0), 0);
    dlg_press(&dm, E200_KEY_DOWN, 0, 0);
    dlg_press(&dm, E200_KEY_DOWN, 0, 0);
    dlg_press(&dm, E200_KEY_CHAR, ' ', 0);
    CHECK(dm.checked[1] && !dm.checked[0]);
    many[8] = (e200_dlg_control){E200_DLG_FIELD, "&Text", E200_KEY_NONE, 0};
    e200_dialog_open(&dm, &many_spec);
    dlg_press(&dm, E200_KEY_UP, 0, 0);
    CHECK_EQ(dm.focus, 7);
    e200_dialog_set_text(&dm, 8, "no room");
    CHECK(strcmp(e200_dialog_text(&dm, 8), "") == 0);

    /* Drawn in the middle and at the foot of small and wide screens. */
    static uint8_t bits[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    for (int wide = 0; wide < 2; wide++) {
        CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, wide ? 640 : 320, wide ? 200 : 160), 0);
        e200_grid g;
        CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
        e200_layout l;
        CHECK(e200_layout_compute(&g, &l));
        int free_row = -1;
        d.focus = 0;
        e200_dialog_draw(&d, &g, &l, "\xE3\x81\x8B", &free_row);
        CHECK(free_row >= l.content.row && free_row < l.content.row + l.content.rows);
    }

    /* Touch: sweep the screen; the check box, each button and a field are
     * found, and nothing outside the box does anything. */
    {
        e200_dialog_frame();
        CHECK_EQ(e200_dialog_touch_targets(), 0);
        d.disabled[4] = false;
        e200_grid g;
        CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
        e200_layout l;
        CHECK(e200_layout_compute(&g, &l));
        e200_dialog_draw(&d, &g, &l, NULL, NULL);
        CHECK_EQ(e200_dialog_touch_targets(), 5);
        bool ticked = false, go = false, skip = false, cancel = false, field = false;
        for (int y = 0; y < fb.height; y += 2) {
            for (int x = 0; x < fb.width; x += 2) {
                d.checked[1] = false;
                d.focus = 3;
                e200_key_event tap = {E200_KEY_POINTER, (uint32_t)x | ((uint32_t)y << 16), 0};
                int r = e200_dialog_key(&d, &tap);
                ticked |= d.checked[1];
                field |= d.focus == 0;
                go |= r == 7;
                skip |= r == 8;
                cancel |= r == E200_DLG_CANCEL;
            }
        }
        CHECK(ticked && field && go && skip && cancel);
        e200_key_event away = {E200_KEY_POINTER, 1u | (1u << 16), 0};
        CHECK_EQ(e200_dialog_key(&d, &away), 0);
    }

    /* A text wider than a small screen (a host key's fingerprint) wraps
     * from the left rather than losing its ends. */
    static const char fp[] = "SHA256:leZBMC7+or/gKwcKu23bNpYvNomOcDHT/JsMglfgHA8";
    static const e200_dlg_control wide_ctl[] = {
        {E200_DLG_TEXT, fp, E200_KEY_NONE, 0},
        {E200_DLG_BUTTON, "&Yes", E200_KEY_NONE, 1},
    };
    static const e200_dlg_spec wide_spec = {"Host Key", wide_ctl, 2, 1, false};
    e200_dialog wd;
    e200_dialog_open(&wd, &wide_spec);
    static uint8_t bits2[E200_FB_BYTES(320, 240)];
    e200_fb fb2;
    CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, 320, 240), 0);
    CHECK_EQ(e200_fb_init(&fb2, bits2, sizeof bits2, 320, 240), 0);
    e200_grid g, g2;
    CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
    CHECK_EQ(e200_grid_init(&g2, &fb2, &e200_font_shinonome16), 0);
    e200_layout l;
    CHECK(e200_layout_compute(&g, &l));
    e200_dialog_draw(&wd, &g, &l, NULL, NULL);
    int cols = l.content.cols - 2;
    CHECK(cols < (int)strlen(fp));
    /* Title, two lines, buttons, and the row their edges reach into. */
    int row = l.content.row + (l.content.rows - 4 - 1) / 2;
    char first[64];
    snprintf(first, sizeof first, "%.*s", cols, fp);
    e200_grid_put(&g2, l.content.col + 1, row + 1, first, cols, E200_ATTR_NORMAL);
    e200_grid_put(&g2, l.content.col + 1, row + 2, fp + cols, cols, E200_ATTR_NORMAL);
    for (int line = 1; line <= 2; line++) {
        e200_rect r = e200_grid_rect(&g, l.content.col + 1, row + line, cols, 1);
        bool same = true;
        for (int y = r.y; y < r.y + r.h; y++)
            for (int x = r.x; x < r.x + r.w; x++)
                if (e200_fb_get_pixel(&fb, x, y) != e200_fb_get_pixel(&fb2, x, y)) same = false;
        CHECK(same);
    }
}


/* ---- Help ------------------------------------------------------------------ */

static bool help_press(e200_help *h, e200_key key, uint8_t mods)
{
    e200_key_event ev = {key, 0, mods};
    return e200_help_key(h, &ev);
}

static void test_help(void)
{
    static const e200_help_page pages[] = {
        {"index", "Index", "See {two|two} and {the help|help}.\nA line."},
        {"two", "Two", "Back to the {index|index}.\nF1          A key whose text is long enough to wrap onto the next row of a narrow screen"},
        {"help", "Using help", "Keys."},
    };
    static const e200_help_book book = {"Test help", pages, 3};
    e200_help h;
    e200_help_open(&h, &book, NULL);
    CHECK(strcmp(e200_help_page_id(&h), "index") == 0);
    CHECK_EQ(h.link, 0); /* the first cross-reference chosen */
    CHECK(help_press(&h, E200_KEY_TAB, 0));
    CHECK_EQ(h.link, 1);
    CHECK(help_press(&h, E200_KEY_TAB, 0)); /* round to the first */
    CHECK_EQ(h.link, 0);
    CHECK(help_press(&h, E200_KEY_TAB, E200_MOD_SHIFT));
    CHECK_EQ(h.link, 1);
    CHECK(help_press(&h, E200_KEY_LEFT, 0));
    CHECK_EQ(h.link, 0);
    /* Enter follows, Back returns, F1 is the index, F3 the help page. */
    CHECK(help_press(&h, E200_KEY_ENTER, 0));
    CHECK(strcmp(e200_help_page_id(&h), "two") == 0);
    CHECK(help_press(&h, E200_KEY_F8, 0));
    CHECK(strcmp(e200_help_page_id(&h), "index") == 0);
    CHECK(help_press(&h, E200_KEY_F3, 0));
    CHECK(strcmp(e200_help_page_id(&h), "help") == 0);
    CHECK_EQ(h.link, -1); /* no cross-reference on it */
    CHECK(help_press(&h, E200_KEY_ENTER, 0));
    CHECK(strcmp(e200_help_page_id(&h), "help") == 0);
    CHECK(help_press(&h, E200_KEY_F1, 0));
    CHECK(strcmp(e200_help_page_id(&h), "index") == 0);
    CHECK(help_press(&h, E200_KEY_BACKSPACE, 0));
    CHECK(strcmp(e200_help_page_id(&h), "help") == 0);
    /* An unknown page opens the index; Esc and F9 close. */
    e200_help_open(&h, &book, "nothing");
    CHECK(strcmp(e200_help_page_id(&h), "index") == 0);
    CHECK(!help_press(&h, E200_KEY_ESC, 0));
    CHECK(!help_press(&h, E200_KEY_F9, 0));

    /* Drawn on 40 columns: the long line wraps under its text, and the
     * page scrolls no further than its end. */
    static uint8_t bits[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, 320, 240), 0);
    e200_grid g;
    CHECK_EQ(e200_grid_init(&g, &fb, &e200_font_shinonome16), 0);
    e200_layout l;
    CHECK(e200_layout_compute(&g, &l));
    e200_help_open(&h, &book, "two");
    e200_help_draw(&h, &g, &l);
    CHECK_EQ(h.width, 38);
    CHECK(help_press(&h, E200_KEY_END, 0));
    CHECK_EQ(h.top, 0); /* it all fits */

    /* Every page of the apps' books is reachable from its index, every
     * cross-reference has a page, and every id is the page's alone. */
    const e200_help_book *books[] = {&e200_notes_help, &e200_calc_help, &e200_term_help,
                                     &e200_launcher_help, &e200_filer_help};
    for (size_t b = 0; b < sizeof books / sizeof books[0]; b++) {
        const e200_help_book *bk = books[b];
        CHECK(strcmp(bk->pages[0].id, "index") == 0);
        for (int i = 0; i < bk->count; i++) {
            /* No two pages of a book share an id: the second would never
             * be found. */
            for (int j = 0; j < i; j++) CHECK(strcmp(bk->pages[i].id, bk->pages[j].id) != 0);
            for (const char *s = bk->pages[i].text; (s = strchr(s, '{')) != NULL; s++) {
                const char *bar = strchr(s, '|'), *end = strchr(s, '}');
                CHECK(bar && end && bar < end);
                if (!bar || !end) break;
                bool found = false;
                for (int j = 0; j < bk->count; j++)
                    found = found || (strlen(bk->pages[j].id) == (size_t)(end - bar - 1) &&
                                      strncmp(bk->pages[j].id, bar + 1, (size_t)(end - bar - 1)) == 0);
                CHECK(found);
            }
            e200_help_open(&h, bk, bk->pages[i].id);
            e200_help_draw(&h, &g, &l);
        }
    }
}

int main(void)
{
    test_utf8();
    test_fb();
    test_fb_rgb565();
    test_fb_png();
    test_blit_against_reference();
    test_font();
    test_font10();
    test_small_font();
    test_grid_and_layout();
    test_profiles();
    test_demo_keys();
    test_keyseq();
    test_hidkbd();
    test_tab5kbd();
    test_menu();
    test_dialog();
    test_help();
    test_indicator();
    return check_report("test_core");
}
