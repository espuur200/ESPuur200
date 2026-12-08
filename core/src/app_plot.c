/* The Solver's graph in the calculator app, after HP Calc's Function
 * Plotting (User's Guide, 19-36 to 19-46). The plot conditions are a
 * value screen of app_calc.c; this is the graph they draw.
 *
 * The graph fills the content area: a frame on the left and at the foot
 * with ticks at steps of 1, 2 or 5 times a power of ten and some of them
 * labelled, light grey lines where X and Y are 0, the curve, and the cursor
 * (+). Its keys:
 *
 *   Arrows          the cursor by a jump (a 28th of the width, a 20th of
 *                   the height); with Shift by a pixel; with Ctrl the
 *                   graph by a quarter
 *   F2 Z-Box        a mark at the cursor; again, the box between them
 *                   fills the graph (with Shift: its width, Y scaled to
 *                   the curve)
 *   F3, F4          Z-In, Z-Out: by 5 about the cursor (with Shift: across
 *                   only, Y scaled to the curve)
 *   F5 Center       the graph about the cursor (with Shift, Y scaled)
 *   F6 (X,Y)        the cursor's coordinates over the graph, then the
 *                   curve traced (the cursor on it, Left and Right moving
 *                   it), then neither
 *   F8 Auto         Y scaled to the curve
 *   F9, Space       Solve: the root nearest the cursor's X, or between the
 *                   mark's and the cursor's
 *   X Enter, Enter  the cursor's X into the calc line; Y Enter its Y
 *   Esc             the plot conditions */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "calc_app_priv.h"
#include "calc_priv.h"
#include "e200/font.h"

enum { MODE_PLAIN, MODE_COORD, MODE_TRACE };

/* What equations are evaluated with: the modes, RAND's state and the time
 * (CDATE, CTIME); the Solver adds its lists and the unknown. */
static e200_eq_env env_of(e200_calc_app *a)
{
    e200_calc *c = &a->calc;
    e200_eq_env env = {c->angle, &c->rand_state, c->style, c->places, -1,
                       a->clock ? a->clock() : (int64_t)time(NULL), NULL};
    return env;
}

/* What the graph is of: the application in front. */
typedef enum { SRC_SOLVER, SRC_CFLOW, SRC_STAT } source;

static source source_of(const e200_calc_app *a)
{
    return a->calc.screen == E200_CALC_CFLOW ? SRC_CFLOW
           : a->calc.screen == E200_CALC_STAT ? SRC_STAT
                                              : SRC_SOLVER;
}

/* NPV at an annual rate in percent (x), over P/YR. */
static bool npv_value(void *ctx, e200_dec x, e200_dec *y)
{
    e200_calc_app *a = ctx;
    e200_dec per;
    if (e200_dec_failed(e200_dec_div(x, a->calc.cf_pyr, &per))) return false;
    return !e200_dec_failed(e200_dec_cflow(a->cf_flows, a->cf_n, per, E200_CFLOW_NPV, y));
}

static bool fit_value(void *ctx, e200_dec x, e200_dec *y)
{
    e200_calc_app *a = ctx;
    return !e200_dec_failed(e200_fit_y(&a->stat_fit, x, y));
}

/* The function plotted: the Solver's equation with its values, Cash
 * Flows' NPV, or List Stat's curve, as made ready by e200_plot_ui_ready. */
