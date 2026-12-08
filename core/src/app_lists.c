/* Cash Flows and List Stat in the calculator app, after HP Calc's (User's
 * Guide, chapters 15 and 17): their lists and the keys that edit them.
 * List Stat's Stats, Forecast and Sums are value screens of app_calc.c,
 * which asks here for their values; the plots are app_plot.c's.
 *
 * A list shows a row a line with the highlighted cell; a number typed and
 * Enter stores it there and moves on (down a column; across, then down,
 * with two columns), as do the arrows when a number is being typed.
 * Cash Flows' rows are the initial flow, then flows with their counts (1
 * unless another is stored), and F2-F10 Insert, Delete, IRR%/YR, NPV,
 * NUS, NFV, I%YR, P/YR, Plot. List Stat's are X, or X and Y (2-Var), with
 * F2-F9 Insert, Delete, 1-Var or 2-Var, SwapVar, Sort, SUM, Frcast (with
 * two columns) and Stats. Each list is kept in a file on the card after
 * each change. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calc_app_priv.h"
#include "calc_priv.h"

void e200_calc_app_set_list_files(e200_calc_app *a, const char *cflow, const char *stat)
{
    a->cflow_file = cflow;
    a->stat_file = stat;
    if (cflow) e200_list_load(&a->cflow, cflow);
    if (stat) e200_list_load(&a->stat, stat);
}

static bool is_cflow(const e200_calc_app *a)
{
    return a->calc.screen == E200_CALC_CFLOW;
}

static e200_list *list_of(e200_calc_app *a)
{
    return is_cflow(a) ? &a->cflow : &a->stat;
}

static int columns(const e200_calc_app *a)
{
    return is_cflow(a) || a->calc.stat_two ? 2 : 1;
}

static void keep(e200_calc_app *a)
{
    const char *path = is_cflow(a) ? a->cflow_file : a->stat_file;
    if (path && !e200_list_save(list_of(a), path))
        snprintf(a->msg, sizeof a->msg, "Cannot save the list");
}

void e200_list_ui_show(e200_calc_app *a)
{
    const char *path = is_cflow(a) ? a->cflow_file : a->stat_file;
    if (path && !e200_list_reload(list_of(a), path))
        snprintf(a->msg, sizeof a->msg, "Cannot read the list");
    a->list_row = 0;
    a->list_col = 0;
    a->list_top = 0;
}

void e200_list_ui_title(const e200_calc_app *a, char *out, size_t cap)
{
    if (is_cflow(a)) snprintf(out, cap, "Cash Flow");
    else snprintf(out, cap, "Statistics: Edit %c", a->list_col ? 'Y' : 'X');
}

/* ---- Values ------------------------------------------------------------------- */

/* Column `col` of the rows that have it (both columns with `both`), in a
 * new array; *n how many. NULL for none. */
static e200_dec *column(const e200_list *l, int col, bool both, int *n)
{
    e200_dec *v = malloc((size_t)(l->n ? l->n : 1) * sizeof *v);
    *n = v ? e200_list_column(l, col, both, v) : 0;
    return v;
}

static e200_dec_status fit_of(const e200_calc_app *a, e200_fit *f)
{
    int n, m;
    e200_dec *x = column(&a->stat, 0, true, &n), *y = column(&a->stat, 1, true, &m);
    e200_dec_status s = x && y ? e200_stat_fit(x, y, n, (e200_fit_model)a->calc.stat_model, f)
                               : E200_DEC_NO_DATA;
    free(x);
    free(y);
    return s;
}

