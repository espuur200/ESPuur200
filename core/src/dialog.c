/* Dialog boxes. See dialog.h. */
#include "e200/dialog.h"

#include <string.h>

#include "e200/menu.h"
#include "e200/utf8.h"

/* ---- State ---------------------------------------------------------------- */

static const e200_dlg_control *ctl(const e200_dialog *d, int i)
{
    return &d->spec->controls[i];
}

static int count(const e200_dialog *d)
{
    int n = d->spec->count;
    if (n > E200_DLG_MAX_CONTROLS) n = E200_DLG_MAX_CONTROLS;
    /* A field past the ones with room for their text ends the dialog. */
    for (int i = E200_DLG_MAX_FIELDS; i < n; i++)
        if (d->spec->controls[i].kind == E200_DLG_FIELD) return i;
    return n;
}

static bool can_focus(const e200_dialog *d, int i)
{
    return ctl(d, i)->kind != E200_DLG_TEXT && !d->disabled[i];
}

void e200_dialog_open(e200_dialog *d, const e200_dlg_spec *spec)
{
    memset(d, 0, sizeof *d);
    d->spec = spec;
    d->focus = -1;
    for (int i = 0; i < count(d) && d->focus < 0; i++)
        if (ctl(d, i)->kind == E200_DLG_FIELD) d->focus = i;
    for (int i = 0; i < count(d) && d->focus < 0; i++)
        if (can_focus(d, i)) d->focus = i;
}

void e200_dialog_wipe(e200_dialog *d)
{
    volatile char *v = (volatile char *)d->text;
    for (size_t k = 0; k < sizeof d->text; k++) v[k] = 0;
    memset(d->len, 0, sizeof d->len);
    memset(d->cur, 0, sizeof d->cur);
}

