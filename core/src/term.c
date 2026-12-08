#include "e200/term.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/utf8.h"

#define TERM_MAX_PARAMS 16
#define TERM_OSC_MAX 96

/* Parser states. */
enum {
    ST_GROUND,
    ST_ESC,       /* after ESC */
    ST_ESC_INTER, /* ESC followed by an intermediate byte, such as ESC ( */
    ST_CSI,
    ST_CSI_IGNORE, /* a malformed control sequence: skip to its final byte */
    ST_OSC,
    ST_OSC_ESC,   /* ESC inside an operating system command */
    ST_STR,       /* DCS, APC, PM or SOS string: ignored up to ST */
    ST_STR_ESC
};

typedef struct {
    int x, y;
    uint8_t sgr;
    bool bg_light, origin, wrap_next;
    uint8_t charset[2];
    uint8_t gl;
} term_saved;

struct e200_term {
    int cols, rows;
    e200_term_cell *main, *alt, *scr; /* scr is main or alt */
    bool *tabs;

    /* Lines scrolled off the top of the main screen, oldest first from
     * sb_head, in a ring of sb_cap lines. */
    e200_term_cell *sb;
    int sb_cap, sb_count, sb_head;
    int view; /* lines the view is scrolled back by */

    int x, y;
    bool wrap_next; /* the last column was written: wrap before the next character */
    int top, bot;   /* scrolling region, inclusive */

    uint8_t sgr;   /* E200_ATTR_BOLD, DIM, UNDERLINE, and INVERSE for reverse video */
    bool bg_light; /* the background colour is light enough to show as inverse */

    bool autowrap, cursor_on, app_cursor, origin, insert, newline_mode, bracketed, alt_on;
    uint8_t charset[2]; /* G0 and G1: 0 ASCII, 1 DEC line drawing */
    uint8_t gl;         /* which of them is in use */
    term_saved saved[2]; /* per screen: main, alternate */

    int state;
    int params[TERM_MAX_PARAMS];
    int nparam;      /* index of the parameter being read */
    bool any_param;  /* a digit or separator was seen */
    char priv;       /* '?', '>', '<' or '=' after CSI, or 0 */
    char inter;      /* intermediate byte, or 0 */
    char osc[TERM_OSC_MAX];
    size_t osc_len;
    uint32_t last_cp; /* last character printed, for REP */

    uint8_t u8[4];
    int u8_len, u8_need;

    char title[E200_TERM_TITLE_MAX];
    char reply[128];
    size_t reply_len;
    bool bell;
};

/* ---- Character widths ---------------------------------------------------- */

typedef struct {
    uint32_t lo, hi;
} cp_range;

static const cp_range zero_width[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x0610, 0x061A}, {0x064B, 0x065F},
    {0x0E31, 0x0E31}, {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x1160, 0x11FF}, {0x1AB0, 0x1AFF},
    {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x2060, 0x2064}, {0x20D0, 0x20FF}, {0x3099, 0x309A},
    {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0xE0100, 0xE01EF},
};

static const cp_range wide[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},   {0x23E9, 0x23EC},
    {0x23F0, 0x23F0},   {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},
    {0x2648, 0x2653},   {0x267F, 0x267F},   {0x2693, 0x2693},   {0x26A1, 0x26A1},
    {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},   {0x26CE, 0x26CE},
    {0x26D4, 0x26D4},   {0x26EA, 0x26EA},   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},
    {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},
    {0x2728, 0x2728},   {0x274C, 0x274C},   {0x274E, 0x274E},   {0x2753, 0x2755},
    {0x2757, 0x2757},   {0x2795, 0x2797},   {0x27B0, 0x27B0},   {0x27BF, 0x27BF},
    {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},   {0x2B55, 0x2B55},   {0x2E80, 0x303E},
    {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},   {0xA000, 0xA4CF},
    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE10, 0xFE19},
    {0xFE30, 0xFE6F},   {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x16FE0, 0x16FE4},
    {0x17000, 0x18AFF}, {0x1B000, 0x1B2FF}, {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF},
    {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A}, {0x1F200, 0x1F202}, {0x1F210, 0x1F23B},
    {0x1F240, 0x1F248}, {0x1F250, 0x1F251}, {0x1F260, 0x1F265}, {0x1F300, 0x1F64F},
    {0x1F680, 0x1F6FF}, {0x1F7E0, 0x1F7EB}, {0x1F90C, 0x1F9FF}, {0x1FA70, 0x1FAFF},
    {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
};

static bool in_ranges(const cp_range *r, size_t n, uint32_t cp)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (r[mid].hi < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && r[lo].lo <= cp && cp <= r[lo].hi;
}

int e200_term_width(uint32_t cp)
{
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    if (cp < 0x300) return 1;
    if (in_ranges(zero_width, sizeof zero_width / sizeof zero_width[0], cp)) return 0;
    if (in_ranges(wide, sizeof wide / sizeof wide[0], cp)) return 2;
    return 1;
}

/* DEC special graphics for bytes 0x60 to 0x7E. */
static const uint16_t dec_graphics[31] = {
    0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518,
    0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524,
    0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
};

/* ---- Cells and lines ----------------------------------------------------- */

static e200_term_cell blank_cell(const e200_term *t)
{
    e200_term_cell c = {' ', t->bg_light ? (uint8_t)E200_ATTR_INVERSE : (uint8_t)0, 0};
    return c;
}

static uint8_t cur_attrs(const e200_term *t)
{
    uint8_t a = (uint8_t)(t->sgr & (E200_ATTR_BOLD | E200_ATTR_DIM | E200_ATTR_UNDERLINE));
    bool inv = ((t->sgr & E200_ATTR_INVERSE) != 0) != t->bg_light;
    if (inv) a |= E200_ATTR_INVERSE;
    return a;
}

static e200_term_cell *line(const e200_term *t, int y)
{
    return t->scr + (size_t)y * (size_t)t->cols;
}

static void fill_cells(e200_term_cell *c, int n, e200_term_cell v)
{
    for (int i = 0; i < n; i++) c[i] = v;
}