e200_dec_status e200_list_ui_value(const e200_calc_app *a, int what, e200_dec *out)
{
    const e200_list *l = &a->stat;
    bool sample = !a->calc.stat_popul;
    int col = a->calc.stat_two ? a->list_col : 0;
    e200_dec_status s = E200_DEC_NO_DATA;
    e200_fit f;
    int n = 0, m = 0;
    e200_dec *x = NULL, *y = NULL;
    switch (what) {
    case LV_MEAN:
    case LV_STDEV:
    case LV_MIN:
    case LV_MEDIAN:
    case LV_MAX:
        x = column(l, col, false, &n);
        if (!x) break;
        s = what == LV_MEAN     ? e200_stat_mean(x, n, out)
            : what == LV_STDEV  ? e200_stat_stdev(x, n, sample, out)
            : what == LV_MIN    ? e200_stat_min(x, n, out)
            : what == LV_MEDIAN ? e200_stat_median(x, n, out)
                                : e200_stat_max(x, n, out);
        break;
    case LV_WMEAN:
    case LV_GSTDEV:
        x = column(l, 0, true, &n);
        y = column(l, 1, true, &m);
        if (!x || !y) break;
        s = what == LV_WMEAN ? e200_stat_wmean(x, y, n, out) : e200_stat_gstdev(x, y, n, sample, out);
        break;
    case LV_CORR:
    case LV_SLOPE:
    case LV_INTRCPT:
        s = fit_of(a, &f);
        if (!e200_dec_failed(s)) *out = what == LV_CORR ? f.corr : what == LV_SLOPE ? f.slope : f.b;
        break;
    case LV_SUMX:
    case LV_SUMY:
        x = column(l, what == LV_SUMX ? 0 : 1, a->calc.stat_two, &n);
        if (x) s = e200_stat_sum(x, n, out);
        break;
    default: /* the sums of products, of the pairs */
        x = column(l, 0, true, &n);
        y = column(l, 1, true, &m);
        if (!x || !y) break;
        s = what == LV_SUMXY  ? e200_stat_sum_xy(x, y, n, out)
            : what == LV_SUMX2 ? e200_stat_sum_xy(x, x, n, out)
                               : e200_stat_sum_xy(y, y, n, out);
        break;
    }
    free(x);
    free(y);
    return s;
}

/* XVALUE and YVALUE: a fresh X is stored; the key alone works its value
 * out from the other through the curve. */
e200_dec_status e200_list_ui_forecast(e200_calc_app *a, int which)
{
    e200_calc *c = &a->calc;
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    e200_dec *v = which ? &c->stat_y : &c->stat_x;
    if (store) {
        *v = c->x;
        c->lift = true;
        return E200_DEC_OK;
    }
    e200_fit f;
    e200_dec_status s = fit_of(a, &f);
    if (e200_dec_failed(s)) return s;
    s = which ? e200_fit_y(&f, c->stat_x, v) : e200_fit_x(&f, c->stat_y, v);
    if (e200_dec_failed(s)) return s;
    e200_calc_bring_(c, *v);
    return s;
}

/* ---- Boxes ---------------------------------------------------------------------- */

