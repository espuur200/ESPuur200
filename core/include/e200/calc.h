/* The RPN calculator: a four-level stack (X, Y, Z, T), Last X and ten
 * storage registers, on the decimal numbers of dec.h. It follows the
 * HP 200LX's Calculator in RPN mode, which keeps the stack-lift rules of
 * HP's RPN calculators:
 *
 *  - Typing a number after an operation pushes the stack (X to Y, Y to Z,
 *    Z to T, T lost) first. After Enter or Clear X it does not: the number
 *    replaces X, so that Enter copies X for the next operation.
 *  - Enter pushes X (X stays, as a copy in Y) and disables that push.
 *  - A two-number operation takes Y and X, leaves the result in X, drops
 *    Z to Y and T to Z, and keeps T. Last X is the X it took.
 *  - Percent leaves Y as it was: X becomes X% of Y.
 *  - Recall and Last X push like a typed number.
 *  - An operation with no result (division by zero, the root of a
 *    negative number) changes nothing but ends the number being typed.
 *  - A result beyond 9.99999999999e99 is that number (of its sign), and
 *    one too small to show is zero.
 *
 * Like the apps, it needs no hardware layer. */
#ifndef E200_CALC_H
#define E200_CALC_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/conv.h"
#include "e200/dec.h"
#include "e200/plot.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_CALC_REGS 10
/* The longest number being typed: a sign, 12 digits, a point, an exponent
 * of a sign and two digits (as on the 200LX), and the NUL; with room to
 * spare. */
#define E200_CALC_ENTRY_MAX 24

typedef enum {
    E200_CALC_ENTER,
    E200_CALC_ADD,         /* Y + X */
    E200_CALC_SUB,         /* Y - X */
    E200_CALC_MUL,         /* Y × X */
    E200_CALC_DIV,         /* Y ÷ X */
    E200_CALC_PERCENT,     /* X% of Y, Y kept */
    E200_CALC_SQRT,
    E200_CALC_INVERSE,     /* 1/X */
    E200_CALC_CHS,         /* the sign of X, or of the exponent being typed */
    E200_CALC_SWAP,        /* X and Y */
    E200_CALC_ROLL_DOWN,   /* Y to X, Z to Y, T to Z, X to T */
    E200_CALC_LAST_X,
    E200_CALC_CLEAR_X,
    E200_CALC_CLEAR_STACK, /* X, Y, Z, T and Last X to zero */
    E200_CALC_CLEAR_REGS,  /* the registers to zero */
    /* Math functions (dec.h, "Functions"). Each but POW, PI, RAND and SEED
     * works on X alone, as SQRT does: Last X is the old X. */
    E200_CALC_POW,         /* Y^X, as ADD takes its two numbers */
    E200_CALC_SQUARE,
    E200_CALC_LN,
    E200_CALC_EXP,         /* e^X */
    E200_CALC_LOG,
    E200_CALC_ALOG,        /* 10^X */
    E200_CALC_SIN,         /* in the angle mode */
    E200_CALC_COS,
    E200_CALC_TAN,
    E200_CALC_ASIN,
    E200_CALC_ACOS,
    E200_CALC_ATAN,
    E200_CALC_TO_DEG,      /* radians to degrees */
    E200_CALC_TO_RAD,
    E200_CALC_TO_HR,       /* H.MMSS to hours */
    E200_CALC_TO_HMS,
    E200_CALC_ABS,
    E200_CALC_IP,          /* the whole part, toward zero */
    E200_CALC_FP,          /* the part after the point */
    E200_CALC_RND,         /* X rounded as it is shown (the style and places) */
    E200_CALC_FACT,        /* X! */
    E200_CALC_PI,          /* π into X, as RCL brings a number */
    E200_CALC_RAND,        /* a random number in [0, 1) into X, the same way */
    E200_CALC_SEED         /* X starts RAND's numbers anew; the stack stays */
} e200_calc_op;