void e200_dialog_set_text(e200_dialog *d, int i, const char *utf8)
{
    if (i < 0 || i >= count(d) || i >= E200_DLG_MAX_FIELDS) return;
    size_t n = strlen(utf8);
    if (n >= E200_DLG_TEXT_MAX) {
        n = E200_DLG_TEXT_MAX - 1;
        while (n > 0 && ((unsigned char)utf8[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(d->text[i], utf8, n);
    d->text[i][n] = '\0';
    d->len[i] = d->cur[i] = n;
    d->whole[i] = n > 0;
}

const char *e200_dialog_text(const e200_dialog *d, int i)
{
    return i >= 0 && i < count(d) && i < E200_DLG_MAX_FIELDS ? d->text[i] : "";
}

bool e200_dialog_typing(const e200_dialog *d)
{
    return d->focus >= 0 && ctl(d, d->focus)->kind == E200_DLG_FIELD;
}

void e200_dialog_insert(e200_dialog *d, const char *utf8, size_t n)
{
    if (!e200_dialog_typing(d)) return;
    int i = d->focus;
    if (d->whole[i]) {
        d->len[i] = d->cur[i] = 0;
        d->text[i][0] = '\0';
        d->whole[i] = false;
    }
    size_t room = E200_DLG_TEXT_MAX - 1 - d->len[i];
    if (n > room) {
        n = room;
        while (n > 0 && ((unsigned char)utf8[n] & 0xC0u) == 0x80u) n--;
    }
    char *t = d->text[i];
    memmove(t + d->cur[i] + n, t + d->cur[i], d->len[i] - d->cur[i] + 1);
    memcpy(t + d->cur[i], utf8, n);
    d->len[i] += n;
    d->cur[i] += n;
}

/* ---- Keys ----------------------------------------------------------------- */

static void move_focus(e200_dialog *d, int dir)
{
    int n = count(d);
    for (int k = 1; k <= n; k++) {
        int i = ((d->focus < 0 ? 0 : d->focus) + dir * k + n * k) % n;
        if (can_focus(d, i)) {
            d->focus = i;
            return;
        }
    }
}

static size_t prev_char(const char *t, size_t pos)
{
    while (pos > 0 && ((unsigned char)t[--pos] & 0xC0u) == 0x80u) {
    }
    return pos;
}

static size_t next_char(const char *t, size_t len, size_t pos)
{
    if (pos < len) pos++;
    while (pos < len && ((unsigned char)t[pos] & 0xC0u) == 0x80u) pos++;
    return pos;
}

/* Edit the field in focus. Returns true if the key was an editing key. */
static bool field_key(e200_dialog *d, const e200_key_event *ev)
{
    int i = d->focus;
    char *t = d->text[i];
    bool plain = !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (!plain || ev->ch < 0x20) return false;
        {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (n > 0) e200_dialog_insert(d, enc, (size_t)n);
        }
        return true;
    case E200_KEY_BACKSPACE:
    case E200_KEY_DELETE:
        if (d->whole[i]) {
            d->len[i] = d->cur[i] = 0;
            t[0] = '\0';
        } else {
            size_t from = ev->key == E200_KEY_BACKSPACE ? prev_char(t, d->cur[i]) : d->cur[i];
            size_t to = ev->key == E200_KEY_BACKSPACE ? d->cur[i] : next_char(t, d->len[i], d->cur[i]);
            memmove(t + from, t + to, d->len[i] - to + 1);
            d->len[i] -= to - from;
            d->cur[i] = from;
        }
        d->whole[i] = false;
        return true;
    case E200_KEY_LEFT:
        d->cur[i] = d->whole[i] ? 0 : prev_char(t, d->cur[i]);
        d->whole[i] = false;
        return true;
    case E200_KEY_RIGHT:
        d->cur[i] = d->whole[i] ? d->len[i] : next_char(t, d->len[i], d->cur[i]);
        d->whole[i] = false;
        return true;
    case E200_KEY_HOME:
    case E200_KEY_END:
        d->cur[i] = ev->key == E200_KEY_HOME ? 0 : d->len[i];
        d->whole[i] = false;
        return true;
    default:
        return false;
    }
}

/* Go to control i by its letter: tick a check box, press a button. */
static int activate(e200_dialog *d, int i)
{
    if (!can_focus(d, i)) return 0;
    d->focus = i;
    switch (ctl(d, i)->kind) {
    case E200_DLG_CHECK: d->checked[i] = !d->checked[i]; return 0;
    case E200_DLG_RADIO:
        /* One of the run it stands in. */
        for (int k = i; k >= 0 && ctl(d, k)->kind == E200_DLG_RADIO; k--) d->checked[k] = false;
        for (int k = i; k < count(d) && ctl(d, k)->kind == E200_DLG_RADIO; k++) d->checked[k] = false;
        d->checked[i] = true;
        return 0;
    case E200_DLG_BUTTON: return ctl(d, i)->cmd;
    default: return 0;
    }
}

static int press_default(e200_dialog *d)
{
    int cmd = d->spec->default_cmd;
    for (int i = 0; i < count(d); i++)
        if (ctl(d, i)->kind == E200_DLG_BUTTON && ctl(d, i)->cmd == cmd && d->disabled[i]) return 0;
    return cmd;
}

/* Where each control was drawn, for touch. */
static struct {
    e200_rect r;
    int control;
} targets[E200_DLG_MAX_CONTROLS];
static int ntargets;

void e200_dialog_frame(void)
{
    ntargets = 0;
}

int e200_dialog_touch_targets(void)
{
    return ntargets;
}

static void add_target(e200_rect r, int control)
{
    if (ntargets < E200_DLG_MAX_CONTROLS) {
        targets[ntargets].r = r;
        targets[ntargets++].control = control;
    }
}

/* The control nearest the touch: in its columns, within a row of its middle. */
static int touched_control(const e200_key_event *ev)
{
    int px = (int)(ev->ch & 0xFFFFu), py = (int)(ev->ch >> 16);
    int best = -1, best_d = 0;
    for (int t = 0; t < ntargets; t++) {
        const e200_rect *r = &targets[t].r;
        if (px < r->x || px >= r->x + r->w) continue;
        int dy = py - (r->y + r->h / 2);
        if (dy < 0) dy = -dy;
        if (dy > r->h) continue;
        if (best < 0 || dy < best_d) {
            best = targets[t].control;
            best_d = dy;
        }
    }
    return best;
}

int e200_dialog_key(e200_dialog *d, const e200_key_event *ev)
{
    if (ev->key == E200_KEY_POINTER) {
        int i = touched_control(ev);
        if (i < 0 || !can_focus(d, i)) return 0;
        if (ctl(d, i)->kind == E200_DLG_FIELD) {
            d->focus = i;
            return 0;
        }
        return activate(d, i);
    }
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool alt = (ev->mods & E200_MOD_ALT) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    switch (ev->key) {
    case E200_KEY_ESC: return E200_DLG_CANCEL;
    case E200_KEY_F9:
        if (!ctrl && !alt) return E200_DLG_CANCEL;
        break;
    case E200_KEY_F10:
        if (!ctrl && !alt) return press_default(d);
        return 0; /* Ctrl+F10 is the host's */
    case E200_KEY_ENTER:
        if (d->focus >= 0 && ctl(d, d->focus)->kind == E200_DLG_BUTTON)
            return activate(d, d->focus);
        return press_default(d);
    case E200_KEY_TAB:
        move_focus(d, shift ? -1 : 1);
        return 0;
    case E200_KEY_DOWN:
    case E200_KEY_UP:
        move_focus(d, ev->key == E200_KEY_UP ? -1 : 1);
        return 0;
    default:
        break;
    }
    /* A button's own function key. */
    if (!ctrl && !alt) {
        for (int i = 0; i < count(d); i++) {
            const e200_dlg_control *c = ctl(d, i);
            if (c->kind == E200_DLG_BUTTON && c->fkey != E200_KEY_NONE && c->fkey == ev->key &&
                (ev->mods & E200_MOD_SHIFT) == 0)
                return d->disabled[i] ? 0 : c->cmd;
        }
    }
    bool typing = e200_dialog_typing(d);
    if (ev->key == E200_KEY_CHAR && !ctrl && (alt || !typing)) {
        uint32_t c = ev->ch >= 'A' && ev->ch <= 'Z' ? ev->ch + ('a' - 'A') : ev->ch;
        for (int i = 0; i < count(d); i++)
            if (e200_label_letter(ctl(d, i)->label) == c) return activate(d, i);
        if (!typing && c == ' ' && d->focus >= 0) return activate(d, d->focus);
        return 0;
    }
    if (typing) field_key(d, ev);
    return 0;
}

/* ---- Drawing -------------------------------------------------------------- */

#define BUTTON_GAP 2

static int button_cells(const e200_font *font, const char *label)
{
    return e200_label_cells(font, label) + 2;
}

void e200_button_draw(const e200_grid *g, int col, int row, int dy, const char *label,
                      unsigned attrs)
{
    if (!g || !label) return;
    int cells = button_cells(g->font, label);
    e200_grid at = *g;
    at.origin_y = (int16_t)(at.origin_y + dy);
    e200_grid_fill(&at, col, row, cells, 1, attrs & E200_ATTR_INVERSE);
    e200_label_put(&at, col + 1, row, label, cells - 2, attrs);

    /* The frame: a line above and on the left, E200_BUTTON_EDGE pixels on
     * the right and under the label's row, the corners cut. */
    e200_rect r = e200_grid_rect(&at, col, row, cells, 1);
    int t = E200_BUTTON_EDGE;
    e200_fb *fb = g->fb;
    e200_fb_hline(fb, r.x + 1, r.y, r.w - 2, E200_BLACK);
    e200_fb_vline(fb, r.x, r.y + 1, r.h + t - 2, E200_BLACK);
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)(r.x + r.w - t), (int16_t)(r.y + 1), (int16_t)t,
                                      (int16_t)(r.h + t - 2)},
                      E200_BLACK);
    e200_fb_fill_rect(fb, (e200_rect){(int16_t)(r.x + 1), (int16_t)(r.y + r.h), (int16_t)(r.w - 2),
                                      (int16_t)t},
                      E200_BLACK);
    e200_fb_set_pixel(fb, r.x, r.y, E200_WHITE);
    e200_fb_set_pixel(fb, r.x + r.w - 1, r.y, E200_WHITE);
}