static const e200_dlg_control clear_cf_controls[] = {
    {E200_DLG_TEXT, "Delete cash flow list?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_F10, 1},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec clear_cf_spec = {"Clear Cash Flow List", clear_cf_controls, 3, 1, false};
static const e200_dlg_control clear_st_controls[] = {
    {E200_DLG_TEXT, "Delete statistics list?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_F10, 1},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec clear_st_spec = {"Clear Statistics List", clear_st_controls, 3, 1, false};
static const e200_dlg_control model_controls[] = {
    {E200_DLG_RADIO, "&Linear", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "L&og", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Exp", E200_KEY_NONE, 0},
    {E200_DLG_RADIO, "&Power", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, 1},
};
static const e200_dlg_spec model_spec = {"Select Forecast Model", model_controls, 6, 1, false};

void e200_list_ui_clear(e200_calc_app *a)
{
    e200_calcapp_open_dialog_(a, is_cflow(a) ? &clear_cf_spec : &clear_st_spec, CALC_DLG_CLEAR_LIST);
}

void e200_list_ui_model(e200_calc_app *a)
{
    e200_calcapp_open_dialog_(a, &model_spec, CALC_DLG_MODEL);
    int m = a->calc.stat_model & 3;
    a->dlg.checked[m] = true;
    a->dlg.focus = m;
}

void e200_list_ui_dialog_key(e200_calc_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    a->mode = E200_CALC_APP_MAIN;
    if (cmd != 1) return;
    e200_calc *c = &a->calc;
    if (a->dialog_kind == CALC_DLG_MODEL) {
        for (int i = 0; i < 4; i++)
            if (a->dlg.checked[i]) c->stat_model = i;
    } else {
        /* HP Calc's Clear Data: the list goes, and Cash Flows' P/YR is 12
         * again (15-7). */
        e200_list_clear(list_of(a));
        if (is_cflow(a)) {
            c->cf_pyr = e200_dec_from_int(12);
            c->cf_i = e200_dec_zero;
        }
        a->list_row = a->list_col = a->list_top = 0;
        keep(a);
    }
    e200_calcapp_changed_(a);
}

/* ---- Plots -------------------------------------------------------------------- */

/* The flows of the list (rows with an amount), in cf_flows; false with
 * fewer than two. */
static bool gather_flows(e200_calc_app *a)
{
    const e200_list *l = &a->cflow;
    free(a->cf_flows);
    a->cf_flows = malloc((size_t)(l->n ? l->n : 1) * sizeof *a->cf_flows);
    a->cf_n = 0;
    if (!a->cf_flows) return false;
    for (int i = 0; i < l->n; i++) {
        const e200_list_row *r = &l->rows[i];
        if (!(r->has & 1)) continue;
        a->cf_flows[a->cf_n].amount = r->v[0];
        a->cf_flows[a->cf_n].count = r->has & 2 ? r->v[1] : e200_dec_from_int(1);
        a->cf_n++;
    }
    return a->cf_n >= 2;
}

bool e200_list_ui_plot(e200_calc_app *a)
{
    if (is_cflow(a)) {
        if (!gather_flows(a)) {
            e200_calcapp_box_(a, E200_CALC_BOX_ERROR, e200_dec_message(E200_DEC_NO_DATA));
            return false;
        }
    } else {
        e200_dec_status s = fit_of(a, &a->stat_fit);
        if (e200_dec_failed(s)) {
            e200_calcapp_box_(a, E200_CALC_BOX_ERROR, e200_dec_message(s));
            return false;
        }
    }
    a->calc.plot_open = true;
    a->plot_dirty = true;
    return true;
}

/* ---- Keys ------------------------------------------------------------------------- */

static void note(e200_calc_app *a, const char *name, e200_dec v)
{
    e200_calcapp_note_(a, name, v);
}

/* Enter, or an arrow while a number is typed: X into the highlighted
 * cell. */
static e200_dec_status store_cell(e200_calc_app *a)
{
    e200_calc *c = &a->calc;
    e200_list *l = list_of(a);
    e200_calc_finish_(c);
    int row = a->list_row, col = a->list_col;
    if (is_cflow(a) && col == 1) {
        e200_dec ip = e200_dec_ip(c->x);
        if (row == 0 || !e200_dec_is_zero(e200_dec_fp(c->x)) ||
            e200_dec_cmp(ip, e200_dec_from_int(1)) < 0)
            return E200_DEC_BAD_INPUT; /* a count is a whole number from 1 */
    }
    if (!e200_list_set(l, row, col, c->x)) {
        snprintf(a->msg, sizeof a->msg, "The list is full");
        return E200_DEC_OK;
    }
    /* A flow counts once unless told otherwise. */
    if (is_cflow(a) && col == 0 && !(l->rows[row].has & 2))
        e200_list_set(l, row, 1, e200_dec_from_int(1));
    c->lift = false;
    c->fresh = false;
    keep(a);
    return E200_DEC_OK;
}

static void move_to(e200_calc_app *a, int row, int col)
{
    int n = list_of(a)->n;
    a->list_row = row < 0 ? 0 : row > n ? n : row;
    a->list_col = col < 0 ? 0 : col >= columns(a) ? columns(a) - 1 : col;
}

/* Enter: stored, then on down the column, or across and down. */
static e200_dec_status enter(e200_calc_app *a)
{
    e200_dec_status s = store_cell(a);
    if (e200_dec_failed(s)) return s;
    bool across = !is_cflow(a) && a->calc.stat_two && a->list_col == 0;
    if (across) move_to(a, a->list_row, 1);
    else move_to(a, a->list_row + 1, 0);
    return s;
}

/* P/YR and I%YR: stored when fresh, else brought. */
static e200_dec_status cf_value(e200_calc_app *a, bool pyr)
{
    e200_calc *c = &a->calc;
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    e200_dec *v = pyr ? &c->cf_pyr : &c->cf_i;
    if (store) {
        if (pyr) {
            e200_dec ip = e200_dec_ip(c->x);
            if (!e200_dec_is_zero(e200_dec_fp(c->x)) || e200_dec_cmp(ip, e200_dec_from_int(1)) < 0 ||
                e200_dec_cmp(ip, e200_dec_from_int(999)) > 0)
                return E200_DEC_BAD_PYR;
        }
        *v = c->x;
        c->lift = true;
    } else {
        e200_calc_bring_(c, *v);
    }
    note(a, pyr ? "P/YR" : "I%YR", *v);
    return E200_DEC_OK;
}

/* IRR%/YR, NPV, NUS, NFV, into X. */
static e200_dec_status cf_result(e200_calc_app *a, int which)
{
    static const char *const names[4] = {"IRR%/YR", "NPV", "NUS", "NFV"};
    e200_calc *c = &a->calc;
    e200_calc_finish_(c);
    c->fresh = false;
    if (!gather_flows(a)) return E200_DEC_NO_DATA;
    e200_dec r, per;
    e200_dec_status s;
    if (which == 0) {
        s = e200_dec_irr(a->cf_flows, a->cf_n, &r);
        if (!e200_dec_failed(s)) s = e200_dec_mul(r, c->cf_pyr, &r);
    } else {
        s = e200_dec_div(c->cf_i, c->cf_pyr, &per);
        if (!e200_dec_failed(s))
            s = e200_dec_cflow(a->cf_flows, a->cf_n, per, (e200_cflow_value)(which - 1), &r);
    }
    if (e200_dec_failed(s)) return s;
    e200_calc_bring_(c, r);
    note(a, names[which], r);
    return s;
}

static e200_dec_status fkey(e200_calc_app *a, int f)
{
    e200_calc *c = &a->calc;
    e200_list *l = list_of(a);
    switch (f) {
    case 2:
        if (a->list_row < l->n && e200_list_insert(l, a->list_row)) keep(a);
        return E200_DEC_OK;
    case 3:
        if (a->list_row < l->n) {
            e200_list_delete(l, a->list_row);
            keep(a);
        }
        return E200_DEC_OK;
    default: break;
    }
    if (is_cflow(a)) {
        switch (f) {
        case 4:
        case 5:
        case 6:
        case 7: return cf_result(a, f - 4);
        case 8: return cf_value(a, false);
        case 9: return cf_value(a, true);
        default: e200_list_ui_plot(a); return E200_DEC_OK;
        }
    }
    switch (f) {
    case 4:
        c->stat_two = !c->stat_two;
        move_to(a, a->list_row, a->list_col);
        break;
    case 5:
        e200_list_swap(l);
        keep(a);
        break;
    case 6:
        e200_list_sort(l, a->list_col);
        keep(a);
        break;
    case 7: {
        e200_dec v;
        e200_dec_status s = e200_list_ui_value(a, a->list_col ? LV_SUMY : LV_SUMX, &v);
        if (e200_dec_failed(s)) return s;
        e200_calc_finish_(c);
        c->fresh = false;
        e200_calc_bring_(c, v);
        note(a, "SUM", v);
        break;
    }
    case 8:
        if (c->stat_two) c->stat_view = E200_STAT_FCAST;
        break;
    case 9: c->stat_view = E200_STAT_STATS; break;
    default: break;
    }
    return E200_DEC_OK;
}

bool e200_list_ui_key(e200_calc_app *a, const e200_key_event *ev)
{
    if (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) return false;
    e200_dec_status s = E200_DEC_OK;
    bool typing = a->calc.entering;
    switch (ev->key) {
    case E200_KEY_ENTER: s = enter(a); break;
    case E200_KEY_UP:
    case E200_KEY_DOWN:
    case E200_KEY_PAGE_UP:
    case E200_KEY_PAGE_DOWN:
    case E200_KEY_HOME:
    case E200_KEY_END:
    case E200_KEY_LEFT:
    case E200_KEY_RIGHT: {
        if (typing) s = store_cell(a);
        if (e200_dec_failed(s)) break;
        int r = a->list_row, col = a->list_col, n = list_of(a)->n;
        switch (ev->key) {
        case E200_KEY_UP: r--; break;
        case E200_KEY_DOWN: r++; break;
        case E200_KEY_PAGE_UP: r -= 8; break;
        case E200_KEY_PAGE_DOWN: r += 8; break;
        case E200_KEY_HOME: r = 0; break;
        case E200_KEY_END: r = n; break;
        case E200_KEY_LEFT: col--; break;
        default: col++; break;
        }
        move_to(a, r, col);
        break;
    }
    default:
        if (ev->key >= E200_KEY_F2 && ev->key <= E200_KEY_F10) {
            s = fkey(a, (int)(ev->key - E200_KEY_F1) + 1);
            break;
        }
        return false;
    }
    if (e200_dec_failed(s)) e200_calcapp_box_(a, E200_CALC_BOX_ERROR, e200_dec_message(s));
    e200_calcapp_changed_(a);
    return true;
}

/* ---- Drawing ------------------------------------------------------------------ */

static void number(const e200_calc_app *a, e200_dec v, char *out, size_t cap)
{
    e200_dec_format(v, a->calc.style, a->calc.places, true, out, cap);
}

void e200_list_ui_draw(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                       int right, const char *keys[E200_KEYBAR_MAX_KEYS])
{
    e200_calc *c = &a->calc;
    e200_list *l = list_of(a);
    bool cf = is_cflow(a);
    int width = right - left + 1;
    char t[96];
    /* Cash Flows' P/YR and I%YR: a framed box at the left where there is
     * room, otherwise a line on top. */
    int list_left = left;
    if (cf) {
        char p[E200_DEC_TEXT_MAX], i[E200_DEC_TEXT_MAX];
        e200_dec_format(c->cf_pyr, E200_DEC_ALL, 0, false, p, sizeof p);
        number(a, c->cf_i, i, sizeof i);
        if (width >= 70 && bottom - top >= 6) {
            int bw = 22, row = top + 2;
            e200_grid_fill(g, left + 1, row, bw, 4, E200_ATTR_NORMAL);
            snprintf(t, sizeof t, "P/YR = %s", p);
            e200_grid_put(g, left + 2, row + 1, t, bw - 2, E200_ATTR_NORMAL);
            snprintf(t, sizeof t, "I%%YR = %s", i);
            e200_grid_put(g, left + 2, row + 2, t, bw - 2, E200_ATTR_NORMAL);
            e200_fb_frame_rect(g->fb, e200_grid_rect(g, left + 1, row, bw, 4), E200_BLACK);
            list_left = left + bw + 2;
        } else {
            snprintf(t, sizeof t, "P/YR = %s   I%%YR = %s", p, i);
            e200_grid_put(g, left + 1, top, t, width - 1, E200_ATTR_NORMAL);
            top++;
        }
    }
    /* List Stat's sums in a frame at the foot. */
    if (!cf && bottom - top >= 3) {
        bottom--;
        e200_grid_fill(g, left, bottom, width, 1, E200_ATTR_NORMAL);
    }
    int ncol = columns(a);
    /* The columns' widths: 16 cells where there is room, less on a narrow
     * screen so that the labels keep theirs. */
    int vw = 16, cw = cf ? 6 : 16;
    if (!cf && ncol == 2 && 9 + 2 * (vw + 1) > width - (list_left - left)) vw = cw = (width - 11) / 2;
    if (cf && 11 + vw + cw + 1 > width - (list_left - left)) vw = width - (list_left - left) - 11 - cw - 1;
    if (vw < 8) vw = 8;
    int label_w = 12;
    int col1_right = right; /* the second column's last cell */
    int col0_right = ncol == 2 ? col1_right - cw - 1 : right - (width >= 70 ? cw + 1 : 0);
    if (col0_right - vw + 1 < list_left + label_w) label_w = col0_right - vw + 1 - list_left;
    if (label_w < 4) label_w = 4;
    int rows = bottom - top;
    if (a->list_row < a->list_top) a->list_top = a->list_row;
    if (a->list_row >= a->list_top + rows) a->list_top = a->list_row - rows + 1;
    for (int k = 0; k < rows; k++) {
        int i = a->list_top + k, y = top + k;
        if (i > l->n) break;
        /* The row's label: "Init Flow:", "Flow#  1)", "Item  1)" and the
         * numbers under them. */
        const char *word = cf ? (i == 1 ? "Flow#" : "") : (i == 0 ? "Item" : "");
        if (cf && i == 0) snprintf(t, sizeof t, "Init Flow:");
        else snprintf(t, sizeof t, "%-5s%*d)", word, label_w - 7 > 1 ? label_w - 7 : 1,
                      cf ? i : i + 1);
        e200_grid_put(g, list_left, y, t, label_w, E200_ATTR_NORMAL);
        if (i == a->list_row) e200_grid_put(g, list_left + label_w - 1, y, "<", 1, E200_ATTR_NORMAL);
        for (int col = 0; col < ncol; col++) {
            int rr = col ? col1_right : col0_right, w = col ? cw : vw;
            bool on = i == a->list_row && col == a->list_col;
            if (on) e200_grid_fill(g, rr - w + 1, y, w, 1, E200_ATTR_INVERSE);
            if (i >= l->n || !(l->rows[i].has & (1u << col))) continue;
            if (cf && i == 0 && col == 1) continue;
            char v[E200_DEC_TEXT_MAX];
            if (cf && col == 1) e200_dec_format(l->rows[i].v[1], E200_DEC_ALL, 0, false, v, sizeof v);
            else number(a, l->rows[i].v[col], v, sizeof v);
            int n = e200_text_cells(g->font, v);
            if (n > w) n = w;
            e200_grid_put(g, rr - n + 1, y, v, n, on ? E200_ATTR_INVERSE : E200_ATTR_NORMAL);
        }
    }
    if (!cf && bottom - top >= 2) {
        e200_grid_put(g, list_left + 1, bottom, "Sum:", 4, E200_ATTR_NORMAL);
        for (int col = 0; col < ncol; col++) {
            e200_dec v;
            if (e200_dec_failed(e200_list_ui_value(a, col ? LV_SUMY : LV_SUMX, &v))) continue;
            char s[E200_DEC_TEXT_MAX];
            number(a, v, s, sizeof s);
            int rr = col ? col1_right : col0_right, n = e200_text_cells(g->font, s);
            e200_grid_put(g, rr - n + 1, bottom, s, n, E200_ATTR_NORMAL);
        }
        e200_fb_frame_rect(g->fb, e200_grid_rect(g, left, bottom, width, 1), E200_BLACK);
    }
    static const char *const cf_keys[9] = {"Insert", "Delete", "IRR%/YR", "NPV", "NUS",
                                           "NFV",    "I%YR",   "P/YR",    "Plot"};
    static const char *const st_keys[9] = {"Insert", "Delete", "", "SwapVar", "Sort",
                                           "SUM",    "",       "Stats", ""};
    keys[0] = "Help";
    for (int k = 0; k < 9; k++) keys[k + 1] = cf ? cf_keys[k] : st_keys[k];
    if (!cf) {
        keys[3] = c->stat_two ? "1-Var" : "2-Var";
        keys[7] = c->stat_two ? "Frcast" : "";
    }
}
