#include "e200/font.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "inflate.h"

/* The smoothed faces in use and Setup's 16-dot choice. Set at start and
 * by Setup, read as each screen is drawn, all on the thread that draws. */
static const e200_fonts *fonts_in_use;
static bool smooth16;
static bool bold_first;

void e200_font_use(const e200_fonts *fonts)
{
    fonts_in_use = fonts && fonts->count > 0 ? fonts : NULL;
}

const char *e200_font_notice(void)
{
    return fonts_in_use && fonts_in_use->notice_z ? fonts_in_use->notice : NULL;
}

void e200_font_set_smooth16(bool on)
{
    smooth16 = on;
}

bool e200_font_smooth16(void)
{
    return smooth16;
}

void e200_font_set_bold_first(bool on)
{
    bold_first = on;
}

bool e200_font_bold_first(void)
{
    return bold_first;
}

const e200_font *e200_font_smooth(int px)
{
    /* Bold at 16 and below, Regular above (ADR-0007): the owner's choice on
     * the glass, step E11e. */
    const int first = bold_first || px <= E200_FONT_BITMAP_MAX ? 1 : 0;
    const e200_font *f = e200_fonts_face(fonts_in_use, px, first);
    return f ? f : e200_fonts_face(fonts_in_use, px, 1 - first);
}

const e200_font *e200_font_by_px(int px)
{
    switch (px) {
    case 8: return &e200_font_misaki8;
    case 10: return &e200_font_mplus10;
    case 12: return &e200_font_shinonome12;
    case 14: return &e200_font_shinonome14;
    case 16: {
        const e200_font *f = smooth16 ? e200_font_smooth(16) : NULL;
        return f ? f : &e200_font_shinonome16;
    }
    default: return px > E200_FONT_BITMAP_MAX ? e200_font_smooth(px) : NULL;
    }
}

int e200_font_sizes(int *px, int max)
{
    int n = 0;
    static const int bitmap[] = {16, 14, 12, 10, 8};
    for (size_t i = 0; i < sizeof bitmap / sizeof bitmap[0] && n < max; i++) px[n++] = bitmap[i];
    /* Then the smoothed sizes above them, smallest first. */
    for (int size = E200_FONT_BITMAP_MAX + 1; size < 256 && n < max; size++)
        if (e200_font_smooth(size)) px[n++] = size;
    return n;
}

int e200_font_next_px(int px)
{
    switch (px) {
    case 16: return 14;
    case 14: return 12;
    case 12: return 10;
    case 10: return 8;
    default: return 16;
    }
}

