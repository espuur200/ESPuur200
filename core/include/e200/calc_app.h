/* The calculator app: the RPN calculator of calc.h on the app host, after
 * the HP 200LX's Calculator in RPN mode (User's Guide, chapters 12 and
 * 20).
 *
 * Six of HP Calc's applications are built: Arithmetic, Math Functions,
 * Business Percentages, Time Value of Money (with its amortization and
 * interest rate conversion screens), Date Arithmetic and the Solver
 * (Applications in the menus, Ctrl+A, M, B, T, D, S; app_solve.c has the
 * Solver's screens). All have the calc line (X, or the number
 * being typed) at the bottom of the content and a rule above it with the
 * annunciators (RPN; RAD or GRAD in Math; STO or RCL while one waits for a
 * register). Arithmetic and Math show the stack above (T, Z, Y);
 * Arithmetic shows the registers beside or above it where there is room,
 * or on a narrow screen in its place (Show Registers in Calculator
 * Modes). Math shows its named values on its third and fourth pages;
 * the others show only theirs, with HP Calc's long labels and dotted
 * leaders where the screen is wide.
 *
 * Keys, the 200LX's where it has them (its letter keys stand for the
 * functions printed under them):
 *
 *   0-9 . e      type a number (e starts the exponent)
 *   Enter, =     Enter
 *   + - * / %    Y + X ... X% of Y
 *   ^            Y^X
 *   Z X L        square root, 1/X, change sign
 *   C V B        X and Y, roll down, Last X
 *   N, M         STO and RCL, then a register 0-9; for STO, + - * / first
 *                does that to the register with X
 *   Backspace    take back a character, or clear X
 *   Del          clear X
 *   F1 Help. In Arithmetic: F2 TVM, F3 Clear (the stack or the registers),
 *   F4 Business%, F5 the Solver, F6 %, F7-F10 the M register (register
 *   0): ->M, RM, M+, M-. In the others, F2-F10 as HP Calc has them (More
 *   for the next page in Math and Business%); Esc goes back from TVM's
 *   other screens, and Right or Left changes TVM's case.
 *   Ctrl+A, M, B, T, D, S the applications, Ctrl+Q closes.
 *   Alt alone or Menu: HP Calc's menu bar (File, Clear, Applications,
 *   Options with Number Format and Calculator Modes, Quit, Help). Clear,
 *   Data clears the application's values.
 *
 * As on the 200LX, an error (division by zero, the root of a negative
 * number) comes in a box that only Enter, Esc or F10 (OK) closes, and an
 * overflow in one that any key closes before doing what it does. A STO to
 * a register not on the screen shows it on the calc line until the next
 * key ("R7 = 12.00").
 *
 * The stack, the registers and the format are kept in a file after each
 * pause of 2 s, at deep standby and on closing, and read back at start. */
#ifndef E200_CALC_APP_H
#define E200_CALC_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/calc.h"
#include "e200/dialog.h"
#include "e200/help.h"
#include "e200/menu.h"
#include "e200/hal.h"
#include "e200/host.h"
#include "e200/profile.h"
#include "e200/lists.h"
#include "e200/solver.h"
#include "e200/stats.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_CALC_APP_MAIN,
    E200_CALC_APP_STO,    /* waits for a register (or + - * / first) */
    E200_CALC_APP_RCL,    /* waits for a register */
    E200_CALC_APP_HELP,
    E200_CALC_APP_MENU,   /* the menu bar (Alt alone, Menu) */
    E200_CALC_APP_DIALOG, /* a dialog box (dialog_kind) */
    E200_CALC_APP_EDIT,   /* the Solve Editor */
    E200_CALC_APP_NAME,   /* typing a name in the Solve Catalog */
    E200_CALC_APP_KEYS,   /* the Set Custom Keys box */
    E200_CALC_APP_STARTUP /* the Set Startup Application box */
} e200_calc_app_mode;

typedef enum {
    E200_CALC_BOX_NONE,
    E200_CALC_BOX_INFO, /* any key closes it, then acts */
    E200_CALC_BOX_ERROR, /* Enter, Esc or F10 closes it; other keys wait */
    E200_CALC_BOX_WARN   /* a Warning Message: any key closes it, and only that */
} e200_calc_box;

