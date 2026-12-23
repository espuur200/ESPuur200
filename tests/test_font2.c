/* The smoothed fonts (ADR-0007): the fonts file's loader, the glyphs it
 * unpacks, the cache of decoded glyphs, the 2-bit blit and the grid
 * drawing through it.
 *
 * The font is build/test_fonts.bin, which tools/make_fonts.py makes from
 * tests/data/font2/test.txt; the glyphs are checked against that text.
 * The grid's screens are compared with reference images in tests/golden,
 * which E200_UPDATE_GOLDEN=1 rewrites. */
#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "e200/fb.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "png.h"

#ifndef E200_TEST_FONTS
#error "E200_TEST_FONTS must be defined by the build"
#endif

/* ---- The test font's source -------------------------------------------- */

#define MAX_GLYPHS 16
#define MAX_PX 20
#define MAX_FACES 8

typedef struct {
    uint32_t cp;
    int cells;
    uint8_t level[MAX_PX][2 * MAX_PX];
} src_glyph;

typedef struct {
    int weight, w, h, n;
    src_glyph g[MAX_GLYPHS];
} src_face;

static src_face src[MAX_FACES];
static int src_faces;

static void read_source(void)
{
    FILE *f = fopen(E200_TEST_FONTS_SOURCE, "r");
    CHECK(f != NULL);
    if (!f) return;
    char line[128], weight[16];
    src_face *face = NULL;
    src_glyph *g = NULL;
    int row = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        unsigned cp;
        if (g && row < face->h && row < MAX_PX) { /* a glyph's row, which may start with # */
            int n = (int)strlen(line);
            g->cells = n > face->w ? 2 : 1;
            for (int x = 0; x < n && x < 2 * MAX_PX; x++)
                g->level[row][x] = (uint8_t)(strchr(".+*#", line[x]) - ".+*#");
            row++;
            continue;
        }
        if (line[0] == '#' || line[0] == 0) continue; /* comments outside glyphs */
        if (sscanf(line, "face %15s", weight) == 1) {
            CHECK(src_faces < MAX_FACES);
            if (src_faces >= MAX_FACES) break;
            face = &src[src_faces++];
            memset(face, 0, sizeof *face);
            sscanf(line, "face %15s %d %d", weight, &face->w, &face->h);
            face->weight = strcmp(weight, "bold") == 0;
            g = NULL;
        } else if (sscanf(line, "glyph U+%x", &cp) == 1 && face) {
            CHECK(face->n < MAX_GLYPHS);
            if (face->n >= MAX_GLYPHS) break;
            g = &face->g[face->n++];
            g->cp = cp;
            row = 0;
        }
    }
    fclose(f);
}

/* The level of pixel x in a 2-bit row. */
static int level_at(const uint8_t *row, int x)
{
    return (row[x >> 2] >> (6 - 2 * (x & 3))) & 3;
}

/* ---- The file in memory ------------------------------------------------- */

static uint8_t *file;
static size_t file_len;

static void read_file(void)
{
    FILE *f = fopen(E200_TEST_FONTS, "rb");
    CHECK(f != NULL);
    if (!f) return;
    fseek(f, 0, SEEK_END);
    file_len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    file = malloc(file_len);
    CHECK(file && fread(file, 1, file_len, f) == file_len);
    fclose(f);
}

