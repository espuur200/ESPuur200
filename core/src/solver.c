/* HP Calc's Solver without its screens (solver.h). */
#include "e200/solver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "calc_priv.h"
#include "e200/safefile.h"
#include "e200/vault.h"

void e200_solver_init(e200_solver *s)
{
    memset(s, 0, sizeof *s);
    s->eq_row = -1;
    s->last_store = -1;
    s->file_mtime = -1;
}

static void free_rows(e200_solver *s)
{
    for (int i = 0; i < s->nrows; i++) {
        free(s->rows[i].name);
        free(s->rows[i].text);
    }
    s->nrows = 0;
}

void e200_solver_free(e200_solver *s)
{
    e200_solver_close(s);
    free_rows(s);
    free(s->rows);
    free(s->values);
    e200_solver_init(s);
}

/* ---- The catalog ---------------------------------------------------------- */

static char *dup_range(const char *p, size_t n)
{
    char *r = malloc(n + 1);
    if (!r) return NULL;
    memcpy(r, p, n);
    r[n] = '\0';
    return r;
}

/* p..p+n without spaces at either end. */
static void trim(const char **p, size_t *n)
{
    while (*n && (**p == ' ' || **p == '\t')) (*p)++, (*n)--;
    while (*n && ((*p)[*n - 1] == ' ' || (*p)[*n - 1] == '\t')) (*n)--;
}

static bool grow_rows(e200_solver *s)
{
    if (s->nrows < s->rows_cap) return true;
    int cap = s->rows_cap ? s->rows_cap * 2 : 16;
    e200_solver_row *r = realloc(s->rows, (size_t)cap * sizeof *r);
    if (!r) return false;
    s->rows = r;
    s->rows_cap = cap;
    return true;
}

/* A line of the file as a row at the end. */
static bool add_line(e200_solver *s, const char *line)
{
    size_t n = strlen(line);
    trim(&line, &n);
    if (n >= 2 && line[0] == '{' && line[n - 1] == '}') {
        line++;
        n -= 2;
    }
    const char *bar = memchr(line, '|', n);
    const char *name = line, *text = line;
    size_t nn = 0, tn = n;
    if (bar) {
        nn = (size_t)(bar - line);
        text = bar + 1;
        tn = n - nn - 1;
    }
    trim(&name, &nn);
    trim(&text, &tn);
    if (nn > E200_SOLVER_ROW_NAME_MAX) nn = E200_SOLVER_ROW_NAME_MAX;
    if (!grow_rows(s)) return false;
    char *a = dup_range(name, nn), *b = dup_range(text, tn);
    if (!a || !b) {
        free(a);
        free(b);
        return false;
    }
    s->rows[s->nrows].name = a;
    s->rows[s->nrows].text = b;
    s->nrows++;
    return true;
}

static void note_file(e200_solver *s, const char *path)
{
    struct stat st;
    if (path && stat(path, &st) == 0) {
        s->file_mtime = (long long)st.st_mtime;
        s->file_size = (long long)st.st_size;
    } else {
        s->file_mtime = -1;
        s->file_size = -1;
    }
}

bool e200_solver_load(e200_solver *s, const char *path)
{
    if (!path) return false;
    e200_safe_recover(path);
    FILE *f = fopen(path, "rb");
    if (!f) {
        free_rows(s);
        note_file(s, NULL);
        return e200_path_stat(path) == E200_PATH_MISSING;
    }
    e200_solver in;
    e200_solver_init(&in);
    char *line = malloc(E200_EQ_TEXT_MAX + 64);
    bool ok = line != NULL;
    while (ok && fgets(line, E200_EQ_TEXT_MAX + 64, f)) {
        size_t n = strlen(line);
        bool whole = n > 0 && line[n - 1] == '\n';
        line[strcspn(line, "\r\n")] = '\0';
        ok = add_line(&in, line);
        /* The rest of a line too long for an equation is left out. */
        int ch;
        if (!whole)
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
    }
    ok = ok && !ferror(f);
    fclose(f);
    free(line);
    /* Blank rows at the end are the catalog's own empty row. */
    while (in.nrows > 0 && !in.rows[in.nrows - 1].name[0] && !in.rows[in.nrows - 1].text[0]) {
        in.nrows--;
        free(in.rows[in.nrows].name);
        free(in.rows[in.nrows].text);
    }
    if (!ok) {
        free_rows(&in);
        free(in.rows);
        return false;
    }
    free_rows(s);
    free(s->rows);
    s->rows = in.rows;
    s->nrows = in.nrows;
    s->rows_cap = in.rows_cap;
    note_file(s, path);
    return true;
}

