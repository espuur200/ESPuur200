#include "e200/indicator.h"

#include <stdio.h>
#include <string.h>

/* Joining fills the arcs one by one, a step every PHASE_MS. */
#define PHASE_MS 400

#define WIFI_CELLS 3
#define LOCK_CELLS 2
#define POWER_CELLS 2 /* the same in both states, so nothing moves between them */
#define BT_CELLS 2

static struct {
    e200_power_icon power;
    bool keyboard; /* a Bluetooth keyboard connected */
    bool set;
    e200_net_status net;
    int bars;  /* 1-3 while up, else 0 */
    int phase; /* 0-3 while joining, else 0 */
} cur;

int e200_indicator_bars(int rssi, int prev)
{
    /* Thresholds at -70 and -60 dBm, moved by 3 dB against the change. */
    int up = rssi >= -57 ? 3 : rssi >= -67 ? 2 : 1;
    int down = rssi >= -63 ? 3 : rssi >= -73 ? 2 : 1;
    if (prev < 1 || prev > 3) return rssi >= -60 ? 3 : rssi >= -70 ? 2 : 1;
    if (prev < up) return up;
    if (prev > down) return down;
    return prev;
}

bool e200_indicator_update(const e200_net_status *net, uint64_t now_ms)
{
    if (!net) {
        bool was = cur.set;
        memset(&cur, 0, sizeof cur);
        return was;
    }
    int bars = net->wifi == E200_WIFI_UP ? e200_indicator_bars(net->rssi, cur.bars) : 0;
    int phase = net->wifi == E200_WIFI_CONNECTING ? (int)((now_ms / PHASE_MS) % 4) : 0;
    bool changed = !cur.set || cur.net.wifi != net->wifi || cur.net.tailnet != net->tailnet ||
                   cur.bars != bars || cur.phase != phase;
    cur.set = true;
    cur.net = *net;
    cur.bars = bars;
    cur.phase = phase;
    return changed;
}

bool e200_indicator_power(e200_power_icon state)
{
    bool changed = cur.power != state;
    cur.power = state;
    return changed;
}

bool e200_indicator_keyboard(bool connected)
{
    bool changed = cur.keyboard != connected;
    cur.keyboard = connected;
    return changed;
}

/* The icons shown, left to right. */
typedef struct {
    bool power, bt, wifi, lock;
} shown_icons;

static int icons(shown_icons *s)
{
    s->power = cur.power != E200_POWER_AWAKE;
    s->bt = cur.keyboard;
    s->wifi = cur.set && cur.net.wifi != E200_WIFI_NONE;
    s->lock = cur.set && cur.net.tailnet != E200_TAILNET_NONE;
    return (s->power ? 1 : 0) + (s->bt ? 1 : 0) + (s->wifi ? 1 : 0) + (s->lock ? 1 : 0);
}

int e200_indicator_cells(void)
{
    shown_icons s;
    int n = icons(&s);
    if (n == 0) return 0;
    return (s.power ? POWER_CELLS : 0) + (s.bt ? BT_CELLS : 0) + (s.wifi ? WIFI_CELLS : 0) +
           (s.lock ? LOCK_CELLS : 0) + (n - 1); /* one blank between */
}

/* ---- Drawing ------------------------------------------------------------- */

typedef struct {
    e200_fb *fb;
    int x, y, w, s; /* the icon's box: w by s pixels */
    e200_color fg, bg;
} pen;

static void dot(const pen *p, int x, int y, e200_color ink)
{
    if (x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->s)
        e200_fb_set_pixel(p->fb, x, y, ink);
}

/* A line from the top left to the bottom right of a square in the middle
 * of the box, with paper beside it so that it stands apart from what it
 * crosses. */
static void slash(const pen *p)
{
    /* Two pixels wide from 10 dots up: a line one pixel wide at 45 degrees
     * falls on the same diagonals as the dotted arcs and is lost in them. */
    int x0 = p->x + (p->w - p->s) / 2;
    int t = p->s >= 10 ? 2 : 1;
    for (int i = 1; i < p->s - 1; i++) {
        dot(p, x0 + i - 1, p->y + i, p->bg);
        dot(p, x0 + i + t, p->y + i, p->bg);
        for (int j = 0; j < t; j++) dot(p, x0 + i + j, p->y + i, p->fg);
    }
}

/* The fan, drawn by hand for each font size: the left half of each row,
 * mirrored for the right. '0' is the dot, '1' to '3' the arcs from the
 * inside out. */