/* Index of cp in a sorted table, or -1. */
static long find(const uint16_t *table, uint32_t n, uint32_t cp)
{
    if (n == 0) return -1;
    /* A run of code points from the table's first (ASCII in the half-width
     * tables) is found at once; text is mostly that. */
    if (cp >= table[0] && cp - table[0] < n && table[cp - table[0]] == cp)
        return (long)(cp - table[0]);
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (table[mid] < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return (lo < n && table[lo] == cp) ? (long)lo : -1;
}

/* Where a code point's glyph is: its number in the font, the half-width
 * glyphs first, and its cells; -1 if the font lacks it. */
static long lookup(const e200_font *font, uint32_t cp, int *cells)
{
    if (!font || cp > 0xFFFFu) return -1;
    long i = find(font->half_cp, font->n_half, cp);
    if (i >= 0) {
        *cells = 1;
        return i;
    }
    i = find(font->full_cp, font->n_full, cp);
    if (i >= 0) {
        *cells = 2;
        return (long)font->n_half + i;
    }
    return -1;
}

const uint8_t *e200_font_glyph(const e200_font *font, uint32_t cp, int *cells, int *stride)
{
    int c = 0;
    long i = lookup(font, cp, &c);
    if (i < 0 || font->bpp == 2) return NULL;
    int st = (font->cell_w * c + 7) / 8;
    if (cells) *cells = c;
    if (stride) *stride = st;
    if (c == 1) return font->half_bits + (size_t)i * (size_t)st * font->cell_h;
    return font->full_bits + (size_t)(i - (long)font->n_half) * (size_t)st * font->cell_h;
}

static int is_wide_fallback(uint32_t cp)
{
    return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
           (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
           (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
           (cp >= 0x20000 && cp <= 0x3FFFD);
}

int e200_font_cells(const e200_font *font, uint32_t cp)
{
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    int cells = 0;
    if (lookup(font, cp, &cells) >= 0) return cells;
    return is_wide_fallback(cp) ? 2 : 1;
}

/* ---- Smoothed fonts ---------------------------------------------------- */

#define FILE_HEADER 32u
#define FACE_RECORD 40u
#define CODING_DEFLATE 1u
#define MAX_CELL 64u /* a sanity bound on cell sizes in a file */
#define WAYS 4u      /* a cache set's slots */
#define EMPTY 0xFFFFFFFFu

/* A face's decoded glyphs: sets of WAYS slots, each the size of a
 * full-width glyph, the least recently used of a set making room. */
struct e200_glyph_cache {
    e200_fonts_state *state;
    size_t budget;
    uint32_t sets; /* 0 until the face first draws */
    uint32_t slot_bytes;
    uint32_t tick;
    bool failed;   /* no memory for it: glyphs go through the scratch */
    uint32_t *key; /* code point in each slot, EMPTY for none */
    uint32_t *used;
    uint8_t *rows;
};

struct e200_fonts_state {
    void *inflater;
    uint8_t *scratch; /* one glyph, when a face has no cache */
    e200_glyph_cache cache[E200_FONTS_MAX];
};

static uint32_t rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* CRC-32 as zlib computes it, four bits at a time. */
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    static const uint32_t t[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u,
        0x4DB26158u, 0x5005713Cu, 0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
        0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        c = (c >> 4) ^ t[c & 15u];
        c = (c >> 4) ^ t[c & 15u];
    }
    return c ^ 0xFFFFFFFFu;
}

static bool in_file(uint64_t off, uint64_t n, size_t len)
{
    return off <= len && n <= len - off;
}

static int row_bytes2(int px)
{
    return (px * 2 + 7) / 8;
}

/* One face's record checked and turned into a font pointing into the
 * file. Returns 0 or -1. */
static int read_face(const uint8_t *b, size_t len, const uint8_t *r, e200_font *f)
{
    unsigned cw = r[0], ch = r[1], weight = r[2], bpp = r[3], coding = r[4];
    if (cw == 0 || ch == 0 || cw > MAX_CELL || ch > MAX_CELL || weight > 1 || bpp != 2 ||
        coding != CODING_DEFLATE)
        return -1;
    uint32_t nh = rd32(r + 8), nf = rd32(r + 12), ho = rd32(r + 16), fo = rd32(r + 20);
    uint32_t io = rd32(r + 24), dofs = rd32(r + 28), dlen = rd32(r + 32);
    if (nh > 0x10000u || nf > 0x10000u || nh + nf == 0) return -1;
    if ((ho & 1u) || (fo & 1u) || (io & 3u)) return -1;
    if (!in_file(ho, 2ull * nh, len) || !in_file(fo, 2ull * nf, len) ||
        !in_file(io, 4ull * (nh + nf + 1), len) || !in_file(dofs, dlen, len))
        return -1;
    const uint16_t *half = (const uint16_t *)(const void *)(b + ho);
    const uint16_t *full = (const uint16_t *)(const void *)(b + fo);
    const uint32_t *index = (const uint32_t *)(const void *)(b + io);
    for (uint32_t i = 1; i < nh; i++)
        if (half[i] <= half[i - 1]) return -1;
    for (uint32_t i = 1; i < nf; i++)
        if (full[i] <= full[i - 1]) return -1;
    if (index[0] != 0 || index[nh + nf] != dlen) return -1;
    for (uint32_t i = 0; i < nh + nf; i++)
        if (index[i + 1] < index[i]) return -1;
    *f = (e200_font){.cell_w = (uint8_t)cw,
                     .cell_h = (uint8_t)ch,
                     .n_half = nh,
                     .n_full = nf,
                     .half_cp = nh ? half : NULL,
                     .full_cp = nf ? full : NULL,
                     .bpp = 2,
                     .weight = (uint8_t)weight,
                     .index = index,
                     .data = b + dofs};
    return 0;
}

int e200_fonts_load(e200_fonts *fonts, const void *blob, size_t len, unsigned flags,
                    size_t cache_bytes)
{
    if (!fonts) return -1;
    memset(fonts, 0, sizeof *fonts);
    const uint8_t *b = blob;
    /* The tables are read in place, as the file's little-endian numbers. */
    const uint16_t one = 1;
    if (*(const uint8_t *)&one != 1) return -1;
    if (!b || len < FILE_HEADER || len > 0xFFFFFFFFu || ((uintptr_t)b & 3u)) return -1;
    if (memcmp(b, "E2SF", 4) != 0 || rd16(b + 4) != 1) return -1;
    uint32_t n = rd16(b + 6), size = rd32(b + 8), crc = rd32(b + 12);
    uint32_t noff = rd32(b + 16), nlen = rd32(b + 20), foff = rd32(b + 24);
    if (n == 0 || n > E200_FONTS_MAX || size != len) return -1;
    if (!in_file(noff, nlen, len) || (foff & 3u) || !in_file(foff, (uint64_t)FACE_RECORD * n, len))
        return -1;
    if ((flags & E200_FONTS_CHECK_CRC) && crc32_of(b + FILE_HEADER, len - FILE_HEADER) != crc)
        return -1;

    e200_fonts f = {0};
    size_t scratch = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (read_face(b, len, b + foff + FACE_RECORD * i, &f.face[i]) != 0) return -1;
        size_t need = (size_t)row_bytes2(2 * f.face[i].cell_w) * f.face[i].cell_h;
        if (need > scratch) scratch = need;
    }
    f.count = (int)n;
    f.notice = (const char *)(b + noff);
    f.notice_len = nlen;
    f.notice_z = (uint64_t)noff + nlen < len && b[noff + nlen] == 0 &&
                 !memchr(f.notice, 0, nlen);
    f.state = calloc(1, sizeof *f.state);
    if (!f.state) return -1;
    f.state->inflater = malloc(e200_inflate_state_size());
    f.state->scratch = malloc(scratch);
    if (!f.state->inflater || !f.state->scratch) {
        e200_fonts_free(&f);
        return -1;
    }
    for (int i = 0; i < f.count; i++) {
        f.state->cache[i].state = f.state;
        f.state->cache[i].budget = cache_bytes ? cache_bytes : E200_FONTS_CACHE_DEFAULT;
        f.face[i].cache = &f.state->cache[i];
    }
    *fonts = f;
    return 0;
}

void e200_fonts_free(e200_fonts *fonts)
{
    if (!fonts) return;
    if (fonts->state) {
        for (int i = 0; i < E200_FONTS_MAX; i++) free(fonts->state->cache[i].key);
        free(fonts->state->inflater);
        free(fonts->state->scratch);
        free(fonts->state);
    }
    memset(fonts, 0, sizeof *fonts);
}

const e200_font *e200_fonts_face(const e200_fonts *fonts, int px, int weight)
{
    if (!fonts) return NULL;
    for (int i = 0; i < fonts->count; i++)
        if (fonts->face[i].cell_h == px && fonts->face[i].weight == weight) return &fonts->face[i];
    return NULL;
}

/* Make a face's cache, the first time it draws: as many sets as fit in its
 * budget, at least one. Without the memory, the face draws through the
 * scratch glyph. */
static void cache_make(e200_glyph_cache *gc, const e200_font *font)
{
    uint32_t slot = (uint32_t)(row_bytes2(2 * font->cell_w) * font->cell_h);
    size_t per_set = WAYS * (2 * sizeof(uint32_t) + slot);
    size_t sets = gc->budget / per_set;
    if (sets == 0) sets = 1;
    size_t slots = sets * WAYS;
    uint8_t *block = malloc(slots * (2 * sizeof(uint32_t) + slot));
    if (!block) {
        gc->failed = true;
        return;
    }
    gc->key = (uint32_t *)(void *)block;
    gc->used = gc->key + slots;
    gc->rows = (uint8_t *)(gc->used + slots);
    for (size_t i = 0; i < slots; i++) {
        gc->key[i] = EMPTY;
        gc->used[i] = 0;
    }
    gc->slot_bytes = slot;
    gc->sets = (uint32_t)sets;
}

const uint8_t *e200_font_glyph2(const e200_font *font, uint32_t cp, int *cells, int *stride)
{
    if (!font || font->bpp != 2 || !font->cache) return NULL;
    int c = 0;
    long i = lookup(font, cp, &c);
    if (i < 0) return NULL;
    int st = row_bytes2(c * font->cell_w);
    size_t need = (size_t)st * font->cell_h;
    const uint8_t *in = font->data + font->index[i];
    size_t in_len = font->index[i + 1] - font->index[i];
    e200_glyph_cache *gc = font->cache;
    if (!gc->sets && !gc->failed) cache_make(gc, font);

    uint8_t *out;
    if (gc->sets) {
        uint32_t base = ((cp ^ (cp >> 7)) % gc->sets) * WAYS, victim = base;
        for (uint32_t w = base; w < base + WAYS; w++) {
            if (gc->key[w] == cp) {
                gc->used[w] = ++gc->tick;
                out = gc->rows + (size_t)w * gc->slot_bytes;
                goto found;
            }
            if (gc->used[w] < gc->used[victim]) victim = w;
        }
        out = gc->rows + (size_t)victim * gc->slot_bytes;
        gc->key[victim] = EMPTY;
        gc->used[victim] = 0;
        if (e200_inflate_raw(gc->state->inflater, in, in_len, out, need) != 0) return NULL;
        gc->key[victim] = cp;
        gc->used[victim] = ++gc->tick;
    } else {
        out = gc->state->scratch;
        if (e200_inflate_raw(gc->state->inflater, in, in_len, out, need) != 0) return NULL;
    }
found:
    if (cells) *cells = c;
    if (stride) *stride = st;
    return out;
}