/* Rows the buttons take in `width` cells, and the first button of each. */
static int button_rows(const e200_dialog *d, const e200_font *font, int width, int *starts)
{
    int rows = 0, used = 0;
    for (int i = 0; i < count(d); i++) {
        if (ctl(d, i)->kind != E200_DLG_BUTTON) continue;
        int w = button_cells(font, ctl(d, i)->label);
        if (rows == 0 || used + BUTTON_GAP + w > width) {
            starts[rows++] = i;
            used = w;
        } else {
            used += BUTTON_GAP + w;
        }
    }
    return rows;
}

/* A field: its text, scrolled so that the cursor shows when it has the
 * focus, with the text being composed underlined at the cursor and the
 * character there inverse; selected whole, all of it inverse. A line
 * under it marks its length. */
static void draw_field(const e200_dialog *d, int i, const e200_grid *g, int col, int row, int w,
                       const char *pre)
{
    const char *t = d->text[i];
    bool focus = d->focus == i;
    bool composing = pre && *pre;
    e200_grid_fill(g, col, row, w, 1, E200_ATTR_NORMAL);
    if (d->secret[i]) {
        /* A star a character, never the text, and the cursor after them. */
        int n = 0;
        for (size_t k = 0; k < d->len[i]; k++) n += (t[k] & 0xC0) != 0x80;
        int shown = n < w - 1 ? n : w - 1;
        for (int k = 0; k < shown; k++) e200_grid_put(g, col + k, row, "*", 1, E200_ATTR_NORMAL);
        if (focus && shown < w) e200_grid_put(g, col + shown, row, " ", 1, E200_ATTR_INVERSE);
        e200_rect r = e200_grid_rect(g, col, row, w, 1);
        e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_BLACK);
        return;
    }
    if (!focus || (d->whole[i] && !composing)) {
        e200_grid_put(g, col, row, t, w, focus ? E200_ATTR_INVERSE : E200_ATTR_NORMAL);
    } else {
        /* Start late enough that what is before the cursor, the text
         * being composed and the cursor's cell fit. */
        int need = (composing ? e200_text_cells(g->font, pre) : 0) + 1;
        size_t from = 0;
        char head[E200_DLG_TEXT_MAX];
        for (;;) {
            size_t n = d->cur[i] - from;
            memcpy(head, t + from, n);
            head[n] = '\0';
            if (e200_text_cells(g->font, head) + need <= w || from >= d->cur[i]) break;
            from = next_char(t, d->len[i], from);
        }
        int x = e200_grid_put(g, col, row, head, w, E200_ATTR_NORMAL);
        if (composing) x += e200_grid_put(g, col + x, row, pre, w - x, E200_ATTR_UNDERLINE);
        const char *rest = t + d->cur[i], *end = t + d->len[i], *p = rest;
        char one[8] = " ";
        if (rest < end) {
            e200_utf8_next(&p, end);
            memcpy(one, rest, (size_t)(p - rest));
            one[p - rest] = '\0';
        }
        if (x < w) x += e200_grid_put(g, col + x, row, one, w - x, E200_ATTR_INVERSE);
        if (x < w) e200_grid_put(g, col + x, row, p, w - x, E200_ATTR_NORMAL);
    }
    e200_rect r = e200_grid_rect(g, col, row, w, 1);
    e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_BLACK);
}

