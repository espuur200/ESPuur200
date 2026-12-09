/* Help pages with cross-references. See help.h. */
#include "e200/help.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

/* ---- Laying out a page ------------------------------------------------------ */

/* What the layout gives for each piece of text placed: a word, or a space
 * inside a cross-reference (drawn so that the reference reads as one). */
typedef void (*piece_fn)(void *ctx, int row, int col, const char *s, size_t n, int link);

#define WORD_MAX 128

/* The indent for the rows a line wraps onto: after the first gap of two
 * spaces or more, when that is in the first half of the row. */
static int hang(const e200_font *font, const char *t, const char *eol, int width)
{
    const char *p = t;
    while (p < eol && *p == ' ') p++;
    for (; p + 2 < eol; p++) {
        if (p[0] == ' ' && p[1] == ' ') {
            const char *q = p;
            while (q < eol && *q == ' ') q++;
            if (q == eol) return 0;
            char head[WORD_MAX];
            size_t n = (size_t)(q - t) < sizeof head - 1 ? (size_t)(q - t) : sizeof head - 1;
            memcpy(head, t, n);
            head[n] = '\0';
            int cells = e200_text_cells(font, head);
            return cells <= width / 2 ? cells : 0;
        }
    }
    return 0;
}

static int cells_of(const e200_font *font, const char *s, size_t n)
{
    char buf[WORD_MAX];
    if (n > sizeof buf - 1) n = sizeof buf - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    return e200_text_cells(font, buf);
}

static size_t char_len(const char *s, size_t n)
{
    size_t k = 1;
    while (k < n && ((unsigned char)s[k] & 0xC0u) == 0x80u) k++;
    return k;
}

/* The cells of the text from s to the next space or the line's end, as
 * shown: braces and the targets of cross-references left out. */
static int run_cells(const e200_font *font, const char *s, const char *eol)
{
    char buf[WORD_MAX];
    size_t n = 0;
    bool target = false;
    for (; s < eol && *s != ' ' && n + 1 < sizeof buf; s++) {
        if (*s == '{') continue;
        if (*s == '|') target = true;
        if (*s == '}') {
            target = false;
            continue;
        }
        if (!target) buf[n++] = *s;
    }
    buf[n] = '\0';
    return e200_text_cells(font, buf);
}

/* A page's text: the fonts' notice for the page that shows it. */
static const char *page_text(const e200_help_page *p)
{
    if (p->text == e200_help_fonts_notice) {
        const char *n = e200_font_notice();
        if (n) return n;
    }
    return p->text;
}

/* Lay out page `p` in `width` cells, calling fn for each piece (fn may be
 * NULL). Returns the rows it takes. */
static int walk(const e200_help_page *p, const e200_font *font, int width, piece_fn fn, void *ctx)
{
    if (width < 8) width = 8;
    const char *t = page_text(p);
    int row = 0, links = 0;
    while (*t) {
        const char *eol = strchr(t, '\n');
        if (!eol) eol = t + strlen(t);
        int indent = hang(font, t, eol, width);
        int col = 0, link = -1;
        const char *s = t;
        while (s < eol) {
            if (*s == '{') {
                link = links++;
                s++;
                continue;
            }
            if (*s == '|' && link >= 0) { /* past the target, to the closing brace */
                while (s < eol && *s != '}') s++;
                if (s < eol) s++;
                link = -1;
                continue;
            }
            if (*s == ' ') {
                const char *e = s;
                while (e < eol && *e == ' ') e++;
                int n = (int)(e - s);
                if (col + n >= width) { /* a break: the spaces go */
                    row++;
                    col = indent;
                } else {
                    if (link >= 0 && fn && col > 0) fn(ctx, row, col, s, (size_t)n, link);
                    col += n;
                }
                s = e;
                continue;
            }
            const char *e = s;
            while (e < eol && *e != ' ' && *e != '{' && !(link >= 0 && *e == '|')) e++;
            size_t n = (size_t)(e - s);
            int w = cells_of(font, s, n);
            /* A run with no space in it, such as "(more)" around a link,
             * breaks as one word. */
            bool run_start = s == t || s[-1] == ' ';
            int run = run_start ? run_cells(font, s, eol) : w;
            if (col + (run > w ? run : w) > width && col > indent && run <= width - indent) {
                row++;
                col = indent;
            }
            if (col + w <= width) {
                if (fn) fn(ctx, row, col, s, n, link);
                col += w;
            } else {
                /* Longer than a row: a character at a time. */
                for (size_t i = 0; i < n;) {
                    size_t k = char_len(s + i, n - i);
                    int cw = cells_of(font, s + i, k);
                    if (col + cw > width) {
                        row++;
                        col = indent;
                    }
                    if (fn) fn(ctx, row, col, s + i, k, link);
                    col += cw;
                    i += k;
                }
            }
            s = e;
        }
        row++;
        t = *eol ? eol + 1 : eol;
    }
    return row;
}