/* Blank the half of a two-cell character that lost its other half. */
static void repair_line(e200_term_cell *l, int cols)
{
    for (int i = 0; i < cols; i++) {
        if ((l[i].flags & E200_TERM_WIDE) && (i + 1 >= cols || !(l[i + 1].flags & E200_TERM_WIDE_TAIL))) {
            l[i].cp = ' ';
            l[i].flags = 0;
        }
        if ((l[i].flags & E200_TERM_WIDE_TAIL) && (i == 0 || !(l[i - 1].flags & E200_TERM_WIDE))) {
            l[i].cp = ' ';
            l[i].flags = 0;
        }
    }
}

/* Before a cell is overwritten: blank the other half of a character it is
 * part of. */
static void break_pair(e200_term_cell *l, int cols, int x)
{
    if (x < 0 || x >= cols) return;
    if ((l[x].flags & E200_TERM_WIDE_TAIL) && x > 0) {
        l[x - 1].cp = ' ';
        l[x - 1].flags = 0;
    }
    if ((l[x].flags & E200_TERM_WIDE) && x + 1 < cols) {
        l[x + 1].cp = ' ';
        l[x + 1].flags = 0;
    }
    l[x].flags = 0;
}

static void erase_range(e200_term *t, int y, int from, int to)
{
    if (from < 0) from = 0;
    if (to > t->cols) to = t->cols;
    if (from >= to) return;
    e200_term_cell *l = line(t, y);
    fill_cells(l + from, to - from, blank_cell(t));
    repair_line(l, t->cols);
}

static void erase_lines(e200_term *t, int from, int to)
{
    for (int y = from; y < to; y++) fill_cells(line(t, y), t->cols, blank_cell(t));
}

static void push_scrollback(e200_term *t, const e200_term_cell *l)
{
    if (t->sb_cap == 0) return;
    int idx;
    if (t->sb_count < t->sb_cap) {
        idx = (t->sb_head + t->sb_count) % t->sb_cap;
        t->sb_count++;
        if (t->view > 0) t->view++; /* keep the same lines in view */
    } else {
        idx = t->sb_head;
        t->sb_head = (t->sb_head + 1) % t->sb_cap;
    }
    memcpy(t->sb + (size_t)idx * (size_t)t->cols, l, (size_t)t->cols * sizeof *l);
    if (t->view > t->sb_count) t->view = t->sb_count;
}

/* Move lines top..bot up by n, bringing in blank lines at the bottom. */
static void scroll_up(e200_term *t, int top, int bot, int n, bool keep)
{
    int h = bot - top + 1;
    if (n > h) n = h;
    if (n <= 0) return;
    if (keep && top == 0 && t->scr == t->main)
        for (int i = 0; i < n; i++) push_scrollback(t, line(t, top + i));
    memmove(line(t, top), line(t, top + n), (size_t)(h - n) * (size_t)t->cols * sizeof(e200_term_cell));
    erase_lines(t, bot - n + 1, bot + 1);
}

static void scroll_down(e200_term *t, int top, int bot, int n)
{
    int h = bot - top + 1;
    if (n > h) n = h;
    if (n <= 0) return;
    memmove(line(t, top + n), line(t, top), (size_t)(h - n) * (size_t)t->cols * sizeof(e200_term_cell));
    erase_lines(t, top, top + n);
}

static void linefeed(e200_term *t)
{
    if (t->y == t->bot)
        scroll_up(t, t->top, t->bot, 1, true);
    else if (t->y < t->rows - 1)
        t->y++;
}

static void reverse_index(e200_term *t)
{
    if (t->y == t->top)
        scroll_down(t, t->top, t->bot, 1);
    else if (t->y > 0)
        t->y--;
}

/* Place the cursor, in screen coordinates, clamped. With origin mode on,
 * rows are kept inside the scrolling region. */
static void move_to(e200_term *t, int x, int y)
{
    int lo = t->origin ? t->top : 0, hi = t->origin ? t->bot : t->rows - 1;
    if (x < 0) x = 0;
    if (x >= t->cols) x = t->cols - 1;
    if (y < lo) y = lo;
    if (y > hi) y = hi;
    t->x = x;
    t->y = y;
    t->wrap_next = false;
}

/* ---- Printing ------------------------------------------------------------ */

static void insert_blanks(e200_term *t, int n)
{
    e200_term_cell *l = line(t, t->y);
    int room = t->cols - t->x;
    if (n > room) n = room;
    if (n <= 0) return;
    memmove(l + t->x + n, l + t->x, (size_t)(room - n) * sizeof *l);
    fill_cells(l + t->x, n, blank_cell(t));
    repair_line(l, t->cols);
}

static void print(e200_term *t, uint32_t cp)
{
    if (t->charset[t->gl] == 1 && cp >= 0x60 && cp <= 0x7E) cp = dec_graphics[cp - 0x60];
    int w = e200_term_width(cp);
    if (w == 0) return;

    if (t->wrap_next) {
        t->x = 0;
        linefeed(t);
        t->wrap_next = false;
    }
    if (w == 2 && t->x == t->cols - 1) {
        if (t->autowrap) {
            e200_term_cell *l = line(t, t->y);
            break_pair(l, t->cols, t->x);
            l[t->x] = blank_cell(t);
            t->x = 0;
            linefeed(t);
        } else {
            t->x = t->cols - 2;
        }
    }
    if (t->insert) insert_blanks(t, w);

    e200_term_cell *l = line(t, t->y);
    break_pair(l, t->cols, t->x);
    if (w == 2) break_pair(l, t->cols, t->x + 1);
    uint8_t a = cur_attrs(t);
    l[t->x].cp = cp;
    l[t->x].attrs = a;
    l[t->x].flags = w == 2 ? E200_TERM_WIDE : 0;
    if (w == 2) {
        l[t->x + 1].cp = ' ';
        l[t->x + 1].attrs = a;
        l[t->x + 1].flags = E200_TERM_WIDE_TAIL;
    }
    t->last_cp = cp;

    if (t->x + w >= t->cols) {
        t->x = t->cols - 1;
        t->wrap_next = t->autowrap;
    } else {
        t->x += w;
    }
}

/* ---- Modes and reset ----------------------------------------------------- */

static void reply(e200_term *t, const char *s)
{
    size_t n = strlen(s);
    if (t->reply_len + n > sizeof t->reply) return;
    memcpy(t->reply + t->reply_len, s, n);
    t->reply_len += n;
}

