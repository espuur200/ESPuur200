/* The Solver's screens in the calculator app, after HP Calc's (User's
 * Guide, chapter 19): the Solve Catalog, the Solve Editor and Solve Calc.
 *
 * The catalog lists the equations with their optional names; Left and
 * Right move between the name field and the equation field, typing starts
 * a name or a new equation, F2 Insert, F3 Delete (an equation, its
 * variables or both), F4 Find, F6 Edit, F9 Calc (and Enter), F10 Plot
 * (the plot conditions, then the graph of app_plot.c). The editor
 * takes the equation's characters, with F2-F7 opening the typing aids
 * (Math, Trig, Conv, Prob, Fin, Other; each key puts in NAME( , ) with the
 * cursor after the parenthesis), F8 NUM-> the calc line's number in full, F9
 * Cancel, F10 OK and Esc (Save changes? when it changed). Solve Calc shows
 * the equation and its variables, each on a key (F10 More when there are
 * more than nine): a number typed and the key stores it, the key alone
 * solves for it. Up and Down highlight a variable (a number being typed
 * is stored as the highlight leaves it) and Space solves for it; Esc goes
 * back to the catalog. Any key stops a search. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "calc_app_priv.h"
#include "e200/font.h"

/* What equations are evaluated with: the modes, RAND's state and the time
 * (CDATE, CTIME); the Solver adds its lists and the unknown. */
static e200_eq_env env_of(e200_calc_app *a)
{
    e200_calc *c = &a->calc;
    e200_eq_env env = {c->angle, &c->rand_state, c->style, c->places, -1,
                       a->clock ? a->clock() : (int64_t)time(NULL), NULL};
    return env;
}

static bool plain(const e200_key_event *ev)
{
    return !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
}

/* A printable character key, or 0. */
static char printable(const e200_key_event *ev)
{
    if (ev->key != E200_KEY_CHAR || !plain(ev) || ev->ch < 0x20 || ev->ch > 0x7E) return 0;
    return (char)ev->ch;
}

static void save_catalog(e200_calc_app *a)
{
    if (a->eqn_file && !e200_solver_save(&a->solver, a->eqn_file))
        snprintf(a->msg, sizeof a->msg, "Cannot save the equations");
}

static int rows_shown(const e200_calc_app *a)
{
    return e200_solver_rows(&a->solver) + 1; /* and the empty row at the end */
}

static int highlighted(const e200_calc_app *a)
{
    int r = a->calc.solve_row;
    int n = rows_shown(a);
    return r < 0 ? 0 : r >= n ? n - 1 : r;
}

void e200_solve_ui_show(e200_calc_app *a)
{
    e200_calc *c = &a->calc;
    if (a->solver.searching) return;
    if (a->eqn_file && !e200_solver_reload(&a->solver, a->eqn_file))
        snprintf(a->msg, sizeof a->msg, "Cannot read the equations");
    c->solve_row = highlighted(a);
    bool open = c->solve_calc || c->plot_open;
    if (open && a->solver.eq_row != c->solve_row) {
        if (!e200_solver_open(&a->solver, c->solve_row, NULL)) c->solve_calc = c->plot_open = false;
        a->calc_page = 0;
        a->calc_point = -1;
    }
    if (c->plot_open) e200_solve_ui_plot_xvar(a, 0);
    if (!c->solve_calc && !c->plot_open) {
        e200_solver_close(&a->solver);
        a->graph = false;
    }
}

void e200_solve_ui_plot_xvar(e200_calc_app *a, int step)
{
    e200_eq *eq = a->solver.eq;
    int n = e200_eq_var_count(eq);
    int v = e200_plot_xvar(eq, a->calc.plot.xvar);
    if (v < 0) return;
    v = (v + step) % n;
    snprintf(a->calc.plot.xvar, sizeof a->calc.plot.xvar, "%s", e200_eq_var_name(eq, v));
    a->plot_dirty = true;
}

bool e200_solve_ui_full(const e200_calc_app *a)
{
    if (a->graph) return true;
    return a->mode == E200_CALC_APP_EDIT || (!a->calc.solve_calc && !a->calc.plot_open);
}

bool e200_solve_ui_busy(const e200_calc_app *a)
{
    return a->solver.searching;
}

void e200_solve_ui_title(const e200_calc_app *a, char *out, size_t cap)
{
    if (a->graph || (a->calc.plot_open && a->mode != E200_CALC_APP_EDIT)) {
        snprintf(out, cap, "Function Plotting");
        return;
    }
    snprintf(out, cap, "%s",
             a->mode == E200_CALC_APP_EDIT ? "Solve Editor"
             : a->calc.solve_calc          ? "Solve Calc"
                                           : "Solve Catalog");
}