/* A copy of the file to change, in malloc'd memory (aligned). */
static uint8_t *copy(void)
{
    uint8_t *c = malloc(file_len);
    memcpy(c, file, file_len);
    return c;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

/* Face i's record in a file. */
static uint8_t *record(uint8_t *b, int i)
{
    return b + rd32(b + 24) + 40u * (unsigned)i;
}

/* zlib's CRC-32, to make a changed file's CRC right again. */
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void fix_crc(uint8_t *b, size_t len)
{
    wr32(b + 12, crc32_of(b + 32, len - 32));
}

/* Whether a changed file is refused, checked with its CRC made right so
 * that the structure's checks are what refuse it. */
static bool refused(uint8_t *b, size_t len)
{
    fix_crc(b, len);
    e200_fonts f;
    memset(&f, 0x55, sizeof f);
    int r = e200_fonts_load(&f, b, len, E200_FONTS_CHECK_CRC, 0);
    bool empty = f.count == 0 && f.state == NULL;
    e200_fonts_free(&f);
    return r == -1 && empty;
}

/* ---- Tests -------------------------------------------------------------- */

static void test_load(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, E200_FONTS_CHECK_CRC, 0), 0);
    CHECK_EQ(f.count, 5);
    CHECK(f.notice_len > 0 && f.notice != NULL);

    const e200_font *r8 = e200_fonts_face(&f, 8, 0), *b8 = e200_fonts_face(&f, 8, 1);
    const e200_font *r10 = e200_fonts_face(&f, 10, 0);
    CHECK(r8 && b8 && r10);
    CHECK(e200_fonts_face(&f, 10, 1) == NULL);
    CHECK(e200_fonts_face(&f, 16, 1) == NULL);
    CHECK(e200_fonts_face(NULL, 8, 0) == NULL);
    if (!r8 || !b8 || !r10) return;
    CHECK_EQ(r8->cell_w, 4);
    CHECK_EQ(r8->cell_h, 8);
    CHECK_EQ(r8->bpp, 2);
    CHECK_EQ(b8->weight, 1);
    CHECK_EQ(r10->cell_w, 5);

    /* Widths come from the file; what it lacks falls back as for bitmaps. */
    CHECK_EQ(e200_font_cells(r8, 'A'), 1);
    CHECK_EQ(e200_font_cells(r8, 0x3042), 2);
    CHECK_EQ(e200_font_cells(r8, 'Z'), 1);
    CHECK_EQ(e200_font_cells(r8, 0x6F22), 2);
    CHECK_EQ(e200_font_cells(r8, '\n'), 0);
    int cells = 0, stride = 0;
    /* Not a bitmap font, and no smoothed glyph from a bitmap one. */
    CHECK(e200_font_glyph(r8, 'A', &cells, &stride) == NULL);
    CHECK(e200_font_glyph2(&e200_font_shinonome16, 'A', &cells, &stride) == NULL);
    CHECK(e200_font_glyph2(r8, 'Z', &cells, &stride) == NULL);
    CHECK(e200_font_glyph2(r8, 0x1F600, &cells, &stride) == NULL);
    CHECK(e200_font_glyph2(NULL, 'A', &cells, &stride) == NULL);
    e200_fonts_free(&f);
    CHECK_EQ(f.count, 0);
    e200_fonts_free(&f);
}

/* The notice Help shows: the file's, ended by the 0 byte after it, and
 * none from a file without that byte (made before step E11f). */
static void test_notice(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 0), 0);
    CHECK(f.notice_z);
    CHECK(strncmp(f.notice, "A test font", 11) == 0);
    e200_font_use(NULL);
    CHECK(e200_font_notice() == NULL);
    e200_font_use(&f);
    CHECK(e200_font_notice() == f.notice);
    CHECK_EQ(strlen(e200_font_notice()), f.notice_len);
    e200_font_use(NULL);
    e200_fonts_free(&f);

    uint8_t *b = malloc(file_len);
    CHECK(b != NULL);
    if (!b) return;
    memcpy(b, file, file_len);
    const uint32_t noff = (uint32_t)b[16] | (uint32_t)b[17] << 8 | (uint32_t)b[18] << 16 |
                          (uint32_t)b[19] << 24;
    const uint32_t nlen = (uint32_t)b[20] | (uint32_t)b[21] << 8 | (uint32_t)b[22] << 16 |
                          (uint32_t)b[23] << 24;
    b[noff + nlen] = '.';
    CHECK_EQ(e200_fonts_load(&f, b, file_len, 0, 0), 0);
    CHECK(!f.notice_z);
    e200_font_use(&f);
    CHECK(e200_font_notice() == NULL);
    e200_font_use(NULL);
    e200_fonts_free(&f);
    free(b);
}