/* The target of cross-reference k on the page, into out. */
static bool link_target(const e200_help_page *p, int k, char *out, size_t cap)
{
    const char *s = page_text(p);
    for (int i = 0; (s = strchr(s, '{')) != NULL; i++, s++) {
        if (i != k) continue;
        const char *bar = strchr(s, '|'), *end = strchr(s, '}');
        if (!bar || !end || bar > end) return false;
        size_t n = (size_t)(end - bar - 1);
        if (n >= cap) return false;
        memcpy(out, bar + 1, n);
        out[n] = '\0';
        return true;
    }
    return false;
}

static int link_count(const e200_help_page *p)
{
    int n = 0;
    for (const char *s = page_text(p); (s = strchr(s, '{')) != NULL; s++) n++;
    return n;
}

struct find_link {
    int link, row;
};

static void find_link_piece(void *ctx, int row, int col, const char *s, size_t n, int link)
{
    (void)col;
    (void)s;
    (void)n;
    struct find_link *f = ctx;
    if (link == f->link && f->row < 0) f->row = row;
}

/* ---- Keys ------------------------------------------------------------------- */

static int find_page(const e200_help_book *b, const char *id)
{
    for (int i = 0; id && i < b->count; i++)
        if (strcmp(b->pages[i].id, id) == 0) return i;
    return -1;
}

static void show(e200_help *h, int page)
{
    h->page = page;
    h->top = 0;
    h->link = link_count(&h->book->pages[page]) > 0 ? 0 : -1;
}

void e200_help_open(e200_help *h, const e200_help_book *book, const char *id)
{
    memset(h, 0, sizeof *h);
    h->book = book;
    int p = find_page(book, id);
    show(h, p < 0 ? 0 : p);
}

const char *e200_help_page_id(const e200_help *h)
{
    return h->book->pages[h->page].id;
}

/* Go to another page, remembering this one for Back. */
static void go(e200_help *h, int page)
{
    if (page < 0 || page == h->page) return;
    if (h->nback == E200_HELP_BACK) {
        memmove(h->back_page, h->back_page + 1, (E200_HELP_BACK - 1) * sizeof h->back_page[0]);
        memmove(h->back_top, h->back_top + 1, (E200_HELP_BACK - 1) * sizeof h->back_top[0]);
        h->nback--;
    }
    h->back_page[h->nback] = h->page;
    h->back_top[h->nback] = h->top;
    h->nback++;
    show(h, page);
}

/* The width the page was last drawn in, or a guess before that. */
static int text_width(const e200_help *h)
{
    return h->rows > 0 && h->width > 0 ? h->width : 38;
}

/* Scroll so that the chosen cross-reference shows. */
static void reveal(e200_help *h)
{
    if (h->link < 0 || !h->font) return;
    struct find_link f = {h->link, -1};
    walk(&h->book->pages[h->page], h->font, text_width(h), find_link_piece, &f);
    int rows = h->rows > 0 ? h->rows : 1;
    if (f.row < 0) return;
    if (f.row < h->top) h->top = f.row;
    if (f.row >= h->top + rows) h->top = f.row - rows + 1;
}