/* The bytes of the next line of `s` that fit in `width` cells: up to the
 * last space that lets it fit, or as many characters as fit. */
static size_t text_line(const e200_font *font, const char *s, const char *end, int width)
{
    char buf[E200_DLG_TEXT_MAX];
    size_t fit = 0, space = 0;
    const char *p = s;
    while (p < end) {
        const char *q = p;
        e200_utf8_next(&q, end);
        size_t n = (size_t)(q - s);
        if (n >= sizeof buf) break;
        memcpy(buf, s, n);
        buf[n] = '\0';
        if (e200_text_cells(font, buf) > width) break;
        fit = n;
        if (*p == ' ') space = (size_t)(p - s);
        p = q;
    }
    if (p < end && space > 0) return space;
    if (fit == 0 && p < end) {
        const char *q = p;
        e200_utf8_next(&q, end); /* at least one character, so it ends */
        return (size_t)(q - s);
    }
    return fit;
}

/* How many lines text_line makes of a label. */
static int text_lines(const e200_font *font, const char *s, int width)
{
    const char *end = s + strlen(s);
    if (e200_label_cells(font, s) <= width || width <= 0) return 1;
    int lines = 0;
    while (s < end) {
        s += text_line(font, s, end, width);
        while (s < end && *s == ' ') s++;
        lines++;
    }
    return lines > 0 ? lines : 1;
}