/* The sizes on offer: the bitmap fonts' up to 16 dots, the fonts file's
 * above, and its 16 when Setup asks for it. */
static void test_sizes(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 0), 0);
    int px[E200_FONT_SIZES_MAX];
    e200_font_use(NULL);
    e200_font_set_smooth16(false);
    CHECK_EQ(e200_font_sizes(px, E200_FONT_SIZES_MAX), 5);
    CHECK(px[0] == 16 && px[1] == 14 && px[2] == 12 && px[3] == 10 && px[4] == 8);
    CHECK(e200_font_by_px(20) == NULL);
    CHECK(e200_font_smooth(20) == NULL);

    e200_font_use(&f);
    const e200_font *r16 = e200_fonts_face(&f, 16, 0), *r20 = e200_fonts_face(&f, 20, 0);
    CHECK(r16 && r20);
    CHECK_EQ(e200_font_sizes(px, E200_FONT_SIZES_MAX), 6);
    CHECK(px[0] == 16 && px[4] == 8 && px[5] == 20);
    CHECK_EQ(e200_font_sizes(px, 2), 2);
    CHECK(e200_font_by_px(20) == r20);
    CHECK(e200_font_by_px(24) == NULL);
    /* The file's smaller faces are not offered: the bitmap fonts are. */
    CHECK(e200_font_by_px(8) == &e200_font_misaki8);
    CHECK(e200_font_by_px(10) == &e200_font_mplus10);
    /* Bold first at 16 and below, Regular where there is no Bold; above
     * 16 Regular first. */
    CHECK(e200_font_smooth(8) == e200_fonts_face(&f, 8, 1));
    CHECK(e200_font_smooth(16) == r16);
    CHECK(e200_font_by_px(20) == r20);
    /* Bold first everywhere (the bench's weight comparison), Regular where
     * there is no Bold. */
    e200_font_set_bold_first(true);
    CHECK(e200_font_bold_first());
    CHECK(e200_font_smooth(8) == e200_fonts_face(&f, 8, 1));
    CHECK(e200_font_by_px(20) == r20);
    e200_font_set_bold_first(false);
    CHECK(e200_font_by_px(16) == &e200_font_shinonome16);
    e200_font_set_smooth16(true);
    CHECK(e200_font_smooth16());
    CHECK(e200_font_by_px(16) == r16);
    e200_font_set_smooth16(false);
    CHECK(e200_font_by_px(16) == &e200_font_shinonome16);

    e200_fonts only_bold = f;
    only_bold.count = 0;
    for (int i = 0; i < f.count; i++)
        if (f.face[i].weight == 1) only_bold.face[only_bold.count++] = f.face[i];
    e200_font_use(&only_bold);
    CHECK(e200_font_smooth(8) == &only_bold.face[0]);
    CHECK(e200_font_by_px(20) == NULL);
    /* An empty file offers nothing. */
    only_bold.count = 0;
    e200_font_use(&only_bold);
    CHECK_EQ(e200_font_sizes(px, E200_FONT_SIZES_MAX), 5);
    e200_font_use(NULL);
    e200_fonts_free(&f);
}