static void reset_tabs(e200_term *t)
{
    for (int i = 0; i < t->cols; i++) t->tabs[i] = i > 0 && i % 8 == 0;
}

static void save_cursor(e200_term *t)
{
    term_saved *s = &t->saved[t->alt_on ? 1 : 0];
    s->x = t->x;
    s->y = t->y;
    s->sgr = t->sgr;
    s->bg_light = t->bg_light;
    s->origin = t->origin;
    s->wrap_next = t->wrap_next;
    s->charset[0] = t->charset[0];
    s->charset[1] = t->charset[1];
    s->gl = t->gl;
}

static void restore_cursor(e200_term *t)
{
    const term_saved *s = &t->saved[t->alt_on ? 1 : 0];
    t->sgr = s->sgr;
    t->bg_light = s->bg_light;
    t->origin = s->origin;
    t->charset[0] = s->charset[0];
    t->charset[1] = s->charset[1];
    t->gl = s->gl;
    t->x = s->x < t->cols ? s->x : t->cols - 1;
    t->y = s->y < t->rows ? s->y : t->rows - 1;
    t->wrap_next = s->wrap_next && t->x == t->cols - 1;
}

static void set_alt(e200_term *t, bool on, bool clear)
{
    if (on == t->alt_on) return;
    t->alt_on = on;
    t->scr = on ? t->alt : t->main;
    if (on) {
        t->view = 0;
        if (clear) erase_lines(t, 0, t->rows);
    }
}

static void reset_state(e200_term *t)
{
    t->x = t->y = 0;
    t->wrap_next = false;
    t->top = 0;
    t->bot = t->rows - 1;
    t->sgr = 0;
    t->bg_light = false;
    t->autowrap = true;
    t->cursor_on = true;
    t->app_cursor = t->origin = t->insert = t->newline_mode = t->bracketed = false;
    t->charset[0] = t->charset[1] = 0;
    t->gl = 0;
    memset(t->saved, 0, sizeof t->saved);
    t->state = ST_GROUND;
    t->u8_len = t->u8_need = 0;
    t->view = 0;
}

static void full_reset(e200_term *t)
{
    set_alt(t, false, false);
    reset_state(t);
    t->scr = t->main;
    erase_lines(t, 0, t->rows);
    t->scr = t->alt;
    erase_lines(t, 0, t->rows);
    t->scr = t->main;
    reset_tabs(t);
}

/* ---- Allocation ---------------------------------------------------------- */

static size_t cells_of(int cols, int rows)
{
    return (size_t)cols * (size_t)rows;
}

e200_term *e200_term_new(int cols, int rows, int scrollback)
{
    if (cols < 2 || rows < 2 || cols > 1000 || rows > 1000 || scrollback < 0) return NULL;
    e200_term *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->cols = cols;
    t->rows = rows;
    t->sb_cap = scrollback;
    t->main = malloc(cells_of(cols, rows) * sizeof(e200_term_cell));
    t->alt = malloc(cells_of(cols, rows) * sizeof(e200_term_cell));
    t->tabs = malloc((size_t)cols * sizeof(bool));
    t->sb = scrollback ? malloc(cells_of(cols, scrollback) * sizeof(e200_term_cell)) : NULL;
    if (!t->main || !t->alt || !t->tabs || (scrollback && !t->sb)) {
        e200_term_free(t);
        return NULL;
    }
    t->scr = t->main;
    full_reset(t);
    return t;
}

void e200_term_free(e200_term *t)
{
    if (!t) return;
    free(t->main);
    free(t->alt);
    free(t->tabs);
    free(t->sb);
    free(t);
}

static void copy_screen(e200_term_cell *dst, int ncols, int nrows, const e200_term_cell *src,
                        int ocols, int orows, int shift, e200_term_cell blank)
{
    for (int y = 0; y < nrows; y++) {
        e200_term_cell *d = dst + (size_t)y * (size_t)ncols;
        fill_cells(d, ncols, blank);
        int sy = y + shift;
        if (sy < orows) {
            int n = ncols < ocols ? ncols : ocols;
            memcpy(d, src + (size_t)sy * (size_t)ocols, (size_t)n * sizeof *d);
            repair_line(d, ncols);
        }
    }
}

bool e200_term_resize(e200_term *t, int cols, int rows)
{
    if (!t || cols < 2 || rows < 2 || cols > 1000 || rows > 1000) return false;
    if (cols == t->cols && rows == t->rows) return true;
    e200_term_cell *nmain = malloc(cells_of(cols, rows) * sizeof(e200_term_cell));
    e200_term_cell *nalt = malloc(cells_of(cols, rows) * sizeof(e200_term_cell));
    bool *ntabs = malloc((size_t)cols * sizeof(bool));
    e200_term_cell *nsb = t->sb_cap ? malloc(cells_of(cols, t->sb_cap) * sizeof(e200_term_cell)) : NULL;
    if (!nmain || !nalt || !ntabs || (t->sb_cap && !nsb)) {
        free(nmain);
        free(nalt);
        free(ntabs);
        free(nsb);
        return false;
    }
    e200_term_cell blank = {' ', 0, 0};
    int shift = t->y >= rows ? t->y - rows + 1 : 0;
    copy_screen(nmain, cols, rows, t->main, t->cols, t->rows, t->alt_on ? 0 : shift, blank);
    copy_screen(nalt, cols, rows, t->alt, t->cols, t->rows, t->alt_on ? shift : 0, blank);
    free(t->main);
    free(t->alt);
    free(t->tabs);
    free(t->sb);
    t->main = nmain;
    t->alt = nalt;
    t->tabs = ntabs;
    t->sb = nsb;
    t->scr = t->alt_on ? t->alt : t->main;
    t->sb_count = t->sb_head = 0;
    t->view = 0;
    t->cols = cols;
    t->rows = rows;
    reset_tabs(t);
    t->top = 0;
    t->bot = rows - 1;
    t->y -= shift;
    if (t->x >= cols) t->x = cols - 1;
    t->wrap_next = false;
    for (int i = 0; i < 2; i++) {
        if (t->saved[i].x >= cols) t->saved[i].x = cols - 1;
        if (t->saved[i].y >= rows) t->saved[i].y = rows - 1;
    }
    return true;
}

int e200_term_cols(const e200_term *t)
{
    return t ? t->cols : 0;
}

