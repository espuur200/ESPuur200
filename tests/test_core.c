#include <string.h>

#include "check.h"
#include "e200/demo.h"
#include "e200/fb.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/layout.h"
#include "e200/profile.h"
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

static int count_ink(const e200_fb *fb)
{
    int n = 0;
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++) n += e200_fb_get_pixel(fb, x, y);
    return n;
}

static void test_fb(void)
{
    uint8_t storage[64];
    e200_fb fb;

    CHECK_EQ(e200_fb_storage_size(20, 10), 30);
    CHECK_EQ(e200_fb_storage_size(0, 10), 0);
    CHECK_EQ(e200_fb_storage_size(10, E200_FB_MAX_DIM + 1), 0);
    CHECK_EQ(e200_fb_init(&fb, storage, 29, 20, 10), -1); /* storage too small */
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 20, 10), 0);
    CHECK_EQ(fb.stride, 3);
    CHECK_EQ(count_ink(&fb), 0);

    /* Init reports the whole surface as changed. */
    e200_rect d = e200_fb_take_dirty(&fb);
    CHECK(d.x == 0 && d.y == 0 && d.w == 20 && d.h == 10);
    d = e200_fb_take_dirty(&fb);
    CHECK(d.w == 0 && d.h == 0);

    e200_fb_set_pixel(&fb, 19, 9, 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 19, 9), 1);
    CHECK_EQ(count_ink(&fb), 1);
    e200_fb_set_pixel(&fb, 20, 9, 1); /* out of range: ignored */
    e200_fb_set_pixel(&fb, -1, 0, 1);
    CHECK_EQ(count_ink(&fb), 1);
    d = e200_fb_take_dirty(&fb);
    CHECK(d.x == 19 && d.y == 9 && d.w == 1 && d.h == 1);

    /* A fill that crosses byte boundaries, and clipping at the edges. */
    e200_fb_clear(&fb);
    e200_fb_fill_rect(&fb, (e200_rect){5, 2, 9, 3}, E200_FILL_INK);
    CHECK_EQ(count_ink(&fb), 27);
    CHECK_EQ(e200_fb_get_pixel(&fb, 4, 2), 0);
    CHECK_EQ(e200_fb_get_pixel(&fb, 5, 2), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 13, 4), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 14, 4), 0);
    e200_fb_fill_rect(&fb, (e200_rect){-5, -5, 100, 100}, E200_FILL_INVERT);
    CHECK_EQ(count_ink(&fb), 200 - 27);
    e200_fb_fill_rect(&fb, (e200_rect){0, 0, 20, 10}, E200_FILL_DITHER);
    CHECK_EQ(count_ink(&fb), 100);
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 0), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 1, 0), 0);
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 1), 0);
    e200_fb_fill_rect(&fb, (e200_rect){30, 30, 5, 5}, E200_FILL_INK); /* fully outside */
    CHECK_EQ(count_ink(&fb), 100);

    /* The padding bits right of the last column stay clear. */
    e200_fb_fill_rect(&fb, (e200_rect){0, 0, 20, 10}, E200_FILL_INK);
    for (int y = 0; y < 10; y++) CHECK_EQ(fb.bits[y * 3 + 2] & 0x0F, 0);

    /* Frame: perimeter of a 6x4 box is 16 pixels. */
    e200_fb_clear(&fb);
    e200_fb_frame_rect(&fb, (e200_rect){2, 2, 6, 4});
    CHECK_EQ(count_ink(&fb), 16);

    /* Blit a 3x2 bitmap "101 / 010", then its variants. */
    static const uint8_t bmp[] = {0xA0, 0x40};
    e200_fb_clear(&fb);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, 0);
    CHECK_EQ(count_ink(&fb), 3);
    CHECK_EQ(e200_fb_get_pixel(&fb, 4, 4), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 5, 4), 0);
    CHECK_EQ(e200_fb_get_pixel(&fb, 5, 5), 1);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_BLIT_INVERSE);
    CHECK_EQ(count_ink(&fb), 3);
    CHECK_EQ(e200_fb_get_pixel(&fb, 5, 4), 1);
    e200_fb_blit(&fb, 4, 4, bmp, 3, 2, 1, E200_BLIT_BOLD);
    CHECK_EQ(count_ink(&fb), 5); /* each pixel also inks its right neighbour: "111 / 011" */
    e200_fb_clear(&fb);
    e200_fb_blit(&fb, 18, 9, bmp, 3, 2, 1, 0); /* clipped at the corner */
    CHECK_EQ(count_ink(&fb), 1);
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
    static const e200_font tiny = {8, 8, 1, 1, half_cp, half_bits, full_cp, full_bits};

    static uint8_t storage[(640 / 8) * 200];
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
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 0), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 7, 7), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 1, 0), 0);
    CHECK_EQ(e200_fb_get_pixel(&fb, 8, 0), 1);   /* top edge of the full-width glyph */
    CHECK_EQ(e200_fb_get_pixel(&fb, 23, 0), 1);
    CHECK_EQ(e200_fb_get_pixel(&fb, 8, 3), 1);   /* left edge */
    CHECK_EQ(e200_fb_get_pixel(&fb, 12, 3), 0);  /* inside */
    CHECK_EQ(e200_fb_get_pixel(&fb, 12, 7), 0);  /* blank last row */
    /* Dimmed text is drawn plain in a font this small. */
    static uint8_t plain[(640 / 8) * 200];
    memcpy(plain, storage, sizeof plain);
    e200_fb_clear(&fb);
    e200_grid_put(&g, 0, 0, "A\xE3\x81\x82", -1, E200_ATTR_DIM);
    CHECK(memcmp(plain, storage, sizeof plain) == 0);
    CHECK_EQ(e200_font_cells(&tiny, 'B'), 1); /* missing: narrow */
    CHECK_EQ(e200_font_cells(&tiny, 0x3042), 2);
}

