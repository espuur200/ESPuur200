/* The Solver's function plotting without a screen, after the HP 200LX's
 * (User's Guide, 19-36 to 19-46): the plot conditions and the arithmetic
 * of the graph, all on the 12-digit numbers of dec.h.
 *
 * What is plotted against the plot variable (XVAR) is the equation's right
 * side when its left side is a variable alone (y = sin(x) plots sin(x)),
 * and otherwise its left side less its right (19-42). RES points evenly
 * spaced from XMIN to XMAX are joined by straight lines. */
#ifndef E200_PLOT_H
#define E200_PLOT_H

#include <stdbool.h>

#include "e200/dec.h"
#include "e200/solve.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_PLOT_RES_MAX 999

/* The plot conditions, kept with the calculator. */
typedef struct {
    e200_dec xmin, xmax, ymin, ymax;
    int res;                             /* points less one: 1 to 999 */
    char xvar[E200_EQ_NAME_MAX + 1];     /* the plot variable's name; "" for the first */
} e200_plot_conds;

/* The 200LX's first conditions: -5 to 5 across, -3 to 3 up, RES 112. */
void e200_plot_reset(e200_plot_conds *p);

/* What is plotted: y for x, false where there is none. */
typedef bool (*e200_plot_value_fn)(void *ctx, e200_dec x, e200_dec *y);
typedef struct {
    e200_plot_value_fn value;
    void *ctx;
} e200_plot_fn;

/* An equation to plot: its values (the plot variable's is changed while
 * plotting), the plot variable and the variable alone on the left (-1).
 * e200_plot_eq_value is its e200_plot_value_fn. */
typedef struct {
    const e200_eq *eq;
    e200_dec *vals;
    int xvar;
    int lone;
    e200_eq_env env;
} e200_plot_eq;
bool e200_plot_eq_value(void *ctx, e200_dec x, e200_dec *y);

/* The variable alone on the left of `eq`, or -1. */
int e200_plot_lone(const e200_eq *eq);
/* The plot variable of `eq` for `name`: that variable, or the first other
 * than the one alone on the left. -1 with no variables. */
int e200_plot_xvar(const e200_eq *eq, const char *name);

/* The plotted value at x (f->value); false where there is none. */
bool e200_plot_value(const e200_plot_fn *f, e200_dec x, e200_dec *y);
/* Point i's x (0 to res). */
e200_dec e200_plot_x(const e200_plot_conds *p, int i);
/* YMIN and YMAX from the points' values, with a twentieth of their spread
 * to spare at each end. False, with nothing changed, if no point has a
 * value. */
bool e200_plot_autoscale(e200_plot_conds *p, const e200_plot_fn *f);
/* Whether the boundaries make a graph: XMIN < XMAX and YMIN < YMAX. */
bool e200_plot_valid(const e200_plot_conds *p);

/* Zoom by 5 about (cx, cy), in or out, across and/or up. */
void e200_plot_zoom(e200_plot_conds *p, e200_dec cx, e200_dec cy, bool in, bool across, bool up);
/* The same ranges about (cx, cy). */
void e200_plot_center(e200_plot_conds *p, e200_dec cx, e200_dec cy);
/* Move the ranges by a quarter of themselves: dx, dy of -1, 0 or 1. */
void e200_plot_pan(e200_plot_conds *p, int dx, int dy);
/* The range of [lo, hi] as `parts` steps: (hi - lo) / parts. */
e200_dec e200_plot_part(e200_dec lo, e200_dec hi, int parts);

/* v's pixel on a line of `pixels` from lo (0) to hi (pixels - 1), rounded;
 * far outside it is held at -100000 or 100000. */
long e200_plot_pixel(e200_dec v, e200_dec lo, e200_dec hi, int pixels);
/* A step of 1, 2 or 5 times a power of ten giving about `ticks` ticks
 * across [lo, hi]. */
e200_dec e200_plot_tick_step(e200_dec lo, e200_dec hi, int ticks);
/* The first multiple of `step` at or above lo. */
e200_dec e200_plot_first_tick(e200_dec lo, e200_dec step);

#ifdef __cplusplus
}
#endif

#endif
