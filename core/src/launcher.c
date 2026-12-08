#define _POSIX_C_SOURCE 200809L /* localtime_r */
#include "e200/launcher.h"
#include "e200/datefmt.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/indicator.h"
#include "e200/layout.h"

/* Each icon's place: ITEM_COLS cells wide and at least ITEM_PX pixels, the
 * icon above its name. */
#define ITEM_COLS 10
#define ITEM_PX 48
/* How often the screen is drawn again while it shows, for the clock. */
#define REFRESH_MS 10000

void e200_launcher_init(e200_launcher *l, e200_host *host, const e200_display_profile *profile,
                        e200_launcher_status_fn status)
{
    memset(l, 0, sizeof *l);
    l->host = host;
    l->profile = *profile;
    l->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    l->per_row = 1;
    l->status = status;
    l->slot = -1;
}

void e200_launcher_set_owner(e200_launcher *l, const char *text)
{
    l->owner = text;
}

static int listed(const e200_launcher *l, int out[E200_HOST_MAX_APPS])
{
    return e200_host_listed(l->host, out);
}

/* ---- Menus ---------------------------------------------------------------- */

/* The Application Manager's menus, as far as there are commands for them. */
enum { LC_OPEN = 1, LC_CLOSE, LC_LEAVE, LC_HELP, LC_HELP_HELP };
static const e200_menu_item app_items[] = {
    {"&Open", "F5", LC_OPEN},
    {"&Close", "F6", LC_CLOSE},
    {NULL, NULL, 0},
    {"E&xit", "Esc", LC_LEAVE},
};
static const e200_menu_item help_items[] = {
    {"&Index...", "F1", LC_HELP},
    {"How to Use &Help...", NULL, LC_HELP_HELP},
};
static const e200_menu launcher_menus[] = {
    {"&Application", app_items, (int)(sizeof app_items / sizeof app_items[0]), 0},
    {"&Quit", NULL, 0, LC_LEAVE},
    {"&Help", help_items, (int)(sizeof help_items / sizeof help_items[0]), 0},
};

static e200_menu_bar launcher_bar(void)
{
    e200_menu_bar bar = {launcher_menus, (int)(sizeof launcher_menus / sizeof launcher_menus[0]),
                         NULL, NULL};
    return bar;
}