static void test_grid_and_layout(void)
{
    static uint8_t storage[(1024 / 8) * 768];
    static const struct {
        int w, h, px, cols, rows, status_rows, key_rows, slots, slot_w, info;
    } cases[] = {
        {640, 200, 16, 80, 12, 0, 1, 8, 8, 16},
        {640, 200, 12, 106, 16, 1, 1, 10, 10, 0},
        {640, 200, 10, 128, 20, 1, 1, 10, 12, 0},
        {640, 200, 8, 160, 25, 1, 1, 10, 16, 0},
        {400, 300, 8, 100, 37, 1, 1, 10, 10, 0},
        {640, 480, 16, 80, 30, 1, 1, 10, 8, 0},
        {792, 272, 16, 99, 17, 1, 1, 10, 9, 0},
        {640, 172, 14, 91, 12, 0, 1, 9, 8, 16},
        {400, 300, 16, 50, 18, 1, 2, 10, 10, 0},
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
        CHECK_EQ(l.key_slots, cases[i].slots);
        CHECK_EQ(l.key_slot_w, cases[i].slot_w);
        CHECK_EQ(l.info_cells, cases[i].info);
        /* The three regions tile the grid exactly. */
        CHECK_EQ(l.status.rows + l.content.rows + l.keys.rows, g.rows);
        CHECK_EQ(l.content.row, l.status.rows);
        CHECK_EQ(l.keys.row, l.content.row + l.content.rows);
        /* The key bar never overflows the grid. */
        int per_row = l.keys.rows == 2 ? 5 : l.key_slots;
        CHECK(per_row * l.key_slot_w + l.info_cells <= g.cols);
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
    CHECK_EQ(e200_fb_get_pixel(&fb, 0, 4 + 15), 1);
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

int main(void)
{
    test_utf8();
    test_fb();
    test_font();
    test_small_font();
    test_grid_and_layout();
    test_profiles();
    test_demo_keys();
    return check_report("test_core");
}
