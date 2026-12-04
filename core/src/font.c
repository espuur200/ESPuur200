#include "e200/font.h"

const e200_font *e200_font_by_px(int px)
{
    switch (px) {
    case 8: return &e200_font_misaki8;
    case 10: return &e200_font_naga10;
    case 12: return &e200_font_shinonome12;
    case 14: return &e200_font_shinonome14;
    case 16: return &e200_font_shinonome16;
    default: return NULL;
    }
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

const uint8_t *e200_font_glyph(const e200_font *font, uint32_t cp, int *cells, int *stride)
{
    if (!font || cp > 0xFFFFu) return NULL;
    int half_stride = (font->cell_w + 7) / 8;
    int full_stride = (font->cell_w * 2 + 7) / 8;
    long i = find(font->half_cp, font->n_half, cp);
    if (i >= 0) {
        if (cells) *cells = 1;
        if (stride) *stride = half_stride;
        return font->half_bits + (size_t)i * (size_t)half_stride * font->cell_h;
    }
    i = find(font->full_cp, font->n_full, cp);
    if (i >= 0) {
        if (cells) *cells = 2;
        if (stride) *stride = full_stride;
        return font->full_bits + (size_t)i * (size_t)full_stride * font->cell_h;
    }
    return NULL;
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
    if (e200_font_glyph(font, cp, &cells, NULL)) return cells;
    return is_wide_fallback(cp) ? 2 : 1;
}
