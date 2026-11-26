/* The calculator app (calc_app.h). */
#include "e200/calc_app.h"

#include <stdio.h>
#include <string.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/layout.h"

/* The calculator is kept this long after the last change. */
#define SAVE_AFTER_MS 2000
/* The widest number shown: "-9.99999999999e-99" is 18 cells. */
#define VALUE_CELLS 20
/* A stack or register line: a label of 2, a blank, the number. */
#define LINE_CELLS (VALUE_CELLS + 3)

void e200_calc_app_init(e200_calc_app *a, const e200_display_profile *profile)
{
    memset(a, 0, sizeof *a);
    e200_calc_init(&a->calc);
    a->profile = *profile;
    a->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    a->show_regs = true;
    a->note_reg = -1;
}

void e200_calc_app_set_file(e200_calc_app *a, const char *file)
{
    a->file = file;
    if (file) e200_calc_load(&a->calc, file);
    a->dirty = false;
}

bool e200_calc_app_save(e200_calc_app *a)
{
    if (!a->dirty || !a->file) return true;
    if (!e200_calc_save(&a->calc, a->file)) return false;
    a->dirty = false;
    return true;
}

static void changed(e200_calc_app *a)
{
    a->dirty = true;
    a->stamp = true;
}

/* The 200LX's boxes and words: an overflow is an Information Message, a
 * result that cannot be had an Error Message. An underflow (zero) says
 * nothing, as there. */
static void report(e200_calc_app *a, e200_dec_status s)
{
    switch (s) {
    case E200_DEC_OVERFLOW:
        a->box = E200_CALC_BOX_INFO;
        a->box_text = "Overflow";
        break;
    case E200_DEC_DIV_ZERO:
        a->box = E200_CALC_BOX_ERROR;
        a->box_text = "Can't divide by 0";
        break;
    case E200_DEC_INVALID:
        a->box = E200_CALC_BOX_ERROR;
        a->box_text = "Can't take square root of a negative number";
        break;
    default: break;
    }
}

/* STO into `reg`; on success the calc line shows the register if the
 * screen does not. */
static e200_dec_status store(e200_calc_app *a, int reg, char op)
{
    e200_dec_status s = e200_calc_store(&a->calc, reg, op);
    if (s != E200_DEC_DIV_ZERO && s != E200_DEC_INVALID) a->note_reg = reg;
    return s;
}

/* ---- Keys ---------------------------------------------------------------- */

static bool is_plain(const e200_key_event *ev)
{
    return !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
}

static int digit_of(const e200_key_event *ev)
{
    if (ev->key != E200_KEY_CHAR || !is_plain(ev) || ev->ch < '0' || ev->ch > '9') return -1;
    return (int)(ev->ch - '0');
}

/* The letter of a plain character key, lower case, or 0. */
static char letter_of(const e200_key_event *ev)
{
    if (ev->key != E200_KEY_CHAR || !is_plain(ev) || ev->ch > 0x7F) return 0;
    char c = (char)ev->ch;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return c >= 'a' && c <= 'z' ? c : 0;
}

static bool is_cancel(const e200_key_event *ev)
{
    return ev->key == E200_KEY_ESC || ev->key == E200_KEY_BACKSPACE ||
           (ev->key == E200_KEY_F9 && is_plain(ev));
}

static const char *const help_lines[] = {
    "0-9 . e    Type a number (e: exponent)",
    "Enter, =   Enter: X copied to Y",
    "+ - * /    Y with X",
    "%          X% of Y (Y kept)",
    "Z          Square root",
    "X          1/X",
    "L          Change sign",
    "C          X and Y swapped",
    "V          Roll the stack down",
    "B          Last X",
    "N, digit   STO: X to register 0-9",
    "N + digit  STO+ (also - * /)",
    "M, digit   RCL: register to X",
    "Backspace  Take back, or clear X",
    "Del        Clear X",
    "",
    "F2         Format: Fix, Sci, Eng, All",
    "F3         Clear the stack or registers",
    "F5         Registers",
    "F7, F8     ->M, RM: register 0",
    "F9, F10    M+, M-: register 0",
    "Ctrl+Q     Close",
    "Ctrl+F10   The app used last",
    "Fn+8       Applications (Tab5: Sym+&)",
};
#define HELP_LINES ((int)(sizeof help_lines / sizeof help_lines[0]))