/* HP Calc's applications (its Applications menu) that are built. */
typedef enum {
    E200_CALC_ARITH = 0, /* Arithmetic */
    E200_CALC_MATH,      /* Math Functions */
    E200_CALC_BUS,       /* Business Percentages */
    E200_CALC_TVM,       /* Time Value of Money, with its other screens */
    E200_CALC_DATE,      /* Date Arithmetic */
    E200_CALC_SOLVER,    /* the Solver: its catalog or Solve Calc */
    E200_CALC_CFLOW,     /* Cash Flows */
    E200_CALC_STAT,      /* List Stat */
    E200_CALC_CONV,      /* Conversions */
    E200_CALC_CUSTOM     /* Custom: keys of one's own choosing */
} e200_calc_screen;

/* Custom's keys: an index into HP Calc's list of choices (app_calc.c), 0
 * for none; F1 is Help, the last, to start. */
#define E200_CALC_CUSTOM_KEYS 10
#define E200_CALC_CHOICE_HELP 41

/* List Stat's screens. */
typedef enum {
    E200_STAT_EDIT = 0, /* the list */
    E200_STAT_STATS,    /* mean, deviation, ... */
    E200_STAT_FCAST,    /* the curve and forecasts */
    E200_STAT_SUMS
} e200_stat_view;

struct e200_solver;

/* TVM's screens. */
typedef enum {
    E200_TVM_MAIN = 0,
    E200_TVM_AMORT,  /* amortization */
    E200_TVM_ADJUST, /* the amortization's adjustment */
    E200_TVM_ICONV   /* interest rate conversion */
} e200_tvm_view;

/* Business%'s values: percent change and of total, then markup and
 * margin (its second page). */
typedef enum {
    E200_BUS_OLD = 0,
    E200_BUS_NEW,
    E200_BUS_PCHG,   /* %CHG */
    E200_BUS_TOTAL,
    E200_BUS_PART,
    E200_BUS_PTOTAL, /* %TOTAL */
    E200_BUS_COST,
    E200_BUS_PRICE,
    E200_BUS_MARKUP, /* percent of cost */
    E200_BUS_MARGIN, /* percent of price */
    E200_BUS_VARS
} e200_bus_var;

/* The amortization's values; N' and FV' are on its adjustment screen. */
typedef enum {
    E200_AM_I = 0, /* I%YR' */
    E200_AM_PMT,   /* PMT' */
    E200_AM_BAL,
    E200_AM_INT,
    E200_AM_ACCUM,
    E200_AM_PRIN,
    E200_AM_N,     /* N': periods left */
    E200_AM_FV,    /* FV': the balloon */
    E200_AM_VARS
} e200_amort_var;

typedef struct {
    e200_dec v[E200_AM_VARS];
    long done;      /* payments amortized */
    long group;     /* the last group's number, 0 before GO */
    long per_group; /* payments a group */
} e200_amort;

/* Date Arithmetic's values: two dates (YYYY.MMDD, dec.h) and the days
 * between, then the 360-day and 365-day counts, which are worked out. */
typedef enum {
    E200_DATE1 = 0,
    E200_DATE2,
    E200_DDAYS,
    E200_D360,
    E200_D365
} e200_date_var;

/* The Math application's named values, shown above the stack on its third
 * and fourth pages of keys. */
typedef enum {
    E200_CALC_XCOORD = 0,
    E200_CALC_YCOORD,
    E200_CALC_RADIUS,
    E200_CALC_ANGLE,
    E200_CALC_N,    /* "X": the things to choose from */
    E200_CALC_K,    /* "Y": how many are chosen */
    E200_CALC_COMB, /* Cx,y */
    E200_CALC_PERM, /* Px,y */
    E200_CALC_VARS
} e200_calc_var;

#define E200_CALC_MATH_PAGES 4