static const char *const fan8[] = {
    "......", "...333", ".33...", "3..222", "..2...", "....11", "......", ".....0",
};
static const char *const fan10[] = {
    ".......", "...3333", ".33....", "3...222", "..22...",
    ".2...11", "....1..", "......0", "......0", ".......",
};
static const char *const fan12[] = {
    ".........", ".....3333", "...33....", "..3......", ".3...2222", "....22...",
    "...2.....", "......111", ".....1...", ".........", "........0", ".........",
};
static const char *const fan14[] = {
    "..........", "........33", ".....33333", "...333....", "..33......",
    ".33....222", ".....22222", "....22....", "...2......", "........11",
    "......1111", ".....1....", "........00", ".........0",
};
static const char *const fan16[] = {
    "............", ".........333", "......333333", "....3333....",
    "...333......", "..33.....222", ".......22222", ".....2222...",
    "....22......", "........1111", "......111111", ".....11.....",
    "............", ".........000", "..........00", "............",
};
static const struct {
    int rows, half;
    const char *const *art;
} fans[] = {
    {8, 6, fan8}, {10, 7, fan10}, {12, 9, fan12}, {14, 10, fan14}, {16, 12, fan16},
};

/* The fan in a box of p->w by p->s pixels: the first `solid` arcs whole
 * and the rest dotted, the dot whole or dotted. */
static void draw_wifi(const pen *p, int solid, bool dot_solid)
{
    int f = 0;
    for (int i = 0; i < (int)(sizeof fans / sizeof fans[0]); i++)
        if (fans[i].rows <= p->s && 2 * fans[i].half <= p->w) f = i;
    int w = 2 * fans[f].half;
    int x0 = p->x + (p->w - w) / 2, y0 = p->y + (p->s - fans[f].rows) / 2;
    for (int y = 0; y < fans[f].rows; y++) {
        for (int x = 0; x < w; x++) {
            int hx = x < fans[f].half ? x : w - 1 - x;
            char c = fans[f].art[y][hx];
            if (c == '.') continue;
            int k = c - '0';
            bool whole = k == 0 ? dot_solid : k <= solid;
            if (whole || ((x + y) & 1) == 0) dot(p, x0 + x, y0 + y, p->fg);
        }
    }
}

/* A padlock: the shackle over a body, the body solid or hollow. */
static void draw_lock(const pen *p, bool solid)
{
    int s = p->s;
    int bw = (s * 5 + 4) / 8;
    if ((s - bw) % 2) bw++;           /* centred exactly */
    int bx = p->x + (s - bw) / 2;
    int top = p->y + (s * 7) / 16;    /* the body's top row */
    int bottom = p->y + s - 2;
    int inset = s >= 12 ? 2 : 1;      /* the shackle's legs, inside the body's edges */
    int lx = bx + inset, rx = bx + bw - 1 - inset;
    int sy = p->y + (s >= 12 ? 1 : 0);
    for (int x = lx + 1; x < rx; x++) dot(p, x, sy, p->fg);
    for (int y = sy + 1; y < top; y++) {
        dot(p, lx, y, p->fg);
        dot(p, rx, y, p->fg);
    }
    for (int y = top; y <= bottom; y++)
        for (int x = bx; x < bx + bw; x++) {
            bool edge = y == top || y == bottom || x == bx || x == bx + bw - 1;
            if (solid || edge) dot(p, x, y, p->fg);
        }
    /* A keyhole in a solid body, where there is room for one. */
    if (solid && s >= 12) {
        int kx = bx + bw / 2 - 1;
        int ky = top + (bottom - top) / 2 - 1;
        for (int y = ky; y < ky + 3; y++) dot(p, kx, y, p->bg), dot(p, kx + 1, y, p->bg);
    }
}

/* A crescent moon in a square of p->s pixels at (x, y): the disc of the
 * square's inscribed circle less a disc moved up and to the right. */
static void draw_moon(const pen *p, int x, int y)
{
    /* In doubled coordinates, so that pixel centres (2i + 1) and the
     * square's centre (s) are whole numbers. */
    int s = p->s;
    int r = s - 1;                                 /* the disc's radius */
    int bx = s + (r * 9) / 16, by = s - (r * 6) / 16; /* the bite's centre */
    int br = (r * 13) / 16;                        /* and radius */
    for (int j = 0; j < s; j++)
        for (int i = 0; i < s; i++) {
            int dx = 2 * i + 1 - s, dy = 2 * j + 1 - s;
            int ex = 2 * i + 1 - bx, ey = 2 * j + 1 - by;
            if (dx * dx + dy * dy <= r * r && ex * ex + ey * ey > br * br)
                dot(p, x + i, y + j, p->fg);
        }
}

/* A "z" in a box of w by h pixels at (x, y). */
static void draw_z(const pen *p, int x, int y, int w, int h)
{
    for (int i = 0; i < w; i++) {
        dot(p, x + i, y, p->fg);
        dot(p, x + i, y + h - 1, p->fg);
    }
    for (int j = 1; j < h - 1; j++) {
        int i = (w - 1) - ((j * (w - 1) + (h - 1) / 2) / (h - 1));
        dot(p, x + i, y + j, p->fg);
    }
}