static void key_help(e200_calc_app *a, const e200_key_event *ev)
{
    int rows = a->help_rows > 0 ? a->help_rows : 1;
    int last = HELP_LINES > rows ? HELP_LINES - rows : 0;
    int step = rows > 1 ? rows - 1 : 1;
    switch (ev->key) {
    case E200_KEY_UP: a->help_top--; break;
    case E200_KEY_DOWN: a->help_top++; break;
    case E200_KEY_PAGE_UP: a->help_top -= step; break;
    case E200_KEY_PAGE_DOWN: a->help_top += step; break;
    case E200_KEY_HOME: a->help_top = 0; break;
    case E200_KEY_END: a->help_top = last; break;
    case E200_KEY_ESC:
    case E200_KEY_ENTER:
    case E200_KEY_F1:
    case E200_KEY_F9:
    case E200_KEY_F10: a->mode = E200_CALC_APP_MAIN; break;
    default: break;
    }
    if (a->help_top > last) a->help_top = last;
    if (a->help_top < 0) a->help_top = 0;
}

/* A prompt that waits for one more key (STO, RCL, Format, Clear). */
static void key_prompt(e200_calc_app *a, const e200_key_event *ev)
{
    if (is_cancel(ev)) {
        a->mode = E200_CALC_APP_MAIN;
        a->sto_op = 0;
        return;
    }
    int d = digit_of(ev);
    char l = letter_of(ev);
    switch (a->mode) {
    case E200_CALC_APP_STO:
        if (ev->key == E200_KEY_CHAR && is_plain(ev) &&
            (ev->ch == '+' || ev->ch == '-' || ev->ch == '*' || ev->ch == '/')) {
            a->sto_op = (char)ev->ch;
        } else if (d >= 0) {
            report(a, store(a, d, a->sto_op));
            a->sto_op = 0;
            a->mode = E200_CALC_APP_MAIN;
            changed(a);
        }
        break;
    case E200_CALC_APP_RCL:
        if (d >= 0) {
            report(a, e200_calc_recall(&a->calc, d));
            a->mode = E200_CALC_APP_MAIN;
            changed(a);
        }
        break;
    case E200_CALC_APP_FORMAT:
        if (l == 'a') {
            a->calc.style = E200_DEC_ALL;
            a->mode = E200_CALC_APP_MAIN;
            changed(a);
        } else if (l == 'f' || l == 's' || l == 'e') {
            a->pending_style = l == 'f' ? E200_DEC_FIX : l == 's' ? E200_DEC_SCI : E200_DEC_ENG;
            a->mode = E200_CALC_APP_PLACES;
        }
        break;
    case E200_CALC_APP_PLACES:
        if (d >= 0) {
            a->calc.style = a->pending_style;
            a->calc.places = d;
            a->mode = E200_CALC_APP_MAIN;
            changed(a);
        }
        break;
    case E200_CALC_APP_CLEAR:
        if (l == 's' || l == 'r') {
            e200_calc_do(&a->calc, l == 's' ? E200_CALC_CLEAR_STACK : E200_CALC_CLEAR_REGS);
            a->mode = E200_CALC_APP_MAIN;
            changed(a);
        }
        break;
    default: break;
    }
}

static void key_char(e200_calc_app *a, uint32_t ch)
{
    e200_calc *c = &a->calc;
    e200_dec_status s = E200_DEC_OK;
    if ((ch >= '0' && ch <= '9') || ch == '.') {
        e200_calc_type(c, (char)ch);
    } else if (ch == 'e' || ch == 'E') {
        e200_calc_type(c, 'e');
    } else {
        switch (ch) {
        case '+': s = e200_calc_do(c, E200_CALC_ADD); break;
        case '-': s = e200_calc_do(c, E200_CALC_SUB); break;
        case '*': s = e200_calc_do(c, E200_CALC_MUL); break;
        case '/': s = e200_calc_do(c, E200_CALC_DIV); break;
        case '%': s = e200_calc_do(c, E200_CALC_PERCENT); break;
        case '=': s = e200_calc_do(c, E200_CALC_ENTER); break;
        case 'z': case 'Z': s = e200_calc_do(c, E200_CALC_SQRT); break;
        case 'x': case 'X': s = e200_calc_do(c, E200_CALC_INVERSE); break;
        case 'l': case 'L': s = e200_calc_do(c, E200_CALC_CHS); break;
        case 'c': case 'C': s = e200_calc_do(c, E200_CALC_SWAP); break;
        case 'v': case 'V': s = e200_calc_do(c, E200_CALC_ROLL_DOWN); break;
        case 'b': case 'B': s = e200_calc_do(c, E200_CALC_LAST_X); break;
        case 'n': case 'N':
            a->mode = E200_CALC_APP_STO;
            a->sto_op = 0;
            return;
        case 'm': case 'M': a->mode = E200_CALC_APP_RCL; return;
        default: return;
        }
    }
    report(a, s);
    changed(a);
}