int e200_term_rows(const e200_term *t)
{
    return t ? t->rows : 0;
}

/* ---- Control sequences --------------------------------------------------- */

static int param(const e200_term *t, int i, int def)
{
    if (i >= t->nparam) return def;
    return t->params[i] > 0 ? t->params[i] : def;
}

static int param0(const e200_term *t, int i)
{
    return i < t->nparam ? t->params[i] : 0;
}

static bool light_rgb(int r, int g, int b)
{
    return 299 * r + 587 * g + 114 * b >= 50 * 1000;
}

static bool light_index(int n)
{
    static const uint8_t basic[16][3] = {
        {0, 0, 0},       {205, 0, 0},   {0, 205, 0},   {205, 205, 0},
        {0, 0, 238},     {205, 0, 205}, {0, 205, 205}, {229, 229, 229},
        {127, 127, 127}, {255, 0, 0},   {0, 255, 0},   {255, 255, 0},
        {92, 92, 255},   {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
    };
    if (n < 0 || n > 255) return false;
    if (n < 16) return light_rgb(basic[n][0], basic[n][1], basic[n][2]);
    if (n >= 232) {
        int v = 8 + 10 * (n - 232);
        return light_rgb(v, v, v);
    }
    static const int level[6] = {0, 95, 135, 175, 215, 255};
    n -= 16;
    return light_rgb(level[n / 36], level[(n / 6) % 6], level[n % 6]);
}

static void sgr(e200_term *t)
{
    if (t->nparam == 0) {
        t->sgr = 0;
        t->bg_light = false;
        return;
    }
    for (int i = 0; i < t->nparam; i++) {
        int p = t->params[i];
        switch (p) {
        case 0: t->sgr = 0; t->bg_light = false; break;
        case 1: t->sgr |= E200_ATTR_BOLD; break;
        case 2: t->sgr |= E200_ATTR_DIM; break;
        case 4: case 21: t->sgr |= E200_ATTR_UNDERLINE; break;
        case 7: t->sgr |= E200_ATTR_INVERSE; break;
        case 22: t->sgr &= (uint8_t)~(E200_ATTR_BOLD | E200_ATTR_DIM); break;
        case 24: t->sgr &= (uint8_t)~E200_ATTR_UNDERLINE; break;
        case 27: t->sgr &= (uint8_t)~E200_ATTR_INVERSE; break;
        case 49: t->bg_light = false; break;
        case 38:
        case 48: {
            /* 38;5;n or 38;2;r;g;b: only the background matters here. */
            int kind = param0(t, i + 1);
            bool light = false;
            if (kind == 5) {
                light = light_index(param0(t, i + 2));
                i += 2;
            } else if (kind == 2) {
                light = light_rgb(param0(t, i + 2), param0(t, i + 3), param0(t, i + 4));
                i += 4;
            } else {
                i = t->nparam; /* unknown form: give up on the rest */
            }
            if (p == 48) t->bg_light = light;
            break;
        }
        default:
            if (p >= 40 && p <= 47) t->bg_light = light_index(p - 40);
            else if (p >= 100 && p <= 107) t->bg_light = light_index(p - 100 + 8);
            break; /* foreground colours, italic, blink and the rest are dropped */
        }
    }
}

static void set_mode(e200_term *t, bool on)
{
    for (int i = 0; i < t->nparam; i++) {
        int p = t->params[i];
        if (t->priv == '?') {
            switch (p) {
            case 1: t->app_cursor = on; break;
            case 6: t->origin = on; move_to(t, 0, t->origin ? t->top : 0); break;
            case 7: t->autowrap = on; if (!on) t->wrap_next = false; break;
            case 25: t->cursor_on = on; break;
            case 47: set_alt(t, on, false); break;
            case 1047:
                if (!on && t->alt_on) erase_lines(t, 0, t->rows);
                set_alt(t, on, false);
                break;
            case 1048:
                if (on) save_cursor(t); else restore_cursor(t);
                break;
            case 1049:
                if (on) {
                    if (!t->alt_on) save_cursor(t);
                    set_alt(t, true, true);
                } else if (t->alt_on) {
                    set_alt(t, false, false);
                    restore_cursor(t);
                }
                break;
            case 2004: t->bracketed = on; break;
            default: break; /* mouse reporting and the rest are not supported */
            }
        } else if (t->priv == 0) {
            if (p == 4) t->insert = on;
            else if (p == 20) t->newline_mode = on;
        }
    }
}

static void tab_forward(e200_term *t, int n)
{
    while (n-- > 0) {
        int x = t->x + 1;
        while (x < t->cols - 1 && !t->tabs[x]) x++;
        t->x = x < t->cols ? x : t->cols - 1;
    }
    t->wrap_next = false;
}

static void tab_back(e200_term *t, int n)
{
    while (n-- > 0 && t->x > 0) {
        int x = t->x - 1;
        while (x > 0 && !t->tabs[x]) x--;
        t->x = x;
    }
    t->wrap_next = false;
}

static void csi_dispatch(e200_term *t, uint32_t final)
{
    if (t->inter) return; /* DECSCUSR, DECSTR and the like: not supported */
    int n = param(t, 0, 1);
    int ytop = t->origin ? t->top : 0;
    char buf[32];

    if (t->priv == '>' || t->priv == '=' || t->priv == '<') {
        if (final == 'c' && t->priv == '>') reply(t, "\033[>0;10;1c");
        return;
    }
    if (t->priv == '?') {
        if (final == 'h') set_mode(t, true);
        else if (final == 'l') set_mode(t, false);
        else if (final == 'n' && param0(t, 0) == 6) {
            snprintf(buf, sizeof buf, "\033[?%d;%dR", t->y - ytop + 1, t->x + 1);
            reply(t, buf);
        }
        return;
    }

    switch (final) {
    case '@': insert_blanks(t, n); t->wrap_next = false; break;
    case 'A': {
        int lo = t->y >= t->top ? t->top : 0;
        move_to(t, t->x, t->y - n < lo ? lo : t->y - n);
        break;
    }
    case 'B': case 'e': {
        int hi = t->y <= t->bot ? t->bot : t->rows - 1;
        move_to(t, t->x, t->y + n > hi ? hi : t->y + n);
        break;
    }
    case 'C': case 'a': move_to(t, t->x + n, t->y); break;
    case 'D': move_to(t, t->x - n, t->y); break;
    case 'E': move_to(t, 0, t->y + n > t->bot && t->y <= t->bot ? t->bot : t->y + n); break;
    case 'F': move_to(t, 0, t->y - n < t->top && t->y >= t->top ? t->top : t->y - n); break;
    case 'G': case '`': move_to(t, n - 1, t->y); break;
    case 'H': case 'f': move_to(t, param(t, 1, 1) - 1, ytop + n - 1); break;
    case 'I': tab_forward(t, n); break;
    case 'Z': tab_back(t, n); break;
    case 'd': move_to(t, t->x, ytop + n - 1); break;
    case 'J':
        switch (param0(t, 0)) {
        case 0:
            erase_range(t, t->y, t->x, t->cols);
            erase_lines(t, t->y + 1, t->rows);
            break;
        case 1:
            erase_lines(t, 0, t->y);
            erase_range(t, t->y, 0, t->x + 1);
            break;
        case 2: erase_lines(t, 0, t->rows); break;
        case 3: t->sb_count = t->sb_head = 0; t->view = 0; break;
        default: break;
        }
        t->wrap_next = false;
        break;
    case 'K':
        switch (param0(t, 0)) {
        case 0: erase_range(t, t->y, t->x, t->cols); break;
        case 1: erase_range(t, t->y, 0, t->x + 1); break;
        case 2: erase_range(t, t->y, 0, t->cols); break;
        default: break;
        }
        t->wrap_next = false;
        break;
    case 'L':
        if (t->y >= t->top && t->y <= t->bot) {
            scroll_down(t, t->y, t->bot, n);
            t->x = 0;
            t->wrap_next = false;
        }
        break;
    case 'M':
        if (t->y >= t->top && t->y <= t->bot) {
            scroll_up(t, t->y, t->bot, n, false);
            t->x = 0;
            t->wrap_next = false;
        }
        break;
    case 'P': {
        e200_term_cell *l = line(t, t->y);
        int room = t->cols - t->x;
        if (n > room) n = room;
        memmove(l + t->x, l + t->x + n, (size_t)(room - n) * sizeof *l);
        fill_cells(l + t->cols - n, n, blank_cell(t));
        repair_line(l, t->cols);
        t->wrap_next = false;
        break;
    }
    case 'X': erase_range(t, t->y, t->x, t->x + n); t->wrap_next = false; break;
    case 'S': scroll_up(t, t->top, t->bot, n, false); break;
    case 'T': if (t->nparam <= 1) scroll_down(t, t->top, t->bot, n); break;
    case 'b':
        if (t->last_cp) {
            if (n > t->cols * t->rows) n = t->cols * t->rows;
            while (n-- > 0) print(t, t->last_cp);
        }
        break;
    case 'c':
        if (param0(t, 0) == 0) reply(t, "\033[?62;22c");
        break;
    case 'g':
        if (param0(t, 0) == 0) t->tabs[t->x] = false;
        else if (param0(t, 0) == 3) memset(t->tabs, 0, (size_t)t->cols * sizeof(bool));
        break;
    case 'h': set_mode(t, true); break;
    case 'l': set_mode(t, false); break;
    case 'm': sgr(t); break;
    case 'n':
        if (param0(t, 0) == 5) {
            reply(t, "\033[0n");
        } else if (param0(t, 0) == 6) {
            snprintf(buf, sizeof buf, "\033[%d;%dR", t->y - ytop + 1, t->x + 1);
            reply(t, buf);
        }
        break;
    case 'r': {
        int top = param(t, 0, 1) - 1, bot = param(t, 1, t->rows) - 1;
        if (bot >= t->rows) bot = t->rows - 1;
        if (top < bot) {
            t->top = top;
            t->bot = bot;
            move_to(t, 0, t->origin ? top : 0);
        }
        break;
    }
    case 's': save_cursor(t); break;
    case 'u': restore_cursor(t); break;
    default: break; /* window operations and others: ignored */
    }
}

static void osc_dispatch(e200_term *t)
{
    t->osc[t->osc_len < sizeof t->osc ? t->osc_len : sizeof t->osc - 1] = '\0';
    const char *s = t->osc;
    if ((s[0] == '0' || s[0] == '2') && s[1] == ';') {
        /* Copy whole characters only. */
        const char *p = s + 2, *end = p + strlen(p);
        size_t n = 0;
        while (p < end) {
            const char *q = p;
            e200_utf8_next(&q, end);
            size_t len = (size_t)(q - p);
            if (n + len >= sizeof t->title) break;
            memcpy(t->title + n, p, len);
            n += len;
            p = q;
        }
        t->title[n] = '\0';
    }
}

static void esc_dispatch(e200_term *t, uint32_t c)
{
    switch (c) {
    case '[':
        t->state = ST_CSI;
        memset(t->params, 0, sizeof t->params);
        t->nparam = 0;
        t->any_param = false;
        t->priv = 0;
        t->inter = 0;
        return;
    case ']':
        t->state = ST_OSC;
        t->osc_len = 0;
        return;
    case 'P': case '_': case '^': case 'X':
        t->state = ST_STR;
        return;
    case '7': save_cursor(t); break;
    case '8': restore_cursor(t); break;
    case 'D': linefeed(t); t->wrap_next = false; break;
    case 'E': t->x = 0; linefeed(t); t->wrap_next = false; break;
    case 'M': reverse_index(t); t->wrap_next = false; break;
    case 'H': t->tabs[t->x] = true; break;
    case 'c': full_reset(t); break;
    default:
        if (c >= 0x20 && c <= 0x2F) {
            t->inter = (char)c;
            t->state = ST_ESC_INTER;
            return;
        }
        break; /* keypad modes, ST and others: ignored */
    }
    t->state = ST_GROUND;
}

static void esc_inter_dispatch(e200_term *t, uint32_t c)
{
    if (t->inter == '(') t->charset[0] = c == '0' ? 1 : 0;
    else if (t->inter == ')') t->charset[1] = c == '0' ? 1 : 0;
    else if (t->inter == '#' && c == '8') {
        /* DECALN: fill the screen with E. */
        e200_term_cell e = {'E', 0, 0};
        for (int y = 0; y < t->rows; y++) fill_cells(line(t, y), t->cols, e);
        move_to(t, 0, 0);
    }
    t->state = ST_GROUND;
}

/* C0 controls act in the middle of escape and control sequences too. */
static void control(e200_term *t, uint32_t c)
{
    switch (c) {
    case 0x07: t->bell = true; break;
    case 0x08:
        if (t->wrap_next) t->wrap_next = false;
        if (t->x > 0) t->x--;
        break;
    case 0x09: tab_forward(t, 1); break;
    case 0x0A: case 0x0B: case 0x0C:
        linefeed(t);
        if (t->newline_mode) t->x = 0;
        t->wrap_next = false;
        break;
    case 0x0D: t->x = 0; t->wrap_next = false; break;
    case 0x0E: t->gl = 1; break;
    case 0x0F: t->gl = 0; break;
    default: break;
    }
}

static void process(e200_term *t, uint32_t c)
{
    if (c == 0x18 || c == 0x1A) { /* CAN, SUB: abandon a sequence */
        t->state = ST_GROUND;
        return;
    }
    if (c == 0x1B) {
        if (t->state == ST_OSC) {
            t->state = ST_OSC_ESC;
        } else if (t->state == ST_STR) {
            t->state = ST_STR_ESC;
        } else {
            t->state = ST_ESC;
            t->inter = 0;
        }
        return;
    }

    switch (t->state) {
    case ST_OSC:
        if (c == 0x07) {
            osc_dispatch(t);
            t->state = ST_GROUND;
        } else if (c >= 0x20) {
            char u[4];
            int n = e200_utf8_encode(c, u);
            if (t->osc_len + (size_t)n < sizeof t->osc) {
                memcpy(t->osc + t->osc_len, u, (size_t)n);
                t->osc_len += (size_t)n;
            }
        }
        return;
    case ST_OSC_ESC:
        osc_dispatch(t);
        t->state = ST_GROUND;
        if (c != '\\') esc_dispatch(t, c);
        return;
    case ST_STR:
        if (c == 0x07) t->state = ST_GROUND;
        return;
    case ST_STR_ESC:
        t->state = ST_GROUND;
        if (c != '\\') esc_dispatch(t, c);
        return;
    default: break;
    }

    if (c < 0x20) {
        control(t, c);
        return;
    }
    if (c == 0x7F) return;

    switch (t->state) {
    case ST_GROUND:
        print(t, c);
        break;
    case ST_ESC:
        esc_dispatch(t, c);
        break;
    case ST_ESC_INTER:
        if (c >= 0x20 && c <= 0x2F) break; /* more intermediates: keep the first */
        esc_inter_dispatch(t, c);
        break;
    case ST_CSI:
        if (c >= '0' && c <= '9') {
            int *p = &t->params[t->nparam];
            if (*p < 10000) *p = *p * 10 + (int)(c - '0');
            t->any_param = true;
        } else if (c == ';' || c == ':') {
            if (t->nparam < TERM_MAX_PARAMS - 1) t->nparam++;
            t->any_param = true;
        } else if (c >= '<' && c <= '?') {
            if (t->any_param || t->priv) t->state = ST_CSI_IGNORE;
            else t->priv = (char)c;
        } else if (c >= 0x20 && c <= 0x2F) {
            t->inter = (char)c;
        } else if (c >= 0x40 && c <= 0x7E) {
            t->nparam = t->any_param ? t->nparam + 1 : 0;
            csi_dispatch(t, c);
            t->state = ST_GROUND;
        } else {
            t->state = ST_CSI_IGNORE;
        }
        break;
    case ST_CSI_IGNORE:
        if (c >= 0x40 && c <= 0x7E) t->state = ST_GROUND;
        break;
    default:
        t->state = ST_GROUND;
        break;
    }
}

/* ---- Bytes in ------------------------------------------------------------ */

static void flush_bad_utf8(e200_term *t)
{
    if (t->u8_need) {
        t->u8_len = t->u8_need = 0;
        process(t, E200_REPLACEMENT_CHAR);
    }
}

void e200_term_feed(e200_term *t, const void *data, size_t n)
{
    if (!t || !data) return;
    const uint8_t *s = data;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = s[i];
        if (b < 0x80) {
            flush_bad_utf8(t);
            process(t, b);
        } else if ((b & 0xC0) == 0x80) {
            if (!t->u8_need) {
                process(t, E200_REPLACEMENT_CHAR);
                continue;
            }
            t->u8[t->u8_len++] = b;
            if (t->u8_len == t->u8_need) {
                const char *p = (const char *)t->u8;
                uint32_t cp = e200_utf8_next(&p, (const char *)t->u8 + t->u8_len);
                if (p != (const char *)t->u8 + t->u8_len) cp = E200_REPLACEMENT_CHAR;
                t->u8_len = t->u8_need = 0;
                process(t, cp);
            }
        } else {
            flush_bad_utf8(t);
            int need = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2;
            if (b < 0xC2 || b > 0xF4) {
                process(t, E200_REPLACEMENT_CHAR);
                continue;
            }
            t->u8[0] = b;
            t->u8_len = 1;
            t->u8_need = need;
        }
    }
}