typedef struct {
    e200_calc calc;
    e200_display_profile profile;
    int font_px;
    e200_calc_app_mode mode;
    char sto_op;                  /* 0 or + - * / while STO waits */
    int dialog_kind;              /* which dialog is open (app_calc.c) */
    bool regs_fit;                /* the last screen drawn had room for the
                                     registers beside the stack */
    char msg[48];                 /* on the status line, until the next key */
    e200_calc_box box;            /* a message box over the screen */
    const char *box_text;
    int note_reg;                 /* a register just stored into, or -1 */
    char note[48];                /* the calc line until the next key ("RADIUS =
                                     5.00"), or "" */
    int64_t (*clock)(void);       /* seconds since 1970 for TODAY; NULL: time() */
    const char *file;             /* where it is kept, or NULL */
    bool dirty;                   /* changed since it was kept */
    bool stamp;                   /* the next tick notes when it changed */
    uint64_t changed_ms;
    e200_help help;
    e200_menu_state menu;
    e200_dialog dlg;
    /* The Solver (solver.h) and its screens. */
    e200_solver solver;
    const char *eqn_file;         /* its catalog, or NULL */
    int cat_top;                  /* the catalog's first row shown */
    bool cat_name;                /* the name field is highlighted */
    char name_buf[E200_SOLVER_ROW_NAME_MAX + 1];
    char *ed;                     /* the Solve Editor's text, while it is open */
    size_t ed_len, ed_cur;
    int ed_top;                   /* its first screen row shown */
    int ed_row;                   /* the row edited */
    bool ed_new;                  /* a new row goes in before ed_row */
    bool ed_changed;
    int ed_aid, ed_page;          /* the typing aid shown (0 none), its page */
    int calc_page;                /* Solve Calc's page of keys */
    int calc_point;               /* its highlighted variable, or -1 */
    char find_text[64];
    /* The Solver's graph (app_plot.c). */
    bool graph;                   /* the graph is shown */
    int graph_mode;               /* plain, coordinates or trace */
    bool graph_mark;              /* Z-Box's mark is set */
    char graph_pending;           /* X or Y pressed, waiting for Enter */
    char graph_note[96];          /* the top row after Solve, until a key */
    bool trace_ok;                /* the curve has a value at the cursor */
    e200_dec cur_x, cur_y, mark_x, mark_y;
    e200_dec *plot_vals;          /* the equation's values while plotting */
    int plot_nvals;
    long *plot_px;                /* the curve's points in pixels, x and y */
    int plot_n, plot_w, plot_h;
    bool plot_dirty;              /* the points must be worked out again */
    e200_plot_eq plot_eq;         /* the Solver's equation while plotting */
    long long solve_t0;           /* when the solve under way began (E200_CALC_TRACE) */
    /* Cash Flows and List Stat (app_lists.c): their lists and files, the
     * highlight, and what their plots draw. */
    e200_list cflow, stat;
    const char *cflow_file, *stat_file;
    int list_row, list_col, list_top;
    e200_cflow *cf_flows;
    int cf_n;
    e200_fit stat_fit;
    /* Currency rates from the net (fx.h). */
    const char *fx_url;           /* NULL or "off": none */
    e200_fx *fx_job;              /* a fetch under way */
    int64_t fx_tried;             /* when one last started, seconds since 1970 */
    /* The Set Custom Keys and Set Startup Application boxes. */
    int pick_focus, pick_top;
    int pick_keys[E200_CALC_CUSTOM_KEYS];
} e200_calc_app;

void e200_calc_app_init(e200_calc_app *a, const e200_display_profile *profile);

/* Let go of what the app holds (the Solver, the lists, the plot's points,
 * a fetch under way), without writing anything. The board never closes
 * Calc; tests and tools that make one call this when done. */
void e200_calc_app_free(e200_calc_app *a);

/* Keep it in `file` (NULL for nowhere; the string must outlive the app),
 * and read what the file has. */
void e200_calc_app_set_file(e200_calc_app *a, const char *file);

/* Keep the Solver's equations in `file` (NULL for nowhere; it must
 * outlive the app), and read them. */
void e200_calc_app_set_solver_file(e200_calc_app *a, const char *file);

/* Where Currency fetches its rates (fx.h; NULL or "off" for nowhere; the
 * string must outlive the app). */
void e200_calc_app_set_fx_url(e200_calc_app *a, const char *url);

/* Keep Cash Flows' and List Stat's lists in these files (NULL for nowhere;
 * they must outlive the app), and read them. */
void e200_calc_app_set_list_files(e200_calc_app *a, const char *cflow, const char *stat);

/* Write the file now if anything changed. False if it could not be
 * written. */
bool e200_calc_app_save(e200_calc_app *a);

/* The calculator on the host: self is an e200_calc_app. */
extern const e200_host_app e200_calc_host_app;

#ifdef __cplusplus
}
#endif

#endif