bool e200_solver_reload(e200_solver *s, const char *path)
{
    struct stat st;
    long long m = -1, z = -1;
    if (path && stat(path, &st) == 0) {
        m = (long long)st.st_mtime;
        z = (long long)st.st_size;
    }
    if (m == s->file_mtime && z == s->file_size) return true;
    return e200_solver_load(s, path);
}

bool e200_solver_save(e200_solver *s, const char *path)
{
    if (!path) return false;
    char dir[E200_PATH_MAX];
    const char *slash = strrchr(path, '/');
    if (slash && slash > path && (size_t)(slash - path) < sizeof dir) {
        memcpy(dir, path, (size_t)(slash - path));
        dir[slash - path] = '\0';
        if (!e200_path_make_dirs(dir)) return false;
    }
    FILE *f = e200_safe_begin(path);
    if (!f) return false;
    bool ok = true;
    int last = s->nrows;
    while (last > 0 && !s->rows[last - 1].name[0] && !s->rows[last - 1].text[0]) last--;
    for (int i = 0; i < last && ok; i++) {
        const e200_solver_row *r = &s->rows[i];
        if (r->name[0]) ok = fprintf(f, "%s |%s%s\n", r->name, r->text[0] ? " " : "", r->text) > 0;
        else ok = fprintf(f, "%s\n", r->text) >= 0;
    }
    ok = e200_safe_finish(f, path, ok);
    note_file(s, path);
    return ok;
}

int e200_solver_rows(const e200_solver *s)
{
    return s->nrows;
}

const char *e200_solver_row_name(const e200_solver *s, int i)
{
    return i >= 0 && i < s->nrows ? s->rows[i].name : "";
}

const char *e200_solver_row_text(const e200_solver *s, int i)
{
    return i >= 0 && i < s->nrows ? s->rows[i].text : "";
}

bool e200_solver_set_row(e200_solver *s, int i, const char *name, const char *text)
{
    if (i < 0 || i > s->nrows) return false;
    size_t nn = strlen(name);
    if (nn > E200_SOLVER_ROW_NAME_MAX) nn = E200_SOLVER_ROW_NAME_MAX;
    char *a = dup_range(name, nn), *b = dup_range(text, strlen(text));
    if (!a || !b || (i == s->nrows && !grow_rows(s))) {
        free(a);
        free(b);
        return false;
    }
    if (i == s->nrows) {
        s->nrows++;
    } else {
        free(s->rows[i].name);
        free(s->rows[i].text);
    }
    s->rows[i].name = a;
    s->rows[i].text = b;
    return true;
}

bool e200_solver_insert_row(e200_solver *s, int i)
{
    if (i < 0 || i > s->nrows || !grow_rows(s)) return false;
    char *a = dup_range("", 0), *b = dup_range("", 0);
    if (!a || !b) {
        free(a);
        free(b);
        return false;
    }
    memmove(&s->rows[i + 1], &s->rows[i], (size_t)(s->nrows - i) * sizeof s->rows[0]);
    s->rows[i].name = a;
    s->rows[i].text = b;
    s->nrows++;
    if (s->eq_row >= i) s->eq_row++;
    return true;
}

void e200_solver_delete_row(e200_solver *s, int i)
{
    if (i < 0 || i >= s->nrows) return;
    free(s->rows[i].name);
    free(s->rows[i].text);
    memmove(&s->rows[i], &s->rows[i + 1], (size_t)(s->nrows - i - 1) * sizeof s->rows[0]);
    s->nrows--;
    if (s->eq_row == i) e200_solver_close(s);
    else if (s->eq_row > i) s->eq_row--;
}

