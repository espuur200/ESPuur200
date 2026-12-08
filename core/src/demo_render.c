#include "e200/demo.h"

#include <string.h>

#include "e200/grid.h"
#include "e200/layout.h"
#include "e200/utf8.h"

void e200_demo_state_init(e200_demo_state *st, const e200_display_profile *profile)
{
    memset(st, 0, sizeof *st);
    st->font_px = (profile && e200_font_by_px(profile->default_font_px))
                      ? profile->default_font_px
                      : 16;
}

bool e200_demo_handle_key(e200_demo_state *st, const e200_key_event *ev)
{
    st->last_key = *ev;
    st->have_last_key = true;

    switch (ev->key) {
    case E200_KEY_QUIT:
    case E200_KEY_F8:
        return false;
    case E200_KEY_F2:
        st->font_px = e200_font_next_px(st->font_px);
        break;
    case E200_KEY_ENTER:
        st->typed_len = 0;
        st->typed[0] = '\0';
        break;
    case E200_KEY_BACKSPACE:
        /* Remove one whole character: step back over continuation bytes. */
        while (st->typed_len > 0) {
            unsigned char c = (unsigned char)st->typed[--st->typed_len];
            if ((c & 0xC0u) != 0x80u) break;
        }
        st->typed[st->typed_len] = '\0';
        break;
    case E200_KEY_CHAR:
        if (ev->mods & E200_MOD_CTRL) {
            if (ev->ch == 'q' || ev->ch == 'Q') return false;
            break;
        }
        if (ev->mods & E200_MOD_ALT) break;
        {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (n > 0 && ev->ch >= 0x20 && st->typed_len + (size_t)n < sizeof st->typed) {
                memcpy(st->typed + st->typed_len, enc, (size_t)n);
                st->typed_len += (size_t)n;
                st->typed[st->typed_len] = '\0';
            }
        }
        break;
    default:
        break;
    }
    return true;
}

static void describe_key(const e200_demo_state *st, char *buf, size_t len)
{
    if (!st->have_last_key) {
        snprintf(buf, len, "Last key: (none yet)");
        return;
    }
    const e200_key_event *ev = &st->last_key;
    char mods[32] = "";
    if (ev->mods & E200_MOD_CTRL) strcat(mods, " Ctrl");
    if (ev->mods & E200_MOD_ALT) strcat(mods, " Alt");
    if (ev->mods & E200_MOD_SHIFT) strcat(mods, " Shift");
    if (ev->mods & E200_MOD_FN) strcat(mods, " Fn");
    if (ev->key == E200_KEY_CHAR) {
        char enc[5] = {0};
        int n = e200_utf8_encode(ev->ch, enc);
        if (n <= 0 || ev->ch < 0x20) enc[0] = '\0';
        snprintf(buf, len, "Last key: %s  U+%04lX%s", enc, (unsigned long)ev->ch, mods);
    } else {
        snprintf(buf, len, "Last key: %s%s", e200_key_name(ev->key), mods);
    }
}

/* One row of text that shows each attribute. Returns nothing; clips itself. */
static void draw_attr_row(const e200_grid *g, int col, int row, int width)
{
    static const struct {
        const char *text;
        unsigned attrs;
    } parts[] = {
        {"Normal", E200_ATTR_NORMAL},     {"Bold", E200_ATTR_BOLD},
        {"Dim", E200_ATTR_DIM},           {"Underline", E200_ATTR_UNDERLINE},
        {"Inverse", E200_ATTR_INVERSE},   {"太字", E200_ATTR_BOLD},
        {"下線", E200_ATTR_UNDERLINE},    {"反転", E200_ATTR_INVERSE},
    };
    int used = 0;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int w = e200_text_cells(g->font, parts[i].text);
        if (used + w > width) break;
        e200_grid_put(g, col + used, row, parts[i].text, w, parts[i].attrs);
        used += w + 2;
    }
}

static void draw_ruler(const e200_grid *g, int row)
{
    char line[512];
    int n = g->cols < (int)sizeof line - 1 ? g->cols : (int)sizeof line - 1;
    for (int i = 0; i < n; i++) {
        int c = i + 1;
        char mark = '.';
        if (c % 10 == 0)
            mark = "0123456789"[(c / 10) % 10];
        else if (c % 5 == 0)
            mark = ':';
        line[i] = mark;
    }
    line[n] = '\0';
    e200_grid_put(g, 0, row, line, g->cols, E200_ATTR_NORMAL);
}