/* Every glyph of every face unpacks to the levels its source has. */
static void check_glyphs(const e200_fonts *f)
{
    for (int i = 0; i < src_faces; i++) {
        const src_face *s = &src[i];
        const e200_font *font = e200_fonts_face(f, s->h, s->weight);
        CHECK(font != NULL);
        if (!font) continue;
        for (int k = 0; k < s->n; k++) {
            const src_glyph *g = &s->g[k];
            int cells = 0, stride = 0;
            const uint8_t *rows = e200_font_glyph2(font, g->cp, &cells, &stride);
            CHECK(rows != NULL);
            if (!rows) continue;
            CHECK_EQ(cells, g->cells);
            CHECK_EQ(stride, (cells * s->w * 2 + 7) / 8);
            int bad = 0;
            for (int y = 0; y < s->h; y++)
                for (int x = 0; x < cells * s->w; x++)
                    bad += level_at(rows + (size_t)y * (size_t)stride, x) != g->level[y][x];
            if (bad) fprintf(stderr, "glyph U+%04X of face %d: %d pixels differ\n", g->cp, i, bad);
            CHECK_EQ(bad, 0);
        }
    }
}

static void test_glyphs(void)
{
    CHECK_EQ(src_faces, 5);
    CHECK(src[0].n > 4); /* more than a cache set holds */
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 0), 0);
    check_glyphs(&f);
    check_glyphs(&f); /* again, from the cache */
    e200_fonts_free(&f);
}

/* A cache of one set of four slots, against a face of seven glyphs: each
 * glyph comes back right however often the others have pushed it out. */
static void test_cache(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 1), 0);
    const e200_font *r8 = e200_fonts_face(&f, 8, 0);
    CHECK(r8 != NULL);
    if (!r8) return;
    const src_face *s = &src[0];
    unsigned seed = 1;
    int bad = 0;
    for (int n = 0; n < 500; n++) {
        seed = seed * 1103515245u + 12345u;
        const src_glyph *g = &s->g[(seed >> 16) % (unsigned)s->n];
        int cells = 0, stride = 0;
        const uint8_t *rows = e200_font_glyph2(r8, g->cp, &cells, &stride);
        if (!rows) {
            bad++;
            continue;
        }
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < cells * s->w; x++)
                bad += level_at(rows + (size_t)y * (size_t)stride, x) != g->level[y][x];
    }
    CHECK_EQ(bad, 0);
    /* The same rows for a glyph asked twice in a row. */
    int c = 0, st = 0;
    const uint8_t *a = e200_font_glyph2(r8, 'A', &c, &st);
    CHECK(a == e200_font_glyph2(r8, 'A', &c, &st));
    e200_fonts_free(&f);
}

