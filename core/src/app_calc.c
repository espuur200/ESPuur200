/* The calculator app (calc_app.h). */
#define _POSIX_C_SOURCE 200809L /* localtime_r */
#include "e200/calc_app.h"
#include "calc_app_priv.h"
#include "calc_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
    a->calc_point = -1;
    e200_solver_init(&a->solver);
    a->calc.solver = &a->solver;
}

static void apply_startup(e200_calc_app *a);

void e200_calc_app_set_file(e200_calc_app *a, const char *file)
{
    a->file = file;
    if (file) e200_calc_load(&a->calc, file);
    apply_startup(a);
    a->dirty = false;
}

long long e200_calcapp_ms_(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

void e200_calc_app_set_solver_file(e200_calc_app *a, const char *file)
{
    a->eqn_file = file;
    if (file) e200_solver_load(&a->solver, file);
    /* The lists equations name are in the same folder (calc/). */
    char dir[512] = "";
    const char *slash = file ? strrchr(file, '/') : NULL;
    if (slash && (size_t)(slash - file) < sizeof dir) {
        memcpy(dir, file, (size_t)(slash - file));
        dir[slash - file] = '\0';
    }
    e200_solver_set_list_dir(&a->solver, dir);
    if (a->calc.screen == E200_CALC_SOLVER) e200_solve_ui_show(a);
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

void e200_calcapp_changed_(e200_calc_app *a)
{
    changed(a);
}

void e200_calcapp_box_(e200_calc_app *a, e200_calc_box box, const char *text)
{
    a->box = box;
    a->box_text = text;
}

void e200_calcapp_open_dialog_(e200_calc_app *a, const e200_dlg_spec *spec, int kind)
{
    e200_dialog_open(&a->dlg, spec);
    a->dialog_kind = kind;
    a->mode = E200_CALC_APP_DIALOG;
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

static bool is_cancel(const e200_key_event *ev)
{
    return ev->key == E200_KEY_ESC || ev->key == E200_KEY_BACKSPACE ||
           (ev->key == E200_KEY_F9 && is_plain(ev));
}

static bool fx_on(const e200_calc_app *a);
static void fx_fetch(e200_calc_app *a);
static void open_startup(e200_calc_app *a);
static void open_keys(e200_calc_app *a);

/* ---- Menus, Number Format and help --------------------------------------------- */

enum {
    CC_EXIT = 1,
    CC_CLEAR_DATA,
    CC_CLEAR_STACK,
    CC_CLEAR_REGS,
    CC_CLEAR_X,
    CC_FORMAT,
    CC_MODES,
    CC_FX_UPDATE,
    CC_STARTUP,
    CC_CUSTOM_KEYS,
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
    {"&Data", NULL, CC_CLEAR_DATA},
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
    {"&Number Format...", NULL, CC_FORMAT},
    {"Calculator &Modes...", NULL, CC_MODES},
    {"&Startup Application...", NULL, CC_STARTUP},
    {"&Custom Application...", NULL, CC_CUSTOM_KEYS},
    {"Update Currency &Rates", NULL, CC_FX_UPDATE},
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
    const e200_calc_app *a = ctx;
    switch (cmd) {
    case CC_FX_UPDATE:
        return a->calc.screen == E200_CALC_CONV && a->calc.conv_kind == E200_CONV_CURRENCY &&
                       fx_on(a) && !a->fx_job
                   ? 0u
                   : E200_MENU_DISABLED;
    case CC_CLEAR_DATA: {
        e200_calc_screen s = a->calc.screen;
        bool data = s == E200_CALC_BUS || s == E200_CALC_TVM || s == E200_CALC_DATE ||
                    s == E200_CALC_CFLOW || s == E200_CALC_STAT || s == E200_CALC_CONV ||
                    (s == E200_CALC_SOLVER && (a->calc.solve_calc || a->calc.plot_open));
        return data ? 0u : E200_MENU_DISABLED;
    }
    default: return 0u;
    }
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
    e200_calcapp_open_dialog_(a, &format_spec, CALC_DLG_FORMAT);
    for (int i = 0; i < 4; i++) {
        a->dlg.checked[i] = a->calc.style == format_styles[i];
        if (a->dlg.checked[i]) a->dlg.focus = i;
    }
    char places[8];
    snprintf(places, sizeof places, "%d", a->calc.places);
    e200_dialog_set_text(&a->dlg, 4, places);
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
    e200_calcapp_open_dialog_(a, &modes_spec, CALC_DLG_MODES);
    int angle = a->calc.angle == E200_DEC_RAD ? MODES_RAD
                : a->calc.angle == E200_DEC_GRAD ? MODES_GRAD
                                                 : MODES_DEG;
    a->dlg.checked[angle] = true;
    a->dlg.focus = angle;
    a->dlg.checked[MODES_STACK] = a->calc.show_stack;
    a->dlg.checked[MODES_REGS] = a->calc.show_regs;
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

static bool rcl_unit(e200_calc_app *a, const e200_key_event *ev);
static void open_select(e200_calc_app *a);

/* A prompt that waits for one more key (STO, RCL, Format, Clear). */
static void key_prompt(e200_calc_app *a, const e200_key_event *ev)
{
    if (is_cancel(ev)) {
        a->mode = E200_CALC_APP_MAIN;
        a->sto_op = 0;
        return;
    }
    int d = digit_of(ev);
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
        if (rcl_unit(a, ev)) {
            a->mode = E200_CALC_APP_MAIN;
        } else if (d >= 0) {
            report(a, e200_calc_recall(&a->calc, d));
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

/* Today from the clock, as a date (dec.h); 2000-01-01 if the clock has
 * none it can use. */
static e200_dec today(const e200_calc_app *a)
{
    int64_t now = a->clock ? a->clock() : (int64_t)time(NULL);
    time_t t = (time_t)now;
    struct tm tm;
    if (!localtime_r(&t, &tm) || tm.tm_year + 1900 < 1583 || tm.tm_year + 1900 > 9999)
        return e200_dec_date_make(2000, 1, 1);
    return e200_dec_date_make(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

/* The application in front; Date Arithmetic starts with today's date. */
static void show_screen(e200_calc_app *a, e200_calc_screen s)
{
    e200_calc *c = &a->calc;
    if (c->screen != s) {
        /* The plot belongs to the application it was opened from. */
        c->plot_open = false;
        a->graph = false;
    }
    c->screen = s;
    if (s == E200_CALC_CFLOW || s == E200_CALC_STAT) e200_list_ui_show(a);
    if (s == E200_CALC_DATE && e200_dec_is_zero(c->date[E200_DATE1]) &&
        e200_dec_is_zero(c->date[E200_DATE2]))
        e200_calc_date_clear(c, today(a));
    if (s == E200_CALC_TVM && (c->tvm_view == E200_TVM_AMORT || c->tvm_view == E200_TVM_ADJUST))
        e200_calc_amort_start(c);
    if (s == E200_CALC_SOLVER) e200_solve_ui_show(a);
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
    case CC_CLEAR_DATA:
        if (a->calc.screen == E200_CALC_CONV) {
            /* The values shown to 0. */
            a->calc.conv_val[a->calc.conv_kind] = e200_dec_zero;
            changed(a);
        } else if (a->calc.screen == E200_CALC_SOLVER) e200_solve_ui_clear(a);
        else if (a->calc.screen == E200_CALC_CFLOW || a->calc.screen == E200_CALC_STAT) {
            if (a->calc.plot_open) {
                e200_plot_reset(&a->calc.plot);
                changed(a);
            } else {
                e200_list_ui_clear(a);
            }
        }
        else if (e200_calc_clear_data(&a->calc, today(a))) changed(a);
        break;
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
    case CC_FX_UPDATE: fx_fetch(a); break;
    case CC_STARTUP: open_startup(a); break;
    case CC_CUSTOM_KEYS: open_keys(a); break;
    case CC_APP_CUSTOM: show_screen(a, E200_CALC_CUSTOM); break;
    case CC_APP_MATH: show_screen(a, E200_CALC_MATH); break;
    case CC_APP_ARITH: show_screen(a, E200_CALC_ARITH); break;
    case CC_APP_BUS: show_screen(a, E200_CALC_BUS); break;
    case CC_APP_TVM: show_screen(a, E200_CALC_TVM); break;
    case CC_APP_DATE: show_screen(a, E200_CALC_DATE); break;
    case CC_APP_SOLVER: show_screen(a, E200_CALC_SOLVER); break;
    case CC_APP_CFLOWS: show_screen(a, E200_CALC_CFLOW); break;
    case CC_APP_STAT: show_screen(a, E200_CALC_STAT); break;
    case CC_APP_CONV: open_select(a); break;
    case CC_HELP: open_help(a, NULL); break;
    case CC_HELP_KEYS: open_help(a, "keys"); break;
    case CC_HELP_HELP: open_help(a, "help"); break;
    case CC_ABOUT: open_help(a, "about"); break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- The applications' function keys -------------------------------------- */

/* What a function key does on a screen. */
typedef enum {
    K_NONE,
    K_OP,     /* an e200_calc_op */
    K_VAR,    /* one of Math's values */
    K_MORE,   /* the next page */
    K_BUS,    /* a Business% value */
    K_TVM,    /* N, I%YR, PV, PMT, FV */
    K_PYR,    /* P/YR */
    K_MODE,   /* B/E */
    K_AMORT,  /* to the amortization screen */
    K_ICONV,  /* to the interest rate conversion screen */
    K_GO,
    K_ADJUST, /* to the adjustment screen */
    K_AM,     /* an amortization value */
    K_ADJ,    /* an adjustment value */
    K_RATE,   /* an interest rate (e200_rate) */
    K_DATE,   /* a date value */
    K_TODAY,
    K_PLOT,   /* a plot condition: XMIN, XMAX, YMIN, YMAX, RES */
    K_XVAR,   /* the plot variable, round the equation's */
    K_PAUTO,  /* Auto: Y scaled to the curve, then the graph */
    K_PDRAW,  /* Draw: the graph */
    K_LV,     /* a List Stat value worked out (LV_...) */
    K_FV,     /* XVALUE or YVALUE */
    K_DEV,    /* Sample or Popul */
    K_SVIEW,  /* to a List Stat screen (e200_stat_view) */
    K_MODEL,  /* the forecast model's box */
    K_LPLOT,  /* Cash Flows' or List Stat's plot conditions */
    K_UNIT,   /* a unit or a currency: X converted */
    K_UMORE,  /* the next page of units */
    K_CEDIT,  /* the currencies' Edit screen */
    K_CNAME,  /* a currency's name */
    K_CRATE   /* a currency's rate */
} key_kind;

typedef struct {
    key_kind kind;
    int which;
    const char *label;
} fkey_def;

/* The screens with their own keys and values. */
typedef enum {
    V_ARITH,
    V_MATH0,
    V_MATH1,
    V_MATH2,
    V_MATH3,
    V_BUS0,
    V_BUS1,
    V_TVM,
    V_AMORT,
    V_ADJUST,
    V_ICONV,
    V_DATE,
    V_SOLVER, /* its keys are its own (app_solve.c) */
    V_PLOT,   /* the plot conditions */
    V_LIST,   /* Cash Flows and List Stat's list (app_lists.c) */
    V_STATS,
    V_FCAST,
    V_SUMS,
    V_CONV,   /* Conversions: a page of units or currencies */
    V_CUREDIT,
    V_CUSTOM,
    V_COUNT
} view;

static view view_of(const e200_calc *c)
{
    switch (c->screen) {
    case E200_CALC_MATH: return (view)(V_MATH0 + (c->math_page & 3));
    case E200_CALC_BUS: return c->bus_page == 1 ? V_BUS1 : V_BUS0;
    case E200_CALC_TVM:
        switch (c->tvm_view) {
        case E200_TVM_AMORT: return V_AMORT;
        case E200_TVM_ADJUST: return V_ADJUST;
        case E200_TVM_ICONV: return V_ICONV;
        default: return V_TVM;
        }
    case E200_CALC_DATE: return V_DATE;
    case E200_CALC_SOLVER: return c->plot_open ? V_PLOT : V_SOLVER;
    case E200_CALC_CFLOW: return c->plot_open ? V_PLOT : V_LIST;
    case E200_CALC_CONV:
        return c->conv_kind == E200_CONV_CURRENCY && c->cur_edit ? V_CUREDIT : V_CONV;
    case E200_CALC_CUSTOM: return V_CUSTOM;
    case E200_CALC_STAT:
        if (c->plot_open) return V_PLOT;
        switch (c->stat_view) {
        case E200_STAT_STATS: return V_STATS;
        case E200_STAT_FCAST: return V_FCAST;
        case E200_STAT_SUMS: return V_SUMS;
        default: return V_LIST;
        }
    default: return V_ARITH;
    }
}

#define NO {K_NONE, 0, ""}
#define OPK(o, l) {K_OP, E200_CALC_##o, l}
#define VARK(v) {K_VAR, E200_CALC_##v, NULL}
#define MORE {K_MORE, 0, "More"}
#define ARROW "\xE2\x86\x92"
/* F2 to F10 of each screen but Arithmetic, whose keys are below. A NULL
 * label is the value's own name. */
static const fkey_def fkeys[V_COUNT][9] = {
    [V_MATH0] = {OPK(RND, "RND"), OPK(IP, "IP"), OPK(FP, "FP"), OPK(ABS, "ABS"), OPK(LN, "LN"),
                 OPK(EXP, "E^X"), OPK(LOG, "LOG"), OPK(ALOG, "10^X"), MORE},
    [V_MATH1] = {OPK(PI, "PI"), OPK(SIN, "SIN"), OPK(COS, "COS"), OPK(TAN, "TAN"),
                 OPK(ASIN, "ASIN"), OPK(ACOS, "ACOS"), OPK(ATAN, "ATAN"), NO, MORE},
    [V_MATH2] = {OPK(TO_DEG, ARROW "DEG"), OPK(TO_RAD, ARROW "RAD"), OPK(TO_HR, ARROW "HR"),
                 OPK(TO_HMS, ARROW "HMS"), VARK(XCOORD), VARK(YCOORD), VARK(RADIUS), VARK(ANGLE),
                 MORE},
    [V_MATH3] = {VARK(N), VARK(K), VARK(COMB), VARK(PERM), OPK(FACT, "N!"), OPK(SEED, "Seed"),
                 OPK(RAND, "RAN#"), NO, MORE},
    [V_BUS0] = {NO, {K_BUS, E200_BUS_OLD, NULL}, {K_BUS, E200_BUS_NEW, NULL},
                {K_BUS, E200_BUS_PCHG, NULL}, NO, {K_BUS, E200_BUS_TOTAL, NULL},
                {K_BUS, E200_BUS_PART, NULL}, {K_BUS, E200_BUS_PTOTAL, NULL}, MORE},
    [V_BUS1] = {NO, NO, NO, NO, {K_BUS, E200_BUS_COST, NULL}, {K_BUS, E200_BUS_PRICE, NULL},
                {K_BUS, E200_BUS_MARKUP, NULL}, {K_BUS, E200_BUS_MARGIN, NULL}, MORE},
    [V_TVM] = {{K_AMORT, 0, "Amort"}, {K_ICONV, 0, "Iconv"}, {K_MODE, 0, "B/E"},
               {K_PYR, 0, "P/YR"}, {K_TVM, E200_TVM_N, NULL}, {K_TVM, E200_TVM_I, NULL},
               {K_TVM, E200_TVM_PV, NULL}, {K_TVM, E200_TVM_PMT, NULL},
               {K_TVM, E200_TVM_FV, NULL}},
    [V_AMORT] = {{K_GO, 0, "Go"}, {K_ADJUST, 0, "Adjust"}, {K_AM, E200_AM_I, "I%YR'"},
                 {K_AM, E200_AM_PMT, "PMT'"}, {K_AM, E200_AM_BAL, "BAL"},
                 {K_AM, E200_AM_INT, "INT"}, {K_AM, E200_AM_ACCUM, "ACCUM"},
                 {K_AM, E200_AM_PRIN, "PRIN"}, NO},
    [V_ADJUST] = {NO, NO, NO, NO, {K_ADJ, E200_AM_N, "N'"}, {K_ADJ, E200_AM_I, "I%YR'"},
                  {K_ADJ, E200_AM_BAL, "BAL"}, {K_ADJ, E200_AM_PMT, "PMT'"},
                  {K_ADJ, E200_AM_FV, "FV'"}},
    [V_ICONV] = {NO, {K_PYR, 1, "P/YR"}, {K_RATE, E200_RATE_NOM, "I%YR"},
                 {K_RATE, E200_RATE_EFF, "EFF%"}, NO, NO, {K_RATE, E200_RATE_PER, "I%PER"},
                 {K_RATE, E200_RATE_CONT, "CONT"}, {K_RATE, E200_RATE_360, "360/5"}},
    [V_DATE] = {NO, {K_DATE, E200_DATE1, "DATE1"}, {K_DATE, E200_DATE2, "DATE2"},
                {K_DATE, E200_DDAYS, "DDAYS"}, NO, {K_DATE, E200_D360, "360/YR"},
                {K_DATE, E200_D365, "365/YR"}, NO, {K_TODAY, 0, "TODAY"}},
    [V_PLOT] = {NO, {K_PAUTO, 0, "Auto"}, {K_PDRAW, 0, "Draw"}, {K_PLOT, 0, "XMIN"},
                {K_PLOT, 1, "XMAX"}, {K_PLOT, 2, "YMIN"}, {K_PLOT, 3, "YMAX"},
                {K_XVAR, 0, "XVAR"}, {K_PLOT, 4, "RES"}},
    [V_STATS] = {{K_LV, LV_MEAN, "MEAN"}, {K_LV, LV_STDEV, "STDEV"}, {K_LV, LV_MIN, "MIN"},
                 {K_LV, LV_MEDIAN, "MEDIAN"}, {K_LV, LV_MAX, "MAX"}, {K_LV, LV_WMEAN, "W.MEAN"},
                 {K_LV, LV_GSTDEV, "G.STDEV"}, {K_DEV, 0, "Popul"},
                 {K_SVIEW, E200_STAT_EDIT, "Edit"}},
    [V_FCAST] = {{K_FV, 0, "XVALUE"}, {K_FV, 1, "YVALUE"}, {K_LV, LV_CORR, "CORR"},
                 {K_LV, LV_SLOPE, "SLOPE"}, {K_LV, LV_INTRCPT, "INTRCPT"}, {K_MODEL, 0, "Model"},
                 {K_SVIEW, E200_STAT_SUMS, "Sums"}, {K_LPLOT, 0, "Plot"},
                 {K_SVIEW, E200_STAT_EDIT, "Edit"}},
    [V_SUMS] = {{K_LV, LV_SUMX, "Sum X"}, {K_LV, LV_SUMY, "Sum Y"}, NO, {K_LV, LV_SUMXY, "Sum XY"},
                NO, {K_LV, LV_SUMX2, "Sum X\xC2\xB2"}, {K_LV, LV_SUMY2, "Sum Y\xC2\xB2"}, NO,
                {K_SVIEW, E200_STAT_FCAST, "Frcast"}},
};
#undef NO
#undef OPK
#undef VARK
#undef MORE

static const char *fkey_label(const fkey_def *k)
{
    if (k->label) return k->label;
    switch (k->kind) {
    case K_VAR: return e200_calc_var_name((e200_calc_var)k->which);
    case K_BUS: return e200_calc_bus_name((e200_bus_var)k->which);
    case K_TVM: return e200_calc_tvm_name((e200_tvm_var)k->which);
    default: return "";
    }
}

static const char *const weekdays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

/* A date as the calc line names it: "Thu 1996-07-04". */
static void date_words(e200_dec d, char *out, size_t cap)
{
    int y, m, dd;
    if (!e200_dec_date_split(d, &y, &m, &dd)) {
        snprintf(out, cap, "?");
        return;
    }
    snprintf(out, cap, "%s %04d-%02d-%02d", weekdays[e200_dec_date_weekday(d)], y, m, dd);
}

typedef enum { AS_NUMBER, AS_DATE, AS_DAYS } note_as;

/* The calc line until the next key: "NAME = value" as the format shows
 * it, for a date its day and the date, for days the whole number. */
static void note_value(e200_calc_app *a, const char *name, e200_dec v, note_as as)
{
    char num[E200_DEC_TEXT_MAX];
    if (as == AS_DATE) date_words(v, num, sizeof num);
    else if (as == AS_DAYS) e200_dec_format(v, E200_DEC_ALL, 0, true, num, sizeof num);
    else e200_dec_format(v, a->calc.style, a->calc.places, true, num, sizeof num);
    snprintf(a->note, sizeof a->note, "%.8s = %s", name, num);
}

void e200_calcapp_note_(e200_calc_app *a, const char *name, e200_dec v)
{
    note_value(a, name, v, AS_NUMBER);
}

/* ---- Custom and the Startup Application ----------------------------------- */

typedef enum { CA_NONE, CA_APP, CA_CONV, CA_MEM, CA_OP, CA_HELP } choice_act;

/* HP Calc's list for the Set Custom Keys box, in its order (seen in
 * DOSBox): the applications, the M register's keys, Math's functions,
 * Help last. */
static const struct {
    const char *label;
    choice_act act;
    int which;
} choices[] = {
    {"", CA_NONE, 0},
    {"TVM", CA_APP, CC_APP_TVM},
    {"CFlows", CA_APP, CC_APP_CFLOWS},
    {"Bus%", CA_APP, CC_APP_BUS},
    {"Solver", CA_APP, CC_APP_SOLVER},
    {"Stat", CA_APP, CC_APP_STAT},
    {"Currncy", CA_CONV, E200_CONV_CURRENCY},
    {"Length", CA_CONV, E200_CONV_LENGTH},
    {"Area", CA_CONV, E200_CONV_AREA},
    {"Volume", CA_CONV, E200_CONV_VOLUME},
    {"Mass", CA_CONV, E200_CONV_MASS},
    {"Temp", CA_CONV, E200_CONV_TEMP},
    {"Math", CA_APP, CC_APP_MATH},
    {"Date", CA_APP, CC_APP_DATE},
    {"Arith", CA_APP, CC_APP_ARITH},
    {"\xE2\x86\x92" "M", CA_MEM, 0},
    {"RM", CA_MEM, 1},
    {"M+", CA_MEM, 2},
    {"M-", CA_MEM, 3},
    {"PI", CA_OP, E200_CALC_PI},
    {"SIN", CA_OP, E200_CALC_SIN},
    {"COS", CA_OP, E200_CALC_COS},
    {"TAN", CA_OP, E200_CALC_TAN},
    {"ASIN", CA_OP, E200_CALC_ASIN},
    {"ACOS", CA_OP, E200_CALC_ACOS},
    {"ATAN", CA_OP, E200_CALC_ATAN},
    {"RND", CA_OP, E200_CALC_RND},
    {"IP", CA_OP, E200_CALC_IP},
    {"FP", CA_OP, E200_CALC_FP},
    {"ABS", CA_OP, E200_CALC_ABS},
    {"LN", CA_OP, E200_CALC_LN},
    {"E^X", CA_OP, E200_CALC_EXP},
    {"LOG", CA_OP, E200_CALC_LOG},
    {"10^X", CA_OP, E200_CALC_ALOG},
    {"\xE2\x86\x92" "DEG", CA_OP, E200_CALC_TO_DEG},
    {"\xE2\x86\x92" "RAD", CA_OP, E200_CALC_TO_RAD},
    {"\xE2\x86\x92" "HR", CA_OP, E200_CALC_TO_HR},
    {"\xE2\x86\x92" "HMS", CA_OP, E200_CALC_TO_HMS},
    {"N!", CA_OP, E200_CALC_FACT},
    {"RAN#", CA_OP, E200_CALC_RAND},
    {"SEED", CA_OP, E200_CALC_SEED},
    {"Help", CA_HELP, 0},
};
#define CHOICES ((int)(sizeof choices / sizeof choices[0]))
_Static_assert(sizeof choices / sizeof choices[0] == E200_CALC_CHOICE_HELP + 1,
               "Help is the last choice, as calc.h says");

static const char *choice_label(int i)
{
    return i >= 0 && i < CHOICES ? choices[i].label : "";
}

static e200_dec_status run_choice(e200_calc_app *a, int i)
{
    e200_calc *c = &a->calc;
    if (i < 0 || i >= CHOICES) return E200_DEC_OK;
    switch (choices[i].act) {
    case CA_APP: run_cmd(a, choices[i].which); break;
    case CA_CONV:
        c->conv_kind = choices[i].which;
        c->cur_edit = false;
        show_screen(a, E200_CALC_CONV);
        break;
    case CA_MEM:
        switch (choices[i].which) {
        case 0: return store(a, 0, 0);
        case 1: return e200_calc_recall(c, 0);
        case 2: return store(a, 0, '+');
        default: return store(a, 0, '-');
        }
    case CA_OP: return e200_calc_do(c, (e200_calc_op)choices[i].which);
    case CA_HELP: open_help(a, NULL); break;
    default: break;
    }
    return E200_DEC_OK;
}

/* HP Calc's Startup Application list: the last screen, then the
 * applications with the kinds of conversion. */
static const struct {
    const char *label;
    e200_calc_screen screen;
    int conv;
} startups[] = {
    {"Last Screen", E200_CALC_ARITH, -1},
    {"TVM", E200_CALC_TVM, -1},
    {"Cash Flows", E200_CALC_CFLOW, -1},
    {"Business%", E200_CALC_BUS, -1},
    {"Solver", E200_CALC_SOLVER, -1},
    {"List Stat", E200_CALC_STAT, -1},
    {"Currency", E200_CALC_CONV, E200_CONV_CURRENCY},
    {"Length", E200_CALC_CONV, E200_CONV_LENGTH},
    {"Area", E200_CALC_CONV, E200_CONV_AREA},
    {"Volume", E200_CALC_CONV, E200_CONV_VOLUME},
    {"Mass", E200_CALC_CONV, E200_CONV_MASS},
    {"Temperature", E200_CALC_CONV, E200_CONV_TEMP},
    {"Math", E200_CALC_MATH, -1},
    {"Custom", E200_CALC_CUSTOM, -1},
    {"Date Calcs", E200_CALC_DATE, -1},
    {"Arithmetic", E200_CALC_ARITH, -1},
};
#define STARTUPS ((int)(sizeof startups / sizeof startups[0]))

/* The Startup Application in front (nothing for the last screen). */
static void apply_startup(e200_calc_app *a)
{
    int k = a->calc.startup;
    if (k <= 0 || k >= STARTUPS) return;
    if (startups[k].conv >= 0) {
        a->calc.conv_kind = startups[k].conv;
        a->calc.cur_edit = false;
    }
    a->calc.plot_open = false;
    a->graph = false;
    show_screen(a, startups[k].screen);
}

static void open_keys(e200_calc_app *a)
{
    memcpy(a->pick_keys, a->calc.custom, sizeof a->pick_keys);
    a->pick_focus = 0;
    a->mode = E200_CALC_APP_KEYS;
}

static void open_startup(e200_calc_app *a)
{
    a->pick_focus = a->calc.startup >= 0 && a->calc.startup < STARTUPS ? a->calc.startup : 0;
    a->pick_top = 0;
    a->mode = E200_CALC_APP_STARTUP;
}

/* The first letter or digit of a label, lower case. */
static char lead(const char *label)
{
    for (const char *p = label; *p; p++) {
        char ch = *p;
        if (ch >= 'A' && ch <= 'Z') return (char)(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) return ch;
    }
    return 0;
}

/* The next entry from `from` whose label starts with `ch`, round the list
 * (HP Calc's: the letter again goes on to the next). */
static int by_letter(int from, int count, char ch, const char *(*label)(int))
{
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    for (int k = 1; k <= count; k++) {
        int i = (from + k) % count;
        if (lead(label(i)) == ch) return i;
    }
    return from;
}

static const char *startup_label(int i)
{
    return i >= 0 && i < STARTUPS ? startups[i].label : "";
}

/* The boxes' keys: Tab and the arrows move, Up and Down go through the
 * choices (Set Custom Keys) or the list (Set Startup Application), a
 * letter goes to the next choice starting with it, F3 clears a key, Enter
 * or F10 is OK, Esc or F9 Cancel. */
static void pick_key(e200_calc_app *a, const e200_key_event *ev)
{
    bool keys = a->mode == E200_CALC_APP_KEYS;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    int *v = keys ? &a->pick_keys[a->pick_focus] : &a->pick_focus;
    int count = keys ? CHOICES : STARTUPS;
    switch (ev->key) {
    case E200_KEY_ESC:
    case E200_KEY_F9: a->mode = E200_CALC_APP_MAIN; return;
    case E200_KEY_ENTER:
    case E200_KEY_F10:
        a->mode = E200_CALC_APP_MAIN;
        if (keys) {
            memcpy(a->calc.custom, a->pick_keys, sizeof a->calc.custom);
            show_screen(a, E200_CALC_CUSTOM); /* HP Calc's: saved and started */
        } else {
            a->calc.startup = a->pick_focus;
        }
        changed(a);
        return;
    case E200_KEY_UP: *v = (*v + count - 1) % count; return;
    case E200_KEY_DOWN: *v = (*v + 1) % count; return;
    case E200_KEY_HOME: *v = 0; return;
    case E200_KEY_END: *v = count - 1; return;
    default: break;
    }
    if (keys) {
        int f = a->pick_focus;
        switch (ev->key) {
        case E200_KEY_TAB: a->pick_focus = (f + (shift ? 9 : 1)) % 10; return;
        case E200_KEY_RIGHT: a->pick_focus = f < 5 ? f + 5 : f; return;
        case E200_KEY_LEFT: a->pick_focus = f >= 5 ? f - 5 : f; return;
        case E200_KEY_F3: *v = 0; return;
        default: break;
        }
    }
    if (ev->key == E200_KEY_CHAR && !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) && ev->ch < 0x80)
        *v = by_letter(*v, count, (char)ev->ch, keys ? choice_label : startup_label);
}

/* A framed box in the middle of the content, with a title bar. Gives its
 * first column and row inside. */
static void pick_frame(const e200_grid *g, const e200_layout *l, int w, int h, const char *title,
                       int *col, int *row)
{
    const e200_region r = l->content;
    if (w > r.cols - 2) w = r.cols - 2;
    if (h > r.rows) h = r.rows;
    int c0 = r.col + (r.cols - w) / 2, r0 = r.row + (r.rows - h) / 2;
    e200_grid_fill(g, c0, r0, w, h, E200_ATTR_NORMAL);
    e200_grid_fill(g, c0, r0, w, 1, E200_ATTR_INVERSE);
    int tw = (int)strlen(title);
    e200_grid_put(g, c0 + (w - tw) / 2, r0, title, w, E200_ATTR_INVERSE);
    e200_fb_frame_rect(g->fb, e200_grid_rect(g, c0, r0, w, h));
    *col = c0 + 1;
    *row = r0 + 1;
}

static void draw_pick(e200_calc_app *a, const e200_grid *g, const e200_layout *l)
{
    int col, row;
    if (a->mode == E200_CALC_APP_KEYS) {
        /* F1-F5 down the left, F6-F10 down the right. */
        pick_frame(g, l, 30, 8, "Set Custom Keys", &col, &row);
        for (int i = 0; i < E200_CALC_CUSTOM_KEYS; i++) {
            int x = col + 1 + (i / 5) * 14, y = row + 1 + i % 5;
            char name[5];
            snprintf(name, sizeof name, "F%d", i + 1);
            e200_grid_put(g, x, y, name, 3, E200_ATTR_NORMAL);
            unsigned at = i == a->pick_focus ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
            e200_grid_put_field(g, x + 4, y, 9, choice_label(a->pick_keys[i]), at);
            if (at == E200_ATTR_NORMAL) /* a field's outline, as HP Calc's */
                e200_fb_frame_rect(g->fb, e200_grid_rect(g, x + 4, y, 9, 1));
        }
        return;
    }
    int visible = l->content.rows - 4;
    if (visible > STARTUPS) visible = STARTUPS;
    if (visible < 3) visible = 3;
    if (a->pick_focus < a->pick_top) a->pick_top = a->pick_focus;
    if (a->pick_focus >= a->pick_top + visible) a->pick_top = a->pick_focus - visible + 1;
    pick_frame(g, l, 26, visible + 3, "Set Startup Application", &col, &row);
    for (int k = 0; k < visible && a->pick_top + k < STARTUPS; k++) {
        int i = a->pick_top + k;
        unsigned at = i == a->pick_focus ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (at == E200_ATTR_INVERSE) e200_grid_fill(g, col + 1, row + 1 + k, 22, 1, at);
        e200_grid_put(g, col + 2, row + 1 + k, startups[i].label, 21, at);
    }
}

/* ---- Currency rates from the net ------------------------------------------- */

void e200_calc_app_set_fx_url(e200_calc_app *a, const char *url)
{
    a->fx_url = url;
}

static bool fx_on(const e200_calc_app *a)
{
    return a->fx_url && a->fx_url[0] && strcmp(a->fx_url, "off") != 0;
}

static int64_t now_s(const e200_calc_app *a)
{
    return a->clock ? a->clock() : (int64_t)time(NULL);
}

/* Update Currency Rates, or the fetch Currency makes for itself. */
static void fx_fetch(e200_calc_app *a)
{
    if (!fx_on(a) || a->fx_job) return;
    a->fx_tried = now_s(a);
    a->fx_job = e200_fx_start(a->fx_url);
    snprintf(a->msg, sizeof a->msg, a->fx_job ? "Fetching rates..." : "Cannot fetch rates");
}

/* A fetch that ended: its rates in (typed ones kept), or why not. True
 * when the screen changed. Currency in front on a device that is online
 * fetches by itself when the rates are a day old, at most once in ten
 * minutes. */
static bool fx_tick(e200_calc_app *a, bool online)
{
    e200_calc *c = &a->calc;
    if (!a->fx_job) {
        int64_t now = now_s(a);
        if (online && fx_on(a) && c->screen == E200_CALC_CONV && c->conv_kind == E200_CONV_CURRENCY &&
            now - c->fx_time > 24 * 3600 && now - a->fx_tried > 600) {
            fx_fetch(a);
            return true;
        }
        return false;
    }
    e200_fx_table t;
    char why[64];
    int s = e200_fx_poll(a->fx_job, &t, why, sizeof why);
    if (s == 0) return false;
    e200_fx_free(a->fx_job);
    a->fx_job = NULL;
    a->msg[0] = '\0';
    static char box[96];
    if (s < 0) {
        snprintf(box, sizeof box, "Rates not updated: %s", why);
    } else if (e200_currency_apply(c->cur, &t) < 0) {
        snprintf(box, sizeof box, "Rates not updated: none for %.15s", c->cur[0].name);
        s = -1;
    }
    if (s < 0) {
        a->box = E200_CALC_BOX_INFO;
        a->box_text = box;
        return true;
    }
    memcpy(c->fx_date, t.date, sizeof c->fx_date);
    c->fx_time = now_s(a);
    c->fx_ecb = strcmp(a->fx_url, E200_FX_DEFAULT_URL) == 0;
    snprintf(a->msg, sizeof a->msg, "Rates of %s", t.date);
    changed(a);
    return true;
}

/* ---- Conversions ------------------------------------------------------------ */

static int conv_pages(int kind)
{
    int n = kind == E200_CONV_CURRENCY ? E200_CURRENCIES : e200_conv_units((e200_conv_kind)kind);
    int per = e200_conv_per_page((e200_conv_kind)kind);
    return (n + per - 1) / per;
}

static bool v_edit(const e200_calc *c)
{
    return c->conv_kind == E200_CONV_CURRENCY && c->cur_edit;
}

/* Unit (or currency) `u` of the kind shown: the number last converted, in
 * it. */
static e200_dec_status conv_value(const e200_calc *c, int u, e200_dec *out)
{
    int k = c->conv_kind;
    if (k == E200_CONV_CURRENCY)
        return e200_currency_convert(c->cur, c->conv_unit[k], u, c->conv_val[k], out);
    return e200_conv((e200_conv_kind)k, c->conv_unit[k], u, c->conv_val[k], out);
}

/* A unit's key: X in that unit, the others showing it. */
static e200_dec_status conv_key(e200_calc_app *a, int u, const char *name)
{
    e200_calc *c = &a->calc;
    int k = c->conv_kind;
    e200_calc_finish_(c);
    if (k == E200_CONV_CURRENCY && e200_dec_is_zero(c->cur[u].rate)) {
        a->box = E200_CALC_BOX_ERROR;
        a->box_text = "Currency rate can't equal 0";
        return E200_DEC_OK;
    }
    c->conv_val[k] = c->x;
    c->conv_unit[k] = u;
    c->fresh = false;
    c->lift = true;
    note_value(a, name, c->x, AS_NUMBER);
    return E200_DEC_OK;
}

/* A currency's key on the Edit screen: a fresh X its rate, else its rate
 * brought; the highlight goes to it. */
static e200_dec_status rate_key(e200_calc_app *a, int i)
{
    e200_calc *c = &a->calc;
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    c->cur_row = i;
    if (store) {
        if (c->x.neg) return E200_DEC_BAD_INPUT;
        c->cur[i].rate = c->x;
        c->cur[i].typed = true; /* an update leaves it */
        c->lift = true;
    } else {
        e200_calc_bring_(c, c->cur[i].rate);
    }
    note_value(a, c->cur[i].name[0] ? c->cur[i].name : "Rate", c->cur[i].rate, AS_NUMBER);
    return E200_DEC_OK;
}

/* F2-F10 of the Conversions screens, made for the page shown. */
static const fkey_def *conv_fkey(const e200_calc *c, bool edit, int idx)
{
    static fkey_def keys[9];
    static char labels[9][8];
    int k = c->conv_kind, per = e200_conv_per_page((e200_conv_kind)k);
    int first = c->conv_page[k] * per;
    bool more = conv_pages(k) > 1;
    keys[idx] = (fkey_def){K_NONE, 0, ""};
    if (idx == 8 && more) {
        keys[idx] = (fkey_def){K_UMORE, 0, "More"};
        return &keys[idx];
    }
    if (k == E200_CONV_CURRENCY) {
        if (idx == 0) {
            keys[idx] = edit ? (fkey_def){K_CNAME, 0, "Name"} : (fkey_def){K_CEDIT, 0, "Edit"};
            return &keys[idx];
        }
        int i = first + idx - 1;
        if (idx > 7 || i >= E200_CURRENCIES) return &keys[idx];
        snprintf(labels[idx], sizeof labels[idx], "%.7s", c->cur[i].name);
        keys[idx] = (fkey_def){edit ? K_CRATE : K_UNIT, i, labels[idx]};
        return &keys[idx];
    }
    const e200_unit *u = e200_conv_unit((e200_conv_kind)k, first + idx);
    if (u && idx < per) keys[idx] = (fkey_def){K_UNIT, first + idx, u->name};
    return &keys[idx];
}

static const fkey_def *fkey_at(const e200_calc_app *a, int v, int idx)
{
    if (v == V_CONV || v == V_CUREDIT) return conv_fkey(&a->calc, v == V_CUREDIT, idx);
    return &fkeys[v][idx];
}

/* RCL and a unit's key: its value into X. True if the key was one. */
static bool rcl_unit(e200_calc_app *a, const e200_key_event *ev)
{
    if (ev->key < E200_KEY_F2 || ev->key > E200_KEY_F10 || view_of(&a->calc) != V_CONV) return false;
    const fkey_def *k = fkey_at(a, V_CONV, (int)(ev->key - E200_KEY_F2));
    e200_dec v;
    if (k->kind != K_UNIT || conv_value(&a->calc, k->which, &v) != E200_DEC_OK) return true;
    e200_calc_finish_(&a->calc);
    e200_calc_bring_(&a->calc, v);
    a->calc.fresh = true;
    note_value(a, fkey_label(k), v, AS_NUMBER);
    changed(a);
    return true;
}

/* HP Calc's Select Conversion box. */
enum { SEL_OK = 1 };
static const e200_dlg_control select_controls[] = {
    {E200_DLG_RADIO, "&Currency", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Length", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Area", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Volume", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Mass", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Temperature", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, SEL_OK},
};
static const e200_dlg_spec select_spec = {"Select Conversion", select_controls, 8, SEL_OK, false};

static void open_select(e200_calc_app *a)
{
    e200_calcapp_open_dialog_(a, &select_spec, CALC_DLG_CONV);
    int k = a->calc.conv_kind % E200_CONV_KINDS;
    a->dlg.checked[k] = true;
    a->dlg.focus = k;
}

static void key_select(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    a->mode = E200_CALC_APP_MAIN;
    if (cmd != SEL_OK) return;
    for (int i = 0; i < E200_CONV_KINDS; i++)
        if (a->dlg.checked[i]) a->calc.conv_kind = i;
    a->calc.cur_edit = false;
    show_screen(a, E200_CALC_CONV);
}

/* HP Calc's Edit Currency Name box, for the highlighted currency. */
enum { NAME_OK = 1 };
/* Code is an addition: the ISO code its rate is fetched by. */
static const e200_dlg_control curname_controls[] = {
    {E200_DLG_FIELD, "&Name", E200_KEY_NONE, 0},
    {E200_DLG_FIELD, "C&ode (USD)", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, NAME_OK},
};
static const e200_dlg_spec curname_spec = {"Edit Currency Name", curname_controls, 4, NAME_OK, false};

static void open_curname(e200_calc_app *a)
{
    e200_calcapp_open_dialog_(a, &curname_spec, CALC_DLG_CURNAME);
    e200_dialog_set_text(&a->dlg, 0, a->calc.cur[a->calc.cur_row].name);
    e200_dialog_set_text(&a->dlg, 1, a->calc.cur[a->calc.cur_row].code);
}

static void key_curname(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    a->mode = E200_CALC_APP_MAIN;
    if (cmd != NAME_OK) return;
    e200_currency *cu = &a->calc.cur[a->calc.cur_row];
    snprintf(cu->name, sizeof cu->name, "%s", e200_dialog_text(&a->dlg, 0));
    /* Three letters, made capitals; anything else is no code. */
    const char *code = e200_dialog_text(&a->dlg, 1);
    char up[4] = "";
    bool ok = strlen(code) == 3;
    for (int i = 0; ok && i < 3; i++) {
        char ch = code[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        ok = ch >= 'A' && ch <= 'Z';
        up[i] = ch;
    }
    snprintf(cu->code, sizeof cu->code, "%s", ok ? up : "");
    changed(a);
}

/* Esc, the arrows and Enter on the Conversions screens: Esc goes from the
 * Edit screen to the currencies and from there to the Select Conversion
 * box; on the Edit screen Up and Down move the highlight and Enter (or an
 * arrow while a number is typed) stores the rate. True if taken. */
static bool conv_nav(e200_calc_app *a, const e200_key_event *ev)
{
    e200_calc *c = &a->calc;
    if (ev->key == E200_KEY_ESC) {
        if (v_edit(c)) c->cur_edit = false;
        else open_select(a);
        return true;
    }
    if (!v_edit(c)) return false;
    if (ev->key == E200_KEY_DELETE) {
        /* Back to the rate last fetched: no longer typed. */
        e200_currency *cu = &c->cur[c->cur_row];
        cu->typed = false;
        if (!e200_dec_is_zero(cu->fetched)) cu->rate = cu->fetched;
        return true;
    }
    int dir = ev->key == E200_KEY_UP ? -1 : ev->key == E200_KEY_DOWN || ev->key == E200_KEY_ENTER ? 1 : 0;
    if (!dir) return false;
    if (c->entering || ev->key == E200_KEY_ENTER) {
        e200_dec_status s = rate_key(a, c->cur_row);
        report(a, s);
        if (e200_dec_failed(s)) return true;
        if (ev->key == E200_KEY_ENTER) return true; /* HP Calc stays on the row */
    }
    c->cur_row = (c->cur_row + dir + E200_CURRENCIES) % E200_CURRENCIES;
    c->conv_page[E200_CONV_CURRENCY] = c->cur_row / E200_CURRENCIES_PER_PAGE;
    return true;
}

/* A plot condition's value. */
static e200_dec *plot_cond(e200_calc *c, int which)
{
    e200_dec *v[4] = {&c->plot.xmin, &c->plot.xmax, &c->plot.ymin, &c->plot.ymax};
    return which >= 0 && which < 4 ? v[which] : NULL;
}

/* XMIN to YMAX and RES: a fresh X stored (RES a whole number from 1 to
 * 999), otherwise brought, as the other applications' values. */
static e200_dec_status plot_key(e200_calc_app *a, int which, const char *name)
{
    e200_calc *c = &a->calc;
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    e200_dec *v = plot_cond(c, which);
    if (store) {
        if (v) {
            *v = c->x;
        } else {
            e200_dec ip = e200_dec_ip(c->x);
            if (!e200_dec_is_zero(e200_dec_fp(c->x)) || e200_dec_cmp(ip, e200_dec_from_int(1)) < 0 ||
                e200_dec_cmp(ip, e200_dec_from_int(E200_PLOT_RES_MAX)) > 0)
                return E200_DEC_BAD_INPUT;
            char t[E200_DEC_TEXT_MAX];
            e200_dec_format(ip, E200_DEC_ALL, 0, false, t, sizeof t); /* "200" */
            c->plot.res = atoi(t);
        }
        c->lift = true;
        a->plot_dirty = true;
    } else {
        e200_calc_bring_(c, v ? *v : e200_dec_from_int(c->plot.res));
    }
    note_value(a, name, v ? *v : e200_dec_from_int(c->plot.res), v ? AS_NUMBER : AS_DAYS);
    return E200_DEC_OK;
}

/* F2-F10 on a screen other than Arithmetic. */
static e200_dec_status app_fkey(e200_calc_app *a, int f, bool shifted)
{
    e200_calc *c = &a->calc;
    const fkey_def *k = fkey_at(a, view_of(c), f - 2);
    const char *name = fkey_label(k);
    e200_dec_status s = E200_DEC_OK;
    e200_dec v;
    switch (k->kind) {
    case K_NONE: break;
    case K_MORE:
        if (c->screen == E200_CALC_MATH) c->math_page = (c->math_page + 1) % E200_CALC_MATH_PAGES;
        else c->bus_page = !c->bus_page;
        break;
    case K_OP: s = e200_calc_do(c, (e200_calc_op)k->which); break;
    case K_VAR:
        s = e200_calc_var_key(c, (e200_calc_var)k->which);
        if (!e200_dec_failed(s)) note_value(a, name, c->var[k->which], AS_NUMBER);
        break;
    case K_BUS:
        s = e200_calc_bus_key(c, (e200_bus_var)k->which);
        if (!e200_dec_failed(s)) note_value(a, name, c->bus[k->which], AS_NUMBER);
        break;
    case K_TVM:
        if (shifted && k->which == E200_TVM_N) s = e200_calc_tvm_years(c);
        else s = e200_calc_tvm_key(c, (e200_tvm_var)k->which);
        if (!e200_dec_failed(s)) note_value(a, name, c->tvm[c->tvm_case].v[k->which], AS_NUMBER);
        break;
    case K_PYR:
        s = e200_calc_tvm_pyr(c, k->which == 1);
        if (!e200_dec_failed(s)) note_value(a, name, c->tvm[c->tvm_case].pyr, AS_DAYS);
        break;
    case K_MODE: e200_calc_tvm_toggle_begin(c); break;
    case K_AMORT:
        c->tvm_view = E200_TVM_AMORT;
        e200_calc_amort_start(c);
        break;
    case K_ICONV: c->tvm_view = E200_TVM_ICONV; break;
    case K_ADJUST: c->tvm_view = E200_TVM_ADJUST; break;
    case K_GO: s = e200_calc_amort_go(c, shifted); break;
    case K_AM:
    case K_ADJ:
        s = k->kind == K_AM ? e200_calc_amort_key(c, (e200_amort_var)k->which)
                            : e200_calc_adjust_key(c, (e200_amort_var)k->which);
        if (!e200_dec_failed(s)) note_value(a, name, c->amort.v[k->which], AS_NUMBER);
        break;
    case K_RATE:
        s = e200_calc_rate_key(c, (e200_rate)k->which);
        if (!e200_dec_failed(s) && e200_calc_rate_value(c, (e200_rate)k->which, &v) == E200_DEC_OK)
            note_value(a, name, v, AS_NUMBER);
        break;
    case K_DATE:
        s = e200_calc_date_key(c, (e200_date_var)k->which);
        if (!e200_dec_failed(s) && e200_calc_date_value(c, (e200_date_var)k->which, &v) == E200_DEC_OK)
            note_value(a, name, v,
                       k->which == E200_DATE1 || k->which == E200_DATE2 ? AS_DATE : AS_DAYS);
        break;
    case K_TODAY:
        e200_calc_date_today(c, today(a));
        note_value(a, name, c->x, AS_DATE);
        break;
    case K_PLOT: s = plot_key(a, k->which, name); break;
    case K_XVAR:
        if (c->screen == E200_CALC_SOLVER) e200_solve_ui_plot_xvar(a, 1);
        break;
    case K_LV:
        if (k->which == LV_WMEAN || k->which == LV_GSTDEV) {
            if (!c->stat_two) break;
        }
        s = e200_list_ui_value(a, k->which, &v);
        if (e200_dec_failed(s)) break;
        e200_calc_finish_(c);
        c->fresh = false;
        e200_calc_bring_(c, v);
        note_value(a, name, v, AS_NUMBER);
        break;
    case K_FV:
        s = e200_list_ui_forecast(a, k->which);
        if (!e200_dec_failed(s)) note_value(a, name, k->which ? c->stat_y : c->stat_x, AS_NUMBER);
        break;
    case K_DEV: c->stat_popul = !c->stat_popul; break;
    case K_SVIEW: c->stat_view = (e200_stat_view)k->which; break;
    case K_MODEL: e200_list_ui_model(a); break;
    case K_LPLOT: e200_list_ui_plot(a); break;
    case K_UNIT: s = conv_key(a, k->which, name); break;
    case K_UMORE: {
        int k2 = c->conv_kind;
        c->conv_page[k2] = (c->conv_page[k2] + 1) % conv_pages(k2);
        if (c->cur_edit) c->cur_row = c->conv_page[k2] * E200_CURRENCIES_PER_PAGE;
        break;
    }
    case K_CEDIT:
        c->cur_edit = true;
        c->cur_row = c->conv_page[E200_CONV_CURRENCY] * E200_CURRENCIES_PER_PAGE;
        break;
    case K_CNAME: open_curname(a); break;
    case K_CRATE: s = rate_key(a, k->which); break;
    case K_PAUTO:
    case K_PDRAW: e200_plot_ui_open(a, k->kind == K_PAUTO); break;
    }
    return s;
}

/* Esc and the arrows on TVM's screens: back to the screen before, and the
 * other case. True if the key was taken. */
static bool tvm_nav(e200_calc_app *a, const e200_key_event *ev)
{
    e200_calc *c = &a->calc;
    if (c->screen != E200_CALC_TVM) return false;
    if (ev->key == E200_KEY_ESC) {
        if (c->tvm_view == E200_TVM_MAIN) return false; /* on to the Startup Application */
        if (c->tvm_view == E200_TVM_ADJUST) c->tvm_view = E200_TVM_AMORT;
        else c->tvm_view = E200_TVM_MAIN;
        return true;
    }
    if ((ev->key == E200_KEY_RIGHT || ev->key == E200_KEY_LEFT) &&
        (c->tvm_view == E200_TVM_MAIN || c->tvm_view == E200_TVM_ICONV)) {
        e200_calc_tvm_case(c, c->tvm_case == 0 ? 1 : 0);
        return true;
    }
    return false;
}

/* Esc in Cash Flows' and List Stat's other screens: back toward the list
 * (Sums to Forecast to the list; the plot conditions to where Plot was).
 * True if the key was taken. */
static bool list_back(e200_calc_app *a)
{
    e200_calc *c = &a->calc;
    if (c->screen != E200_CALC_CFLOW && c->screen != E200_CALC_STAT) return false;
    if (c->plot_open) {
        c->plot_open = false;
        return true;
    }
    if (c->screen != E200_CALC_STAT || c->stat_view == E200_STAT_EDIT) return false;
    c->stat_view = c->stat_view == E200_STAT_SUMS ? E200_STAT_FCAST : E200_STAT_EDIT;
    return true;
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
    if (a->box == E200_CALC_BOX_WARN) {
        a->box = E200_CALC_BOX_NONE;
        return E200_HOST_STAY;
    }
    if (a->solver.searching) {
        e200_solve_ui_key(a, ev); /* stops it */
        return E200_HOST_STAY;
    }
    a->box = E200_CALC_BOX_NONE; /* an information box: the key goes on */
    a->msg[0] = '\0';
    a->note_reg = -1;
    a->note[0] = '\0';
    if (a->mode == E200_CALC_APP_HELP) {
        if (!e200_help_key(&a->help, ev)) a->mode = E200_CALC_APP_MAIN;
        return E200_HOST_STAY;
    }
    if (a->mode == E200_CALC_APP_DIALOG) {
        if (a->dialog_kind == CALC_DLG_MODES) key_modes(a, ev);
        else if (a->dialog_kind == CALC_DLG_FORMAT) key_format(a, ev);
        else if (a->dialog_kind == CALC_DLG_CLEAR_LIST || a->dialog_kind == CALC_DLG_MODEL)
            e200_list_ui_dialog_key(a, ev);
        else if (a->dialog_kind == CALC_DLG_CONV) key_select(a, ev);
        else if (a->dialog_kind == CALC_DLG_CURNAME) key_curname(a, ev);
        else e200_solve_ui_dialog_key(a, ev);
        return E200_HOST_STAY;
    }
    if (a->mode == E200_CALC_APP_EDIT || a->mode == E200_CALC_APP_NAME) {
        e200_solve_ui_key(a, ev);
        return E200_HOST_STAY;
    }
    if (a->mode == E200_CALC_APP_KEYS || a->mode == E200_CALC_APP_STARTUP) {
        pick_key(a, ev);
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
    if (a->mode == E200_CALC_APP_MAIN && c->screen == E200_CALC_CUSTOM && plain &&
        ev->key >= E200_KEY_F1 && ev->key <= E200_KEY_F10) {
        int k = (int)(ev->key - E200_KEY_F1);
        report(a, run_choice(a, c->custom[k]));
        changed(a);
        return E200_HOST_STAY;
    }
    bool own = ev->key != E200_KEY_F1 && ev->key != E200_KEY_MENU;
    if (own && a->graph && c->screen != E200_CALC_SOLVER && e200_plot_ui_key(a, ev))
        return E200_HOST_STAY;
    if (own && c->screen == E200_CALC_SOLVER && e200_solve_ui_key(a, ev)) {
        report(a, s);
        return E200_HOST_STAY;
    }
    if (own && view_of(c) == V_LIST && e200_list_ui_key(a, ev)) return E200_HOST_STAY;
    if (plain && ev->key == E200_KEY_ESC && list_back(a)) {
        changed(a);
        return E200_HOST_STAY;
    }
    if (plain && c->screen == E200_CALC_CONV && conv_nav(a, ev)) {
        changed(a);
        return E200_HOST_STAY;
    }
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (plain) {
            key_char(a, ev->ch);
        } else if ((ev->mods & E200_MOD_CTRL) && !(ev->mods & E200_MOD_ALT)) {
            /* The applications' shortcuts. */
            switch (ev->ch) {
            case 'a': case 'A': run_cmd(a, CC_APP_ARITH); break;
            case 'm': case 'M': run_cmd(a, CC_APP_MATH); break;
            case 'b': case 'B': run_cmd(a, CC_APP_BUS); break;
            case 't': case 'T': run_cmd(a, CC_APP_TVM); break;
            case 'd': case 'D': run_cmd(a, CC_APP_DATE); break;
            case 's': case 'S': run_cmd(a, CC_APP_SOLVER); break;
            case 'f': case 'F': run_cmd(a, CC_APP_CFLOWS); break;
            case 'l': case 'L': run_cmd(a, CC_APP_STAT); break;
            case 'o': case 'O': run_cmd(a, CC_APP_CONV); break;
            case 'u': case 'U': run_cmd(a, CC_APP_CUSTOM); break;
            default: break;
            }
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
    if (plain && tvm_nav(a, ev)) {
        changed(a);
        return E200_HOST_STAY;
    }
    if (plain && ev->key == E200_KEY_ESC) {
        /* Esc with nothing else to do: the Startup Application (HP Calc). */
        if (c->startup) apply_startup(a);
        return E200_HOST_STAY;
    }
    bool fkey = ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10;
    if (c->screen != E200_CALC_ARITH && fkey) {
        if (!plain) return E200_HOST_STAY;
        s = app_fkey(a, (int)(ev->key - E200_KEY_F1) + 1, (ev->mods & E200_MOD_SHIFT) != 0);
        report(a, s);
        changed(a);
        return E200_HOST_STAY;
    }
    switch (ev->key) {
    case E200_KEY_ENTER: s = e200_calc_do(c, E200_CALC_ENTER); break;
    case E200_KEY_BACKSPACE: e200_calc_backspace(c); break;
    case E200_KEY_DELETE: s = e200_calc_do(c, E200_CALC_CLEAR_X); break;
    case E200_KEY_F2:
        if (plain) run_cmd(a, CC_APP_TVM);
        return E200_HOST_STAY;
    case E200_KEY_F3:
        if (plain) run_cmd(a, CC_APP_CFLOWS);
        return E200_HOST_STAY;
    case E200_KEY_F4:
        if (plain) run_cmd(a, CC_APP_BUS);
        return E200_HOST_STAY;
    case E200_KEY_F5:
        if (plain) run_cmd(a, CC_APP_SOLVER);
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

void e200_calcapp_put_number_(const e200_grid *g, const e200_calc *c, e200_dec v, int right,
                              int row)
{
    put_number(g, c, v, right, row);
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
    const char *title = error                         ? "Error Message"
                        : a->box == E200_CALC_BOX_WARN ? "Warning Message"
                                                       : "Information Message";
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
    default: return NULL;
    }
}

/* ---- The value screens ------------------------------------------------- */

/* How a row of a value screen shows its value. */
typedef enum {
    R_BLANK,
    R_HEAD,  /* a line of text the screen writes (amortization, adjustment) */
    R_NUM,   /* a number in the format */
    R_PYR,   /* P/YR, a whole number */
    R_MODE,  /* BEGIN or END */
    R_DATE,  /* YYYY.MMDD */
    R_DAYS,  /* a whole number of days */
    R_TEXT,  /* words: the plot variable */
    R_NAME   /* a currency: its whole name, no label */
} row_kind;

typedef struct {
    const char *label; /* HP Calc's long label, before the dots */
    const char *name;  /* its key's name */
    row_kind kind;
    key_kind of;       /* what the value is, as the keys name it */
    int which;
} vrow;

#define END_ROWS {NULL, NULL, R_BLANK, K_NONE, -1}
#define BLANK {"", "", R_BLANK, K_NONE, 0}
static const vrow bus0_rows[] = {
    {"Old value", "OLD", R_NUM, K_BUS, E200_BUS_OLD},
    {"New value", "NEW", R_NUM, K_BUS, E200_BUS_NEW},
    {"Percent change", "%CHG", R_NUM, K_BUS, E200_BUS_PCHG},
    BLANK,
    {"Total amount", "TOTAL", R_NUM, K_BUS, E200_BUS_TOTAL},
    {"Part of total", "PART", R_NUM, K_BUS, E200_BUS_PART},
    {"Percent of total", "%TOTAL", R_NUM, K_BUS, E200_BUS_PTOTAL},
    END_ROWS,
};
static const vrow bus1_rows[] = {
    {"Cost", "COST", R_NUM, K_BUS, E200_BUS_COST},
    {"Price", "PRICE", R_NUM, K_BUS, E200_BUS_PRICE},
    BLANK,
    {"Markup", "MARKUP", R_NUM, K_BUS, E200_BUS_MARKUP},
    {"Margin", "MARGIN", R_NUM, K_BUS, E200_BUS_MARGIN},
    END_ROWS,
};
static const vrow tvm_rows[] = {
    {"Number of periods", "N", R_NUM, K_TVM, E200_TVM_N},
    {"Annual interest", "I%YR", R_NUM, K_TVM, E200_TVM_I},
    {"Present value", "PV", R_NUM, K_TVM, E200_TVM_PV},
    {"Payment", "PMT", R_NUM, K_TVM, E200_TVM_PMT},
    {"Future value", "FV", R_NUM, K_TVM, E200_TVM_FV},
    BLANK,
    {"Payments per year", "P/YR", R_PYR, K_PYR, 0},
    {"Begin/End mode", "B/E", R_MODE, K_MODE, 0},
    END_ROWS,
};
static const vrow amort_rows[] = {
    {"", "", R_HEAD, K_NONE, 0},
    {"", "", R_HEAD, K_NONE, 1},
    BLANK,
    {"Amort interest rate", "I%YR'", R_NUM, K_AM, E200_AM_I},
    {"Amort payment", "PMT'", R_NUM, K_AM, E200_AM_PMT},
    {"Remaining balance", "BAL", R_NUM, K_AM, E200_AM_BAL},
    {"Interest", "INT", R_NUM, K_AM, E200_AM_INT},
    {"Accum. interest", "ACCUM", R_NUM, K_AM, E200_AM_ACCUM},
    {"Principal", "PRIN", R_NUM, K_AM, E200_AM_PRIN},
    END_ROWS,
};
static const vrow adjust_rows[] = {
    {"", "", R_HEAD, K_NONE, 2},
    {"", "", R_HEAD, K_NONE, 3},
    BLANK,
    {"Remaining periods", "N'", R_NUM, K_AM, E200_AM_N},
    {"Amort interest rate", "I%YR'", R_NUM, K_AM, E200_AM_I},
    {"Remaining balance", "BAL", R_NUM, K_AM, E200_AM_BAL},
    {"Amort payment", "PMT'", R_NUM, K_AM, E200_AM_PMT},
    {"Balloon payment", "FV'", R_NUM, K_AM, E200_AM_FV},
    END_ROWS,
};
static const vrow iconv_rows[] = {
    {"Payments per year", "P/YR", R_PYR, K_PYR, 0},
    BLANK,
    {"Nominal annual rate", "I%YR", R_NUM, K_RATE, E200_RATE_NOM},
    {"Effective annual rate", "EFF%", R_NUM, K_RATE, E200_RATE_EFF},
    BLANK,
    {"Periodic interest rate", "I%PER", R_NUM, K_RATE, E200_RATE_PER},
    {"Continuous annual rate", "CONT", R_NUM, K_RATE, E200_RATE_CONT},
    {"360/365 annual rate", "360/5", R_NUM, K_RATE, E200_RATE_360},
    END_ROWS,
};
static const vrow date_rows[] = {
    {"First date", "DATE1", R_DATE, K_DATE, E200_DATE1},
    {"Second date", "DATE2", R_DATE, K_DATE, E200_DATE2},
    {"Actual days between dates", "DDAYS", R_DAYS, K_DATE, E200_DDAYS},
    BLANK,
    {"360/Yr days between dates", "360/YR", R_DAYS, K_DATE, E200_D360},
    {"365/Yr days between dates", "365/YR", R_DAYS, K_DATE, E200_D365},
    END_ROWS,
};
static const vrow plot_rows[] = {
    {"", "", R_HEAD, K_NONE, 4},
    BLANK,
    {"X-minimum", "XMIN", R_NUM, K_PLOT, 0},
    {"X-maximum", "XMAX", R_NUM, K_PLOT, 1},
    {"Y-minimum", "YMIN", R_NUM, K_PLOT, 2},
    {"Y-maximum", "YMAX", R_NUM, K_PLOT, 3},
    BLANK,
    {"Plot-variable", "XVAR", R_TEXT, K_XVAR, 0},
    {"Resolution", "RES", R_PYR, K_PLOT, 4},
    END_ROWS,
};
static const vrow stats1_rows[] = {
    {"Mean Value", "MEAN", R_NUM, K_LV, LV_MEAN},
    {"Standard Deviation", "STDEV", R_NUM, K_LV, LV_STDEV},
    BLANK,
    {"Minimum Value", "MIN", R_NUM, K_LV, LV_MIN},
    {"Median Value", "MEDIAN", R_NUM, K_LV, LV_MEDIAN},
    {"Maximum Value", "MAX", R_NUM, K_LV, LV_MAX},
    END_ROWS,
};
static const vrow stats2_rows[] = {
    {"Mean Value", "MEAN", R_NUM, K_LV, LV_MEAN},
    {"Standard Deviation", "STDEV", R_NUM, K_LV, LV_STDEV},
    BLANK,
    {"Minimum Value", "MIN", R_NUM, K_LV, LV_MIN},
    {"Median Value", "MEDIAN", R_NUM, K_LV, LV_MEDIAN},
    {"Maximum Value", "MAX", R_NUM, K_LV, LV_MAX},
    BLANK,
    {"Weighted Mean", "W.MEAN", R_NUM, K_LV, LV_WMEAN},
    {"Group Standard Deviation", "G.STDEV", R_NUM, K_LV, LV_GSTDEV},
    END_ROWS,
};
static const vrow fcast_rows[] = {
    {"X Value", "XVALUE", R_NUM, K_FV, 0},
    {"Y Value", "YVALUE", R_NUM, K_FV, 1},
    BLANK,
    {"Correlation", "CORR", R_NUM, K_LV, LV_CORR},
    {"Slope", "SLOPE", R_NUM, K_LV, LV_SLOPE},
    {"Intercept", "INTRCPT", R_NUM, K_LV, LV_INTRCPT},
    BLANK,
    {"Forecast model", "Model", R_TEXT, K_MODEL, 0},
    END_ROWS,
};
static const vrow sums_rows[] = {
    {"Sum X", "Sum X", R_NUM, K_LV, LV_SUMX},
    {"Sum Y", "Sum Y", R_NUM, K_LV, LV_SUMY},
    BLANK,
    {"Sum X*Y", "Sum XY", R_NUM, K_LV, LV_SUMXY},
    BLANK,
    {"Sum X\xC2\xB2", "Sum X\xC2\xB2", R_NUM, K_LV, LV_SUMX2},
    {"Sum Y\xC2\xB2", "Sum Y\xC2\xB2", R_NUM, K_LV, LV_SUMY2},
    END_ROWS,
};
#undef BLANK
#undef END_ROWS

/* The rows of the page shown: the units with HP Calc's labels; the
 * currencies by name; on the Edit screen each currency's Rate. */
static const vrow *conv_rows(const e200_calc *c, bool edit)
{
    static vrow rows[16];
    int k = c->conv_kind, per = e200_conv_per_page((e200_conv_kind)k);
    int first = c->conv_page[k] * per, n = 0;
    if (edit) {
        rows[n++] = (vrow){"", "", R_HEAD, K_NONE, 5};
        rows[n++] = (vrow){"", "", R_BLANK, K_NONE, 0};
    } else if (k == E200_CONV_CURRENCY) {
        rows[n++] = (vrow){"", "", R_HEAD, K_NONE, 6}; /* where the rates are from */
    }
    for (int i = first; i < first + per; i++) {
        if (k == E200_CONV_CURRENCY) {
            if (i >= E200_CURRENCIES) break;
            const char *nm = c->cur[i].name[0] ? c->cur[i].name : ".....";
            rows[n++] = edit ? (vrow){nm, c->cur[i].typed ? "Rate*" : "Rate", R_NUM, K_CRATE, i}
                             : (vrow){nm, nm, R_NAME, K_UNIT, i};
        } else {
            const e200_unit *u = e200_conv_unit((e200_conv_kind)k, i);
            if (!u) break;
            rows[n++] = (vrow){u->label, u->name, R_NUM, K_UNIT, i};
        }
    }
    rows[n] = (vrow){NULL, NULL, R_BLANK, K_NONE, -1};
    return rows;
}

/* The row highlighted: the Edit screen's currency. */
static int rows_hl(const e200_calc *c, view v)
{
    if (v != V_CUREDIT) return -1;
    return 2 + c->cur_row % E200_CURRENCIES_PER_PAGE;
}

static const vrow *rows_of(const e200_calc *c, view v)
{
    switch (v) {
    case V_STATS: return c->stat_two ? stats2_rows : stats1_rows;
    case V_FCAST: return fcast_rows;
    case V_SUMS: return sums_rows;
    case V_CONV:
    case V_CUREDIT: return conv_rows(c, v == V_CUREDIT);
    case V_BUS0: return bus0_rows;
    case V_BUS1: return bus1_rows;
    case V_TVM: return tvm_rows;
    case V_AMORT: return amort_rows;
    case V_ADJUST: return adjust_rows;
    case V_ICONV: return iconv_rows;
    case V_DATE: return date_rows;
    case V_PLOT: return plot_rows;
    default: return NULL;
    }
}

/* A row's value as it shows. */
static void row_text(const e200_calc_app *a, const vrow *row, char *out, size_t cap)
{
    const e200_calc *c = &a->calc;
    const e200_tvm *t = &c->tvm[c->tvm_case == 1 ? 1 : 0];
    e200_dec v = e200_dec_zero;
    out[0] = '\0';
    switch (row->of) {
    case K_BUS: v = c->bus[row->which]; break;
    case K_TVM: v = t->v[row->which]; break;
    case K_PYR: v = t->pyr; break;
    case K_MODE: snprintf(out, cap, "%s", t->begin ? "BEGIN" : "END"); return;
    case K_AM: v = c->amort.v[row->which]; break;
    case K_PLOT:
        v = row->which < 4 ? *plot_cond((e200_calc *)c, row->which) : e200_dec_from_int(c->plot.res);
        break;
    case K_XVAR:
        snprintf(out, cap, "%s", c->screen == E200_CALC_CFLOW ? "I%YR"
                                 : c->screen == E200_CALC_STAT ? "X"
                                                               : c->plot.xvar);
        return;
    case K_MODEL: {
        static const char *const models[4] = {"LINEAR", "LOG", "EXP", "POWER"};
        snprintf(out, cap, "%s", models[c->stat_model & 3]);
        return;
    }
    case K_FV: v = row->which ? c->stat_y : c->stat_x; break;
    case K_UNIT:
        if (conv_value(c, row->which, &v) != E200_DEC_OK) return; /* a currency left out */
        break;
    case K_CRATE:
        if (e200_dec_is_zero(c->cur[row->which].rate)) return;
        v = c->cur[row->which].rate;
        break;
    case K_LV:
        if (e200_dec_failed(e200_list_ui_value(a, row->which, &v))) {
            snprintf(out, cap, "-");
            return;
        }
        break;
    case K_RATE:
        if (e200_dec_failed(e200_calc_rate_value(c, (e200_rate)row->which, &v))) {
            snprintf(out, cap, "-");
            return;
        }
        break;
    case K_DATE:
        if (e200_dec_failed(e200_calc_date_value(c, (e200_date_var)row->which, &v))) {
            snprintf(out, cap, "-");
            return;
        }
        break;
    default: return;
    }
    switch (row->kind) {
    case R_PYR: e200_dec_format(v, E200_DEC_ALL, 0, false, out, cap); break;
    case R_DAYS: e200_dec_format(v, E200_DEC_ALL, 0, true, out, cap); break;
    case R_DATE: e200_dec_format(v, E200_DEC_FIX, 4, false, out, cap); break;
    default: e200_dec_format(v, c->style, c->places, true, out, cap); break;
    }
}

/* The amortization's and the adjustment's lines of text. */
static void head_text(const e200_calc *c, int which, char *out, size_t cap)
{
    const e200_amort *am = &c->amort;
    switch (which) {
    case 0:
        if (am->group == 0)
            snprintf(out, cap, "Press F2 (GO) to begin amortization.");
        else
            snprintf(out, cap, "Group %ld   Payments %ld - %ld", am->group,
                     am->done - am->per_group + 1, am->done);
        break;
    case 1: snprintf(out, cap, "Payments per Group: %ld", am->per_group); break;
    case 2: snprintf(out, cap, "Compute adjusted I%%YR and/or PMT,"); break;
    case 5: snprintf(out, cap, "Update currency conversion rates."); break;
    case 6:
        if (c->fx_date[0]) snprintf(out, cap, "%s rates of %s", c->fx_ecb ? "ECB" : "Fetched", c->fx_date);
        else snprintf(out, cap, "Rates as typed");
        break;
    case 4: {
        if (c->screen != E200_CALC_SOLVER) {
            out[0] = '\0'; /* Cash Flows' and List Stat's plots name nothing */
            break;
        }
        const char *name = e200_solver_row_name(c->solver, c->solve_row);
        snprintf(out, cap, "%s: %s", name[0] ? name : "Equation",
                 e200_solver_row_text(c->solver, c->solve_row));
        break;
    }
    default: snprintf(out, cap, "press Esc to continue amortization."); break;
    }
}

/* The rows from the top of the content: "label..... NAME   = value" where
 * the label fits, else "NAME   = value". Blank rows go first when the
 * screen is short. */
static void draw_rows(const e200_calc_app *a, const vrow *rows, const e200_grid *g, int top,
                      int bottom, int left, int right, int hl)
{
    const e200_calc *c = &a->calc;
    int n = 0, blanks = 0;
    while (rows[n].label) {
        if (rows[n].kind == R_BLANK) blanks++;
        n++;
    }
    int room = bottom - top;
    int drop = n - room; /* blank rows to leave out */
    const int name_w = 7;
    int value_left = right - VALUE_CELLS + 1;
    int name_col = value_left - (name_w + 3);
    bool labels = name_col - left >= 26;
    int row = top;
    for (int i = 0; i < n && row < bottom; i++) {
        const vrow *rw = &rows[i];
        /* A currency's Rate without room for its name in front: the name
         * stands for it, as on the main currency screen. */
        vrow named;
        if (!labels && rw->of == K_CRATE) {
            named = *rw;
            named.kind = R_NAME;
            named.name = rw->label;
            rw = &named;
        }
        if (rw->kind == R_BLANK) {
            if (drop > 0) {
                drop--;
                continue;
            }
            row++;
            continue;
        }
        if (rw->kind == R_HEAD) {
            char text[64];
            head_text(c, rw->which, text, sizeof text);
            e200_grid_put(g, left + 1, row, text, right - left, E200_ATTR_NORMAL);
            row++;
            continue;
        }
        unsigned at = i == hl ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (i == hl) e200_grid_fill(g, left + 1, row, right - left, 1, at);
        if (rw->kind == R_NAME) {
            /* A currency: "Canadian $ =", its name ending before the "=". */
            int eq = labels ? name_col + name_w : value_left - 3;
            int w = e200_text_cells(g->font, rw->name), from = eq - 1 - w;
            if (from < left + 1) from = left + 1;
            e200_grid_put(g, from, row, rw->name, eq - 1 - from, at);
            e200_grid_put(g, eq, row, "=", 1, at);
            char v[E200_DEC_TEXT_MAX];
            row_text(a, rw, v, sizeof v);
            int vw = e200_text_cells(g->font, v);
            e200_grid_put(g, right - vw + 1, row, v, vw, at);
            row++;
            continue;
        }
        int col = labels ? name_col : left + 1;
        if (labels) {
            char lab[64];
            int w = name_col - left - 2;
            if (w > (int)sizeof lab - 1) w = (int)sizeof lab - 1;
            int len = (int)strlen(rw->label);
            for (int k = 0; k < w; k++) lab[k] = k < len ? rw->label[k] : '.';
            lab[w] = '\0';
            e200_grid_put(g, left + 1, row, lab, w, at);
        }
        /* The name, then "=" a cell after its column (names may hold ² and
         * ³, two bytes a cell). */
        e200_grid_put(g, col, row, rw->name, name_w, at);
        e200_grid_put(g, col + name_w, row, "=", 1, at);
        char v[E200_DEC_TEXT_MAX];
        row_text(a, rw, v, sizeof v);
        int w = e200_text_cells(g->font, v);
        e200_grid_put(g, right - w + 1, row, v, w, at);
        row++;
    }
    (void)blanks;
}

/* HP Calc's title for the screen, or with `brief` a shorter one for a
 * narrow screen. */
static void title_of(const e200_calc *c, bool brief, char *out, size_t cap)
{
    int k = c->tvm_case + 1;
    switch (view_of(c)) {
    case V_MATH0:
    case V_MATH1:
    case V_MATH2:
    case V_MATH3: snprintf(out, cap, "Math Functions"); break;
    case V_BUS0:
    case V_BUS1: snprintf(out, cap, brief ? "Business%%" : "Business Percentages"); break;
    case V_TVM:
        snprintf(out, cap, brief ? "TVM - case %d" : "Time Value of Money - case %d", k);
        break;
    case V_AMORT:
        snprintf(out, cap, brief ? "Amortization - case %d" : "TVM Amortization - case %d", k);
        break;
    case V_ADJUST: snprintf(out, cap, brief ? "Amortization Adjust" : "TVM Amortization Adjust"); break;
    case V_ICONV:
        snprintf(out, cap, brief ? "Iconv - case %d" : "Interest Rate Conversion - case %d", k);
        break;
    case V_DATE: snprintf(out, cap, "Date Arithmetic"); break;
    case V_SOLVER: snprintf(out, cap, "Solver"); break;
    case V_FCAST: snprintf(out, cap, "Forecast"); break;
    case V_CUSTOM: snprintf(out, cap, "Custom"); break;
    case V_CONV:
    case V_CUREDIT: {
        static const char *const kinds[E200_CONV_KINDS] = {"Currency", "Length", "Area",
                                                           "Volume",   "Mass",   "Temperature"};
        snprintf(out, cap, "%s%s%s", kinds[c->conv_kind % E200_CONV_KINDS],
                 brief ? "" : " Conversions", v_edit(c) ? " Edit" : "");
        break;
    }
    case V_SUMS: snprintf(out, cap, "Sums"); break;
    case V_PLOT:
        snprintf(out, cap, "%s", c->screen == E200_CALC_CFLOW ? (brief ? "NPV vs I%YR" : "NPV vs I%YR plotting")
                                 : c->screen == E200_CALC_STAT ? "List plotting"
                                                               : "Function Plotting");
        break;
    default: snprintf(out, cap, "Arithmetic"); break;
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
    view v = view_of(c);
    const vrow *rows = rows_of(c, v);
    char info[24], title[64], full[80];
    style_text(c, info, sizeof info);
    bool solver = c->screen == E200_CALC_SOLVER;
    /* HP Calc's title with "Calculator: " where it fits beside the format
     * and the icons, else the title alone, else a shorter one. */
    const int spare = 8;
    if (solver) e200_solve_ui_title(a, title, sizeof title);
    else if (v == V_LIST) e200_list_ui_title(a, title, sizeof title);
    else if (v == V_STATS)
        snprintf(title, sizeof title, "Statistics: %c", c->stat_two && a->list_col ? 'Y' : 'X');
    else title_of(c, false, title, sizeof title);
    /* The format, or a message until the next key, on the right. */
    const char *aside = a->msg[0] ? a->msg : info;
    snprintf(full, sizeof full, "Calculator: %s", title);
    if ((int)(strlen(full) + strlen(aside)) + spare > g.cols) {
        snprintf(full, sizeof full, "%s", title);
        if ((int)(strlen(full) + strlen(aside)) + spare > g.cols && !solver && v != V_LIST &&
            v != V_STATS)
            title_of(c, true, full, sizeof full);
        /* A message too long for any title beside it has the row alone. */
        if (a->msg[0] && (int)(strlen(full) + strlen(aside)) + spare > g.cols) full[0] = '\0';
    }
    e200_status_draw(&g, &lay, full, aside);
    const char *solver_keys[E200_KEYBAR_MAX_KEYS] = {NULL};
    static const char *const box_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "", "OK",
    };
    static const char *const ok_cancel_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    if ((solver && e200_solve_ui_full(a)) || a->graph) {
        /* The catalog and the editor: the whole content is theirs. */
        if (a->graph) e200_plot_ui_draw(a, &g, r.col, r.row, r.cols, r.rows, solver_keys);
        else e200_solve_ui_draw(a, &g, r.row, r.row + r.rows, r.col, r.col + r.cols - 2, solver_keys);
        if (a->box != E200_CALC_BOX_NONE) draw_box(a, &g, &lay);
        bool over_s = a->mode == E200_CALC_APP_MENU || a->mode == E200_CALC_APP_DIALOG;
        e200_keybar_draw(&g, &lay, over_s ? ok_cancel_keys
                                   : a->box == E200_CALC_BOX_ERROR ? box_keys
                                                                   : solver_keys);
        if (a->mode == E200_CALC_APP_MENU) {
            e200_menu_bar bar = calc_bar(a);
            e200_menu_draw(&bar, &a->menu, &g, 0, lay.keys.rows ? lay.keys.row : g.rows);
        }
        if (a->mode == E200_CALC_APP_DIALOG) e200_dialog_draw(&a->dlg, &g, &lay, NULL, NULL);
        return;
    }

    /* Where the registers go in Arithmetic: above the stack in two columns
     * of five on a wide screen, in one of ten on a tall one, otherwise in
     * its place (F5). Everything lines up on the right, as the numbers do. */
    const int half = E200_CALC_REGS / 2;
    bool pairs = r.cols >= 2 * LINE_CELLS + 4 && r.rows >= 2 + 3 + half;
    bool column = !pairs && r.rows >= 2 + 3 + E200_CALC_REGS;
    bool room = pairs || column;
    a->regs_fit = room;
    bool stack = c->show_stack && !rows && !solver && v != V_LIST;
    bool regs = (c->screen == E200_CALC_ARITH || c->screen == E200_CALC_CUSTOM) && c->show_regs &&
                (room || !stack);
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
    /* List Stat's: the columns, and Sample or Popul on Stats. */
    if (c->screen == E200_CALC_STAT && !c->plot_open) {
        const char *marks[2] = {c->stat_two ? " 2-Var " : " 1-Var ",
                                c->stat_popul ? " Popul " : " Sample "};
        for (int i = 0; i < (v == V_STATS ? 2 : 1); i++) {
            int w = (int)strlen(marks[i]);
            e200_grid_put_field(&g, ann, arow, w, marks[i], E200_ATTR_NORMAL);
            ann += w + 1;
        }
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
        int nrows = pairs ? half : E200_CALC_REGS;
        int bottom = above;
        if (stack && bottom - nrows - 1 >= r.row) bottom--; /* a blank row */
        if (bottom - nrows < r.row) nrows = bottom - r.row;
        for (int i = 0; i < E200_CALC_REGS; i++) {
            int k = pairs ? i % half : i;
            if (k >= nrows) continue;
            int col_right = pairs && i < half ? right - LINE_CELLS - 3 : right;
            char label[4];
            snprintf(label, sizeof label, "R%d", i);
            put_line(&g, c, label, c->reg[i], col_right, bottom - nrows + k);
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
            int idx = first + i;
            put_named(&g, c, e200_calc_var_name((e200_calc_var)idx), c->var[idx], right, row);
        }
    }

    if (rows) draw_rows(a, rows, &g, r.row, arow, left, right, rows_hl(c, v));
    if (solver && !c->plot_open) e200_solve_ui_draw(a, &g, r.row, arow, left, right, solver_keys);
    if (v == V_LIST) e200_list_ui_draw(a, &g, r.row, arow, left, right, solver_keys);

    /* The calc line: X, the number being typed, or a register or value
     * just stored or worked out. */
    if (solver && e200_solve_ui_calc_line(a, &g, xrow, left, right)) {
        /* "Solving" */
    } else if (c->entering) {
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
    } else if (a->note[0]) {
        /* As HP Calc, whether or not the value shows above. */
        int w = e200_text_cells(font, a->note);
        e200_grid_put(&g, right - w + 1, xrow, a->note, w, E200_ATTR_NORMAL);
    } else if (c->screen == E200_CALC_DATE) {
        /* Dates need their four places, as HP Calc shows six there. */
        char num[E200_DEC_TEXT_MAX];
        e200_dec_format(c->x, E200_DEC_FIX, 4, false, num, sizeof num);
        int w = e200_text_cells(font, num);
        e200_grid_put(&g, right - w + 1, xrow, num, w, E200_ATTR_NORMAL);
    } else {
        put_number(&g, c, c->x, right, xrow);
    }

    static const char *const main_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "TVM", "Clear", "Bus%", "Regs", "%", "\xE2\x86\x92M", "RM", "M+", "M-",
    };
    const char *app_keys[E200_KEYBAR_MAX_KEYS] = {"Help"};
    for (int k = 0; k < 9; k++) app_keys[k + 1] = fkey_label(fkey_at(a, v, k));
    if (v == V_STATS) {
        app_keys[8] = c->stat_popul ? "Sample" : "Popul";
        if (!c->stat_two) app_keys[6] = app_keys[7] = "";
    }
    if (v == V_PLOT && !solver) app_keys[8] = ""; /* XVAR is the Solver's */
    const char *custom_keys[E200_KEYBAR_MAX_KEYS];
    for (int k = 0; k < E200_KEYBAR_MAX_KEYS; k++) custom_keys[k] = choice_label(c->custom[k]);
    const char *const *idle_keys = v == V_CUSTOM                                ? custom_keys
                                   : v == V_ARITH                                  ? main_keys
                                   : (solver && !c->plot_open) || v == V_LIST ? solver_keys
                                                                               : app_keys;
    static const char *const prompt_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "",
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
    if (a->mode == E200_CALC_APP_KEYS || a->mode == E200_CALC_APP_STARTUP) {
        static const char *const keys_keys[E200_KEYBAR_MAX_KEYS] = {
            "Help", "", "Clear", "", "", "", "", "", "Cancel", "OK",
        };
        draw_pick(a, &g, &lay);
        e200_keybar_draw(&g, &lay, a->mode == E200_CALC_APP_KEYS ? keys_keys : ok_cancel_keys);
    }
}

/* ---- On the host ------------------------------------------------------------ */

static bool tick(void *self, uint64_t now_ms, bool online)
{
    e200_calc_app *a = self;
    bool redraw = e200_solve_ui_tick(a);
    redraw = fx_tick(a, online) || redraw;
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
    return redraw;
}

static bool wants_tick(const void *self)
{
    const e200_calc_app *a = self;
    return e200_solve_ui_busy(self) || a->fx_job != NULL;
}

/* Opened again after Quit: the Startup Application, as HP Calc starts. */
static void reopen(void *self)
{
    e200_calc_app *a = self;
    apply_startup(a);
    a->mode = E200_CALC_APP_MAIN;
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
    .reopen = reopen,
    .icon = calc_icon,
};