typedef struct {
    e200_dec x, y, z, t, last_x;
    e200_dec reg[E200_CALC_REGS];
    bool lift;     /* typing or recalling a number pushes the stack first */
    bool entering; /* a number is being typed into X */
    char entry[E200_CALC_ENTRY_MAX]; /* as typed, while entering */
    /* How numbers are shown (dec.h); kept with the rest. */
    e200_dec_style style;
    int places;
    e200_dec_angle angle; /* the Angle Mode: degrees to start, as the 200LX */
    uint64_t rand_state;  /* RAND's state, kept too */
    e200_dec var[E200_CALC_VARS];
    /* X was just typed or worked out, so that a value's key stores it
     * rather than working the value out (e200_calc_var_key). */
    bool fresh;
    /* How the app shows it, kept with the rest: the application in front,
     * Math's page of keys (0-3), and the Calculator Modes check boxes. */
    e200_calc_screen screen;
    int math_page;
    bool show_stack, show_regs;
    /* Business%, TVM's two cases, amortization, dates. */
    e200_dec bus[E200_BUS_VARS];
    int bus_page;
    e200_tvm tvm[2];
    int tvm_case; /* 0 or 1 */
    e200_tvm_view tvm_view;
    e200_amort amort;
    e200_dec date[3]; /* DATE1, DATE2, DDAYS; zero dates until first shown */
    /* The Solver (solver.h): its values, kept with the rest when set, and
     * where it was: Solve Calc rather than the catalog, the row. */
    struct e200_solver *solver;
    bool solve_calc;
    bool plot_open; /* the plot conditions (Plot in the catalog) */
    int solve_row;
    e200_plot_conds plot; /* the Solver's, Cash Flows' and List Stat's, as on the 200LX */
    /* Cash Flows and List Stat; their lists are files (lists.h). */
    e200_dec cf_pyr, cf_i; /* P/YR, I%YR */
    bool stat_two;         /* two columns (2-Var) */
    bool stat_popul;       /* deviations of a population rather than a sample */
    int stat_model;        /* e200_fit_model */
    e200_stat_view stat_view;
    e200_dec stat_x, stat_y; /* XVALUE, YVALUE */
    /* Conversions: the kind shown, and for each kind the number last
     * converted, the unit it was in and the page of units shown; the
     * currencies, and their Edit screen with its highlighted row. */
    int conv_kind;
    e200_dec conv_val[E200_CONV_KINDS];
    int conv_unit[E200_CONV_KINDS];
    int conv_page[E200_CONV_KINDS];
    e200_currency cur[E200_CURRENCIES];
    bool cur_edit;
    int cur_row;
    char fx_date[11]; /* the fetched rates' day, "" for none */
    bool fx_ecb;      /* they came from the ECB's file */
    int64_t fx_time;  /* when they were fetched, in seconds since 1970 */
    /* Custom's F1-F10 and the Startup Application (0: the last screen). */
    int custom[E200_CALC_CUSTOM_KEYS];
    int startup;
} e200_calc;

/* All zeros, shown with two places, as the 200LX starts. */
void e200_calc_init(e200_calc *c);

/* Type into X: a digit, '.' or 'e' (the exponent; "1e" when no digit came
 * before it). Returns false for a character that does not fit there (a
 * second point, a 13th digit, a 3rd exponent digit), which is ignored. */
bool e200_calc_type(e200_calc *c, char ch);

/* Take back the last character typed. With nothing typed, or once the
 * last character is gone, it clears X as E200_CALC_CLEAR_X. */
void e200_calc_backspace(e200_calc *c);

/* Apply `op`. Returns what dec.h says of the result; on DIV_ZERO and
 * INVALID nothing but the typing changed. */
e200_dec_status e200_calc_do(e200_calc *c, e200_calc_op op);

/* STO: put X in register `reg` (0-9), or with `op` '+', '-', '*' or '/'
 * do that to the register with X (register 3 ÷ X for '/'). */
e200_dec_status e200_calc_store(e200_calc *c, int reg, char op);

/* RCL: register `reg` to X, pushing as a typed number does. */
e200_dec_status e200_calc_recall(e200_calc *c, int reg);

/* The key of one of Math's named values, as HP Calc has them:
 *  - N and K ("X" and "Y") only store X.
 *  - COMB and PERM only work out their value from N and K.
 *  - The other four store X when it is fresh (just typed or worked out by
 *    an operation), and otherwise work out their pair from the other
 *    pair: XCOORD or YCOORD both from RADIUS and ANGLE, RADIUS or ANGLE
 *    both from XCOORD and YCOORD, in the angle mode.
 * A value worked out goes into X as RCL brings a number; a store leaves
 * the stack. Either way the next key of a value works its value out. */
e200_dec_status e200_calc_var_key(e200_calc *c, e200_calc_var v);

/* Its label, as on HP Calc's keys ("XCOORD", "Cx,y"). */
const char *e200_calc_var_name(e200_calc_var v);