static e200_host_result run_cmd(e200_launcher *l, int cmd, const int *apps, int n)
{
    switch (cmd) {
    case LC_OPEN:
        if (n > 0) e200_host_open(l->host, apps[l->sel]);
        break;
    case LC_CLOSE:
        if (n > 0) e200_host_close(l->host, apps[l->sel]);
        break;
    case LC_LEAVE: return E200_HOST_LEAVE;
    case LC_HELP:
    case LC_HELP_HELP:
        e200_help_open(&l->help, &e200_launcher_help, cmd == LC_HELP ? NULL : "help");
        l->helping = true;
        break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- Keys ---------------------------------------------------------------- */

static e200_host_result key(void *self, const e200_key_event *ev)
{
    e200_launcher *l = self;
    int apps[E200_HOST_MAX_APPS];
    int n = listed(l, apps);
    if (l->sel >= n) l->sel = n > 0 ? n - 1 : 0;
    bool plain = !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));

    if (ev->key == E200_KEY_QUIT) return E200_HOST_EXIT; /* nothing to lose */
    if (l->helping) {
        l->helping = e200_help_key(&l->help, ev);
        return E200_HOST_STAY;
    }
    if (l->menu.open) {
        e200_menu_bar bar = launcher_bar();
        int cmd = e200_menu_key(&bar, &l->menu, ev);
        return cmd ? run_cmd(l, cmd, apps, n) : E200_HOST_STAY;
    }

    switch (ev->key) {
    case E200_KEY_MENU: e200_menu_open(&l->menu); break;
    case E200_KEY_F1:
        if (plain) return run_cmd(l, LC_HELP, apps, n);
        break;
    case E200_KEY_LEFT:
        if (l->sel > 0) l->sel--;
        break;
    case E200_KEY_RIGHT:
        if (l->sel + 1 < n) l->sel++;
        break;
    case E200_KEY_UP:
        if (l->sel >= l->per_row) l->sel -= l->per_row;
        break;
    case E200_KEY_DOWN:
        if (l->sel + l->per_row < n) l->sel += l->per_row;
        else if (l->sel / l->per_row < (n - 1) / l->per_row) l->sel = n - 1;
        break;
    case E200_KEY_HOME: l->sel = 0; break;
    case E200_KEY_END: l->sel = n > 0 ? n - 1 : 0; break;
    case E200_KEY_ENTER:
    case E200_KEY_F5:
        if (n > 0 && plain) e200_host_open(l->host, apps[l->sel]);
        break;
    case E200_KEY_F6:
        if (n > 0 && plain) e200_host_close(l->host, apps[l->sel]);
        break;
    case E200_KEY_ESC:
    case E200_KEY_F9:
        if (plain) return E200_HOST_LEAVE;
        break;
    case E200_KEY_CHAR: {
        if ((ev->mods & E200_MOD_ALT) && !(ev->mods & E200_MOD_CTRL)) {
            e200_menu_bar bar = launcher_bar();
            e200_menu_open_letter(&bar, &l->menu, ev->ch);
            break;
        }
        if (!plain || ev->ch > 0x7F) break;
        uint32_t c = ev->ch | 0x20;
        for (int k = 0; k < n; k++) {
            const char *name = l->host->apps[apps[k]].app->name;
            if (((uint32_t)(unsigned char)name[0] | 0x20) == c) {
                l->sel = k;
                e200_host_open(l->host, apps[k]);
                break;
            }
        }
        break;
    }
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- Drawing ------------------------------------------------------------- */

static void draw_icon(e200_fb *fb, int x, int y, const uint8_t *icon)
{
    for (int r = 0; r < E200_HOST_ICON_PX; r++)
        for (int c = 0; c < E200_HOST_ICON_PX; c++)
            if (icon[r * 4 + c / 8] & (0x80u >> (c % 8)))
                e200_fb_set_pixel(fb, x + c, y + r, E200_BLACK);
}

/* Memory as the 200LX shows it: "162K free / 320K". */
static void memory_text(char *out, size_t cap, const e200_launcher_status *s, bool total)
{
    if (!s->has_memory) {
        out[0] = '\0';
        return;
    }
    if (total)
        snprintf(out, cap, "%uK free / %uK", (unsigned)(s->free_bytes / 1024),
                 (unsigned)(s->total_bytes / 1024));
    else
        snprintf(out, cap, "%uK free", (unsigned)(s->free_bytes / 1024));
}

static void device_text(char *out, size_t cap, const e200_launcher_status *s)
{
    out[0] = '\0';
    if (s->battery >= 0)
        snprintf(out, cap, "%s %d%%", s->charging ? "Charging" : "Battery", s->battery);
}

/* The bottom line: memory on the left, the battery on the right, the total
 * dropped when the line is short of room. */
static void draw_device(const e200_grid *g, int row, int cols, const e200_launcher_status *s)
{
    char left[48], right[48];
    device_text(right, sizeof right, s);
    memory_text(left, sizeof left, s, true);
    int rw = e200_text_cells(g->font, right);
    if (e200_text_cells(g->font, left) + rw + 3 > cols) memory_text(left, sizeof left, s, false);
    e200_grid_put(g, 1, row, left, cols - 2, E200_ATTR_NORMAL);
    int lw = e200_text_cells(g->font, left);
    if (rw > 0 && cols - 1 - rw > lw + 2)
        e200_grid_put(g, cols - 1 - rw, row, right, rw, E200_ATTR_NORMAL);
}

static void render(void *self, e200_fb *fb)
{
    e200_launcher *l = self;
    e200_fb_clear(fb);
    const e200_font *font = e200_font_by_px(l->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &lay)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }
    if (l->helping) {
        e200_help_draw(&l->help, &g, &lay);
        return;
    }

    e200_launcher_status s = {.battery = -1};
    if (l->status) l->status(&s);
    char when[40] = "--:--";
    if (s.time > 0) {
        /* Setup's formats; the year in two digits when the whole date would
         * cut the title short (a long format on a narrow screen). */
        e200_datefmt_when(when, sizeof when, s.time);
        int room = g.cols - 3 - e200_indicator_cells() - e200_text_cells(font, "Applications");
        time_t t = (time_t)s.time;
        struct tm tm;
        if (e200_text_cells(font, when) > room && localtime_r(&t, &tm)) {
            char d[24], h[16];
            e200_datefmt_date_short(d, sizeof d, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            e200_datefmt_time(h, sizeof h, tm.tm_hour, tm.tm_min);
            snprintf(when, sizeof when, "%s %s", d, h);
        }
    }

    /* The title and the clock: in the status bar, or on a short screen
     * (which has none) in the first row. */
    int top = lay.content.row, rows = lay.content.rows;
    if (lay.status.rows > 0) {
        e200_status_draw(&g, &lay, "Applications", when);
    } else {
        e200_layout bar = lay;
        bar.status = (e200_region){0, (uint16_t)top, g.cols, 1};
        e200_status_draw(&g, &bar, "Applications", when);
        top++;
        rows--;
    }
    draw_device(&g, top + rows - 1, g.cols, &s);
    /* The network on a line of its own above it: the status row has its
     * icons, this has the figures. */
    char net[64] = "";
    if (s.has_net) e200_indicator_text(&s.net, net, sizeof net);
    if (net[0]) {
        e200_grid_put(&g, 1, top + rows - 2, net, g.cols - 2, E200_ATTR_NORMAL);
        rows--;
    }

    /* The icons, in rows, between the top and the device line. */
    int apps[E200_HOST_MAX_APPS];
    int n = listed(l, apps);
    if (l->sel >= n) l->sel = n > 0 ? n - 1 : 0;
    int item_cols = (ITEM_PX + font->cell_w - 1) / font->cell_w;
    if (item_cols < ITEM_COLS) item_cols = ITEM_COLS;
    int per_row = g.cols / item_cols > 0 ? g.cols / item_cols : 1;
    l->per_row = per_row;
    int icon_rows = (E200_HOST_ICON_PX + font->cell_h - 1) / font->cell_h;
    int item_rows = icon_rows + 1;
    int avail = rows - 2; /* a blank row above, the device (or network) line below */
    int fit = (avail + 1) / (item_rows + 1);
    /* The owner's card above those lines, when every row of icons still
     * fits without its row. */
    int need = n > 0 ? (n + per_row - 1) / per_row : 1;
    if (l->owner && l->owner[0] && avail >= 2 && avail / (item_rows + 1) >= need) {
        e200_grid_put(&g, 1, top + rows - 2, l->owner, g.cols - 2, E200_ATTR_BOLD);
        rows--;
        avail--;
        fit = (avail + 1) / (item_rows + 1);
    }
    if (fit < 1) fit = 1;
    int first = l->sel / per_row - fit + 1;
    if (first < 0) first = 0;
    int left = (g.cols - per_row * item_cols) / 2;
    for (int k = first * per_row; k < n; k++) {
        int r = k / per_row - first;
        if (r >= fit) break;
        int col = left + (k % per_row) * item_cols;
        int row = top + 1 + r * (item_rows + 1);
        const e200_host_app *app = l->host->apps[apps[k]].app;
        if (app->icon) {
            e200_rect cell = e200_grid_rect(&g, col, row, item_cols, icon_rows);
            draw_icon(fb, cell.x + (cell.w - E200_HOST_ICON_PX) / 2,
                      cell.y + cell.h - E200_HOST_ICON_PX, app->icon);
        }
        /* The name, its first letter underlined (the key that opens it), in
         * inverse when chosen. */
        int w = e200_text_cells(font, app->name);
        if (w > item_cols - 2) w = item_cols - 2;
        int x = col + (item_cols - w) / 2;
        unsigned attrs = k == l->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (k == l->sel) e200_grid_fill(&g, x - 1, row + icon_rows, w + 2, 1, attrs);
        char first_letter[2] = {app->name[0], '\0'};
        e200_grid_put(&g, x, row + icon_rows, first_letter, 1, attrs | E200_ATTR_UNDERLINE);
        e200_grid_put(&g, x + 1, row + icon_rows, app->name + 1, w - 1, attrs);
    }

    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "", "", "", "Open", "Close", "", "", "Cancel", "",
    };
    static const char *const menu_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    e200_keybar_draw(&g, &lay, l->menu.open ? menu_keys : keys);
    if (l->menu.open) {
        e200_menu_bar bar = launcher_bar();
        e200_menu_draw(&bar, &l->menu, &g, 0, lay.keys.rows ? lay.keys.row : g.rows);
    }
}

/* ---- On the host ----------------------------------------------------------- */

static bool tick(void *self, uint64_t now_ms, bool online)
{
    e200_launcher *l = self;
    (void)online;
    /* Drawn again now and then, for the clock and the device line. */
    int64_t slot = (int64_t)(now_ms / REFRESH_MS);
    if (slot == l->slot) return false;
    l->slot = slot;
    return true;
}

static bool wants_tick(const void *self)
{
    (void)self;
    return false;
}

const e200_host_app e200_launcher_host_app = {
    .name = "Launcher",
    .key = key,
    .render = render,
    .tick = tick,
    .wants_tick = wants_tick,
    .home = true,
};