static void test_refused(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, NULL, file_len, 0, 0), -1);
    CHECK_EQ(e200_fonts_load(NULL, file, file_len, 0, 0), -1);
    CHECK_EQ(e200_fonts_load(&f, file, 31, 0, 0), -1);
    CHECK_EQ(e200_fonts_load(&f, file, file_len - 4, 0, 0), -1); /* size */
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 0), 0);
    e200_fonts_free(&f);

    /* Not on a 4-byte boundary. */
    uint8_t *odd = malloc(file_len + 1);
    memcpy(odd + 1, file, file_len);
    CHECK_EQ(e200_fonts_load(&f, odd + 1, file_len, 0, 0), -1);
    free(odd);

    /* A changed byte the CRC catches, and only with the check asked for. */
    uint8_t *b = copy();
    b[file_len - 1] ^= 0x40u;
    CHECK_EQ(e200_fonts_load(&f, b, file_len, E200_FONTS_CHECK_CRC, 0), -1);
    CHECK_EQ(e200_fonts_load(&f, b, file_len, 0, 0), 0);
    e200_fonts_free(&f);
    free(b);

    struct {
        const char *what;
        int face, at, size; /* face -1: the header */
        uint32_t value;
    } cases[] = {
        {"magic", -1, 0, 1, 'X'},
        {"version", -1, 4, 2, 2},
        {"no faces", -1, 6, 2, 0},
        {"too many faces", -1, 6, 2, E200_FONTS_MAX + 1},
        {"notice outside", -1, 16, 4, 0xFFFFFF00u},
        {"notice too long", -1, 20, 4, 0x7FFFFFFFu},
        {"records outside", -1, 24, 4, 0x7FFFFFF0u},
        {"records misaligned", -1, 24, 4, 34},
        {"cell width 0", 0, 0, 1, 0},
        {"cell height 0", 0, 1, 1, 0},
        {"cell too large", 1, 1, 1, 200},
        {"weight", 0, 2, 1, 2},
        {"1 bit", 0, 3, 1, 1},
        {"coding", 2, 4, 1, 0},
        {"no glyphs", 1, 8, 4, 0},
        {"too many glyphs", 0, 8, 4, 0x20000u},
        {"half outside", 0, 16, 4, 0x7FFFFFF0u},
        {"full misaligned", 0, 20, 4, 33},
        {"index misaligned", 2, 24, 4, 34},
        {"index outside", 2, 24, 4, 0x7FFFFFF0u},
        {"data outside", 1, 28, 4, 0x7FFFFFF0u},
        {"data length", 0, 32, 4, 5},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        b = copy();
        uint8_t *p = (cases[i].face < 0 ? b : record(b, cases[i].face)) + cases[i].at;
        for (int k = 0; k < cases[i].size; k++) p[k] = (uint8_t)(cases[i].value >> (8 * k));
        bool r = refused(b, file_len);
        if (!r) fprintf(stderr, "not refused: %s\n", cases[i].what);
        CHECK(r);
        free(b);
    }

    /* Code points out of order, and an index that goes back. */
    b = copy();
    uint8_t *r0 = record(b, 0), *cp = b + rd32(r0 + 16);
    uint8_t t[2] = {cp[0], cp[1]};
    memcpy(cp, cp + 2, 2);
    memcpy(cp + 2, t, 2);
    CHECK(refused(b, file_len));
    free(b);
    b = copy();
    r0 = record(b, 0);
    uint8_t *ix = b + rd32(r0 + 24);
    wr32(ix + 8, rd32(ix + 4) - 1);
    CHECK(refused(b, file_len));
    free(b);
    b = copy();
    r0 = record(b, 0);
    ix = b + rd32(r0 + 24);
    wr32(ix, 1);
    CHECK(refused(b, file_len));
    free(b);
}

/* Draw every glyph of every face of a font file, in every attribute. */
static void draw_all(const e200_fonts *f, e200_fb *fb)
{
    for (int i = 0; i < f->count; i++) {
        e200_grid g;
        if (e200_grid_init(&g, fb, &f->face[i]) != 0 || g.rows == 0 || g.cols == 0) continue;
        const char *text = "ABCDg\xe3\x81\x82\xe6\x97\xa5\xe6\xbc\xa2Z";
        for (unsigned a = 0; a < 0x20u; a += 3) e200_grid_put(&g, 0, (int)(a / 3) % g.rows, text, -1, a);
    }
}

/* Broken glyph data that the structure's checks let through: a glyph that
 * does not unpack is drawn as a missing character, and random changes to
 * the file are either refused or drawn without reading outside it (which
 * the sanitizers would report). */
static void test_broken_data(void)
{
    static uint8_t storage[E200_FB_BYTES(64, 32)];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 64, 32), 0);

    uint8_t *b = copy();
    uint8_t *r0 = record(b, 0);
    uint8_t *data = b + rd32(r0 + 28);
    memset(data, 0xFF, rd32(r0 + 32));
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, b, file_len, 0, 0), 0);
    const e200_font *r8 = e200_fonts_face(&f, 8, 0);
    int cells = 0, stride = 0;
    CHECK(r8 && e200_font_glyph2(r8, 'A', &cells, &stride) == NULL);
    e200_grid g;
    CHECK_EQ(e200_grid_init(&g, &fb, r8), 0);
    CHECK_EQ(e200_grid_put(&g, 0, 0, "A\xe3\x81\x82", -1, 0), 3);
    /* The missing character's box: its frame, at (1, 2) in the cell. */
    CHECK_EQ(e200_fb_get_shade(&fb, g.origin_x + 1, g.origin_y + 2), E200_SHADE_K);
    CHECK_EQ(e200_fb_get_shade(&fb, g.origin_x + 4 + 1, g.origin_y + 2), E200_SHADE_K);
    e200_fonts_free(&f);
    free(b);

    unsigned seed = 7;
    int loaded = 0;
    for (int n = 0; n < 3000; n++) {
        b = copy();
        int changes = 1 + n % 4;
        for (int k = 0; k < changes; k++) {
            seed = seed * 1103515245u + 12345u;
            size_t at = 32 + (seed >> 8) % (file_len - 32);
            seed = seed * 1103515245u + 12345u;
            b[at] = (uint8_t)(n & 1 ? b[at] ^ (1u << ((seed >> 16) & 7)) : seed >> 16);
        }
        if (e200_fonts_load(&f, b, file_len, 0, 0) == 0) {
            loaded++;
            draw_all(&f, &fb);
            e200_fonts_free(&f);
        }
        free(b);
    }
    CHECK(loaded > 0);
}