void e200_dialog_draw(const e200_dialog *d, const e200_grid *g, const e200_layout *l,
                      const char *pre, int *free_row)
{
    const e200_region c = l->content;
    const e200_font *font = g->font;
    int n = count(d);

    /* Width: the title, the widest field label with room to type, the
     * check boxes and texts, and the buttons on one row if they fit. */
    int label_w = 0, w = e200_text_cells(font, d->spec->title) + 4, lines = 0;
    int buttons_w = 0, nbuttons = 0;
    for (int i = 0; i < n; i++) {
        const e200_dlg_control *k = ctl(d, i);
        int lw = e200_label_cells(font, k->label);
        switch (k->kind) {
        case E200_DLG_FIELD:
            if (lw > label_w) label_w = lw;
            lines++;
            break;
        case E200_DLG_CHECK:
        case E200_DLG_RADIO:
            if (lw + 6 > w) w = lw + 6;
            lines++;
            break;
        case E200_DLG_TEXT:
            if (lw + 4 > w) w = lw + 4;
            break; /* its lines once the width is known */
        case E200_DLG_BUTTON:
            buttons_w += (nbuttons++ ? BUTTON_GAP : 0) + button_cells(font, k->label);
            break;
        }
    }
    if (label_w > 0 && label_w + 1 + 24 + 2 > w) w = label_w + 1 + 24 + 2;
    if (buttons_w + 4 > w) w = buttons_w + 4;
    if (d->spec->bottom || w > c.cols) w = c.cols;
    int inner = w - 2;
    for (int i = 0; i < n; i++)
        if (ctl(d, i)->kind == E200_DLG_TEXT) lines += text_lines(font, ctl(d, i)->label, inner);
    int starts[E200_DLG_MAX_CONTROLS];
    int brows = button_rows(d, font, inner, starts);
    int h = 1 + lines + brows;
    bool bottom = d->spec->bottom;

    /* The buttons' edges go below their rows: each row of buttons after
     * the first starts that much lower, and under the last a blank line
     * comes before the box's own. The rows those pixels and the box's
     * shadow reach into are kept free of the content too. */
    e200_rect cell = e200_grid_rect(g, 0, 0, 1, 1);
    int16_t sx = (int16_t)(cell.w / 2 > 2 ? cell.w / 2 : 2);
    int edge = E200_BUTTON_EDGE + 1;
    int ext = brows > 0 ? brows * edge + 1 : 0;
    int ext_rows = ext > 0 ? (ext + (bottom ? 0 : sx) + cell.h - 1) / cell.h : 0;
    if (h + ext_rows > c.rows) h = c.rows - ext_rows;
    int col = c.col + (c.cols - w) / 2;
    int row = bottom ? c.row + c.rows - ext_rows - h : c.row + (c.rows - h - ext_rows) / 2;
    if (free_row) {
        int below = row + h + ext_rows;
        *free_row = bottom ? row - 1 : (below < c.row + c.rows ? below : c.row);
    }

    /* The box, as the calculator's: shadow, paper, frame, title. At the
     * foot of the screen it fills the rows kept for the buttons' edges. */
    e200_box_draw(g, col, row, w, h, bottom ? ext_rows * cell.h : ext, d->spec->title, !bottom);

    ntargets = 0;
    int y = row + 1;
    for (int i = 0; i < n && y < row + h; i++) {
        const e200_dlg_control *k = ctl(d, i);
        if (k->kind == E200_DLG_FIELD || k->kind == E200_DLG_CHECK || k->kind == E200_DLG_RADIO)
            add_target(e200_grid_rect(g, col + 1, y, inner, 1), i);
        bool focus = d->focus == i;
        unsigned dim = d->disabled[i] ? E200_ATTR_DIM : 0u;
        switch (k->kind) {
        case E200_DLG_FIELD: {
            e200_label_put(g, col + 1, y, k->label, label_w, E200_ATTR_NORMAL | dim);
            int fx = col + 1 + label_w + 1;
            draw_field(d, i, g, fx, y, col + w - 1 - fx, focus ? pre : NULL);
            y++;
            break;
        }
        case E200_DLG_CHECK:
        case E200_DLG_RADIO:
            if (k->kind == E200_DLG_CHECK)
                e200_grid_put(g, col + 1, y, d->checked[i] ? "[x]" : "[ ]", 3, E200_ATTR_NORMAL);
            else
                e200_grid_put(g, col + 1, y, d->checked[i] ? "(*)" : "( )", 3, E200_ATTR_NORMAL);
            e200_label_put(g, col + 5, y, k->label, inner - 4,
                           (focus ? E200_ATTR_INVERSE : E200_ATTR_NORMAL) | dim);
            y++;
            break;
        case E200_DLG_TEXT: {
            int lw = e200_label_cells(font, k->label);
            if (lw <= inner) {
                e200_label_put(g, col + (w - lw) / 2, y, k->label, inner, E200_ATTR_NORMAL);
                y++;
                break;
            }
            /* Too wide for the screen (a host key's fingerprint on a
             * small one): wrapped, from the left, so all of it shows. */
            const char *t = k->label, *end = t + strlen(t);
            while (t < end && y < row + h) {
                size_t len = text_line(font, t, end, inner);
                char part[E200_DLG_TEXT_MAX];
                memcpy(part, t, len);
                part[len] = '\0';
                e200_grid_put(g, col + 1, y, part, inner, E200_ATTR_NORMAL);
                y++;
                t += len;
                while (t < end && *t == ' ') t++;
            }
            break;
        }
        default:
            break;
        }
    }

    /* The buttons, each row centred. */
    for (int r = 0; r < brows && y < row + h; r++, y++) {
        int end = r + 1 < brows ? starts[r + 1] : n;
        int rw = 0;
        for (int i = starts[r]; i < end; i++)
            if (ctl(d, i)->kind == E200_DLG_BUTTON)
                rw += (rw ? BUTTON_GAP : 0) + button_cells(font, ctl(d, i)->label);
        int x = col + (w - rw) / 2;
        for (int i = starts[r]; i < end; i++) {
            const e200_dlg_control *k = ctl(d, i);
            if (k->kind != E200_DLG_BUTTON) continue;
            unsigned attrs = (d->focus == i ? E200_ATTR_INVERSE : E200_ATTR_NORMAL) |
                             (d->disabled[i] ? E200_ATTR_DIM : 0u);
            e200_rect br = e200_grid_rect(g, x, y, button_cells(font, k->label), 1);
            br.y = (int16_t)(br.y + r * edge);
            br.h = (int16_t)(br.h + E200_BUTTON_EDGE);
            add_target(br, i);
            e200_button_draw(g, x, y, r * edge, k->label, attrs);
            x += button_cells(font, k->label) + BUTTON_GAP;
        }
    }
}