bool e200_help_key(e200_help *h, const e200_key_event *ev)
{
    const e200_help_page *p = &h->book->pages[h->page];
    bool ctrl = (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    int rows = h->rows > 0 ? h->rows : 1;
    /* Before the first draw the page's length is not known: no limit
     * below, the draw puts it right. */
    int total = h->font ? walk(p, h->font, text_width(h), NULL, NULL) : 0;
    int last = !h->font ? INT_MAX : total > rows ? total - rows : 0;
    int links = link_count(p);
    switch (ev->key) {
    case E200_KEY_ESC: return false;
    case E200_KEY_F9:
        if (!ctrl) return false;
        break;
    case E200_KEY_F1:
        if (!ctrl) go(h, 0);
        break;
    case E200_KEY_F3:
        if (!ctrl) go(h, find_page(h->book, "help"));
        break;
    case E200_KEY_F8:
    case E200_KEY_BACKSPACE:
        if (h->nback > 0) {
            h->nback--;
            show(h, h->back_page[h->nback]);
            h->top = h->back_top[h->nback];
        }
        break;
    case E200_KEY_TAB:
    case E200_KEY_RIGHT:
    case E200_KEY_LEFT: {
        bool back = ev->key == E200_KEY_LEFT || (ev->key == E200_KEY_TAB && shift);
        if (links > 0) {
            h->link = (h->link + (back ? links - 1 : 1)) % links;
            reveal(h);
        }
        break;
    }
    case E200_KEY_ENTER: {
        char id[64];
        if (h->link >= 0 && link_target(p, h->link, id, sizeof id)) go(h, find_page(h->book, id));
        break;
    }
    case E200_KEY_UP: h->top--; break;
    case E200_KEY_DOWN: h->top++; break;
    case E200_KEY_PAGE_UP:
    case E200_KEY_F6: h->top -= rows > 1 ? rows - 1 : 1; break;
    case E200_KEY_PAGE_DOWN:
    case E200_KEY_F7: h->top += rows > 1 ? rows - 1 : 1; break;
    case E200_KEY_HOME: h->top = 0; break;
    case E200_KEY_END: h->top = last; break;
    default: break;
    }
    if (h->page == (int)(p - h->book->pages)) {
        if (h->top > last) h->top = last;
        if (h->top < 0) h->top = 0;
    }
    return true;
}

/* ---- Drawing ---------------------------------------------------------------- */

struct draw_ctx {
    const e200_help *h;
    const e200_grid *g;
    int col, row, rows;
};

static void draw_piece(void *ctx, int row, int col, const char *s, size_t n, int link)
{
    struct draw_ctx *d = ctx;
    int y = row - d->h->top;
    if (y < 0 || y >= d->rows) return;
    char buf[WORD_MAX];
    if (n > sizeof buf - 1) n = sizeof buf - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    unsigned attrs = link < 0 ? E200_ATTR_NORMAL
                     : link == d->h->link ? E200_ATTR_INVERSE
                                          : E200_ATTR_UNDERLINE;
    e200_grid_put(d->g, d->col + col, d->row + y, buf, -1, attrs);
}

void e200_help_draw(e200_help *h, const e200_grid *g, const e200_layout *l)
{
    const e200_region c = l->content;
    const e200_help_page *p = &h->book->pages[h->page];
    e200_grid_fill(g, c.col, c.row, c.cols, c.rows, E200_ATTR_NORMAL);

    /* The topic's title, as Memo's window has it, with a rule under it. */
    int tw = e200_text_cells(g->font, p->title);
    e200_grid_put(g, c.col + (tw < c.cols ? (c.cols - tw) / 2 : 0), c.row, p->title, c.cols,
                  E200_ATTR_BOLD);
    e200_rect r = e200_grid_rect(g, c.col, c.row, c.cols, 1);
    e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_BLACK);

    h->font = g->font;
    h->width = c.cols - 2;
    h->rows = c.rows > 1 ? c.rows - 1 : 1;
    int total = walk(p, g->font, h->width, NULL, NULL);
    int last = total > h->rows ? total - h->rows : 0;
    if (h->top > last) h->top = last;
    struct draw_ctx d = {h, g, c.col + 1, c.row + 1, h->rows};
    walk(p, g->font, h->width, draw_piece, &d);

    char info[40];
    int shown = total - h->top < h->rows ? total - h->top : h->rows;
    snprintf(info, sizeof info, "%d-%d/%d", h->top + 1, h->top + shown, total);
    e200_status_draw(g, l, h->book->name, info);
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "Index", "", "HlpKeys", "", "", "PgUp", "PgDn", "Back", "Cancel", "",
    };
    e200_keybar_draw(g, l, keys);
}