/* ---- HP Calc's business applications (calcapps.c) ----------------------
 *
 * Their values' keys follow the rule of e200_calc_var_key: a value stores
 * X when X is fresh, and is otherwise worked out from the others and
 * brought into X as RCL does. */

/* Business%: OLD, NEW and %CHG from the other two, TOTAL, PART and %TOTAL
 * likewise, COST and PRICE from each other and MARKUP (or MARGIN, which is
 * kept in step with it), MARKUP and MARGIN from COST and PRICE. */
e200_dec_status e200_calc_bus_key(e200_calc *c, e200_bus_var v);
const char *e200_calc_bus_name(e200_bus_var v);

/* TVM's N, I%YR, PV, PMT and FV in the case shown (dec.h, "Money"). */
e200_dec_status e200_calc_tvm_key(e200_calc *c, e200_tvm_var v);
/* Shift+N: X times P/YR stored in N. */
e200_dec_status e200_calc_tvm_years(e200_calc *c);
/* P/YR: X stored when fresh (a whole number from 1 to 999), else
 * brought. With `keep_eff` (Interest Rate Conversion), I%YR changes so
 * that the effective rate stays. */
e200_dec_status e200_calc_tvm_pyr(e200_calc *c, bool keep_eff);
void e200_calc_tvm_toggle_begin(e200_calc *c);
void e200_calc_tvm_case(e200_calc *c, int k);
/* Clear Data in TVM: the case's values to 0, P/YR to 12, End. */
void e200_calc_tvm_clear(e200_calc *c);
const char *e200_calc_tvm_name(e200_tvm_var v);

/* Interest Rate Conversion: I%YR and the rates worked out from it. A
 * fresh X stored in any of them sets I%YR to match. */
e200_dec_status e200_calc_rate_key(e200_calc *c, e200_rate r);
e200_dec_status e200_calc_rate_value(const e200_calc *c, e200_rate r, e200_dec *out);

/* Amortization of the case shown: start from TVM's values, then GO
 * amortizes a group of payments (X of them when fresh, else P/YR), or
 * with `groups` X groups of the size last used. Amounts are rounded as
 * the format shows them, as on the 200LX. */
void e200_calc_amort_start(e200_calc *c);
e200_dec_status e200_calc_amort_go(e200_calc *c, bool groups);
/* I%YR' stores or is brought; PMT' stores or is worked out to pay off BAL
 * over the periods left; BAL, INT, ACCUM and PRIN are brought. */
e200_dec_status e200_calc_amort_key(e200_calc *c, e200_amort_var v);
/* The adjustment screen: N', I%YR', BAL, PMT' and FV' as a TVM problem of
 * their own. */
e200_dec_status e200_calc_adjust_key(e200_calc *c, e200_amort_var v);

/* Date Arithmetic. DATE1 and DATE2 store a fresh X that is a date, or are
 * worked out from the other and DDAYS; DDAYS stores or is the days between
 * on the calendar; 360/YR and 365/YR are always worked out. */
e200_dec_status e200_calc_date_key(e200_calc *c, e200_date_var v);
e200_dec_status e200_calc_date_value(const e200_calc *c, e200_date_var v, e200_dec *out);
/* TODAY: brings `today` (a date) into X. */
void e200_calc_date_today(e200_calc *c, e200_dec today);
/* Clear Data in Date Arithmetic, or its first showing: both dates today,
 * DDAYS 0. */
void e200_calc_date_clear(e200_calc *c, e200_dec today);

/* Clear Data for the application in front: Business% to zeros, TVM's case
 * as e200_calc_tvm_clear, the dates to `today`. False where it has no
 * data (Arithmetic, Math). */
bool e200_calc_clear_data(e200_calc *c, e200_dec today);

/* Keep the stack, Last X, the registers, the display style, the angle mode,
 * RAND's state, the applications' values (the Solver's when `solver` is
 * set) and how it is shown in `path`
 * (through safefile.h), and read them back. A number being typed is kept
 * as X. A missing or unreadable file leaves `c` as it was and returns
 * false; a line not understood is skipped. */
bool e200_calc_save(const e200_calc *c, const char *path);
bool e200_calc_load(e200_calc *c, const char *path);

#ifdef __cplusplus
}
#endif

#endif