size_t e200_term_take_reply(e200_term *t, char *out, size_t cap)
{
    if (!t || !out) return 0;
    size_t n = t->reply_len < cap ? t->reply_len : cap;
    memcpy(out, t->reply, n);
    memmove(t->reply, t->reply + n, t->reply_len - n);
    t->reply_len -= n;
    return n;
}

/* ---- Keys out ------------------------------------------------------------ */

static size_t put_str(char *out, const char *s)
{
    size_t n = strlen(s);
    memcpy(out, s, n);
    return n;
}

/* Control character for Ctrl plus a character, or -1. */
static int ctrl_code(uint32_t ch)
{
    if (ch >= 'a' && ch <= 'z') return (int)(ch - 'a' + 1);
    if (ch >= '@' && ch <= '_') return (int)(ch - '@');
    switch (ch) {
    case ' ': case '2': return 0;
    case '3': return 0x1B;
    case '4': return 0x1C;
    case '5': return 0x1D;
    case '6': return 0x1E;
    case '7': case '/': return 0x1F;
    case '8': case '?': return 0x7F;
    default: return -1;
    }
}

size_t e200_term_key(const e200_term *t, const e200_key_event *ev, char out[E200_TERM_KEY_MAX])
{
    if (!t || !ev) return 0;
    bool shift = ev->mods & E200_MOD_SHIFT, ctrl = ev->mods & E200_MOD_CTRL,
         alt = ev->mods & E200_MOD_ALT;
    int m = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    size_t n = 0;

    const char *letter = NULL; /* final byte of a cursor-style key */
    int tilde = 0;             /* number of a ~-style key */
    switch (ev->key) {
    case E200_KEY_CHAR: {
        if (alt) out[n++] = '\033';
        int c = ctrl ? ctrl_code(ev->ch) : -1;
        if (c >= 0) {
            out[n++] = (char)c;
        } else {
            int len = e200_utf8_encode(ev->ch, out + n);
            if (len == 0) return 0;
            n += (size_t)len;
        }
        return n;
    }
    case E200_KEY_ENTER:
        if (alt) out[n++] = '\033';
        out[n++] = '\r';
        return n;
    case E200_KEY_ESC:
        out[n++] = '\033';
        return n;
    case E200_KEY_BACKSPACE:
        if (alt) out[n++] = '\033';
        out[n++] = ctrl ? '\b' : '\x7f';
        return n;
    case E200_KEY_TAB:
        return put_str(out, shift ? "\033[Z" : "\t");
    case E200_KEY_UP: letter = "A"; break;
    case E200_KEY_DOWN: letter = "B"; break;
    case E200_KEY_RIGHT: letter = "C"; break;
    case E200_KEY_LEFT: letter = "D"; break;
    case E200_KEY_HOME: letter = "H"; break;
    case E200_KEY_END: letter = "F"; break;
    case E200_KEY_F1: letter = "P"; break;
    case E200_KEY_F2: letter = "Q"; break;
    case E200_KEY_F3: letter = "R"; break;
    case E200_KEY_F4: letter = "S"; break;
    case E200_KEY_INSERT: tilde = 2; break;
    case E200_KEY_DELETE: tilde = 3; break;
    case E200_KEY_PAGE_UP: tilde = 5; break;
    case E200_KEY_PAGE_DOWN: tilde = 6; break;
    case E200_KEY_F5: tilde = 15; break;
    case E200_KEY_F6: tilde = 17; break;
    case E200_KEY_F7: tilde = 18; break;
    case E200_KEY_F8: tilde = 19; break;
    case E200_KEY_F9: tilde = 20; break;
    case E200_KEY_F10: tilde = 21; break;
    default: return 0;
    }

    int len;
    if (letter) {
        bool fkey = letter[0] >= 'P';
        if (m > 1) len = snprintf(out, E200_TERM_KEY_MAX, "\033[1;%d%s", m, letter);
        else if (fkey || t->app_cursor) len = snprintf(out, E200_TERM_KEY_MAX, "\033O%s", letter);
        else len = snprintf(out, E200_TERM_KEY_MAX, "\033[%s", letter);
    } else if (m > 1) {
        len = snprintf(out, E200_TERM_KEY_MAX, "\033[%d;%d~", tilde, m);
    } else {
        len = snprintf(out, E200_TERM_KEY_MAX, "\033[%d~", tilde);
    }
    return len > 0 ? (size_t)len : 0;
}