static void draw_typed(const e200_grid *g, int row, const e200_demo_state *st)
{
    const int margin = 1;
    int avail = g->cols - 2 * margin - 2 /* prompt */ - 1 /* cursor */;
    e200_grid_fill(g, 0, row, g->cols, 1, E200_ATTR_NORMAL);
    e200_grid_put(g, margin, row, "> ", 2, E200_ATTR_BOLD);
    if (avail < 1) return;

    /* Show the tail of the text when it is longer than the line. */
    const char *p = st->typed, *end = st->typed + st->typed_len;
    int total = e200_text_cells(g->font, st->typed);
    while (total > avail && p < end) {
        uint32_t cp = e200_utf8_next(&p, end);
        total -= e200_font_cells(g->font, cp);
    }
    int used = e200_grid_put(g, margin + 2, row, p, avail, E200_ATTR_NORMAL);
    e200_grid_put(g, margin + 2 + used, row, " ", 1, E200_ATTR_INVERSE);
}

void e200_demo_render(e200_fb *fb, const e200_display_profile *profile,
                      const e200_demo_state *st)
{
    const e200_font *font = e200_font_by_px(st->font_px);
    if (!font) font = &e200_font_shinonome16;

    e200_fb_clear(fb);

    e200_grid g;
    e200_layout l;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &l)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }

    char info[32];
    snprintf(info, sizeof info, "%ux%u %d-dot", (unsigned)g.cols, (unsigned)g.rows,
             (int)font->cell_h);
    e200_status_draw(&g, &l, "ESPuur200 simulator", info);

    static const char *const labels[E200_KEYBAR_MAX_KEYS] = {
        "", "Font", "", "", "", "", "", "Quit", "", "",
    };
    e200_keybar_draw(&g, &l, labels);

    /* The last two content rows are pinned: last key, then the typed line. */
    int top = l.content.row;
    int typed_row = l.content.row + l.content.rows - 1;
    int key_row = typed_row - 1;
    const int margin = 1;
    int width = g.cols - 2 * margin;

    char panel[96];
    snprintf(panel, sizeof panel, "Panel %ux%u px%s", (unsigned)fb->width, (unsigned)fb->height,
             (profile && (profile->flags & E200_DISPLAY_SLOW_REFRESH)) ? ", slow refresh" : "");

    int row = top;
    if (row < key_row)
        e200_grid_put(&g, margin, row++, "A pocket writing tool with a real keyboard.", width,
                      E200_ATTR_NORMAL);
    if (row < key_row)
        e200_grid_put(&g, margin, row++, "手のひらサイズの、書くための道具。", width,
                      E200_ATTR_NORMAL);
    if (row < key_row)
        e200_grid_put(&g, margin, row++,
                      "日本語と English を混ぜて書ける。半角ｶﾅも表示できる。", width,
                      E200_ATTR_NORMAL);
    if (row < key_row) draw_attr_row(&g, margin, row++, width);
    if (row < key_row) e200_grid_put(&g, margin, row++, panel, width, E200_ATTR_NORMAL);
    if (row < key_row) draw_ruler(&g, row++);

    char keytext[96];
    describe_key(st, keytext, sizeof keytext);
    if (key_row >= top) e200_grid_put(&g, margin, key_row, keytext, width, E200_ATTR_NORMAL);
    draw_typed(&g, typed_row, st);
}

int e200_fb_write_pbm(const e200_fb *fb, FILE *out)
{
    if (!fb || !out) return -1;
    if (fprintf(out, "P4\n%u %u\n", (unsigned)fb->width, (unsigned)fb->height) < 0) return -1;
    /* The black-and-white view, whose bits past the right edge of each row
     * are zero, as PBM requires. */
    uint8_t row[E200_FB_MAX_DIM / 8];
    size_t n = (size_t)(fb->width + 7) / 8;
    for (int y = 0; y < fb->height; y++) {
        e200_fb_mono_row(fb, y, row);
        if (fwrite(row, 1, n, out) != n) return -1;
    }
    return 0;
}