static bool holds(const char *hay, const char *what, bool cs)
{
    size_t n = strlen(what);
    if (n == 0) return false;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        for (; i < n && p[i]; i++) {
            char a = p[i], b = what[i];
            if (!cs) {
                if (a >= 'a' && a <= 'z') a = (char)(a - 32);
                if (b >= 'a' && b <= 'z') b = (char)(b - 32);
            }
            if (a != b) break;
        }
        if (i == n) return true;
    }
    return false;
}

int e200_solver_find(const e200_solver *s, int from, const char *what, bool case_sensitive,
                     bool back)
{
    int n = s->nrows;
    if (n == 0) return -1;
    for (int k = 1; k <= n; k++) {
        int i = ((from + (back ? -k : k)) % n + n) % n;
        if (holds(s->rows[i].name, what, case_sensitive) ||
            holds(s->rows[i].text, what, case_sensitive))
            return i;
    }
    return -1;
}

/* ---- Values ---------------------------------------------------------------- */

int e200_solver_values(const e200_solver *s)
{
    return s->nvalues;
}

const char *e200_solver_value_name(const e200_solver *s, int i)
{
    return i >= 0 && i < s->nvalues ? s->values[i].name : "";
}

e200_dec e200_solver_value_get(const e200_solver *s, int i)
{
    return i >= 0 && i < s->nvalues ? s->values[i].v : e200_dec_zero;
}

static int value_index(const e200_solver *s, const char *name)
{
    for (int i = 0; i < s->nvalues; i++)
        if (strcmp(s->values[i].name, name) == 0) return i;
    return -1;
}

e200_dec e200_solver_get(const e200_solver *s, const char *name)
{
    int i = value_index(s, name);
    return i >= 0 ? s->values[i].v : e200_dec_zero;
}

/* The place of `name`, made with 0 if need be; -1 if it cannot be. */
static int value_slot(e200_solver *s, const char *name)
{
    int i = value_index(s, name);
    if (i >= 0) return i;
    if (strlen(name) > E200_EQ_NAME_MAX || s->nvalues >= E200_SOLVER_VALUES_MAX) return -1;
    if (s->nvalues == s->values_cap) {
        int cap = s->values_cap ? s->values_cap * 2 : 32;
        e200_solver_value *v = realloc(s->values, (size_t)cap * sizeof *v);
        if (!v) return -1;
        s->values = v;
        s->values_cap = cap;
    }
    e200_solver_value *v = &s->values[s->nvalues];
    snprintf(v->name, sizeof v->name, "%s", name);
    v->v = e200_dec_zero;
    return s->nvalues++;
}

bool e200_solver_set(e200_solver *s, const char *name, e200_dec v)
{
    if (!e200_eq_name_ok(name)) return false;
    int i = value_slot(s, name);
    if (i < 0) return false;
    s->values[i].v = v;
    return true;
}

void e200_solver_forget(e200_solver *s, int row)
{
    if (row < 0 || row >= s->nrows) return;
    e200_eq *eq = e200_eq_compile(s->rows[row].text, NULL);
    if (!eq) return;
    if (s->eq) e200_solver_close(s); /* its places move */
    for (int k = 0; k < e200_eq_var_count(eq); k++) {
        int i = value_index(s, e200_eq_var_name(eq, k));
        if (i < 0) continue;
        memmove(&s->values[i], &s->values[i + 1], (size_t)(s->nvalues - i - 1) * sizeof s->values[0]);
        s->nvalues--;
    }
    e200_eq_free(eq);
}

/* ---- Solve Calc ---------------------------------------------------------------- */

void e200_solver_set_list_dir(e200_solver *s, const char *dir)
{
    snprintf(s->list_dir, sizeof s->list_dir, "%s", dir ? dir : "");
}

const e200_list *const *e200_solver_lists(const e200_solver *s)
{
    return s->list_ptrs;
}

/* The lists the open equation names, read again: DIR/NAME.txt, or with
 * the name in small letters (CASHFLOW is cashflow.txt). */