static void test_level_colors(void)
{
    static const e200_color k = E200_BLACK, d = E200_DARK, l = E200_LIGHT, w = E200_WHITE;
    static const struct {
        e200_color fg, bg, want[4];
    } cases[] = {
        {k, w, {w, l, d, k}}, /* black on white */
        {d, w, {w, l, l, d}}, /* dimmed */
        {w, k, {k, d, l, w}}, /* inverse */
        {l, k, {k, d, d, l}}, /* dimmed inverse */
        {k, l, {l, d, d, k}}, /* on the selection */
        {k, k, {k, k, k, k}},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        for (int lv = 0; lv < 4; lv++) CHECK_EQ(e200_level_color(cases[i].fg, cases[i].bg, lv), cases[i].want[lv]);
    /* Other colours blend by thirds. */
    CHECK_EQ(e200_level_color(0xFF0000u, 0xFFFFFFu, 1), 0xFFAAAAu);
    CHECK_EQ(e200_level_color(0xFF0000u, 0xFFFFFFu, 2), 0xFF5555u);
    CHECK_EQ(e200_level_color(0x0000FFu, 0x000000u, 1), 0x000055u);
    CHECK_EQ(e200_level_color(0x0000FFu, 0x000000u, 3), 0x0000FFu);
}

/* A 2-bit source of 6 x 2 pixels: levels 0 1 2 3 0 2, then 3 0 0 1 0 0. */
static const uint8_t ramp[2][2] = {{0x1B, 0x20}, {0xC1, 0x00}};

static void test_blit2(void)
{
    static uint8_t s2[E200_FB_BYTES_GREY2(16, 4)];
    static uint16_t s565[16 * 4];
    e200_fb fb, rgb;
    CHECK_EQ(e200_fb_init_format(&fb, E200_FB_FORMAT_GREY2, s2, sizeof s2, 16, 4), 0);
    CHECK_EQ(e200_fb_init_format(&rgb, E200_FB_FORMAT_RGB565, (uint8_t *)s565, sizeof s565, 16, 4),
             0);
    e200_fb *both[2] = {&fb, &rgb};
    for (int i = 0; i < 2; i++) {
        e200_fb *t = both[i];
        e200_fb_clear(t);
        (void)e200_fb_take_dirty(t);
        e200_fb_blit2(t, 1, 0, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, 0);
        static const int row0[6] = {0, 1, 2, 3, 0, 2}, row1[6] = {3, 0, 0, 1, 0, 0};
        for (int x = 0; x < 6; x++) {
            CHECK_EQ(e200_fb_get_shade(t, 1 + x, 0), row0[x]);
            CHECK_EQ(e200_fb_get_shade(t, 1 + x, 1), row1[x]);
        }
        e200_rect dirty = e200_fb_take_dirty(t);
        CHECK(dirty.x == 1 && dirty.y == 0 && dirty.w == 6 && dirty.h == 2);

        /* Bold: each pixel the larger of itself and its left neighbour. */
        e200_fb_blit2(t, 1, 0, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, E200_BLIT_BOLD);
        static const int bold0[6] = {0, 1, 2, 3, 3, 2}, bold1[6] = {3, 3, 0, 1, 1, 0};
        for (int x = 0; x < 6; x++) {
            CHECK_EQ(e200_fb_get_shade(t, 1 + x, 0), bold0[x]);
            CHECK_EQ(e200_fb_get_shade(t, 1 + x, 1), bold1[x]);
        }

        /* Inverse and the selection's light grey. */
        e200_fb_blit2(t, 1, 2, &ramp[0][0], 6, 2, 2, E200_WHITE, E200_BLACK, 0);
        static const int inv0[6] = {3, 2, 1, 0, 3, 1};
        for (int x = 0; x < 6; x++) CHECK_EQ(e200_fb_get_shade(t, 1 + x, 2), inv0[x]);
        e200_fb_blit2(t, 8, 2, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_LIGHT, 0);
        static const int sel0[6] = {1, 2, 2, 3, 1, 2};
        for (int x = 0; x < 6; x++) CHECK_EQ(e200_fb_get_shade(t, 8 + x, 2), sel0[x]);

        /* Clipped on the left, bold taking the hidden neighbour; on the
         * right; above and below. */
        e200_fb_clear(t);
        e200_fb_blit2(t, -4, 0, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, E200_BLIT_BOLD);
        CHECK_EQ(e200_fb_get_shade(t, 0, 0), 3);
        CHECK_EQ(e200_fb_get_shade(t, 1, 0), 2);
        CHECK_EQ(e200_fb_get_shade(t, 0, 1), 1);
        CHECK_EQ(e200_fb_get_shade(t, 2, 0), 0);
        e200_fb_blit2(t, 13, -1, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, 0);
        CHECK_EQ(e200_fb_get_shade(t, 13, 0), 3);
        CHECK_EQ(e200_fb_get_shade(t, 14, 0), 0);
        CHECK_EQ(e200_fb_get_shade(t, 15, 0), 0);
        e200_fb_blit2(t, 2, 3, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, 0);
        CHECK_EQ(e200_fb_get_shade(t, 5, 3), 3);
        e200_fb_blit2(t, 40, 40, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, 0);
        e200_fb_blit2(t, -40, -40, &ramp[0][0], 6, 2, 2, E200_BLACK, E200_WHITE, 0);
        e200_fb_blit2(t, 0, 0, NULL, 6, 2, 2, E200_BLACK, E200_WHITE, 0);
    }
    /* A colour blends in RGB565 and takes its nearest shade in 2-bit. */
    e200_fb_blit2(&rgb, 0, 0, &ramp[0][0], 6, 2, 2, 0xFF0000u, 0xFFFFFFu, 0);
    e200_color c = e200_fb_get_pixel(&rgb, 1, 0); /* 0xFFAAAA in 5-6-5 bits */
    CHECK_EQ(c >> 16, 0xFF);
    CHECK(abs((int)((c >> 8) & 0xFFu) - 0xAA) <= 4 && abs((int)(c & 0xFFu) - 0xAA) <= 4);
}

/* Pixels whose shade differs between two framebuffers. */
static long shade_diff(const e200_fb *a, const e200_fb *b)
{
    long n = 0;
    for (int y = 0; y < a->height; y++)
        for (int x = 0; x < a->width; x++) n += e200_fb_get_shade(a, x, y) != e200_fb_get_shade(b, x, y);
    return n;
}

/* A screen of the face px high in the grid's attributes, both formats. */
static void draw_screen(e200_fb *fb, const e200_font *font)
{
    e200_fb_clear(fb);
    e200_grid g;
    if (e200_grid_init(&g, fb, font) != 0) return;
    const char *text = "ABCDg\xe3\x81\x82\xe6\x97\xa5\xe6\xbc\xa2Z";
    static const unsigned attrs[] = {
        E200_ATTR_NORMAL, E200_ATTR_INVERSE, E200_ATTR_SHADED, E200_ATTR_BOLD,
        E200_ATTR_UNDERLINE, E200_ATTR_DIM | E200_ATTR_INVERSE, E200_ATTR_BOLD | E200_ATTR_SHADED,
    };
    for (int i = 0; i < (int)(sizeof attrs / sizeof attrs[0]) && i < g.rows; i++)
        e200_grid_put(&g, 0, i, text, -1, attrs[i]);
    /* A full-width character with one cell left is not split. */
    if (g.rows > 7) e200_grid_put(&g, g.cols - 1, 7, "\xe3\x81\x82", -1, 0);
}

static void test_grid_golden(void)
{
    e200_fonts f;
    CHECK_EQ(e200_fonts_load(&f, file, file_len, 0, 0), 0);
    static const struct {
        int px, weight;
        const char *name;
    } screens[] = {{8, 0, "font2_4x8"}, {8, 1, "font2_4x8_bold"}, {10, 0, "font2_5x10"}};
    int update = getenv("E200_UPDATE_GOLDEN") != NULL;
    enum { W = 64, H = 84 };
    static uint8_t s2[E200_FB_BYTES_GREY2(W, H)];
    static uint16_t s565[W * H];
    static uint8_t actual[W * H * 3];
    for (size_t i = 0; i < sizeof screens / sizeof screens[0]; i++) {
        const e200_font *font = e200_fonts_face(&f, screens[i].px, screens[i].weight);
        CHECK(font != NULL);
        if (!font) continue;
        e200_fb fb, rgb;
        CHECK_EQ(e200_fb_init_format(&fb, E200_FB_FORMAT_GREY2, s2, sizeof s2, W, H), 0);
        CHECK_EQ(e200_fb_init_format(&rgb, E200_FB_FORMAT_RGB565, (uint8_t *)s565, sizeof s565, W, H), 0);
        draw_screen(&fb, font);
        draw_screen(&rgb, font);
        long mixed = shade_diff(&fb, &rgb);
        if (mixed) fprintf(stderr, "FAIL %s: %ld pixels of another shade in RGB565\n", screens[i].name, mixed);
        CHECK_EQ(mixed, 0);

        char golden[512], out[128];
        snprintf(golden, sizeof golden, "%s/%s.png", E200_GOLDEN_DIR, screens[i].name);
        snprintf(out, sizeof out, "%s.actual.png", screens[i].name);
        if (update) {
            CHECK_EQ(e200_png_write(&fb, golden), 0);
            printf("updated %s\n", golden);
            continue;
        }
        int gw = 0, gh = 0;
        uint8_t *expected = NULL;
        check_count++;
        if (e200_png_read_rgb(golden, &gw, &gh, &expected) != 0) {
            check_failures++;
            fprintf(stderr, "FAIL %s: no reference image at %s\n", screens[i].name, golden);
            e200_png_write(&fb, out);
            continue;
        }
        e200_png_fb_rgb(&fb, actual);
        long differ = 0;
        if (gw == W && gh == H)
            for (size_t k = 0; k < (size_t)W * H; k++) differ += memcmp(expected + 3 * k, actual + 3 * k, 3) != 0;
        free(expected);
        if (gw != W || gh != H || differ) {
            check_failures++;
            e200_png_write(&fb, out);
            fprintf(stderr, "FAIL %s: %ld pixels differ from %s; actual output written to %s\n",
                    screens[i].name, differ, golden, out);
        }
    }
    e200_fonts_free(&f);
}

int main(void)
{
    read_source();
    read_file();
    if (!file) return check_report("test_font2");
    test_load();
    test_notice();
    test_sizes();
    test_glyphs();
    test_cache();
    test_refused();
    test_broken_data();
    test_level_colors();
    test_blit2();
    test_grid_golden();
    free(file);
    return check_report("test_font2");
}
