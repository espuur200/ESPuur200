/* HP Calc's Solver application (User's Guide, chapter 19) without its
 * screens: the Solve Catalog, the values of the variables, and the keys of
 * Solve Calc. The equations themselves are solve.h's.
 *
 * The catalog is a plain text file that Notes can edit too, one row a
 * line, as the Guide's files made on a PC (19-35) but without the braces:
 *
 *     Carpet | PPSY*L*W/9=COST      a name and its equation
 *     V=L*W*H                       an equation alone
 *     Note Price |                  a name alone
 *                                   a blank row
 *
 * "{Carpet|PPSY*L*W/9=COST}", the Guide's form, is read too.
 *
 * Variables are shared by name between the equations, as on the 200LX:
 * storing L for one equation stores it for every equation with an L. Their
 * values are kept with the calculator's (calc.h). */
#ifndef E200_SOLVER_H
#define E200_SOLVER_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/calc.h"
#include "e200/lists.h"
#include "e200/solve.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A row's name, as the catalog's name field holds it. */
#define E200_SOLVER_ROW_NAME_MAX 15
/* Values kept at most. */
#define E200_SOLVER_VALUES_MAX 1024

typedef struct {
    char *name; /* "" for none */
    char *text; /* "" for none */
} e200_solver_row;

typedef struct {
    char name[E200_EQ_NAME_MAX + 1];
    e200_dec v;
} e200_solver_value;

typedef struct e200_solver {
    e200_solver_row *rows;
    int nrows, rows_cap;
    e200_solver_value *values;
    int nvalues, values_cap;
    long long file_mtime, file_size; /* of the catalog when last read or written */
    /* The equation in Solve Calc. */
    e200_eq *eq;
    int eq_row;
    e200_dec *vals; /* one per variable of eq, while it solves */
    int *slot;      /* each variable's place in `values`; -1 for a SIGMA counter */
    int *shown;     /* the variables with keys (not SIGMA's counters), as eq has them */
    int nshown;
    /* The lists the equation names (S4), from `list_dir`. */
    char list_dir[512];
    e200_list lists[E200_EQ_FILES_MAX];
    const e200_list *list_ptrs[E200_EQ_FILES_MAX];
    /* Guesses: two stores in a row into one variable make two. */
    int last_store;
    bool two;
    e200_dec prev;
    /* A search under way, and how the last one ended. */
    bool searching;
    e200_solve search;
    int unknown;     /* the variable solved for, as eq has it */
    int key_unknown; /* the same as a key of Solve Calc (e200_solver_vars) */
    e200_dec before;
    bool show_sides; /* Left and Right to judge the answer by */
    e200_dec left, right;
} e200_solver;

void e200_solver_init(e200_solver *s);
void e200_solver_free(e200_solver *s);

/* ---- The catalog ---------------------------------------------------------- */

/* Read the rows from `path`; a missing file is an empty catalog. False on
 * a file that is there but cannot be read (the rows stay). */
bool e200_solver_load(e200_solver *s, const char *path);
/* Read it again if it changed since it was last read or written. */
bool e200_solver_reload(e200_solver *s, const char *path);
/* Write the rows, making its folder if need be. */
bool e200_solver_save(e200_solver *s, const char *path);

int e200_solver_rows(const e200_solver *s);
const char *e200_solver_row_name(const e200_solver *s, int i);
const char *e200_solver_row_text(const e200_solver *s, int i);
/* Set row i (i == rows adds one at the end). False if memory runs out. */
bool e200_solver_set_row(e200_solver *s, int i, const char *name, const char *text);
/* A blank row before row i. */
bool e200_solver_insert_row(e200_solver *s, int i);
void e200_solver_delete_row(e200_solver *s, int i);
/* The row from `from` on (or back with `back`), wrapping round, whose name
 * or equation holds `what`; -1 if none. */
int e200_solver_find(const e200_solver *s, int from, const char *what, bool case_sensitive,
                     bool back);

/* ---- Values ---------------------------------------------------------------- */

int e200_solver_values(const e200_solver *s);
const char *e200_solver_value_name(const e200_solver *s, int i);
e200_dec e200_solver_value_get(const e200_solver *s, int i);
/* Its value, 0 for a name never stored. */
e200_dec e200_solver_get(const e200_solver *s, const char *name);
bool e200_solver_set(e200_solver *s, const char *name, e200_dec v);
/* Forget the values of row i's variables. */
void e200_solver_forget(e200_solver *s, int row);

/* ---- Solve Calc ---------------------------------------------------------------- */

/* The folder of the lists that equations name (FLOW(cashflow, 1) reads
 * DIR/cashflow.txt). */
void e200_solver_set_list_dir(e200_solver *s, const char *dir);
/* The open equation's lists, for e200_eq_env (NULL where one could not be
 * read). */
const e200_list *const *e200_solver_lists(const e200_solver *s);

/* Open row i in Solve Calc. False if its equation breaks the rules (with
 * `*err_at` the byte, when not NULL) or is empty. */
bool e200_solver_open(e200_solver *s, int row, size_t *err_at);
void e200_solver_close(e200_solver *s);
/* The open equation's variables with keys (SIGMA's counters have none). */
int e200_solver_vars(const e200_solver *s);
const char *e200_solver_var_name(const e200_solver *s, int v);
e200_dec e200_solver_var_value(const e200_solver *s, int v);

/* The key of variable v: X stored when fresh (calc.h, e200_calc_var_key),
 * otherwise v solved for. Gives E200_SOLVE_ROOT for a store or an answer
 * at once, RUNNING when a search has started (go on with
 * e200_solver_run), or how the solving ended. One guess is a number
 * stored and the key again; two are a number stored, a second stored, and
 * the key again. */
e200_solve_result e200_solver_key(e200_solver *s, e200_calc *c, int v, const e200_eq_env *env);
/* Go on with the search for at most `evals` evaluations; the answer goes
 * into X when it ends. */
e200_solve_result e200_solver_run(e200_solver *s, e200_calc *c, int evals);
/* Stop it: the best value so far goes into the variable and X, and the
 * key again goes on from there. */
void e200_solver_stop(e200_solver *s, e200_calc *c);
/* Clear Data in Solve Calc: the open equation's values to 0. */
void e200_solver_clear(e200_solver *s);

#ifdef __cplusplus
}
#endif

#endif