static bool plot_fn(e200_calc_app *a, e200_plot_fn *f)
{
    switch (source_of(a)) {
    case SRC_CFLOW:
        f->value = npv_value;
        f->ctx = a;
        return a->cf_n > 0;
    case SRC_STAT:
        f->value = fit_value;
        f->ctx = a;
        return true;
    default: break;
    }
    e200_solver *s = &a->solver;
    int n = e200_solver_vars(s);
    if (!s->eq || n == 0) return false;
    if (a->plot_nvals < n) {
        e200_dec *v = realloc(a->plot_vals, (size_t)n * sizeof *v);
        if (!v) return false;
        a->plot_vals = v;
        a->plot_nvals = n;
    }
    for (int i = 0; i < n; i++) a->plot_vals[i] = e200_solver_var_value(s, i);
    e200_plot_eq *q = &a->plot_eq;
    q->eq = s->eq;
    q->vals = a->plot_vals;
    q->xvar = e200_plot_xvar(s->eq, a->calc.plot.xvar);
    q->lone = e200_plot_lone(s->eq);
    q->env = env_of(a);
    q->env.lists = e200_solver_lists(s);
    q->env.solving = q->xvar; /* S(XVAR) is true while plotting against it */
    f->value = e200_plot_eq_value;
    f->ctx = q;
    return q->xvar >= 0;
}

static e200_dec mid_of(e200_dec lo, e200_dec hi)
{
    e200_dec h = e200_plot_part(lo, hi, 2), r;
    e200_dec_add(lo, h, &r);
    return r;
}

/* lo to hi with a twentieth of their spread to spare (or 1 about a single
 * value). */
static void spread(e200_dec lo, e200_dec hi, e200_dec *a, e200_dec *b)
{
    e200_dec spare = e200_dec_cmp(lo, hi) == 0 ? e200_dec_from_int(1) : e200_plot_part(lo, hi, 20);
    e200_dec_sub(lo, spare, a);
    e200_dec_add(hi, spare, b);
}

/* List Stat's Auto: both ranges from the data, as HP Calc's. */
static void data_scale(e200_calc_app *a)
{
    e200_plot_conds *p = &a->calc.plot;
    bool any = false;
    e200_dec x0 = e200_dec_zero, x1 = x0, y0 = x0, y1 = x0;
    for (int i = 0; i < a->stat.n; i++) {
        const e200_list_row *r = &a->stat.rows[i];
        if ((r->has & 3) != 3) continue;
        if (!any || e200_dec_cmp(r->v[0], x0) < 0) x0 = r->v[0];
        if (!any || e200_dec_cmp(r->v[0], x1) > 0) x1 = r->v[0];
        if (!any || e200_dec_cmp(r->v[1], y0) < 0) y0 = r->v[1];
        if (!any || e200_dec_cmp(r->v[1], y1) > 0) y1 = r->v[1];
        any = true;
    }
    if (!any) return;
    spread(x0, x1, &p->xmin, &p->xmax);
    spread(y0, y1, &p->ymin, &p->ymax);
}

static void autoscale(e200_calc_app *a)
{
    if (source_of(a) == SRC_STAT) {
        data_scale(a);
        return;
    }
    e200_plot_fn f;
    if (plot_fn(a, &f)) e200_plot_autoscale(&a->calc.plot, &f);
}

void e200_plot_ui_open(e200_calc_app *a, bool autoscale_y)
{
    e200_plot_conds *p = &a->calc.plot;
    e200_plot_fn f;
    if (!plot_fn(a, &f)) return;
    if (autoscale_y) autoscale(a);
    if (!e200_plot_valid(p)) {
        e200_calcapp_box_(a, E200_CALC_BOX_ERROR, "XMIN must be below XMAX, YMIN below YMAX");
        return;
    }
    a->graph = true;
    a->graph_mode = MODE_PLAIN;
    a->graph_mark = false;
    a->graph_note[0] = '\0';
    a->plot_dirty = true;
    a->cur_x = mid_of(p->xmin, p->xmax);
    a->cur_y = mid_of(p->ymin, p->ymax);
    e200_calcapp_changed_(a);
}

/* The cursor on the curve, for tracing. */
static void onto_curve(e200_calc_app *a)
{
    e200_plot_fn f;
    e200_dec y;
    a->trace_ok = plot_fn(a, &f) && e200_plot_value(&f, a->cur_x, &y);
    if (a->trace_ok) a->cur_y = y;
}