size_t e200_term_paste(const e200_term *t, const char *utf8, size_t n, char *out, size_t cap)
{
    if (!t || !utf8 || !out) return 0;
    static const char open[] = "\033[200~", close[] = "\033[201~";
    size_t o = 0, reserve = 0;
    if (t->bracketed) {
        if (cap < sizeof open - 1 + sizeof close - 1) return 0;
        memcpy(out, open, sizeof open - 1);
        o = sizeof open - 1;
        reserve = sizeof close - 1;
    }
    const char *p = utf8, *end = utf8 + n;
    while (p < end) {
        const char *q = p;
        e200_utf8_next(&q, end);
        size_t len = (size_t)(q - p);
        if (o + len + reserve > cap) break;
        if (len == 1 && *p == '\033') {
            /* dropped: pasted text must not end the bracket or start a sequence */
        } else if (len == 1 && *p == '\n') {
            out[o++] = '\r';
        } else {
            memcpy(out + o, p, len);
            o += len;
        }
        p = q;
    }
    if (t->bracketed) {
        memcpy(out + o, close, sizeof close - 1);
        o += sizeof close - 1;
    }
    return o;
}

/* ---- State out ----------------------------------------------------------- */

const e200_term_cell *e200_term_cell_at(const e200_term *t, int col, int row)
{
    if (!t || col < 0 || row < 0 || col >= t->cols || row >= t->rows) return NULL;
    if (t->view > 0 && !t->alt_on) {
        int l = t->sb_count - t->view + row;
        if (l < t->sb_count) {
            int idx = (t->sb_head + l) % t->sb_cap;
            return t->sb + (size_t)idx * (size_t)t->cols + col;
        }
        return t->main + (size_t)(l - t->sb_count) * (size_t)t->cols + col;
    }
    return t->scr + (size_t)row * (size_t)t->cols + col;
}