/* ---- Solve Calc ------------------------------------------------------------- */

static int var_count(const e200_calc_app *a)
{
    return e200_solver_vars(&a->solver);
}

static int per_page(const e200_calc_app *a)
{
    return var_count(a) <= 9 ? 9 : 8;
}

static int page_count(const e200_calc_app *a)
{
    int n = var_count(a);
    return n <= 9 ? 1 : (n + 7) / 8;
}

/* How a solve ended, on the screen. */
static void outcome(e200_calc_app *a, e200_solve_result r)
{
    int v = a->solver.key_unknown;
    switch (r) {
    case E200_SOLVE_ROOT:
    case E200_SOLVE_EXTREMUM:
        e200_calcapp_note_(a, e200_solver_var_name(&a->solver, v),
                           e200_solver_var_value(&a->solver, v));
        break;
    case E200_SOLVE_BAD_GUESSES:
        e200_calcapp_box_(a, E200_CALC_BOX_ERROR, "Try again. Bad guesses");
        break;
    case E200_SOLVE_NOT_FOUND:
        e200_calcapp_box_(a, E200_CALC_BOX_ERROR, "Solution not found");
        break;
    default: break;
    }
}

/* The log line for a search that ended: from the key to its end, across
 * the ticks it ran in. */
static void trace_search(const e200_calc_app *a, e200_solve_result r)
{
    CALC_TRACE("[e200-solve] search result=%d evals=%d vars=%d ms=%lld\n", (int)r,
               a->solver.search.evals, var_count(a), e200_calcapp_ms_() - a->solve_t0);
    (void)a;
    (void)r;
}

static void var_key(e200_calc_app *a, int v)
{
    e200_calc *c = &a->calc;
    if (v < 0 || v >= var_count(a)) return;
    e200_eq_env env = env_of(a);
    bool store = c->fresh || c->entering;
    a->solve_t0 = e200_calcapp_ms_();
    e200_solve_result r = e200_solver_key(&a->solver, c, v, &env);
    if (store) {
        a->solver.key_unknown = v;
        outcome(a, E200_SOLVE_ROOT);
    } else {
        if (r == E200_SOLVE_RUNNING) {
            r = e200_solver_run(&a->solver, c, E200_SOLVE_UI_EVALS);
            if (r != E200_SOLVE_RUNNING) trace_search(a, r);
        } else {
            CALC_TRACE("[e200-solve] direct result=%d vars=%d ms=%lld\n", (int)r, var_count(a),
                       e200_calcapp_ms_() - a->solve_t0);
        }
        outcome(a, r);
    }
    e200_calcapp_changed_(a);
}

/* Up and Down: the highlight to another variable, storing a number being
 * typed in the one it leaves. */
static void point(e200_calc_app *a, int dir)
{
    int n = var_count(a);
    if (n == 0) return;
    if (a->calc_point >= 0 && a->calc.entering) var_key(a, a->calc_point);
    if (a->calc_point < 0) a->calc_point = dir < 0 ? n - 1 : 0;
    else a->calc_point = (a->calc_point + dir + n) % n;
    a->calc_page = a->calc_point / per_page(a);
}

static bool calc_key(e200_calc_app *a, const e200_key_event *ev)
{
    e200_calc *c = &a->calc;
    if (!plain(ev)) return false;
    if (ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10) {
        int k = (int)(ev->key - E200_KEY_F2);
        if (var_count(a) > 9 && k == 8) {
            a->calc_page = (a->calc_page + 1) % page_count(a);
        } else {
            var_key(a, a->calc_page * per_page(a) + k);
        }
        return true;
    }
    switch (ev->key) {
    case E200_KEY_ESC:
        if (a->calc_point >= 0) {
            a->calc_point = -1;
            return true;
        }
        c->solve_calc = false;
        e200_solver_close(&a->solver);
        e200_calcapp_changed_(a);
        return true;
    case E200_KEY_UP: point(a, -1); return true;
    case E200_KEY_DOWN: point(a, 1); return true;
    case E200_KEY_CHAR:
        if (ev->ch == ' ') {
            if (a->calc_point >= 0) var_key(a, a->calc_point);
            return true;
        }
        return false;
    default: return false;
    }
}

bool e200_solve_ui_tick(e200_calc_app *a)
{
    if (!a->solver.searching) return false;
    e200_solve_result r = e200_solver_run(&a->solver, &a->calc, E200_SOLVE_UI_EVALS);
    if (r != E200_SOLVE_RUNNING) {
        trace_search(a, r);
        outcome(a, r);
        e200_calcapp_changed_(a);
    }
    return true;
}