static void read_lists(e200_solver *s)
{
    for (int i = 0; i < E200_EQ_FILES_MAX; i++) s->list_ptrs[i] = NULL;
    for (int i = 0; s->eq && i < e200_eq_files(s->eq) && s->list_dir[0]; i++) {
        char name[E200_EQ_NAME_MAX + 1], path[600];
        snprintf(name, sizeof name, "%s", e200_eq_file(s->eq, i));
        for (int pass = 0; pass < 2 && !s->list_ptrs[i]; pass++) {
            if (pass)
                for (char *q = name; *q; q++)
                    if (*q >= 'A' && *q <= 'Z') *q = (char)(*q - 'A' + 'a');
            snprintf(path, sizeof path, "%s/%s.txt", s->list_dir, name);
            if (e200_path_stat(path) == E200_PATH_FILE && e200_list_load(&s->lists[i], path))
                s->list_ptrs[i] = &s->lists[i];
        }
    }
}

void e200_solver_close(e200_solver *s)
{
    e200_eq_free(s->eq);
    free(s->vals);
    free(s->slot);
    free(s->shown);
    for (int i = 0; i < E200_EQ_FILES_MAX; i++) {
        e200_list_free(&s->lists[i]);
        s->list_ptrs[i] = NULL;
    }
    s->eq = NULL;
    s->vals = NULL;
    s->slot = NULL;
    s->shown = NULL;
    s->nshown = 0;
    s->eq_row = -1;
    s->searching = false;
    s->show_sides = false;
    s->last_store = -1;
    s->two = false;
}

bool e200_solver_open(e200_solver *s, int row, size_t *err_at)
{
    e200_solver_close(s);
    if (err_at) *err_at = 0;
    if (row < 0 || row >= s->nrows || !s->rows[row].text[0]) return false;
    e200_eq *eq = e200_eq_compile(s->rows[row].text, err_at);
    if (!eq) return false;
    int n = e200_eq_var_count(eq);
    size_t m = (size_t)(n ? n : 1);
    s->vals = calloc(m, sizeof *s->vals);
    s->slot = calloc(m, sizeof *s->slot);
    s->shown = calloc(m, sizeof *s->shown);
    bool ok = s->vals && s->slot && s->shown;
    for (int i = 0; ok && i < n; i++) {
        if (e200_eq_var_hidden(eq, i)) {
            s->slot[i] = -1; /* a SIGMA's counter: no key, no value kept */
            continue;
        }
        s->slot[i] = value_slot(s, e200_eq_var_name(eq, i));
        ok = s->slot[i] >= 0;
        s->shown[s->nshown++] = i;
    }
    s->eq = eq;
    s->eq_row = row;
    for (int i = 0; i < E200_EQ_FILES_MAX; i++) e200_list_init(&s->lists[i]);
    read_lists(s);
    if (!ok) {
        e200_solver_close(s);
        return false;
    }
    return true;
}

int e200_solver_vars(const e200_solver *s)
{
    return s->eq ? s->nshown : 0;
}

const char *e200_solver_var_name(const e200_solver *s, int v)
{
    if (!s->eq || v < 0 || v >= s->nshown) return "";
    return e200_eq_var_name(s->eq, s->shown[v]);
}

e200_dec e200_solver_var_value(const e200_solver *s, int v)
{
    if (!s->eq || v < 0 || v >= s->nshown) return e200_dec_zero;
    return s->values[s->slot[s->shown[v]]].v;
}

static void fill_vals(e200_solver *s)
{
    for (int i = 0; i < e200_eq_var_count(s->eq); i++)
        s->vals[i] = s->slot[i] >= 0 ? s->values[s->slot[i]].v : e200_dec_zero;
}

/* x is `before` or a number next to it. */
static bool unchanged(e200_dec x, e200_dec before)
{
    e200_dec sum, mid;
    if (e200_dec_cmp(x, before) == 0) return true;
    if (e200_dec_add(x, before, &sum) != E200_DEC_OK ||
        e200_dec_failed(e200_dec_div(sum, e200_dec_from_int(2), &mid)))
        return false;
    return e200_dec_cmp(mid, x) == 0 || e200_dec_cmp(mid, before) == 0;
}