void e200_term_cursor(const e200_term *t, int *col, int *row, bool *visible)
{
    if (!t) return;
    if (col) *col = t->x;
    if (row) *row = t->y;
    if (visible) *visible = t->cursor_on;
}

const char *e200_term_title(const e200_term *t)
{
    return t ? t->title : "";
}

bool e200_term_take_bell(e200_term *t)
{
    if (!t) return false;
    bool b = t->bell;
    t->bell = false;
    return b;
}

bool e200_term_alt_screen(const e200_term *t)
{
    return t && t->alt_on;
}

int e200_term_scroll_view(e200_term *t, int delta)
{
    if (!t) return 0;
    if (t->alt_on) return t->view = 0;
    long v = (long)t->view + delta;
    if (v < 0) v = 0;
    if (v > t->sb_count) v = t->sb_count;
    t->view = (int)v;
    return t->view;
}

int e200_term_view_offset(const e200_term *t)
{
    return t ? t->view : 0;
}

/* ---- Drawing ------------------------------------------------------------- */

/* Arms of the box-drawing characters U+2500 to U+257F: up 1, right 2,
 * down 4, left 8. Heavy and double lines are drawn light; 0 means the
 * character is not drawn as lines. */
static const uint8_t box_arms[128] = {
    0xA, 0xA, 0x5, 0x5, 0xA, 0xA, 0x5, 0x5, 0xA, 0xA, 0x5, 0x5, /* 2500 */
    0x6, 0x6, 0x6, 0x6, 0xC, 0xC, 0xC, 0xC, 0x3, 0x3, 0x3, 0x3, /* 250C */
    0x9, 0x9, 0x9, 0x9, 0x7, 0x7, 0x7, 0x7, 0x7, 0x7, 0x7, 0x7, /* 2518 */
    0xD, 0xD, 0xD, 0xD, 0xD, 0xD, 0xD, 0xD, 0xE, 0xE, 0xE, 0xE, /* 2524 */
    0xE, 0xE, 0xE, 0xE, 0xB, 0xB, 0xB, 0xB, 0xB, 0xB, 0xB, 0xB, /* 2530 */
    0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, /* 253C */
    0xF, 0xF, 0xF, 0xF, 0xA, 0xA, 0x5, 0x5, 0xA, 0x5, 0x6, 0x6, /* 2548 */
    0x6, 0xC, 0xC, 0xC, 0x3, 0x3, 0x3, 0x9, 0x9, 0x9, 0x7, 0x7, /* 2554 */
    0x7, 0xD, 0xD, 0xD, 0xE, 0xE, 0xE, 0xB, 0xB, 0xB, 0xF, 0xF, /* 2560 */
    0xF, 0x6, 0xC, 0x9, 0x3, 0x0, 0x0, 0x0, 0x8, 0x1, 0x2, 0x4, /* 256C */
    0x8, 0x1, 0x2, 0x4, 0xA, 0x5, 0xA, 0x5,                     /* 2578 */
};