static void move(e200_calc_app *a, int dx, int dy, bool pixel)
{
    e200_plot_conds *p = &a->calc.plot;
    e200_dec sx = pixel ? e200_plot_part(p->xmin, p->xmax, a->plot_w > 1 ? a->plot_w - 1 : 28)
                        : e200_plot_part(p->xmin, p->xmax, 28);
    e200_dec sy = pixel ? e200_plot_part(p->ymin, p->ymax, a->plot_h > 1 ? a->plot_h - 1 : 20)
                        : e200_plot_part(p->ymin, p->ymax, 20);
    if (dx) {
        if (dx < 0) sx = e200_dec_neg(sx);
        e200_dec_add(a->cur_x, sx, &a->cur_x);
    }
    if (a->graph_mode == MODE_TRACE) {
        onto_curve(a);
        return;
    }
    if (dy) {
        if (dy < 0) sy = e200_dec_neg(sy);
        e200_dec_add(a->cur_y, sy, &a->cur_y);
    }
}

static bool plotted(void *ctx, e200_dec x, e200_dec *y)
{
    return e200_plot_value(ctx, x, y);
}

/* Solve on the graph: a root of what is plotted (for Y=f(X), of f), from
 * the cursor's X (and the mark's). */
static void solve_here(e200_calc_app *a)
{
    e200_plot_fn f;
    if (!plot_fn(a, &f)) return;
    e200_dec g1 = a->graph_mark ? a->mark_x : a->cur_x, g2 = a->cur_x;
    e200_solve s;
    long long t0 = e200_calcapp_ms_();
    e200_solve_start_fn(&s, plotted, &f, g1, g2);
    e200_solve_result r = e200_solve_run(&s, E200_SOLVE_MAX_EVALS + 4);
    CALC_TRACE("[e200-plot] solve result=%d evals=%d ms=%lld\n", (int)r, s.evals,
               e200_calcapp_ms_() - t0);
    (void)t0;
    a->graph_mark = false;
    if (r == E200_SOLVE_ROOT || r == E200_SOLVE_EXTREMUM) {
        a->cur_x = s.answer;
        e200_dec y = e200_dec_zero;
        bool has = e200_plot_value(&f, a->cur_x, &y);
        if (has) a->cur_y = y;
        char xs[E200_DEC_TEXT_MAX], ys[E200_DEC_TEXT_MAX];
        e200_dec_format(a->cur_x, a->calc.style, a->calc.places, false, xs, sizeof xs);
        e200_dec_format(y, a->calc.style, a->calc.places, false, ys, sizeof ys);
        snprintf(a->graph_note, sizeof a->graph_note, "%s X=%s Y=%s",
                 r == E200_SOLVE_ROOT ? "ROOT" : "EXTREMUM", xs, has ? ys : "-");
    } else {
        e200_calcapp_box_(a, E200_CALC_BOX_ERROR, r == E200_SOLVE_BAD_GUESSES
                                                      ? "Try again. Bad guesses"
                                                      : "Solution not found");
    }
}

/* Z-Box's second press: the box between the mark and the cursor. */
static void zoom_box(e200_calc_app *a, bool shifted)
{
    e200_plot_conds *p = &a->calc.plot;
    bool xl = e200_dec_cmp(a->mark_x, a->cur_x) < 0, yl = e200_dec_cmp(a->mark_y, a->cur_y) < 0;
    e200_dec x0 = xl ? a->mark_x : a->cur_x, x1 = xl ? a->cur_x : a->mark_x;
    e200_dec y0 = yl ? a->mark_y : a->cur_y, y1 = yl ? a->cur_y : a->mark_y;
    a->graph_mark = false;
    if (e200_dec_cmp(x0, x1) == 0) return;
    p->xmin = x0;
    p->xmax = x1;
    if (shifted) {
        autoscale(a);
    } else if (e200_dec_cmp(y0, y1) != 0) {
        p->ymin = y0;
        p->ymax = y1;
    }
    a->cur_x = mid_of(p->xmin, p->xmax);
    a->cur_y = mid_of(p->ymin, p->ymax);
}