/* The moon, and in deep standby a "z" in its bite, at the top right. */
static void draw_power(const pen *p, e200_power_icon state)
{
    int moon = p->s - (p->s >= 12 ? 2 : 1);
    if (moon > p->w) moon = p->w;
    int mx = p->x + (p->w - moon) / 2, my = p->y + (p->s - moon) / 2;
    pen m = *p;
    m.s = moon;
    draw_moon(&m, mx, my);
    if (state == E200_POWER_STANDBY) {
        int z = moon >= 10 ? (moon * 3 + 4) / 8 : 3;
        draw_z(p, mx + moon - z, my, z, z);
    }
}

/* A line of single pixels from (x0, y0) to (x1, y1). */
static void line(const pen *p, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        dot(p, x0, y0, p->fg);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) err -= dy, x0 += sx;
        if (e2 < dx) err += dx, y0 += sy;
    }
}

/* The Bluetooth rune: a stem with two arrowheads on its right, crossing
 * to the left at a quarter and three quarters of its height. */
static void draw_bt(const pen *p)
{
    int top = p->y + (p->s >= 12 ? 1 : 0), bottom = p->y + p->s - (p->s >= 12 ? 2 : 1);
    int h = bottom - top;
    int a = h / 4 > 1 ? h / 4 : 1;
    int q1 = top + a, q3 = bottom - a;
    /* Two pixels wide from 14 dots up, as heavy as the fan's solid arcs. */
    int t = p->s >= 14 ? 2 : 1;
    for (int k = 0; k < t; k++) {
        int cx = p->x + p->w / 2 - 1 + k - (t - 1);
        line(p, cx, top, cx, bottom);
        line(p, cx, top, cx + a, q1);
        line(p, cx + a, q1, cx - a, q3);
        line(p, cx, bottom, cx + a, q3);
        line(p, cx + a, q3, cx - a, q1);
    }
}

void e200_indicator_draw(const e200_grid *g, int col, int row, unsigned attrs)
{
    shown_icons s;
    if (!g || !g->fb || icons(&s) == 0) return;
    const bool power = s.power, wifi = s.wifi, lock = s.lock;
    bool inverse = (attrs & E200_ATTR_INVERSE) != 0;
    pen p = {g->fb, 0, 0, 0, 0, inverse ? E200_WHITE : E200_BLACK,
             inverse ? E200_BLACK : E200_WHITE};
    e200_grid_fill(g, col, row, e200_indicator_cells(), 1, attrs);
    if (power) {
        e200_rect r = e200_grid_rect(g, col, row, POWER_CELLS, 1);
        p.x = r.x, p.y = r.y, p.w = r.w, p.s = r.h;
        draw_power(&p, cur.power);
        col += POWER_CELLS + 1;
    }
    if (s.bt) {
        e200_rect r = e200_grid_rect(g, col, row, BT_CELLS, 1);
        p.x = r.x, p.y = r.y, p.w = r.w, p.s = r.h;
        draw_bt(&p);
        col += BT_CELLS + 1;
    }
    if (wifi) {
        e200_rect r = e200_grid_rect(g, col, row, WIFI_CELLS, 1);
        p.x = r.x, p.y = r.y, p.w = r.w, p.s = r.h;
        switch (cur.net.wifi) {
        case E200_WIFI_UP: draw_wifi(&p, cur.bars, true); break;
        case E200_WIFI_CONNECTING: draw_wifi(&p, cur.phase, true); break;
        case E200_WIFI_LOST:
            draw_wifi(&p, 0, false);
            slash(&p);
            break;
        default: draw_wifi(&p, 0, false); break;
        }
        col += WIFI_CELLS + 1;
    }
    if (lock) {
        e200_rect r = e200_grid_rect(g, col, row, LOCK_CELLS, 1);
        p.x = r.x, p.y = r.y, p.s = r.w < r.h ? r.w : r.h, p.w = p.s;
        draw_lock(&p, cur.net.tailnet == E200_TAILNET_UP);
        if (cur.net.tailnet == E200_TAILNET_FAILED) slash(&p);
    }
}

void e200_indicator_text(const e200_net_status *net, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!net) return;
    char wifi[24] = "", tail[24] = "";
    switch (net->wifi) {
    case E200_WIFI_UP: snprintf(wifi, sizeof wifi, "Wi-Fi %d dBm", net->rssi); break;
    case E200_WIFI_CONNECTING: snprintf(wifi, sizeof wifi, "Wi-Fi ..."); break;
    case E200_WIFI_LOST: snprintf(wifi, sizeof wifi, "Wi-Fi lost"); break;
    case E200_WIFI_OFF: snprintf(wifi, sizeof wifi, "Wi-Fi off"); break;
    default: break;
    }
    switch (net->tailnet) {
    case E200_TAILNET_UP: snprintf(tail, sizeof tail, "Tailnet up"); break;
    case E200_TAILNET_JOINING: snprintf(tail, sizeof tail, "Tailnet ..."); break;
    case E200_TAILNET_FAILED: snprintf(tail, sizeof tail, "Tailnet failed"); break;
    default: break;
    }
    snprintf(out, cap, "%s%s%s", wifi, wifi[0] && tail[0] ? "  " : "", tail);
}