static e200_host_result key(void *self, const e200_key_event *ev)
{
    e200_calc_app *a = self;
    if (ev->key == E200_KEY_QUIT ||
        (ev->key == E200_KEY_CHAR && (ev->mods & E200_MOD_CTRL) && !(ev->mods & E200_MOD_ALT) &&
         (ev->ch == 'q' || ev->ch == 'Q'))) {
        e200_calc_app_save(a);
        a->mode = E200_CALC_APP_MAIN;
        return E200_HOST_EXIT;
    }
    if (a->box == E200_CALC_BOX_ERROR) {
        if (ev->key == E200_KEY_ENTER || ev->key == E200_KEY_ESC ||
            (ev->key == E200_KEY_F10 && is_plain(ev)))
            a->box = E200_CALC_BOX_NONE;
        return E200_HOST_STAY;
    }
    a->box = E200_CALC_BOX_NONE; /* an information box: the key goes on */
    a->msg[0] = '\0';
    a->note_reg = -1;
    if (a->mode == E200_CALC_APP_HELP) {
        key_help(a, ev);
        return E200_HOST_STAY;
    }
    if (a->mode != E200_CALC_APP_MAIN) {
        key_prompt(a, ev);
        return E200_HOST_STAY;
    }
    bool plain = is_plain(ev);
    e200_calc *c = &a->calc;
    e200_dec_status s = E200_DEC_OK;
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (plain) key_char(a, ev->ch);
        return E200_HOST_STAY;
    case E200_KEY_ENTER: s = e200_calc_do(c, E200_CALC_ENTER); break;
    case E200_KEY_BACKSPACE: e200_calc_backspace(c); break;
    case E200_KEY_DELETE: s = e200_calc_do(c, E200_CALC_CLEAR_X); break;
    case E200_KEY_F1:
        if (plain) {
            a->mode = E200_CALC_APP_HELP;
            a->help_top = 0;
        }
        return E200_HOST_STAY;
    case E200_KEY_F2:
        if (plain) a->mode = E200_CALC_APP_FORMAT;
        return E200_HOST_STAY;
    case E200_KEY_F3:
        if (plain) a->mode = E200_CALC_APP_CLEAR;
        return E200_HOST_STAY;
    case E200_KEY_F5:
        if (plain) a->show_regs = !a->show_regs;
        return E200_HOST_STAY;
    case E200_KEY_F7:
        if (!plain) return E200_HOST_STAY;
        s = store(a, 0, 0);
        break;
    case E200_KEY_F8:
        if (!plain) return E200_HOST_STAY;
        s = e200_calc_recall(c, 0);
        break;
    case E200_KEY_F9:
        if (!plain) return E200_HOST_STAY;
        s = store(a, 0, '+');
        break;
    case E200_KEY_F10:
        if (!plain) return E200_HOST_STAY;
        s = store(a, 0, '-');
        break;
    default: return E200_HOST_STAY;
    }
    report(a, s);
    changed(a);
    return E200_HOST_STAY;
}

/* ---- Drawing ------------------------------------------------------------- */

static void style_text(const e200_calc *c, char *out, size_t cap)
{
    switch (c->style) {
    case E200_DEC_SCI: snprintf(out, cap, "Sci %d", c->places); break;
    case E200_DEC_ENG: snprintf(out, cap, "Eng %d", c->places); break;
    case E200_DEC_ALL: snprintf(out, cap, "All"); break;
    default: snprintf(out, cap, "Fix %d", c->places); break;
    }
}

static void put_number(const e200_grid *g, const e200_calc *c, e200_dec v, int right, int row)
{
    char s[E200_DEC_TEXT_MAX];
    e200_dec_format(v, c->style, c->places, true, s, sizeof s);
    int w = e200_text_cells(g->font, s);
    e200_grid_put(g, right - w + 1, row, s, w, E200_ATTR_NORMAL);
}