bool e200_plot_ui_key(e200_calc_app *a, const e200_key_event *ev)
{
    e200_calc *c = &a->calc;
    e200_plot_conds *p = &c->plot;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0, ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    if ((ev->mods & E200_MOD_ALT) || (ctrl && ev->key == E200_KEY_CHAR)) return false;
    char pending = a->graph_pending;
    a->graph_pending = 0;
    a->graph_note[0] = '\0';
    int dx = 0, dy = 0;
    switch (ev->key) {
    case E200_KEY_LEFT: dx = -1; break;
    case E200_KEY_RIGHT: dx = 1; break;
    case E200_KEY_UP: dy = 1; break;
    case E200_KEY_DOWN: dy = -1; break;
    default: break;
    }
    if (dx || dy) {
        if (ctrl) {
            e200_plot_pan(p, dx, dy);
            a->plot_dirty = true;
            if (a->graph_mode == MODE_TRACE) onto_curve(a);
        } else {
            move(a, dx, dy, shift);
        }
        return true;
    }
    switch (ev->key) {
    case E200_KEY_ESC: a->graph = false; break;
    case E200_KEY_F2:
        if (!a->graph_mark) {
            a->graph_mark = true;
            a->mark_x = a->cur_x;
            a->mark_y = a->cur_y;
        } else {
            zoom_box(a, shift);
            a->plot_dirty = true;
        }
        break;
    case E200_KEY_F3:
    case E200_KEY_F4:
        e200_plot_zoom(p, a->cur_x, a->cur_y, ev->key == E200_KEY_F3, true, !shift);
        if (shift) autoscale(a);
        a->plot_dirty = true;
        break;
    case E200_KEY_F5:
        e200_plot_center(p, a->cur_x, a->cur_y);
        if (shift) autoscale(a);
        a->plot_dirty = true;
        break;
    case E200_KEY_F6:
        a->graph_mode = (a->graph_mode + 1) % 3;
        if (a->graph_mode == MODE_TRACE) onto_curve(a);
        break;
    case E200_KEY_F8:
        autoscale(a);
        a->plot_dirty = true;
        break;
    case E200_KEY_F9: solve_here(a); break;
    case E200_KEY_ENTER: {
        e200_dec v = pending == 'y' ? a->cur_y : a->cur_x;
        e200_calc_finish_(c);
        e200_calc_bring_(c, v);
        c->fresh = true;
        snprintf(a->msg, sizeof a->msg, "%c in the calc line", pending == 'y' ? 'Y' : 'X');
        break;
    }
    case E200_KEY_CHAR:
        if (ev->ch == ' ') solve_here(a);
        else if (ev->ch == 'x' || ev->ch == 'X') a->graph_pending = 'x';
        else if (ev->ch == 'y' || ev->ch == 'Y') a->graph_pending = 'y';
        break;
    default: break;
    }
    e200_calcapp_changed_(a);
    return true;
}

/* The line over the graph: the root found, or the cursor's coordinates;
 * "" when there is none. */
static void readout(const e200_calc_app *a, char *out, size_t cap)
{
    if (a->graph_note[0]) {
        snprintf(out, cap, "%s", a->graph_note);
        return;
    }
    if (a->graph_mode == MODE_PLAIN) {
        out[0] = '\0';
        return;
    }
    char xs[E200_DEC_TEXT_MAX], ys[E200_DEC_TEXT_MAX];
    e200_dec_format(a->cur_x, a->calc.style, a->calc.places, false, xs, sizeof xs);
    e200_dec_format(a->cur_y, a->calc.style, a->calc.places, false, ys, sizeof ys);
    bool none = a->graph_mode == MODE_TRACE && !a->trace_ok;
    snprintf(out, cap, "%s X=%s Y=%s", a->graph_mode == MODE_TRACE ? "TRACE" : "COORD", xs,
             none ? "-" : ys);
}

