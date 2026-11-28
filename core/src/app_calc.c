/* The calculator app (calc_app.h). */
#include "e200/calc_app.h"

#include <stdio.h>
#include <stdlib.h>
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
    a->note_reg = -1;
    a->note_var = -1;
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
    const char *text = e200_dec_message(s);
    if (!text) return;
    a->box = s == E200_DEC_OVERFLOW ? E200_CALC_BOX_INFO : E200_CALC_BOX_ERROR;
    a->box_text = text;
}

/* STO into `reg`; on success the calc line shows the register if the
 * screen does not. */
static e200_dec_status store(e200_calc_app *a, int reg, char op)
{
    e200_dec_status s = e200_calc_store(&a->calc, reg, op);
    if (!e200_dec_failed(s)) a->note_reg = reg;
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

/* ---- Menus, Number Format and help --------------------------------------------- */

enum {
    CC_EXIT = 1,
    CC_CLEAR_STACK,
    CC_CLEAR_REGS,
    CC_CLEAR_X,
    CC_FORMAT,
    CC_MODES,
    CC_APP_TVM,
    CC_APP_CFLOWS,
    CC_APP_BUS,
    CC_APP_SOLVER,
    CC_APP_STAT,
    CC_APP_CONV,
    CC_APP_MATH,
    CC_APP_CUSTOM,
    CC_APP_DATE,
    CC_APP_ARITH,
    CC_HELP,
    CC_HELP_KEYS,
    CC_HELP_HELP,
    CC_ABOUT
};

/* HP Calc's menus, as far as this calculator has their commands. */
static const e200_menu_item file_items[] = {{"E&xit", "Ctrl+Q", CC_EXIT}};
static const e200_menu_item clear_items[] = {
    {"&Stack", NULL, CC_CLEAR_STACK},
    {"&Registers", NULL, CC_CLEAR_REGS},
    {"Calc &Line", "Del", CC_CLEAR_X},
};
/* HP Calc's applications; those not built yet cannot be chosen. */
static const e200_menu_item app_items[] = {
    {"&TVM", "Ctrl+T", CC_APP_TVM},
    {"Cash &Flows", "Ctrl+F", CC_APP_CFLOWS},
    {"&Business%", "Ctrl+B", CC_APP_BUS},
    {"&Solver", "Ctrl+S", CC_APP_SOLVER},
    {"&List Stat", "Ctrl+L", CC_APP_STAT},
    {"C&onversions", "Ctrl+O", CC_APP_CONV},
    {"&Math", "Ctrl+M", CC_APP_MATH},
    {"C&ustom", "Ctrl+U", CC_APP_CUSTOM},
    {"&Date Calcs", "Ctrl+D", CC_APP_DATE},
    {"&Arithmetic", "Ctrl+A", CC_APP_ARITH},
};
static const e200_menu_item options_items[] = {
    {"&Number Format...", "F2", CC_FORMAT},
    {"Calculator &Modes...", NULL, CC_MODES},
};
static const e200_menu_item help_items[] = {
    {"&Index...", "F1", CC_HELP},
    {NULL, NULL, 0},
    {"&Keys...", NULL, CC_HELP_KEYS},
    {"How to Use &Help...", NULL, CC_HELP_HELP},
    {NULL, NULL, 0},
    {"&About Calc...", NULL, CC_ABOUT},
};
#define ITEMS(a) a, (int)(sizeof a / sizeof a[0]), 0
static const e200_menu calc_menus[] = {
    {"&File", ITEMS(file_items)},
    {"&Clear", ITEMS(clear_items)},
    {"&Applications", ITEMS(app_items)},
    {"&Options", ITEMS(options_items)},
    {"&Quit", NULL, 0, CC_EXIT},
    {"&Help", ITEMS(help_items)},
};
#undef ITEMS

static unsigned calc_flags(const void *ctx, int cmd)
{
    (void)ctx;
    bool app = cmd >= CC_APP_TVM && cmd <= CC_APP_ARITH;
    return app && cmd != CC_APP_MATH && cmd != CC_APP_ARITH ? E200_MENU_DISABLED : 0u;
}

static e200_menu_bar calc_bar(const e200_calc_app *a)
{
    e200_menu_bar bar = {calc_menus, (int)(sizeof calc_menus / sizeof calc_menus[0]), calc_flags,
                         a};
    return bar;
}

/* HP Calc's Number Format: the style as a choice, and the places. */
enum { FMT_OK = 1 };
static const e200_dlg_control format_controls[] = {
    {E200_DLG_RADIO, "&Fixed Point", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Scientific", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Engineering", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&All", E200_KEY_NONE, 0},
    {E200_DLG_FIELD, "&Digits (0-11)", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, FMT_OK},
};
static const e200_dlg_spec format_spec = {"Number Format", format_controls, 7, FMT_OK, false};
static const e200_dec_style format_styles[4] = {E200_DEC_FIX, E200_DEC_SCI, E200_DEC_ENG,
                                                E200_DEC_ALL};

static void open_format(e200_calc_app *a)
{
    e200_dialog_open(&a->dlg, &format_spec);
    for (int i = 0; i < 4; i++) {
        a->dlg.checked[i] = a->calc.style == format_styles[i];
        if (a->dlg.checked[i]) a->dlg.focus = i;
    }
    char places[8];
    snprintf(places, sizeof places, "%d", a->calc.places);
    e200_dialog_set_text(&a->dlg, 4, places);
    a->modes_dialog = false;
    a->mode = E200_CALC_APP_DIALOG;
}

/* HP Calc's Calculator Modes. Its Operation Mode is RPN only here, so it
 * is a line of text rather than a choice. */
enum { MODES_OK = 1 };
enum { MODES_DEG = 0, MODES_RAD, MODES_GRAD, MODES_STACK, MODES_REGS };
static const e200_dlg_control modes_controls[] = {
    {E200_DLG_RADIO, "&Degrees", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Radians", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Grads", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "Show S&tack", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "Show Re&gisters", E200_KEY_NONE, 0},
    {E200_DLG_TEXT, "Operation Mode: RPN", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, MODES_OK},
};
static const e200_dlg_spec modes_spec = {"Calculator Modes", modes_controls, 8, MODES_OK, false};

static void open_modes(e200_calc_app *a)
{
    e200_dialog_open(&a->dlg, &modes_spec);
    int angle = a->calc.angle == E200_DEC_RAD ? MODES_RAD
                : a->calc.angle == E200_DEC_GRAD ? MODES_GRAD
                                                 : MODES_DEG;
    a->dlg.checked[angle] = true;
    a->dlg.focus = angle;
    a->dlg.checked[MODES_STACK] = a->calc.show_stack;
    a->dlg.checked[MODES_REGS] = a->calc.show_regs;
    a->modes_dialog = true;
    a->mode = E200_CALC_APP_DIALOG;
}

static void changed(e200_calc_app *a);

static void key_modes(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    a->mode = E200_CALC_APP_MAIN;
    if (cmd != MODES_OK) return;
    a->calc.angle = a->dlg.checked[MODES_RAD]    ? E200_DEC_RAD
                    : a->dlg.checked[MODES_GRAD] ? E200_DEC_GRAD
                                                 : E200_DEC_DEG;
    a->calc.show_stack = a->dlg.checked[MODES_STACK];
    a->calc.show_regs = a->dlg.checked[MODES_REGS];
    changed(a);
}

static void key_format(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    a->mode = E200_CALC_APP_MAIN;
    if (cmd != FMT_OK) return;
    for (int i = 0; i < 4; i++)
        if (a->dlg.checked[i]) a->calc.style = format_styles[i];
    long places = strtol(e200_dialog_text(&a->dlg, 4), NULL, 10);
    a->calc.places = places < 0 ? 0 : places > 11 ? 11 : (int)places;
    changed(a);
}

static void open_help(e200_calc_app *a, const char *page)
{
    e200_help_open(&a->help, &e200_calc_help, page);
    a->mode = E200_CALC_APP_HELP;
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
        case '^': s = e200_calc_do(c, E200_CALC_POW); break;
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

/* A command from the menus. */
static e200_host_result run_cmd(e200_calc_app *a, int cmd)
{
    switch (cmd) {
    case CC_EXIT:
        e200_calc_app_save(a);
        a->mode = E200_CALC_APP_MAIN;
        return E200_HOST_EXIT;
    case CC_CLEAR_STACK:
    case CC_CLEAR_REGS:
    case CC_CLEAR_X:
        e200_calc_do(&a->calc, cmd == CC_CLEAR_STACK ? E200_CALC_CLEAR_STACK
                               : cmd == CC_CLEAR_REGS ? E200_CALC_CLEAR_REGS
                                                      : E200_CALC_CLEAR_X);
        changed(a);
        break;
    case CC_FORMAT: open_format(a); break;
    case CC_MODES: open_modes(a); break;
    case CC_APP_MATH:
    case CC_APP_ARITH:
        a->calc.screen = cmd == CC_APP_MATH ? E200_CALC_MATH : E200_CALC_ARITH;
        changed(a);
        break;
    case CC_HELP: open_help(a, NULL); break;
    case CC_HELP_KEYS: open_help(a, "keys"); break;
    case CC_HELP_HELP: open_help(a, "help"); break;
    case CC_ABOUT: open_help(a, "about"); break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* Math's keys F2-F9 on each page: an operation on the stack, or one of
 * its named values (calc.h), or nothing. */
typedef struct {
    int op;  /* an e200_calc_op, or -1 */
    int var; /* an e200_calc_var, or -1 */
} math_key;
#define OP(o) {E200_CALC_##o, -1}
#define VAR(v) {-1, E200_CALC_##v}
#define NONE {-1, -1}
static const math_key math_keys[E200_CALC_MATH_PAGES][8] = {
    {OP(RND), OP(IP), OP(FP), OP(ABS), OP(LN), OP(EXP), OP(LOG), OP(ALOG)},
    {OP(PI), OP(SIN), OP(COS), OP(TAN), OP(ASIN), OP(ACOS), OP(ATAN), NONE},
    {OP(TO_DEG), OP(TO_RAD), OP(TO_HR), OP(TO_HMS), VAR(XCOORD), VAR(YCOORD), VAR(RADIUS),
     VAR(ANGLE)},
    {VAR(N), VAR(K), VAR(COMB), VAR(PERM), OP(FACT), OP(SEED), OP(RAND), NONE},
};
#undef OP
#undef VAR
#undef NONE

/* F2-F10 in Math. */
static e200_dec_status math_fkey(e200_calc_app *a, int f)
{
    e200_calc *c = &a->calc;
    if (f == 10) {
        c->math_page = (c->math_page + 1) % E200_CALC_MATH_PAGES;
        return E200_DEC_OK;
    }
    int page = c->math_page < 0 || c->math_page >= E200_CALC_MATH_PAGES ? 0 : c->math_page;
    math_key k = math_keys[page][f - 2];
    if (k.var >= 0) {
        e200_dec_status s = e200_calc_var_key(c, (e200_calc_var)k.var);
        if (!e200_dec_failed(s)) a->note_var = k.var;
        return s;
    }
    if (k.op >= 0) return e200_calc_do(c, (e200_calc_op)k.op);
    return E200_DEC_OK;
}

/* F5 in Arithmetic: the registers beside the stack where there is room,
 * otherwise in its place (F5 again for the stack). */
static void toggle_regs(e200_calc_app *a, bool room)
{
    e200_calc *c = &a->calc;
    if (room) {
        c->show_regs = !c->show_regs;
    } else if (c->show_stack) {
        c->show_stack = false;
        c->show_regs = true;
    } else {
        c->show_stack = true;
    }
}

static bool regs_room(const e200_calc_app *a)
{
    return a->regs_fit;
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
    a->note_var = -1;
    if (a->mode == E200_CALC_APP_HELP) {
        if (!e200_help_key(&a->help, ev)) a->mode = E200_CALC_APP_MAIN;
        return E200_HOST_STAY;
    }
    if (a->mode == E200_CALC_APP_DIALOG) {
        if (a->modes_dialog) key_modes(a, ev);
        else key_format(a, ev);
        return E200_HOST_STAY;
    }
    if (a->mode == E200_CALC_APP_MENU) {
        e200_menu_bar bar = calc_bar(a);
        int cmd = e200_menu_key(&bar, &a->menu, ev);
        if (!a->menu.open) a->mode = E200_CALC_APP_MAIN;
        return cmd ? run_cmd(a, cmd) : E200_HOST_STAY;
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
        if (plain) {
            key_char(a, ev->ch);
        } else if ((ev->mods & E200_MOD_CTRL) && !(ev->mods & E200_MOD_ALT)) {
            /* The applications' shortcuts. */
            if (ev->ch == 'a' || ev->ch == 'A') run_cmd(a, CC_APP_ARITH);
            if (ev->ch == 'm' || ev->ch == 'M') run_cmd(a, CC_APP_MATH);
        } else if ((ev->mods & E200_MOD_ALT) && !(ev->mods & E200_MOD_CTRL)) {
            /* Alt and a menu's letter open that menu. */
            e200_menu_bar bar = calc_bar(a);
            if (e200_menu_open_letter(&bar, &a->menu, ev->ch)) a->mode = E200_CALC_APP_MENU;
        }
        return E200_HOST_STAY;
    case E200_KEY_F1:
        if (plain) open_help(a, NULL);
        return E200_HOST_STAY;
    case E200_KEY_MENU:
        e200_menu_open(&a->menu);
        a->mode = E200_CALC_APP_MENU;
        return E200_HOST_STAY;
    default: break;
    }
    bool math_f = ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10;
    if (c->screen == E200_CALC_MATH && math_f) {
        if (!plain) return E200_HOST_STAY;
        s = math_fkey(a, (int)(ev->key - E200_KEY_F1) + 1);
        report(a, s);
        changed(a);
        return E200_HOST_STAY;
    }
    switch (ev->key) {
    case E200_KEY_ENTER: s = e200_calc_do(c, E200_CALC_ENTER); break;
    case E200_KEY_BACKSPACE: e200_calc_backspace(c); break;
    case E200_KEY_DELETE: s = e200_calc_do(c, E200_CALC_CLEAR_X); break;
    case E200_KEY_F2:
        if (plain) a->mode = E200_CALC_APP_FORMAT;
        return E200_HOST_STAY;
    case E200_KEY_F3:
        if (plain) a->mode = E200_CALC_APP_CLEAR;
        return E200_HOST_STAY;
    case E200_KEY_F5:
        if (!plain) return E200_HOST_STAY;
        toggle_regs(a, regs_room(a));
        changed(a);
        return E200_HOST_STAY;
    case E200_KEY_F6:
        if (!plain) return E200_HOST_STAY;
        s = e200_calc_do(c, E200_CALC_PERCENT);
        break;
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

/* One of Math's values: "XCOORD =" and the number ending at `right`. */
static void put_named(const e200_grid *g, const e200_calc *c, const char *name, e200_dec v,
                      int right, int row)
{
    char label[12];
    snprintf(label, sizeof label, "%-6s =", name);
    e200_grid_put(g, right - VALUE_CELLS - 8, row, label, 8, E200_ATTR_NORMAL);
    put_number(g, c, v, right, row);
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
        e200_help_draw(&a->help, &g, &lay);
        return;
    }
    const e200_calc *c = &a->calc;
    const e200_region r = lay.content;
    bool math = c->screen == E200_CALC_MATH;
    char info[24];
    style_text(c, info, sizeof info);
    e200_status_draw(&g, &lay, math ? "Calculator: Math Functions" : "Calculator: Arithmetic",
                     a->msg[0] ? a->msg : info);

    /* Where the registers go in Arithmetic: above the stack in two columns
     * of five on a wide screen, in one of ten on a tall one, otherwise in
     * its place (F5). Everything lines up on the right, as the numbers do. */
    const int half = E200_CALC_REGS / 2;
    bool pairs = r.cols >= 2 * LINE_CELLS + 4 && r.rows >= 2 + 3 + half;
    bool column = !pairs && r.rows >= 2 + 3 + E200_CALC_REGS;
    bool room = pairs || column;
    a->regs_fit = room;
    bool stack = c->show_stack;
    bool regs = !math && c->show_regs && (room || !stack);
    if (!room && regs) stack = false;
    int right = r.col + r.cols - 2; /* the last cell of a number */
    int left = r.col;

    /* The rule above the calc line, with the annunciators. */
    int xrow = r.row + r.rows - 1, arow = xrow - 1;
    e200_rect rule = e200_grid_rect(&g, left, arow, r.col + r.cols - left, 1);
    e200_fb_hline(fb, rule.x, rule.y + rule.h / 2, rule.w, 1);
    e200_grid_put_field(&g, left + 1, arow, 5, " RPN ", E200_ATTR_NORMAL);
    int ann = left + 7; /* where the next annunciator goes */
    if (math && c->angle != E200_DEC_DEG) {
        const char *mode = c->angle == E200_DEC_RAD ? " RAD " : " GRAD ";
        int w = (int)strlen(mode);
        e200_grid_put_field(&g, ann, arow, w, mode, E200_ATTR_NORMAL);
        ann += w + 1;
    }
    const char *prompt = prompt_text(a);
    if (prompt) {
        char p[48];
        snprintf(p, sizeof p, " %s ", prompt);
        int w = e200_text_cells(font, p);
        int room_cells = r.col + r.cols - ann;
        if (w > room_cells) w = room_cells;
        e200_grid_put_field(&g, ann, arow, w, p, E200_ATTR_INVERSE);
    }

    /* The stack above the rule. */
    if (stack) {
        const char *names[3] = {"T", "Z", "Y"};
        const e200_dec vals[3] = {c->t, c->z, c->y};
        for (int i = 0; i < 3; i++) {
            int row = arow - 3 + i;
            if (row >= r.row) put_line(&g, c, names[i], vals[i], right, row);
        }
    }
    int above = stack ? arow - 3 : arow; /* the row under what goes above */
    bool reg_shown[E200_CALC_REGS] = {false};
    if (regs) {
        /* rows: lines in a column; bottom: the row under the last. */
        int rows = pairs ? half : E200_CALC_REGS;
        int bottom = above;
        if (stack && bottom - rows - 1 >= r.row) bottom--; /* a blank row */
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
    /* Math's named values on its third and fourth pages, as many as fit. */
    if (math && (c->math_page == 2 || c->math_page == 3)) {
        int first = c->math_page == 2 ? E200_CALC_XCOORD : E200_CALC_N;
        int bottom = above;
        if (stack && bottom - 5 >= r.row) bottom--; /* a blank row */
        for (int i = 0; i < 4; i++) {
            int row = bottom - 4 + i;
            if (row < r.row) continue;
            int v = first + i;
            put_named(&g, c, e200_calc_var_name((e200_calc_var)v), c->var[v], right, row);
        }
    }

    /* The calc line: X, the number being typed, or a register or value
     * just stored or worked out. */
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
    } else if (a->note_var >= 0 && a->note_var < E200_CALC_VARS) {
        /* As HP Calc, whether or not the value shows above. */
        char num[E200_DEC_TEXT_MAX], note[E200_DEC_TEXT_MAX + 12];
        e200_dec_format(c->var[a->note_var], c->style, c->places, true, num, sizeof num);
        snprintf(note, sizeof note, "%s = %s", e200_calc_var_name((e200_calc_var)a->note_var),
                 num);
        int w = e200_text_cells(font, note);
        e200_grid_put(&g, right - w + 1, xrow, note, w, E200_ATTR_NORMAL);
    } else {
        put_number(&g, c, c->x, right, xrow);
    }

    static const char *const main_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Fmt", "Clear", "", "Regs", "%", "\xE2\x86\x92M", "RM", "M+", "M-",
    };
    static const char *const math_keybar[E200_CALC_MATH_PAGES][E200_KEYBAR_MAX_KEYS] = {
        {"Help", "RND", "IP", "FP", "ABS", "LN", "E^X", "LOG", "10^X", "More"},
        {"Help", "PI", "SIN", "COS", "TAN", "ASIN", "ACOS", "ATAN", "", "More"},
        {"Help", "\xE2\x86\x92" "DEG", "\xE2\x86\x92" "RAD", "\xE2\x86\x92" "HR",
         "\xE2\x86\x92" "HMS", "XCOORD", "YCOORD", "RADIUS", "ANGLE", "More"},
        {"Help", "X", "Y", "Cx,y", "Px,y", "N!", "Seed", "RAN#", "", "More"},
    };
    int page = c->math_page >= 0 && c->math_page < E200_CALC_MATH_PAGES ? c->math_page : 0;
    const char *const *idle_keys = math ? math_keybar[page] : main_keys;
    static const char *const prompt_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "",
    };
    static const char *const box_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "", "OK",
    };
    static const char *const ok_cancel_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    if (a->box != E200_CALC_BOX_NONE) draw_box(a, &g, &lay);
    bool over = a->mode == E200_CALC_APP_MENU || a->mode == E200_CALC_APP_DIALOG;
    e200_keybar_draw(&g, &lay,
                     over                            ? ok_cancel_keys
                     : a->box == E200_CALC_BOX_ERROR ? box_keys
                     : prompt                        ? prompt_keys
                                                     : idle_keys);
    if (a->mode == E200_CALC_APP_MENU) {
        e200_menu_bar bar = calc_bar(a);
        e200_menu_draw(&bar, &a->menu, &g, 0, lay.keys.rows ? lay.keys.row : g.rows);
    }
    if (a->mode == E200_CALC_APP_DIALOG) e200_dialog_draw(&a->dlg, &g, &lay, NULL, NULL);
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