/* The number being typed, with commas in its whole part. */
static void entry_text(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    const char *p = in;
    if (*p == '-' && n + 1 < cap) out[n++] = *p++;
    int whole = 0;
    while (p[whole] >= '0' && p[whole] <= '9') whole++;
    for (int i = 0; i < whole && n + 1 < cap; i++) {
        out[n++] = p[i];
        int left = whole - 1 - i;
        if (left > 0 && left % 3 == 0 && n + 1 < cap) out[n++] = ',';
    }
    for (p += whole; *p && n + 1 < cap; p++) out[n++] = *p;
    out[n] = '\0';
}

/* A label and a number ending at `right`. */
static void put_line(const e200_grid *g, const e200_calc *c, const char *label, e200_dec v,
                     int right, int row)
{
    e200_grid_put(g, right - LINE_CELLS + 1, row, label, 2, E200_ATTR_NORMAL);
    put_number(g, c, v, right, row);
}

static void draw_help(e200_calc_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region c = l->content;
    int rows = c.rows;
    a->help_rows = rows;
    int last = HELP_LINES > rows ? HELP_LINES - rows : 0;
    if (a->help_top > last) a->help_top = last;
    for (int i = 0; i < rows && a->help_top + i < HELP_LINES; i++)
        e200_grid_put(g, c.col + 1, c.row + i, help_lines[a->help_top + i], c.cols - 2,
                      E200_ATTR_NORMAL);
    char info[24];
    int shown = HELP_LINES < rows ? HELP_LINES : rows;
    snprintf(info, sizeof info, "%d-%d/%d", a->help_top + 1, a->help_top + shown, HELP_LINES);
    e200_status_draw(g, l, "Calculator keys", info);
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Close", "",
    };
    e200_keybar_draw(g, l, keys);
}

/* Up to `max` lines of at most `width` cells from `text`, broken at
 * spaces (ASCII only, as the messages are). Returns the count. */
static int wrap(const char *text, int width, char lines[][48], int max)
{
    int n = 0;
    while (*text && n < max) {
        int len = (int)strlen(text);
        int cut = len;
        if (len > width) {
            cut = width;
            while (cut > 0 && text[cut] != ' ') cut--;
            if (cut == 0) cut = width;
        }
        if (cut > 47) cut = 47;
        memcpy(lines[n], text, (size_t)cut);
        lines[n][cut] = '\0';
        n++;
        text += cut;
        while (*text == ' ') text++;
    }
    return n;
}

/* The message box, centred on the content, as the 200LX draws it: a
 * title bar, the message, OK for an error, and a shadow. */
static void draw_box(const e200_calc_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    bool error = a->box == E200_CALC_BOX_ERROR;
    const char *title = error ? "Error Message" : "Information Message";
    char lines[3][48];
    int tw = (int)strlen(title);
    int n = wrap(a->box_text ? a->box_text : "", r.cols - 8, lines, 3);
    int w = tw;
    for (int i = 0; i < n; i++)
        if ((int)strlen(lines[i]) > w) w = (int)strlen(lines[i]);
    int bw = w + 4;
    if (bw > r.cols - 2) bw = r.cols - 2;
    int bh = 1 + 1 + n + 1 + (error ? 2 : 0);
    if (bh > r.rows) bh = r.rows;
    int col = r.col + (r.cols - bw) / 2;
    int row = r.row + (r.rows - bh) / 2;
    e200_rect box = e200_grid_rect(g, col, row, bw, bh);
    e200_rect cell = e200_grid_rect(g, 0, 0, 1, 1);
    int16_t sx = (int16_t)(cell.w / 2 > 2 ? cell.w / 2 : 2);
    e200_rect right = {(int16_t)(box.x + box.w), (int16_t)(box.y + sx), sx, box.h};
    e200_rect under = {(int16_t)(box.x + sx), (int16_t)(box.y + box.h), box.w, sx};
    e200_fb_fill_rect(g->fb, right, E200_FILL_DITHER);
    e200_fb_fill_rect(g->fb, under, E200_FILL_DITHER);
    e200_grid_fill(g, col, row, bw, bh, E200_ATTR_NORMAL);
    e200_fb_frame_rect(g->fb, box);
    e200_grid_fill(g, col, row, bw, 1, E200_ATTR_INVERSE);
    e200_grid_put(g, col + (bw - tw) / 2, row, title, bw, E200_ATTR_INVERSE);
    for (int i = 0; i < n && row + 2 + i < row + bh; i++) {
        int lw = (int)strlen(lines[i]);
        e200_grid_put(g, col + (bw - lw) / 2, row + 2 + i, lines[i], bw - 2, E200_ATTR_NORMAL);
    }
    if (error && bh >= 4)
        e200_grid_put_field(g, col + (bw - 6) / 2, row + bh - 2, 6, "  OK", E200_ATTR_INVERSE);
}