bool e200_solve_ui_clear(e200_calc_app *a)
{
    if (a->calc.plot_open && a->solver.eq) {
        /* The 200LX's first conditions (19-36), XVAR the first again. */
        e200_plot_reset(&a->calc.plot);
        e200_solve_ui_plot_xvar(a, 0);
        e200_calcapp_changed_(a);
        return true;
    }
    if (!a->calc.solve_calc || !a->solver.eq) return false;
    e200_solver_clear(&a->solver);
    e200_calcapp_changed_(a);
    return true;
}

/* ---- The Solve Editor -------------------------------------------------------- */

static void open_editor(e200_calc_app *a, int row, bool is_new, const char *text, size_t cur)
{
    free(a->ed);
    a->ed = malloc(E200_EQ_TEXT_MAX + 1);
    if (!a->ed) {
        snprintf(a->msg, sizeof a->msg, "Not enough memory");
        return;
    }
    snprintf(a->ed, E200_EQ_TEXT_MAX + 1, "%s", text);
    a->ed_len = strlen(a->ed);
    a->ed_cur = cur > a->ed_len ? a->ed_len : cur;
    a->ed_top = 0;
    a->ed_row = row;
    a->ed_new = is_new;
    a->ed_changed = false;
    a->ed_aid = 0;
    a->ed_page = 0;
    a->mode = E200_CALC_APP_EDIT;
}

static void close_editor(e200_calc_app *a)
{
    free(a->ed);
    a->ed = NULL;
    a->mode = E200_CALC_APP_MAIN;
}

/* OK: the equation into its row, and the row kept. */
static void commit(e200_calc_app *a)
{
    e200_solver *s = &a->solver;
    int row = a->ed_row;
    bool ok = true;
    if (a->ed_new && a->ed_len > 0) {
        if (row < e200_solver_rows(s)) ok = e200_solver_insert_row(s, row);
        ok = ok && e200_solver_set_row(s, row, "", a->ed);
    } else if (!a->ed_new) {
        if (row < e200_solver_rows(s))
            ok = e200_solver_set_row(s, row, e200_solver_row_name(s, row), a->ed);
        else if (a->ed_len > 0)
            ok = e200_solver_set_row(s, row, "", a->ed);
    }
    if (!ok) snprintf(a->msg, sizeof a->msg, "Not enough memory");
    else save_catalog(a);
    a->calc.solve_row = row;
    a->cat_name = false;
    close_editor(a);
    e200_calcapp_changed_(a);
}

static void ed_insert(e200_calc_app *a, const char *t, size_t back)
{
    size_t n = strlen(t);
    if (a->ed_len + n > E200_EQ_TEXT_MAX) return;
    memmove(a->ed + a->ed_cur + n, a->ed + a->ed_cur, a->ed_len - a->ed_cur + 1);
    memcpy(a->ed + a->ed_cur, t, n);
    a->ed_len += n;
    a->ed_cur += n - back;
    a->ed_changed = true;
}

#define MORE_LABEL "More"
#define AID_GROUPS 6
/* The typing aids of the Solve Editor, F2 to F10 of each page, in the
 * 200LX's places: Math, Trig, Conv, Prob, Fin, Other. Other's first page
 * holds 1-2-3's functions on the 200LX, which are not built; the lists'
 * functions (S4) are there instead. */
static const char *const aid_keys[AID_GROUPS][3][9] = {
    {{"RND", "IP", "FP", "ABS", "LN", "EXP", "LOG", "ALOG", MORE_LABEL},
     {"SQRT", "SQ", "INV", "TRN", "LNP1", "EXPM1", "IDIV", "INT", MORE_LABEL},
     {"MOD", "MIN", "MAX", "SGN", "SIGMA", "", "", "", MORE_LABEL}},
    {{"PI", "SIN", "COS", "TAN", "ASIN", "ACOS", "ATAN", "", ""}},
    {{"DEG", "RAD", "HR", "HMS", "XCOORD", "YCOORD", "RADIUS", "ANGLE", MORE_LABEL},
     {"CTIME", "CDATE", "DATE", "DDAYS", "", "", "", "", MORE_LABEL}},
    {{"", "", "COMB", "PERM", "FACT", "", "RAN#", "", ""}},
    {{"N", "I%YR", "PV", "PMT", "FV", "SPFV", "SPPV", "USFV", "USPV"}},
    {{"FLOW", "#T", "SIZEC", "ITEM", "SIZES", "", "", "", MORE_LABEL},
     {"IF", "OR", "XOR", "AND", "NOT", "S", "L", "G", MORE_LABEL}},
};
static const int aid_pages[AID_GROUPS] = {3, 1, 2, 1, 1, 2};