/* The search ended in an answer: into the variable and X, with Left and
 * Right to judge it by after a minimum, or when solving again changed
 * nothing (beyond the 12th digit) but Left and Right differ (as the
 * 200LX's "additional information"). */
static void answered(e200_solver *s, e200_calc *c, e200_solve_result r, e200_dec x)
{
    s->values[s->slot[s->unknown]].v = x;
    e200_calc_bring_(c, x);
    fill_vals(s);
    s->show_sides = false;
    if (!e200_dec_failed(e200_eq_eval(s->eq, s->vals, &s->search.env, &s->left, &s->right))) {
        bool differ = e200_dec_cmp(s->left, s->right) != 0;
        s->show_sides = r == E200_SOLVE_EXTREMUM || (differ && unchanged(x, s->before));
        /* What L stored at the answer is kept (19-25). */
        for (int i = 0; i < e200_eq_var_count(s->eq); i++)
            if (s->slot[i] >= 0 && i != s->unknown) s->values[s->slot[i]].v = s->vals[i];
    }
}

e200_solve_result e200_solver_key(e200_solver *s, e200_calc *c, int key, const e200_eq_env *given)
{
    if (!s->eq || key < 0 || key >= s->nshown) return E200_SOLVE_NOT_FOUND;
    int v = s->shown[key];
    s->key_unknown = key;
    /* The lists read again for this solve, and the environment given them. */
    read_lists(s);
    e200_eq_env env_copy = *given;
    env_copy.lists = s->list_ptrs;
    const e200_eq_env *env = &env_copy;
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    s->show_sides = false;
    e200_solver_value *val = &s->values[s->slot[v]];
    if (store) {
        s->two = s->last_store == v;
        s->prev = val->v;
        s->last_store = v;
        val->v = c->x;
        c->lift = true;
        return E200_SOLVE_ROOT;
    }
    e200_dec g1 = val->v, g2 = s->two && s->last_store == v ? s->prev : g1;
    s->last_store = -1;
    s->two = false;
    s->unknown = v;
    s->before = g1;
    s->search.env = *env;
    fill_vals(s);
    e200_dec d;
    if (g2.coef == g1.coef && g2.exp == g1.exp && g2.neg == g1.neg &&
        e200_eq_solve_direct(s->eq, s->vals, env, v, &d)) {
        s->vals[v] = d;
        e200_dec l, r;
        if (!e200_dec_failed(e200_eq_eval(s->eq, s->vals, env, &l, &r)) &&
            e200_dec_cmp(l, r) == 0) {
            answered(s, c, E200_SOLVE_ROOT, d);
            return E200_SOLVE_ROOT;
        }
        g1 = g2 = d; /* close: the search finishes it */
    }
    e200_solve_start(&s->search, s->eq, s->vals, env, v, g1, g2);
    s->searching = true;
    return E200_SOLVE_RUNNING;
}

e200_solve_result e200_solver_run(e200_solver *s, e200_calc *c, int evals)
{
    if (!s->searching) return E200_SOLVE_NOT_FOUND;
    e200_solve_result r = e200_solve_run(&s->search, evals);
    if (r == E200_SOLVE_RUNNING) return r;
    s->searching = false;
    if (r == E200_SOLVE_ROOT || r == E200_SOLVE_EXTREMUM) answered(s, c, r, s->search.answer);
    else fill_vals(s);
    return r;
}

void e200_solver_stop(e200_solver *s, e200_calc *c)
{
    if (!s->searching) return;
    s->searching = false;
    e200_dec best = e200_solve_best(&s->search), x1, x2;
    int s1, s2;
    e200_solve_points(&s->search, &x1, &s1, &x2, &s2);
    s->values[s->slot[s->unknown]].v = best;
    e200_calc_bring_(c, best);
    /* The key again goes on from the two last points. */
    s->last_store = s->unknown;
    s->two = true;
    s->prev = e200_dec_cmp(x1, best) == 0 ? x2 : x1;
    fill_vals(s);
}

void e200_solver_clear(e200_solver *s)
{
    for (int i = 0; i < e200_eq_var_count(s->eq); i++)
        if (s->slot[i] >= 0) s->values[s->slot[i]].v = e200_dec_zero;
    s->show_sides = false;
}