/* What the rule above the calc line says while a prompt waits. */
static const char *prompt_text(const e200_calc_app *a)
{
    switch (a->mode) {
    case E200_CALC_APP_STO:
        switch (a->sto_op) {
        case '+': return "STO+ 0-9";
        case '-': return "STO- 0-9";
        case '*': return "STO* 0-9";
        case '/': return "STO/ 0-9";
        default: return "STO 0-9";
        }
    case E200_CALC_APP_RCL: return "RCL 0-9";
    case E200_CALC_APP_FORMAT: return "F Fix S Sci E Eng A All";
    case E200_CALC_APP_PLACES: return "Places: 0-9";
    case E200_CALC_APP_CLEAR: return "Clear: S stack, R regs";
    default: return NULL;
    }
}

static void render(void *self, e200_fb *fb)
{
    e200_calc_app *a = self;
    e200_fb_clear(fb);
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &lay)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }
    if (a->mode == E200_CALC_APP_HELP) {
        draw_help(a, &g, &lay);
        return;
    }
    const e200_calc *c = &a->calc;
    const e200_region r = lay.content;
    char info[24];
    style_text(c, info, sizeof info);
    e200_status_draw(&g, &lay, "Calculator", a->msg[0] ? a->msg : info);

    /* Where the registers go: above the stack in two columns of five on
     * a wide screen, in one of ten on a tall one, otherwise (F5) in its
     * place. Everything lines up on the right, as the numbers do. */
    const int half = E200_CALC_REGS / 2;
    bool pairs = r.cols >= 2 * LINE_CELLS + 4 && r.rows >= 2 + 3 + half;
    bool column = !pairs && r.rows >= 2 + 3 + E200_CALC_REGS;
    bool room = pairs || column;
    bool regs = room ? a->show_regs : !a->show_regs;
    int right = r.col + r.cols - 2; /* the last cell of a number */
    int left = r.col;

    /* The rule above the calc line, with the annunciators. */
    int xrow = r.row + r.rows - 1, arow = xrow - 1;
    e200_rect rule = e200_grid_rect(&g, left, arow, r.col + r.cols - left, 1);
    e200_fb_hline(fb, rule.x, rule.y + rule.h / 2, rule.w, 1);
    e200_grid_put_field(&g, left + 1, arow, 5, " RPN ", E200_ATTR_NORMAL);
    const char *prompt = prompt_text(a);
    if (prompt) {
        char p[48];
        snprintf(p, sizeof p, " %s ", prompt);
        int w = e200_text_cells(font, p);
        int room_cells = r.col + r.cols - (left + 7);
        if (w > room_cells) w = room_cells;
        e200_grid_put_field(&g, left + 7, arow, w, p, E200_ATTR_INVERSE);
    }

    /* The stack above the rule, unless the registers take its place. */
    if (!regs || room) {
        const char *names[3] = {"T", "Z", "Y"};
        const e200_dec vals[3] = {c->t, c->z, c->y};
        for (int i = 0; i < 3; i++) {
            int row = arow - 3 + i;
            if (row >= r.row) put_line(&g, c, names[i], vals[i], right, row);
        }
    }
    bool reg_shown[E200_CALC_REGS] = {false};
    if (regs) {
        /* rows: lines in a column; bottom: the row under the last. */
        int rows = pairs ? half : E200_CALC_REGS;
        int bottom = room ? arow - 3 : arow;
        if (room && bottom - rows - 1 >= r.row) bottom--; /* a blank row */
        if (bottom - rows < r.row) rows = bottom - r.row;
        for (int i = 0; i < E200_CALC_REGS; i++) {
            int k = pairs ? i % half : i;
            if (k >= rows) continue;
            int col_right = pairs && i < half ? right - LINE_CELLS - 3 : right;
            char label[4];
            snprintf(label, sizeof label, "R%d", i);
            put_line(&g, c, label, c->reg[i], col_right, bottom - rows + k);
            reg_shown[i] = true;
        }
    }

    /* The calc line: X, the number being typed, or a register just
     * stored into that the screen does not show. */
    if (c->entering) {
        char e[E200_CALC_ENTRY_MAX + 8];
        entry_text(c->entry, e, sizeof e);
        int w = e200_text_cells(font, e);
        e200_grid_put(&g, right - w, xrow, e, w, E200_ATTR_NORMAL);
        e200_grid_fill(&g, right, xrow, 1, 1, E200_ATTR_INVERSE); /* the cursor */
    } else if (a->note_reg >= 0 && a->note_reg < E200_CALC_REGS && !reg_shown[a->note_reg]) {
        char num[E200_DEC_TEXT_MAX], note[E200_DEC_TEXT_MAX + 8];
        e200_dec_format(c->reg[a->note_reg], c->style, c->places, true, num, sizeof num);
        snprintf(note, sizeof note, "R%d = %s", a->note_reg, num);
        int w = e200_text_cells(font, note);
        e200_grid_put(&g, right - w + 1, xrow, note, w, E200_ATTR_NORMAL);
    } else {
        put_number(&g, c, c->x, right, xrow);
    }

    static const char *const main_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Fmt", "Clear", "", "Regs", "", "\xE2\x86\x92M", "RM", "M+", "M-",
    };
    static const char *const prompt_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "",
    };
    static const char *const box_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "", "OK",
    };
    if (a->box != E200_CALC_BOX_NONE) draw_box(a, &g, &lay);
    e200_keybar_draw(&g, &lay,
                     a->box == E200_CALC_BOX_ERROR ? box_keys : prompt ? prompt_keys : main_keys);
}