/* How many arguments a function of the aids takes as it is put in (0 for
 * none); -1 for a word put in with spaces (OR, AND ...). */
static int aid_args(const char *f)
{
    static const struct {
        const char *name;
        int n;
    } counts[] = {
        {"PI", 0},     {"RAN#", 0},   {"CTIME", 0},  {"CDATE", 0},  {"RND", 2},    {"TRN", 2},
        {"IDIV", 2},   {"MOD", 2},    {"MIN", 2},    {"MAX", 2},    {"COMB", 2},   {"PERM", 2},
        {"XCOORD", 2}, {"YCOORD", 2}, {"RADIUS", 2}, {"ANGLE", 2},  {"SIGMA", 5},  {"N", 6},
        {"I%YR", 6},   {"PV", 6},     {"PMT", 6},    {"FV", 6},     {"SPFV", 2},   {"SPPV", 2},
        {"USFV", 2},   {"USPV", 2},   {"DATE", 2},   {"DDAYS", 3},  {"FLOW", 2},   {"#T", 2},
        {"ITEM", 3},   {"IF", 3},     {"L", 2},      {"OR", -1},    {"XOR", -1},   {"AND", -1},
        {"NOT", -1},
    };
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++)
        if (strcmp(f, counts[i].name) == 0) return counts[i].n;
    return 1;
}

static void aid_key(e200_calc_app *a, int k)
{
    const char *f = aid_keys[a->ed_aid - 1][a->ed_page][k];
    if (!f || !f[0]) return;
    if (strcmp(f, MORE_LABEL) == 0) {
        a->ed_page = (a->ed_page + 1) % aid_pages[a->ed_aid - 1];
        return;
    }
    int n = aid_args(f);
    char t[32];
    if (n < 0) { /* a word between operands */
        snprintf(t, sizeof t, strcmp(f, "NOT") == 0 ? "%s " : " %s ", f);
        ed_insert(a, t, 0);
        return;
    }
    if (n == 0) {
        ed_insert(a, f, 0);
        return;
    }
    /* NAME( , , ) with the cursor after the parenthesis. */
    int len = snprintf(t, sizeof t, "%s(", f);
    for (int c = 1; c < n && len < (int)sizeof t - 2; c++) t[len++] = ',';
    t[len++] = ')';
    t[len] = '\0';
    ed_insert(a, t, (size_t)n);
}

