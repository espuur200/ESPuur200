/* Menu bar and pull-down menus. See menu.h. */
#include "e200/menu.h"

#include <string.h>

#define CHECK_MARK "\xE2\x88\x9A" /* √: the fonts have no ✓; two cells */
#define MARK_CELLS 2
#define LABEL_MAX 64

/* ---- Tables -------------------------------------------------------------- */

static unsigned flags_of(const e200_menu_bar *bar, int cmd)
{
    return bar->flags ? bar->flags(bar->ctx, cmd) : 0u;
}

static uint32_t lower(uint32_t c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* The letter after '&', in lower case, or 0. */
uint32_t e200_label_letter(const char *label)
{
    const char *a = label ? strchr(label, '&') : NULL;
    return a && a[1] ? lower((unsigned char)a[1]) : 0;
}

/* The label without its '&'; *at is the byte offset of the letter, or -1. */
static void strip(const char *label, char *out, size_t cap, int *at)
{
    size_t n = 0;
    *at = -1;
    for (const char *p = label; *p && n + 1 < cap; p++) {
        if (*p == '&' && p[1] && *at < 0) {
            *at = (int)n;
            continue;
        }
        out[n++] = *p;
    }
    out[n] = '\0';
}

static bool selectable(const e200_menu_bar *bar, const e200_menu_item *it)
{
    return it->label && !(flags_of(bar, it->cmd) & E200_MENU_DISABLED);
}

/* From item `from`, step by `dir` (+1 or -1) to the next item that can be
 * chosen, wrapping; `from` itself counts when `dir` is 0. Returns -1 if
 * there is none. */
static int step(const e200_menu_bar *bar, const e200_menu *m, int from, int dir)
{
    if (m->count <= 0) return -1;
    int i = from;
    for (int n = 0; n < m->count; n++) {
        if (n > 0 || dir != 0) i = (i + (dir < 0 ? -1 : 1) + m->count) % m->count;
        if (selectable(bar, &m->items[i])) return i;
        if (dir == 0) dir = 1;
    }
    return -1;
}

/* ---- Keys ---------------------------------------------------------------- */

void e200_menu_open(e200_menu_state *s)
{
    s->open = true;
    s->down = false;
    s->menu = 0;
    s->item = -1;
}

static void close_all(e200_menu_state *s)
{
    s->open = false;
    s->down = false;
}

static void drop(const e200_menu_bar *bar, e200_menu_state *s)
{
    s->down = true;
    s->item = step(bar, &bar->menus[s->menu], 0, 0);
}

/* Choose `cmd` unless it cannot be chosen now. */
static int choose(const e200_menu_bar *bar, e200_menu_state *s, int cmd)
{
    if (flags_of(bar, cmd) & E200_MENU_DISABLED) return 0;
    close_all(s);
    return cmd;
}

static int title_with(const e200_menu_bar *bar, uint32_t c)
{
    for (int i = 0; i < bar->count; i++)
        if (e200_label_letter(bar->menus[i].title) == c) return i;
    return -1;
}

bool e200_menu_open_letter(const e200_menu_bar *bar, e200_menu_state *s, uint32_t ch)
{
    int i = title_with(bar, lower(ch));
    if (i < 0 || bar->menus[i].count == 0) return false;
    e200_menu_open(s);
    s->menu = i;
    drop(bar, s);
    return true;
}

/* Where a touch can land, as the last draws left them. */
typedef struct {
    e200_rect r;
    int menu, item; /* item -1: the title */
} touch_target;
static touch_target targets[64];
static int ntargets;

void e200_menu_frame(void)
{
    ntargets = 0;
}

int e200_menu_touch_targets(void)
{
    return ntargets;
}

static void add_target(e200_rect r, int menu, int item)
{
    if (ntargets < (int)(sizeof targets / sizeof targets[0]))
        targets[ntargets++] = (touch_target){r, menu, item};
}

/* A finger lands lower than the bar's row, so the top rows count as the bar:
 * a title by its columns alone, and a tap between titles is not a miss. */
#define BAR_TOUCH_Y 30

static int touched(const e200_key_event *ev, bool *on_bar)
{
    int px = (int)(ev->ch & 0xFFFFu), py = (int)(ev->ch >> 16);
    *on_bar = py < BAR_TOUCH_Y;
    for (int i = ntargets - 1; i >= 0; i--) {   /* items, drawn last, first */
        const e200_rect *r = &targets[i].r;
        bool in_x = px >= r->x && px < r->x + r->w;
        if (*on_bar ? targets[i].item < 0 && in_x : in_x && py >= r->y && py < r->y + r->h) return i;
    }
    return -1;
}

int e200_menu_key(const e200_menu_bar *bar, e200_menu_state *s, const e200_key_event *ev)
{
    if (!s->open || bar->count <= 0) return 0;
    const e200_menu *m = &bar->menus[s->menu];
    bool chord = (ev->mods & E200_MOD_CTRL) != 0;
    switch (ev->key) {
    case E200_KEY_MENU:
        close_all(s);
        return 0;
    case E200_KEY_POINTER: {
        bool on_bar;
        int t = touched(ev, &on_bar);
        if (t < 0) {
            if (!on_bar) close_all(s);
            return 0;
        }
        const touch_target *hit = &targets[t];
        s->menu = hit->menu;
        if (hit->item < 0) {
            if (bar->menus[hit->menu].count == 0) return choose(bar, s, bar->menus[hit->menu].cmd);
            drop(bar, s);
            return 0;
        }
        const e200_menu_item *it = &bar->menus[hit->menu].items[hit->item];
        if (!selectable(bar, it)) return 0;
        return choose(bar, s, it->cmd);
    }
    case E200_KEY_ESC:
    case E200_KEY_F9:
        if (s->down)
            s->down = false;
        else
            close_all(s);
        return 0;
    case E200_KEY_LEFT:
    case E200_KEY_RIGHT:
        s->menu = (s->menu + (ev->key == E200_KEY_LEFT ? bar->count - 1 : 1)) % bar->count;
        if (s->down) drop(bar, s);
        return 0;
    case E200_KEY_DOWN:
        if (!s->down)
            drop(bar, s);
        else if (s->item >= 0)
            s->item = step(bar, m, s->item, 1);
        return 0;
    case E200_KEY_UP:
        if (s->down && s->item >= 0) s->item = step(bar, m, s->item, -1);
        return 0;
    case E200_KEY_HOME:
    case E200_KEY_END:
        if (s->down && m->count > 0)
            s->item = ev->key == E200_KEY_HOME ? step(bar, m, 0, 0)
                                                : step(bar, m, 0, -1);
        return 0;
    case E200_KEY_ENTER:
    case E200_KEY_F10:
        if (chord) return 0;
        if (m->count == 0) return choose(bar, s, m->cmd);
        if (!s->down) {
            drop(bar, s);
            return 0;
        }
        return s->item >= 0 ? choose(bar, s, m->items[s->item].cmd) : 0;
    case E200_KEY_CHAR: {
        if (chord) return 0;
        uint32_t c = lower(ev->ch);
        if (s->down && m->count > 0) {
            for (int i = 0; i < m->count; i++)
                if (e200_label_letter(m->items[i].label) == c && selectable(bar, &m->items[i]))
                    return choose(bar, s, m->items[i].cmd);
            return 0;
        }
        int t = title_with(bar, c);
        if (t < 0) return 0;
        s->menu = t;
        if (bar->menus[t].count == 0) return choose(bar, s, bar->menus[t].cmd);
        drop(bar, s);
        return 0;
    }
    default:
        return 0;
    }
}

/* ---- Drawing ------------------------------------------------------------- */

/* Draw a label at (col, row), its letter underlined. Returns its cells. */
int e200_label_put(const e200_grid *g, int col, int row, const char *label, int max,
                   unsigned attrs)
{
    char text[LABEL_MAX];
    int at;
    strip(label, text, sizeof text, &at);
    int used = e200_grid_put(g, col, row, text, max, attrs);
    if (at >= 0) {
        char before[LABEL_MAX];
        memcpy(before, text, (size_t)at);
        before[at] = '\0';
        int x = e200_text_cells(g->font, before);
        /* The letter alone, drawn again with the line under it. */
        const char *p = text + at;
        size_t n = 1;
        while (p[n] && ((unsigned char)p[n] & 0xC0u) == 0x80u) n++;
        char one[8];
        if (n < sizeof one && x < used) {
            memcpy(one, p, n);
            one[n] = '\0';
            e200_grid_put(g, col + x, row, one, used - x, attrs | E200_ATTR_UNDERLINE);
        }
    }
    return used;
}

int e200_label_cells(const e200_font *font, const char *label)
{
    char text[LABEL_MAX];
    int at;
    strip(label, text, sizeof text, &at);
    return e200_text_cells(font, text);
}

/* Where each title starts on the bar, and how wide its highlight is.
 * Titles are padded with a cell on each side when they all fit that way,
 * else set one cell apart; if they still do not fit, the bar starts at a
 * later title so that the chosen one shows. Returns the first title
 * drawn. */
static int bar_layout(const e200_menu_bar *bar, const e200_grid *g, int chosen, int *x, int *w,
                      bool *padded_out)
{
    int total = 0;
    for (int i = 0; i < bar->count; i++) total += e200_label_cells(g->font, bar->menus[i].title) + 2;
    bool padded = total <= g->cols;
    *padded_out = padded;
    int first = 0;
    for (;;) {
        int col = 0;
        for (int i = 0; i < bar->count; i++) {
            int tw = e200_label_cells(g->font, bar->menus[i].title) + (padded ? 2 : 0);
            x[i] = i < first ? -1 : col;
            w[i] = tw;
            if (i >= first) col += tw + (padded ? 0 : 1);
        }
        if (first >= chosen || x[chosen] + w[chosen] <= g->cols) return first;
        first++;
    }
}

void e200_box_draw(const e200_grid *g, int col, int row, int w, int h, int extra_px,
                   const char *title, bool shadow)
{
    if (!g) return;
    e200_rect box = e200_grid_rect(g, col, row, w, h);
    box.h = (int16_t)(box.h + extra_px);
    if (shadow) {
        e200_rect cell = e200_grid_rect(g, 0, 0, 1, 1);
        int16_t sx = (int16_t)(cell.w / 2 > 2 ? cell.w / 2 : 2);
        e200_rect right = {(int16_t)(box.x + box.w), (int16_t)(box.y + sx), sx, box.h};
        e200_rect under = {(int16_t)(box.x + sx), (int16_t)(box.y + box.h), box.w, sx};
        e200_fb_fill_rect(g->fb, right, E200_LIGHT);
        e200_fb_fill_rect(g->fb, under, E200_LIGHT);
    }
    e200_fb_fill_rect(g->fb, box, E200_WHITE);
    e200_fb_frame_rect(g->fb, box, E200_BLACK);
    if (!title) return;
    e200_grid_fill(g, col, row, w, 1, E200_ATTR_INVERSE);
    int tw = e200_text_cells(g->font, title);
    e200_grid_put(g, col + (w - tw) / 2, row, title, w, E200_ATTR_INVERSE);
}

/* A menu's box, 2 pixels more than its rows to clear the last one's glyphs. */
static void draw_box(const e200_grid *g, int col, int row, int w, int h)
{
    e200_box_draw(g, col, row, w, h, 2, NULL, true);
}

static void draw_menu(const e200_menu_bar *bar, const e200_menu_state *s, const e200_grid *g,
                      int col, int row, int bottom)
{
    const e200_menu *m = &bar->menus[s->menu];
    if (m->count <= 0) return;
    int label_w = 0, keys_w = 0, items = 0, seps = 0;
    for (int i = 0; i < m->count; i++) {
        const e200_menu_item *it = &m->items[i];
        if (!it->label) {
            seps++;
            continue;
        }
        items++;
        int lw = e200_label_cells(g->font, it->label);
        if (lw > label_w) label_w = lw;
        int kw = it->keys ? e200_text_cells(g->font, it->keys) : 0;
        if (kw > keys_w) keys_w = kw;
    }
    int w = 1 + MARK_CELLS + label_w + (keys_w ? 2 + keys_w : 0) + 1;
    if (w > g->cols) w = g->cols;
    if (col + w > g->cols) col = g->cols - w;
    if (col < 0) col = 0;

    /* Separators take a row of their own while there is room, else they
     * become a line between two items; past that the menu scrolls. */
    if (bottom > g->rows) bottom = g->rows;
    int room = bottom - row - 1;
    if (room < 1) return;
    bool sep_rows = items + seps <= room;
    int shown = sep_rows ? items + seps : (items < room ? items : room);
    int skip = 0; /* items scrolled away above */
    if (!sep_rows && items > room && s->item >= 0) {
        int idx = 0;
        for (int i = 0; i < s->item; i++)
            if (m->items[i].label) idx++;
        if (idx >= room) skip = idx - room + 1;
    }
    draw_box(g, col, row + 1, w, shown);

    int y = row + 1, seen = 0;
    bool line_above = false;
    for (int i = 0; i < m->count && y < row + 1 + shown; i++) {
        const e200_menu_item *it = &m->items[i];
        if (!it->label) {
            if (sep_rows) {
                e200_rect r = e200_grid_rect(g, col, y, w, 1);
                e200_fb_hline(g->fb, r.x, r.y + r.h / 2, r.w, E200_BLACK);
                y++;
            } else {
                line_above = seen > skip;
            }
            continue;
        }
        if (seen++ < skip) continue;
        add_target(e200_grid_rect(g, col, y, w, 1), s->menu, i);
        unsigned f = flags_of(bar, it->cmd);
        unsigned attrs = i == s->item ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (f & E200_MENU_DISABLED) attrs |= E200_ATTR_DIM;
        e200_grid_fill(g, col, y, w, 1, attrs & E200_ATTR_INVERSE);
        if (f & E200_MENU_CHECKED) e200_grid_put(g, col + 1, y, CHECK_MARK, MARK_CELLS, attrs);
        e200_label_put(g, col + 1 + MARK_CELLS, y, it->label, w - 2 - MARK_CELLS, attrs);
        if (it->keys && keys_w) {
            int kw = e200_text_cells(g->font, it->keys);
            int kx = col + w - 1 - kw;
            if (kx > col + 1 + MARK_CELLS + e200_label_cells(g->font, it->label))
                e200_grid_put(g, kx, y, it->keys, kw, attrs);
        }
        if (line_above) {
            e200_rect r = e200_grid_rect(g, col, y, w, 1);
            e200_fb_hline(g->fb, r.x, r.y, r.w, E200_BLACK);
            line_above = false;
        }
        y++;
    }
    /* The frame again, over a chosen row that reached the edges. */
    e200_rect box = e200_grid_rect(g, col, row + 1, w, shown);
    box.h = (int16_t)(box.h + 2);
    e200_fb_frame_rect(g->fb, box, E200_BLACK);
}

void e200_menu_draw(const e200_menu_bar *bar, const e200_menu_state *s, const e200_grid *g,
                    int row, int bottom)
{
    if (!s->open || bar->count <= 0 || bar->count > 16) return;
    int x[16], w[16];
    bool padded;
    int first = bar_layout(bar, g, s->menu, x, w, &padded);

    e200_grid_fill(g, 0, row, g->cols, 1, E200_ATTR_NORMAL);
    for (int i = first; i < bar->count; i++) {
        if (x[i] < 0 || x[i] >= g->cols) break;
        unsigned attrs = i == s->menu ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        int room = g->cols - x[i];
        int tw = w[i] < room ? w[i] : room;
        e200_grid_fill(g, x[i], row, tw, 1, attrs);
        add_target(e200_grid_rect(g, x[i], row, tw, 1), i, -1);
        e200_label_put(g, x[i] + (padded ? 1 : 0), row, bar->menus[i].title,
                  tw - (padded ? 1 : 0), attrs);
    }
    e200_rect r = e200_grid_rect(g, 0, row, g->cols, 1);
    e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_BLACK);
    if (s->down) draw_menu(bar, s, g, x[s->menu], row, bottom);
}