/* Draw box-drawing and block characters with lines and rectangles, so
 * they join up whatever the font. Returns false for other characters. */
static bool draw_shape(const e200_grid *g, int col, int row, uint32_t cp, unsigned attrs)
{
    e200_rect r = e200_grid_rect(g, col, row, 1, 1);
    bool inv = (attrs & E200_ATTR_INVERSE) != 0;
    e200_color ink = inv ? E200_WHITE : E200_BLACK;

    if (cp >= 0x2500 && cp <= 0x257F) {
        unsigned arms = box_arms[cp - 0x2500];
        if (!arms) return false;
        e200_grid_fill(g, col, row, 1, 1, attrs);
        int mx = r.x + r.w / 2, my = r.y + r.h / 2;
        if (arms & 8) e200_fb_hline(g->fb, r.x, my, mx - r.x + 1, ink);
        if (arms & 2) e200_fb_hline(g->fb, mx, my, r.x + r.w - mx, ink);
        if (arms & 1) e200_fb_vline(g->fb, mx, r.y, my - r.y + 1, ink);
        if (arms & 4) e200_fb_vline(g->fb, mx, my, r.y + r.h - my, ink);
        return true;
    }
    if (cp < 0x2580 || cp > 0x2595) return false;
    e200_grid_fill(g, col, row, 1, 1, attrs);
    e200_rect b = r;
    if (cp == 0x2580) {
        b.h = (int16_t)(r.h / 2);
    } else if (cp >= 0x2581 && cp <= 0x2588) { /* lower eighths, up to full */
        b.h = (int16_t)(r.h * (int)(cp - 0x2580) / 8);
        b.y = (int16_t)(r.y + r.h - b.h);
    } else if (cp >= 0x2589 && cp <= 0x258F) { /* left eighths */
        b.w = (int16_t)(r.w * (int)(0x2590 - cp) / 8);
    } else if (cp == 0x2590) {
        b.w = (int16_t)(r.w - r.w / 2);
        b.x = (int16_t)(r.x + r.w / 2);
    } else if (cp >= 0x2591 && cp <= 0x2593) { /* shades: light, medium and dark */
        e200_fb_fill_rect(g->fb, r, cp == 0x2593 ? E200_DARK : E200_LIGHT);
        return true;
    } else if (cp == 0x2594) {
        b.h = (int16_t)(r.h / 8 > 0 ? r.h / 8 : 1);
    } else { /* 0x2595, right eighth */
        b.w = (int16_t)(r.w / 8 > 0 ? r.w / 8 : 1);
        b.x = (int16_t)(r.x + r.w - b.w);
    }
    if (b.w > 0 && b.h > 0) e200_fb_fill_rect(g->fb, b, ink);
    return true;
}

static void draw_cell(const e200_grid *g, int col, int row, const e200_term_cell *c,
                      unsigned attrs)
{
    int w = (c->flags & E200_TERM_WIDE) ? 2 : 1;
    uint32_t cp = c->cp;
    if (cp == 0) cp = ' ';
    if (cp != ' ' && draw_shape(g, col, row, cp, attrs)) return;

    /* The font's idea of the width may differ from the remote program's:
     * then a box (one cell) or a geta mark (two cells) stands in. */
    int cells = 0;
    if (cp != ' ' && !e200_font_glyph(g->font, cp, &cells, NULL)) cells = 0;
    if (cp != ' ' && cells != w) cp = w == 2 ? 0x3013 : E200_REPLACEMENT_CHAR;

    char u[5];
    int n = e200_utf8_encode(cp, u);
    u[n > 0 ? n : 0] = '\0';
    e200_grid_put_field(g, col, row, w, u, attrs);
}

void e200_term_draw(const e200_term *t, const e200_grid *g, int col, int row, bool show_cursor)
{
    if (!t || !g) return;
    bool cursor = show_cursor && t->cursor_on && t->view == 0;
    int cx = t->x, cy = t->y;
    const e200_term_cell *cc = e200_term_cell_at(t, cx, cy);
    if (cc && (cc->flags & E200_TERM_WIDE_TAIL) && cx > 0) cx--;

    for (int y = 0; y < t->rows && row + y < g->rows; y++) {
        for (int x = 0; x < t->cols && col + x < g->cols; x++) {
            const e200_term_cell *c = e200_term_cell_at(t, x, y);
            if (c->flags & E200_TERM_WIDE_TAIL) continue;
            unsigned attrs = c->attrs;
            if (cursor && x == cx && y == cy) attrs ^= E200_ATTR_INVERSE;
            draw_cell(g, col + x, row + y, c, attrs);
        }
    }
}