/* ---- On the host ------------------------------------------------------------ */

static bool tick(void *self, uint64_t now_ms, bool online)
{
    e200_calc_app *a = self;
    (void)online;
    if (a->stamp) {
        a->changed_ms = now_ms;
        a->stamp = false;
    }
    if (a->dirty && now_ms - a->changed_ms >= SAVE_AFTER_MS && !e200_calc_app_save(a)) {
        /* Tried again after the next pause, and said once. */
        a->changed_ms = now_ms;
        snprintf(a->msg, sizeof a->msg, "Cannot keep the stack");
        return true;
    }
    return false;
}

static bool wants_tick(const void *self)
{
    (void)self;
    return false;
}

static bool checkpoint(void *self)
{
    return e200_calc_app_save(self);
}

static const uint8_t calc_icon[E200_HOST_ICON_PX * 4] = {
    0x00, 0x00, 0x00, 0x00, 0x07, 0xFF, 0xFF, 0xE0,
    0x08, 0x00, 0x00, 0x10, 0x0B, 0xFF, 0xFF, 0xD0,
    0x0A, 0x00, 0x00, 0x50, 0x0A, 0x00, 0x6E, 0x50,
    0x0A, 0x00, 0xAA, 0x50, 0x0A, 0x00, 0x2A, 0x50,
    0x0A, 0x00, 0x2A, 0x50, 0x0A, 0x00, 0x77, 0x50,
    0x0A, 0x00, 0x00, 0x50, 0x0B, 0xFF, 0xFF, 0xD0,
    0x08, 0x00, 0x00, 0x10, 0x0B, 0x9C, 0xE7, 0x90,
    0x0A, 0x94, 0xA4, 0x90, 0x0B, 0x9C, 0xE7, 0x90,
    0x08, 0x00, 0x00, 0x10, 0x0B, 0x9C, 0xE7, 0x90,
    0x0A, 0x94, 0xA4, 0x90, 0x0B, 0x9C, 0xE7, 0x90,
    0x08, 0x00, 0x00, 0x10, 0x0B, 0x9C, 0xE7, 0x90,
    0x0A, 0x94, 0xA4, 0x90, 0x0B, 0x9C, 0xE4, 0x90,
    0x08, 0x00, 0x04, 0x90, 0x0B, 0xFC, 0xE4, 0x90,
    0x0A, 0x04, 0xA4, 0x90, 0x0B, 0xFC, 0xE7, 0x90,
    0x08, 0x00, 0x00, 0x10, 0x07, 0xFF, 0xFF, 0xE0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const e200_host_app e200_calc_host_app = {
    .name = "Calc",
    .key = key,
    .render = render,
    .tick = tick,
    .wants_tick = wants_tick,
    .checkpoint = checkpoint,
    .icon = calc_icon,
};