static const e200_dlg_control save_controls[] = {
    {E200_DLG_TEXT, "Save changes?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_F10, 1},
    {E200_DLG_BUTTON, "&No", E200_KEY_F5, 2},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec save_spec = {"Exit Equation Edit", save_controls, 4, 1, false};

/* The width the editor wraps at, set when it is drawn. */
static int ed_width = 38;

static void editor_key(e200_calc_app *a, const e200_key_event *ev)
{
    size_t w = (size_t)(ed_width > 1 ? ed_width : 1);
    char ch = printable(ev);
    if (ch) {
        char t[2] = {ch, '\0'};
        ed_insert(a, t, 0);
        return;
    }
    bool pl = plain(ev);
    if (pl && ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10) {
        int k = (int)(ev->key - E200_KEY_F2);
        if (a->ed_aid) {
            aid_key(a, k);
            return;
        }
        if (k <= 5) { /* Math, Trig, Conv, Prob, Fin, Other */
            a->ed_aid = k + 1;
            a->ed_page = 0;
        } else if (ev->key == E200_KEY_F8) {
            char num[E200_DEC_TEXT_MAX];
            e200_dec_to_string(a->calc.x, num, sizeof num);
            ed_insert(a, num, 0);
        } else if (ev->key == E200_KEY_F9) {
            close_editor(a);
        } else if (ev->key == E200_KEY_F10) {
            commit(a);
        }
        return;
    }
    switch (ev->key) {
    case E200_KEY_ESC:
        if (a->ed_aid) a->ed_aid = 0;
        else if (a->ed_changed) e200_calcapp_open_dialog_(a, &save_spec, CALC_DLG_SAVE);
        else close_editor(a);
        break;
    case E200_KEY_BACKSPACE:
        if (a->ed_cur == 0) break;
        a->ed_cur--;
        /* fall through */
    case E200_KEY_DELETE:
        if (a->ed_cur >= a->ed_len) break;
        memmove(a->ed + a->ed_cur, a->ed + a->ed_cur + 1, a->ed_len - a->ed_cur);
        a->ed_len--;
        a->ed_changed = true;
        break;
    case E200_KEY_LEFT:
        if (a->ed_cur > 0) a->ed_cur--;
        break;
    case E200_KEY_RIGHT:
        if (a->ed_cur < a->ed_len) a->ed_cur++;
        break;
    case E200_KEY_UP:
        if (a->ed_cur >= w) a->ed_cur -= w;
        break;
    case E200_KEY_DOWN: a->ed_cur = a->ed_cur + w <= a->ed_len ? a->ed_cur + w : a->ed_len; break;
    case E200_KEY_HOME: a->ed_cur = a->ed_cur / w * w; break;
    case E200_KEY_END: {
        size_t end = a->ed_cur / w * w + w - 1;
        a->ed_cur = end < a->ed_len ? end : a->ed_len;
        break;
    }
    default: break;
    }
}

/* ---- The Solve Catalog ----------------------------------------------------- */

static const e200_dlg_control delete_controls[] = {
    {E200_DLG_RADIO, "&Equation", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Variables", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Both", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, 1},
};
static const e200_dlg_spec delete_spec = {"Delete Equation", delete_controls, 5, 1, false};

enum { FIND_OK = 1, FIND_PREV, FIND_NEXT };
static const e200_dlg_control find_controls[] = {
    {E200_DLG_FIELD, "&Find", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "&Case Sensitive", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Prev", E200_KEY_F3, FIND_PREV},
    {E200_DLG_BUTTON, "&Next", E200_KEY_F4, FIND_NEXT},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, FIND_OK},
};
static const e200_dlg_spec find_spec = {"Find", find_controls, 6, FIND_OK, false};

/* F9 Calc: Solve Calc for the highlighted equation, or the editor at the
 * fault with a warning. */
static void calc_row(e200_calc_app *a, bool plot)
{
    e200_calc *c = &a->calc;
    int row = highlighted(a);
    const char *text = e200_solver_row_text(&a->solver, row);
    if (!text[0]) return;
    size_t at = 0;
    if (e200_solver_open(&a->solver, row, &at)) {
        c->solve_calc = !plot;
        c->plot_open = plot;
        a->calc_page = 0;
        a->calc_point = -1;
        if (plot) e200_solve_ui_plot_xvar(a, 0);
        e200_calcapp_changed_(a);
        return;
    }
    open_editor(a, row, false, text, at);
    e200_calcapp_box_(a, E200_CALC_BOX_WARN, "Invalid equation");
}

static void delete_row(e200_calc_app *a)
{
    e200_solver *s = &a->solver;
    int row = highlighted(a);
    if (row >= e200_solver_rows(s)) return;
    const char *name = e200_solver_row_name(s, row), *text = e200_solver_row_text(s, row);
    if (a->cat_name && name[0]) {
        e200_solver_set_row(s, row, "", text);
    } else if (text[0] && !a->cat_name) {
        e200_calcapp_open_dialog_(a, &delete_spec, CALC_DLG_DELETE);
        a->dlg.checked[2] = true;
        a->dlg.focus = 2;
        return;
    } else if (!text[0] && (!name[0] || !a->cat_name)) {
        e200_solver_delete_row(s, row);
    } else {
        return;
    }
    save_catalog(a);
}

static void move_to(e200_calc_app *a, int row)
{
    int n = rows_shown(a);
    a->calc.solve_row = row < 0 ? 0 : row >= n ? n - 1 : row;
}

static bool catalog_key(e200_calc_app *a, const e200_key_event *ev)
{
    e200_calc *c = &a->calc;
    int row = highlighted(a);
    char ch = printable(ev);
    if (ch && ch != ' ') {
        if (a->cat_name) {
            if (ch == '|') return true;
            a->name_buf[0] = ch;
            a->name_buf[1] = '\0';
            a->mode = E200_CALC_APP_NAME;
        } else {
            char t[2] = {ch, '\0'};
            bool filled = e200_solver_row_text(&a->solver, row)[0] != '\0';
            open_editor(a, row, filled, t, 1);
            a->ed_changed = true;
        }
        return true;
    }
    if (!plain(ev)) return false;
    switch (ev->key) {
    case E200_KEY_UP: move_to(a, row - 1); break;
    case E200_KEY_DOWN: move_to(a, row + 1); break;
    case E200_KEY_PAGE_UP: move_to(a, row - 8); break;
    case E200_KEY_PAGE_DOWN: move_to(a, row + 8); break;
    case E200_KEY_HOME: move_to(a, 0); break;
    case E200_KEY_END: move_to(a, rows_shown(a) - 1); break;
    case E200_KEY_LEFT: a->cat_name = true; break;
    case E200_KEY_RIGHT: a->cat_name = false; break;
    case E200_KEY_F2:
        if (row < e200_solver_rows(&a->solver) && e200_solver_insert_row(&a->solver, row))
            save_catalog(a);
        break;
    case E200_KEY_F3: delete_row(a); break;
    case E200_KEY_F4:
        e200_calcapp_open_dialog_(a, &find_spec, CALC_DLG_FIND);
        e200_dialog_set_text(&a->dlg, 0, a->find_text);
        break;
    case E200_KEY_F6:
        if (a->cat_name) {
            snprintf(a->name_buf, sizeof a->name_buf, "%s",
                     e200_solver_row_name(&a->solver, row));
            a->mode = E200_CALC_APP_NAME;
        } else {
            const char *t = e200_solver_row_text(&a->solver, row);
            open_editor(a, row, false, t, strlen(t));
        }
        break;
    case E200_KEY_F9:
    case E200_KEY_ENTER: calc_row(a, false); break;
    case E200_KEY_F10: calc_row(a, true); break;
    default: return ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10;
    }
    (void)c;
    return true;
}

static void name_key(e200_calc_app *a, const e200_key_event *ev)
{
    size_t n = strlen(a->name_buf);
    char ch = printable(ev);
    if (ch) {
        if (ch != '|' && n < E200_SOLVER_ROW_NAME_MAX) {
            a->name_buf[n] = ch;
            a->name_buf[n + 1] = '\0';
        }
        return;
    }
    switch (ev->key) {
    case E200_KEY_BACKSPACE:
        if (n) a->name_buf[n - 1] = '\0';
        break;
    case E200_KEY_ESC: a->mode = E200_CALC_APP_MAIN; break;
    case E200_KEY_ENTER: {
        e200_solver *s = &a->solver;
        int row = highlighted(a);
        /* Spaces at the ends do not count. */
        char *p = a->name_buf;
        while (*p == ' ') p++;
        size_t len = strlen(p);
        while (len && p[len - 1] == ' ') p[--len] = '\0';
        if (e200_solver_set_row(s, row, p, e200_solver_row_text(s, row))) save_catalog(a);
        a->mode = E200_CALC_APP_MAIN;
        break;
    }
    default: break;
    }
}

bool e200_solve_ui_key(e200_calc_app *a, const e200_key_event *ev)
{
    if (a->solver.searching) {
        /* Any key stops a search, and does nothing more. */
        e200_solver_stop(&a->solver, &a->calc);
        e200_calcapp_note_(a, e200_solver_var_name(&a->solver, a->solver.key_unknown),
                           e200_solver_var_value(&a->solver, a->solver.key_unknown));
        snprintf(a->msg, sizeof a->msg, "Interrupted");
        e200_calcapp_changed_(a);
        return true;
    }
    a->solver.show_sides = false;
    if (a->graph) return e200_plot_ui_key(a, ev);
    if (a->mode == E200_CALC_APP_EDIT) {
        editor_key(a, ev);
        return true;
    }
    if (a->mode == E200_CALC_APP_NAME) {
        name_key(a, ev);
        return true;
    }
    if (a->calc.solve_calc) return calc_key(a, ev);
    if (a->calc.plot_open) {
        /* The plot conditions are a value screen of the app's own; Esc
         * goes back to the catalog. */
        if (ev->key != E200_KEY_ESC || !plain(ev)) return false;
        a->calc.plot_open = false;
        e200_solver_close(&a->solver);
        e200_calcapp_changed_(a);
        return true;
    }
    return catalog_key(a, ev);
}

void e200_solve_ui_dialog_key(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    int kind = a->dialog_kind;
    a->mode = kind == CALC_DLG_SAVE ? E200_CALC_APP_EDIT : E200_CALC_APP_MAIN;
    if (cmd == E200_DLG_CANCEL) return;
    e200_solver *s = &a->solver;
    int row = highlighted(a);
    switch (kind) {
    case CALC_DLG_SAVE:
        if (cmd == 1) commit(a);
        else close_editor(a);
        break;
    case CALC_DLG_DELETE:
        if (a->dlg.checked[1] || a->dlg.checked[2]) e200_solver_forget(s, row);
        if (a->dlg.checked[0] || a->dlg.checked[2]) e200_solver_delete_row(s, row);
        save_catalog(a);
        e200_calcapp_changed_(a);
        break;
    case CALC_DLG_FIND: {
        snprintf(a->find_text, sizeof a->find_text, "%s", e200_dialog_text(&a->dlg, 0));
        int found = e200_solver_find(s, row, a->find_text, a->dlg.checked[1], cmd == FIND_PREV);
        if (found >= 0) move_to(a, found);
        else e200_calcapp_box_(a, E200_CALC_BOX_WARN, "Text not found");
        break;
    }
    default: break;
    }
}

/* ---- Drawing ----------------------------------------------------------------- */

/* Two lines in a frame at the foot of the area, `w` cells wide, ending at
 * `right`. */
static void framed(const e200_grid *g, int right, int bottom, int w, const char *l1,
                   const char *l2)
{
    int col = right - w + 1;
    e200_grid_fill(g, col, bottom - 2, w, 2, E200_ATTR_NORMAL);
    e200_grid_put(g, col + 1, bottom - 2, l1, w - 2, E200_ATTR_NORMAL);
    e200_grid_put(g, col + 1, bottom - 1, l2, w - 2, E200_ATTR_NORMAL);
    e200_fb_frame_rect(g->fb, e200_grid_rect(g, col, bottom - 2, w, 2), E200_BLACK);
}

static void draw_calc(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                      int right, const char *keys[E200_KEYBAR_MAX_KEYS])
{
    const e200_calc *c = &a->calc;
    e200_solver *s = &a->solver;
    int row = s->eq_row;
    const char *name = e200_solver_row_name(s, row);
    char line[160];
    snprintf(line, sizeof line, "%s: %s", name[0] ? name : "Equation",
             e200_solver_row_text(s, row));
    e200_grid_put(g, left + 1, top, line, right - left, E200_ATTR_NORMAL);
    int n = var_count(a), per = per_page(a), first = a->calc_page * per;
    int y = top + (bottom - top >= per + 2 ? 2 : 1);
    for (int i = first; i < n && i < first + per && y < bottom; i++, y++) {
        char label[16];
        snprintf(label, sizeof label, "%-7.7s =", e200_solver_var_name(s, i));
        int col = right - 20 - 9;
        if (col < left + 1) col = left + 1;
        e200_grid_put(g, col, y, label, 9,
                      i == a->calc_point ? E200_ATTR_INVERSE : E200_ATTR_NORMAL);
        e200_calcapp_put_number_(g, c, e200_solver_var_value(s, i), right, y);
    }
    /* The search's two last points, or Left and Right to judge by. */
    int w = right - left + 1 < 38 ? right - left + 1 : 38;
    if (s->searching || s->show_sides) {
        char l1[64], l2[64], v1[E200_DEC_TEXT_MAX], v2[E200_DEC_TEXT_MAX];
        if (s->searching) {
            e200_dec x1, x2;
            int g1, g2;
            e200_solve_points(&s->search, &x1, &g1, &x2, &g2);
            static const char signs[] = "- +?";
            e200_dec_format(x1, E200_DEC_ALL, 0, false, v1, sizeof v1);
            e200_dec_format(x2, E200_DEC_ALL, 0, false, v2, sizeof v2);
            const char *nm = e200_solver_var_name(s, s->key_unknown);
            snprintf(l1, sizeof l1, "%-7.7s: %*s %c", nm, w - 14 > 0 ? w - 14 : 1, v1,
                     signs[g1 + 1]);
            snprintf(l2, sizeof l2, "%-7.7s: %*s %c", nm, w - 14 > 0 ? w - 14 : 1, v2,
                     signs[g2 + 1]);
        } else {
            e200_dec_format(s->left, E200_DEC_ALL, 0, false, v1, sizeof v1);
            e200_dec_format(s->right, E200_DEC_ALL, 0, false, v2, sizeof v2);
            snprintf(l1, sizeof l1, "Left:  %*s", w - 9 > 0 ? w - 9 : 1, v1);
            snprintf(l2, sizeof l2, "Right: %*s", w - 9 > 0 ? w - 9 : 1, v2);
        }
        framed(g, right, bottom, w, l1, l2);
    }
    static char labels[9][8];
    for (int k = 0; k < 9; k++) {
        int v = first + k;
        labels[k][0] = '\0';
        if (n > 9 && k == 8) snprintf(labels[k], sizeof labels[k], "More");
        else if (v < n && k < per) snprintf(labels[k], sizeof labels[k], "%.7s", e200_solver_var_name(s, v));
        keys[k + 1] = labels[k];
    }
}

static void draw_editor(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                        int right, const char *keys[E200_KEYBAR_MAX_KEYS])
{
    int w = right - left;
    if (w < 1) w = 1;
    ed_width = w;
    int rows = bottom - top;
    int cur_row = (int)(a->ed_cur / (size_t)w);
    if (cur_row < a->ed_top) a->ed_top = cur_row;
    if (cur_row >= a->ed_top + rows) a->ed_top = cur_row - rows + 1;
    for (int r = 0; r < rows; r++) {
        size_t from = (size_t)(a->ed_top + r) * (size_t)w;
        if (from > a->ed_len) break;
        char piece[256];
        size_t n = a->ed_len - from < (size_t)w ? a->ed_len - from : (size_t)w;
        if (n >= sizeof piece) n = sizeof piece - 1;
        memcpy(piece, a->ed + from, n);
        piece[n] = '\0';
        e200_grid_put(g, left + 1, top + r, piece, w, E200_ATTR_NORMAL);
    }
    int ccol = (int)(a->ed_cur % (size_t)w), crow = cur_row - a->ed_top;
    if (crow >= 0 && crow < rows) {
        char under[2] = {a->ed_cur < a->ed_len ? a->ed[a->ed_cur] : ' ', '\0'};
        e200_grid_put(g, left + 1 + ccol, top + crow, under, 1, E200_ATTR_INVERSE);
    }
    static const char *const main_keys[9] = {"Math", "Trig", "Conv",   "Prob", "Fin",
                                              "Other", "NUM\xE2\x86\x92", "Cancel", "OK"};
    for (int k = 0; k < 9; k++)
        keys[k + 1] = a->ed_aid ? aid_keys[a->ed_aid - 1][a->ed_page][k] : main_keys[k];
}

static void draw_catalog(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                         int right, const char *keys[E200_KEYBAR_MAX_KEYS])
{
    e200_solver *s = &a->solver;
    int width = right - left + 1;
    int nw = width >= 60 ? 16 : 10; /* the name field */
    int ecol = left + 1 + nw + 1, ew = right - ecol + 1;
    int rows = bottom - top, hl = highlighted(a);
    if (hl < a->cat_top) a->cat_top = hl;
    if (hl >= a->cat_top + rows) a->cat_top = hl - rows + 1;
    for (int r = 0; r < rows; r++) {
        int i = a->cat_top + r;
        if (i >= rows_shown(a)) break;
        const char *name = e200_solver_row_name(s, i);
        bool on = i == hl;
        if (on && a->mode == E200_CALC_APP_NAME) {
            char t[E200_SOLVER_ROW_NAME_MAX + 2];
            snprintf(t, sizeof t, "%s", a->name_buf);
            e200_grid_fill(g, left + 1, top + r, nw, 1, E200_ATTR_INVERSE);
            e200_grid_put(g, left + 1, top + r, t, nw, E200_ATTR_INVERSE);
            int cur = (int)strlen(t) < nw ? (int)strlen(t) : nw - 1;
            e200_grid_put(g, left + 1 + cur, top + r, " ", 1, E200_ATTR_NORMAL);
        } else {
            unsigned at = on && a->cat_name ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
            if (at == E200_ATTR_INVERSE) e200_grid_fill(g, left + 1, top + r, nw, 1, at);
            e200_grid_put(g, left + 1, top + r, name, nw, at);
        }
        unsigned at = on && !a->cat_name ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (at == E200_ATTR_INVERSE) e200_grid_fill(g, ecol, top + r, ew, 1, at);
        e200_grid_put(g, ecol, top + r, e200_solver_row_text(s, i), ew, at);
    }
    static const char *const cat_keys[9] = {"Insert", "Delete", "Find", "", "Edit", "",
                                             "",       "Calc",   "Plot"};
    for (int k = 0; k < 9; k++)
        keys[k + 1] = a->mode == E200_CALC_APP_NAME ? "" : cat_keys[k];
}

void e200_solve_ui_draw(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                        int right, const char *keys[E200_KEYBAR_MAX_KEYS])
{
    keys[0] = "Help";
    if (a->mode == E200_CALC_APP_EDIT && a->ed) draw_editor(a, g, top, bottom, left, right, keys);
    else if (a->calc.solve_calc && a->solver.eq) draw_calc(a, g, top, bottom, left, right, keys);
    else draw_catalog(a, g, top, bottom, left, right, keys);
}

bool e200_solve_ui_calc_line(const e200_calc_app *a, const e200_grid *g, int row, int left,
                             int right)
{
    (void)right;
    if (!a->solver.searching) return false;
    e200_grid_put(g, left + 1, row, "Solving", 7, E200_ATTR_NORMAL);
    return true;
}