/* ---- Drawing ---------------------------------------------------------------- */

/* The points of the curve in the plot's pixels; NONE where there is no
 * value. */
#define NONE (-2000000L)

static void compute(e200_calc_app *a, int w, int h)
{
    e200_plot_conds *p = &a->calc.plot;
    int n = p->res + 1;
    if (!a->plot_dirty && a->plot_w == w && a->plot_h == h && a->plot_n == n) return;
    long *px = realloc(a->plot_px, (size_t)n * 2 * sizeof *px);
    if (!px) {
        a->plot_n = 0;
        return;
    }
    a->plot_px = px;
    long long t0 = e200_calcapp_ms_();
    int values = 0;
    e200_plot_fn f;
    bool ok = plot_fn(a, &f);
    for (int i = 0; i < n; i++) {
        e200_dec x = e200_plot_x(p, i), y;
        px[2 * i] = e200_plot_pixel(x, p->xmin, p->xmax, w);
        px[2 * i + 1] = ok && e200_plot_value(&f, x, &y)
                            ? (h - 1) - e200_plot_pixel(y, p->ymin, p->ymax, h)
                            : NONE;
        if (px[2 * i + 1] != NONE) values++;
    }
    CALC_TRACE("[e200-plot] points=%d values=%d ms=%lld\n", n, values, e200_calcapp_ms_() - t0);
    (void)t0;
    (void)values;
    a->plot_n = n;
    a->plot_w = w;
    a->plot_h = h;
    a->plot_dirty = false;
}

typedef struct {
    e200_fb *fb;
    int x0, y0, w, h; /* the plot's pixels on the screen */
} area;

static void dot_in(const area *ar, long x, long y, e200_color c)
{
    if (x >= 0 && y >= 0 && x < ar->w && y < ar->h)
        e200_fb_set_pixel(ar->fb, ar->x0 + (int)x, ar->y0 + (int)y, c);
}

static void dot(const area *ar, long x, long y)
{
    dot_in(ar, x, y, E200_BLACK);
}

static void flip(const area *ar, long x, long y)
{
    if (x < 0 || y < 0 || x >= ar->w || y >= ar->h) return;
    e200_fb_invert_rect(ar->fb, (e200_rect){(int16_t)(ar->x0 + x), (int16_t)(ar->y0 + y), 1, 1});
}

static int outcode(const area *ar, long x, long y)
{
    return (x < 0 ? 1 : 0) | (x >= ar->w ? 2 : 0) | (y < 0 ? 4 : 0) | (y >= ar->h ? 8 : 0);
}

/* A line, cut to the area first (Cohen-Sutherland). */
static void line(const area *ar, long x1, long y1, long x2, long y2)
{
    int c1 = outcode(ar, x1, y1), c2 = outcode(ar, x2, y2);
    for (int guard = 0; guard < 8 && (c1 | c2); guard++) {
        if (c1 & c2) return;
        int c = c1 ? c1 : c2;
        long long x = 0, y = 0, dx = x2 - x1, dy = y2 - y1;
        if (c & 8) {
            y = ar->h - 1;
            x = x1 + (dy ? dx * (y - y1) / dy : 0);
        } else if (c & 4) {
            y = 0;
            x = x1 + (dy ? dx * (y - y1) / dy : 0);
        } else if (c & 2) {
            x = ar->w - 1;
            y = y1 + (dx ? dy * (x - x1) / dx : 0);
        } else {
            x = 0;
            y = y1 + (dx ? dy * (x - x1) / dx : 0);
        }
        if (c == c1) {
            x1 = (long)x;
            y1 = (long)y;
            c1 = outcode(ar, x1, y1);
        } else {
            x2 = (long)x;
            y2 = (long)y;
            c2 = outcode(ar, x2, y2);
        }
    }
    if (c1 | c2) return;
    long dx = labs(x2 - x1), dy = -labs(y2 - y1), sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
    long err = dx + dy;
    for (;;) {
        dot(ar, x1, y1);
        if (x1 == x2 && y1 == y2) break;
        long e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x1 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y1 += sy;
        }
    }
}

