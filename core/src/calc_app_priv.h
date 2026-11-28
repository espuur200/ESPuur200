/* What app_calc.c and app_solve.c (the Solver's screens) share. */
#ifndef E200_CALC_APP_PRIV_H
#define E200_CALC_APP_PRIV_H

#include <stdio.h>

#include "e200/calc_app.h"

/* With E200_CALC_TRACE (the device build), a line to stderr for each
 * solve and each curve worked out: counts and times, never values. */
#ifdef E200_CALC_TRACE
#define CALC_TRACE(...) fprintf(stderr, __VA_ARGS__)
#else
#define CALC_TRACE(...)                                                                    \
    do {                                                                                   \
        if (0) fprintf(stderr, __VA_ARGS__);                                               \
    } while (0)
#endif

/* A clock for those lines, in milliseconds (app_calc.c). */
long long e200_calcapp_ms_(void);

/* app_calc.c */
void e200_calcapp_changed_(e200_calc_app *a);
/* The calc line until the next key: "NAME = value" in the format. */
void e200_calcapp_note_(e200_calc_app *a, const char *name, e200_dec v);
void e200_calcapp_box_(e200_calc_app *a, e200_calc_box box, const char *text);
void e200_calcapp_put_number_(const e200_grid *g, const e200_calc *c, e200_dec v, int right,
                              int row);
void e200_calcapp_open_dialog_(e200_calc_app *a, const e200_dlg_spec *spec, int kind);

/* The dialogs' kinds. */
enum {
    CALC_DLG_FORMAT,
    CALC_DLG_MODES,
    CALC_DLG_DELETE,
    CALC_DLG_SAVE,
    CALC_DLG_FIND,
    CALC_DLG_CLEAR_LIST,
    CALC_DLG_MODEL,
    CALC_DLG_CONV,
    CALC_DLG_CURNAME
};

/* app_solve.c */
/* The Solver comes to the front: its catalog read again if it changed,
 * Solve Calc opened again if it was open. */
void e200_solve_ui_show(e200_calc_app *a);
/* A key in the Solver's screens; false when it is the calculator's (Solve
 * Calc's numbers and operations). */
bool e200_solve_ui_key(e200_calc_app *a, const e200_key_event *ev);
void e200_solve_ui_dialog_key(e200_calc_app *a, const e200_key_event *ev);
/* Clear Data in the Solver; false where it has none (the catalog). */
bool e200_solve_ui_clear(e200_calc_app *a);
/* The catalog and the editor fill the screen; Solve Calc has the calc
 * line. */
bool e200_solve_ui_full(const e200_calc_app *a);
/* Draw the Solver's part of the content, from `top` to above `bottom`, and
 * give the key labels (F1 to F10). */
void e200_solve_ui_draw(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                        int right, const char *keys[E200_KEYBAR_MAX_KEYS]);
/* Solve Calc's calc line while it searches or after: true if it drew it. */
bool e200_solve_ui_calc_line(const e200_calc_app *a, const e200_grid *g, int row, int left,
                             int right);
void e200_solve_ui_title(const e200_calc_app *a, char *out, size_t cap);
/* Go on with a search; true when the screen changed. */
bool e200_solve_ui_tick(e200_calc_app *a);
bool e200_solve_ui_busy(const e200_calc_app *a);
/* app_plot.c: the graph. Open it from the plot conditions (with Y
 * scaled to the curve first when `autoscale`), its keys while it shows
 * (false for those it leaves to the app: Ctrl and Alt with a letter), and
 * its drawing in the content's cells. */
void e200_plot_ui_open(e200_calc_app *a, bool autoscale);
bool e200_plot_ui_key(e200_calc_app *a, const e200_key_event *ev);
void e200_plot_ui_draw(e200_calc_app *a, const e200_grid *g, int col, int row, int cols, int rows,
                       const char *keys[E200_KEYBAR_MAX_KEYS]);
/* The plot conditions for the open equation: XVAR named. */
void e200_solve_ui_plot_xvar(e200_calc_app *a, int step);

/* app_lists.c: Cash Flows and List Stat. Their lists read again when they
 * come to the front; the keys of the list screens (false for those that
 * are the calculator's); their drawing, title, values, Clear Data box,
 * the model box and its keys, XVALUE and YVALUE, and the plot made ready
 * (false, with a message box, when there is nothing to plot). */
void e200_list_ui_show(e200_calc_app *a);
bool e200_list_ui_key(e200_calc_app *a, const e200_key_event *ev);
void e200_list_ui_draw(e200_calc_app *a, const e200_grid *g, int top, int bottom, int left,
                       int right, const char *keys[E200_KEYBAR_MAX_KEYS]);
void e200_list_ui_title(const e200_calc_app *a, char *out, size_t cap);
enum {
    LV_MEAN,
    LV_STDEV,
    LV_MIN,
    LV_MEDIAN,
    LV_MAX,
    LV_WMEAN,
    LV_GSTDEV,
    LV_CORR,
    LV_SLOPE,
    LV_INTRCPT,
    LV_SUMX,
    LV_SUMY,
    LV_SUMXY,
    LV_SUMX2,
    LV_SUMY2
};
e200_dec_status e200_list_ui_value(const e200_calc_app *a, int what, e200_dec *out);
void e200_list_ui_clear(e200_calc_app *a);
void e200_list_ui_model(e200_calc_app *a);
void e200_list_ui_dialog_key(e200_calc_app *a, const e200_key_event *ev);
e200_dec_status e200_list_ui_forecast(e200_calc_app *a, int which);
bool e200_list_ui_plot(e200_calc_app *a);

/* The search's evaluations for each tick. */
#define E200_SOLVE_UI_EVALS 40

#endif