/* A tick's label: the number with every digit it needs. */
static void label_of(e200_dec v, char *out, size_t cap)
{
    e200_dec_format(e200_dec_round_sig(v, 6), E200_DEC_ALL, 0, false, out, cap);
}

void e200_plot_ui_draw(e200_calc_app *a, const e200_grid *g, int col, int row, int cols, int rows,
                       const char *keys[E200_KEYBAR_MAX_KEYS])
{
    static const char *const graph_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Z-Box", "Z-In", "Z-Out", "Center", "(X,Y)", "", "Auto", "Solve", "",
    };
    for (int k = 0; k < E200_KEYBAR_MAX_KEYS; k++) keys[k] = graph_keys[k];
    e200_plot_conds *p = &a->calc.plot;
    /* HP Calc has this line in its title row, which some panels here do
     * not show: it goes over the graph instead. */
    char top[128];
    readout(a, top, sizeof top);
    if (top[0] && rows > 4) {
        e200_grid_put(g, col, row, top, cols, E200_ATTR_NORMAL);
        row++;
        rows--;
    }
    e200_rect all = e200_grid_rect(g, col, row, cols, rows);
    e200_rect cell = e200_grid_rect(g, 0, 0, 1, 1);
    int cw = cell.w, ch = cell.h;
    /* The Y labels' width decides the left margin. */
    e200_dec ystep = e200_plot_tick_step(p->ymin, p->ymax, rows > 8 ? 5 : 3);
    e200_dec t = e200_plot_first_tick(p->ymin, ystep);
    int lw = 1;
    for (int i = 0; i < 40 && e200_dec_cmp(t, p->ymax) <= 0; i++) {
        char s[E200_DEC_TEXT_MAX];
        label_of(t, s, sizeof s);
        int n = (int)strlen(s);
        if (n > lw) lw = n;
        e200_dec_add(t, ystep, &t);
    }
    if (lw > 8) lw = 8;
    area ar;
    ar.fb = g->fb;
    ar.x0 = all.x + (lw + 1) * cw + 2;
    ar.y0 = all.y + 2;
    ar.w = all.x + all.w - 2 - ar.x0;
    ar.h = all.y + all.h - ch - 4 - ar.y0;
    if (ar.w < 8 || ar.h < 8) return;
    compute(a, ar.w, ar.h);
    /* The frame, left and foot. */
    e200_fb_vline(g->fb, ar.x0 - 1, ar.y0, ar.h + 1, E200_BLACK);
    e200_fb_hline(g->fb, ar.x0 - 1, ar.y0 + ar.h, ar.w + 1, E200_BLACK);
    /* Light grey lines at 0, under the curve (dotted black before the
     * greys). */
    long zx = e200_plot_pixel(e200_dec_zero, p->xmin, p->xmax, ar.w);
    long zy = (ar.h - 1) - e200_plot_pixel(e200_dec_zero, p->ymin, p->ymax, ar.h);
    for (long y = 0; zx >= 0 && zx < ar.w && y < ar.h; y++) dot_in(&ar, zx, y, E200_LIGHT);
    for (long x = 0; zy >= 0 && zy < ar.h && x < ar.w; x++) dot_in(&ar, x, zy, E200_LIGHT);
    /* Y ticks and labels, one a text row at most. */
    int last_row = -1;
    t = e200_plot_first_tick(p->ymin, ystep);
    for (int i = 0; i < 40 && e200_dec_cmp(t, p->ymax) <= 0; i++) {
        long py = (ar.h - 1) - e200_plot_pixel(t, p->ymin, p->ymax, ar.h);
        e200_fb_hline(g->fb, ar.x0 - 4, ar.y0 + (int)py, 3, E200_BLACK);
        int trow = row + (ar.y0 + (int)py - all.y) / ch;
        if (trow != last_row && trow >= row && trow < row + rows - 1) {
            char s[E200_DEC_TEXT_MAX];
            label_of(t, s, sizeof s);
            int n = (int)strlen(s);
            if (n <= lw) {
                e200_grid_put(g, col + lw - n, trow, s, n, E200_ATTR_NORMAL);
                last_row = trow;
            }
        }
        e200_dec_add(t, ystep, &t);
    }
    /* X ticks and labels on the last row, apart. */
    e200_dec xstep = e200_plot_tick_step(p->xmin, p->xmax, cols >= 60 ? 8 : 5);
    t = e200_plot_first_tick(p->xmin, xstep);
    int free_col = col;
    for (int i = 0; i < 40 && e200_dec_cmp(t, p->xmax) <= 0; i++) {
        long px = e200_plot_pixel(t, p->xmin, p->xmax, ar.w);
        e200_fb_vline(g->fb, ar.x0 + (int)px, ar.y0 + ar.h + 1, 3, E200_BLACK);
        char s[E200_DEC_TEXT_MAX];
        label_of(t, s, sizeof s);
        int n = (int)strlen(s);
        int lc = col + (ar.x0 + (int)px - all.x) / cw - n / 2;
        if (lc >= free_col && lc + n <= col + cols) {
            e200_grid_put(g, lc, row + rows - 1, s, n, E200_ATTR_NORMAL);
            free_col = lc + n + 1;
        }
        e200_dec_add(t, xstep, &t);
    }
    /* The curve. */
    long *pt = a->plot_px;
    for (int i = 0; i + 1 < a->plot_n; i++) {
        if (pt[2 * i + 1] == NONE || pt[2 * i + 3] == NONE) {
            if (pt[2 * i + 1] != NONE) dot(&ar, pt[2 * i], pt[2 * i + 1]);
            continue;
        }
        line(&ar, pt[2 * i], pt[2 * i + 1], pt[2 * i + 2], pt[2 * i + 3]);
    }
    /* List Stat's data, each a small diamond. */
    if (source_of(a) == SRC_STAT) {
        for (int i = 0; i < a->stat.n; i++) {
            const e200_list_row *r = &a->stat.rows[i];
            if ((r->has & 3) != 3) continue;
            long dx = e200_plot_pixel(r->v[0], p->xmin, p->xmax, ar.w);
            long dy = (ar.h - 1) - e200_plot_pixel(r->v[1], p->ymin, p->ymax, ar.h);
            dot(&ar, dx, dy - 2);
            dot(&ar, dx - 1, dy - 1);
            dot(&ar, dx + 1, dy - 1);
            dot(&ar, dx - 2, dy);
            dot(&ar, dx + 2, dy);
            dot(&ar, dx - 1, dy + 1);
            dot(&ar, dx + 1, dy + 1);
            dot(&ar, dx, dy + 2);
        }
    }
    /* The mark (x) and the cursor (+, or a tick on the curve). */
    long cx = e200_plot_pixel(a->cur_x, p->xmin, p->xmax, ar.w);
    long cy = (ar.h - 1) - e200_plot_pixel(a->cur_y, p->ymin, p->ymax, ar.h);
    if (a->graph_mark) {
        long mx = e200_plot_pixel(a->mark_x, p->xmin, p->xmax, ar.w);
        long my = (ar.h - 1) - e200_plot_pixel(a->mark_y, p->ymin, p->ymax, ar.h);
        for (int d = -2; d <= 2; d++) {
            flip(&ar, mx + d, my + d);
            if (d) flip(&ar, mx + d, my - d);
        }
    }
    if (a->graph_mode == MODE_TRACE) {
        for (int d = -3; d <= 3; d++) flip(&ar, cx, cy + d);
    } else {
        for (int d = -3; d <= 3; d++) {
            flip(&ar, cx + d, cy);
            if (d) flip(&ar, cx, cy + d);
        }
    }
}
