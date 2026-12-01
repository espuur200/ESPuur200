/* The Solver's equations and their solving (solve.h). */
#define _POSIX_C_SOURCE 200809L /* localtime_r */
#include "e200/solve.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "calc_priv.h"

/* ---- Functions ------------------------------------------------------------- */

typedef enum {
    F_ABS, F_ACOS, F_ALOG, F_ANGLE, F_ASIN, F_ATAN, F_COMB, F_COS, F_DEG, F_EXP,
    F_EXPM1, F_FACT, F_FP, F_HMS, F_HR, F_IDIV, F_INT, F_INV, F_IP, F_LN,
    F_LNP1, F_LOG, F_MAX, F_MIN, F_MOD, F_PERM, F_PI, F_RAD, F_RADIUS, F_RAN,
    F_RND, F_SGN, F_SIN, F_SQ, F_SQRT, F_TAN, F_TRN, F_XCOORD, F_YCOORD,
    /* S1-S4 */
    F_IF, F_S, F_L, F_G, F_SIGMA,
    F_TVM_N, F_TVM_I, F_TVM_PV, F_TVM_PMT, F_TVM_FV, F_SPFV, F_SPPV, F_USFV, F_USPV,
    F_DATE, F_DDAYS, F_CDATE, F_CTIME,
    F_FLOW, F_NT, F_SIZEC, F_ITEM, F_SIZES
} fn_id;

/* What a function's first argument is: an expression, a variable's name
 * (S, L, G and SIGMA's counter) or a list's name (FLOW and the rest). */
enum { A_EXPR, A_VAR, A_COUNTER, A_FILE };

static const struct {
    const char *name;
    fn_id id;
    int args, most; /* how many arguments, at least and at most */
    int first;      /* A_... */
} fns[] = {
    {"ABS", F_ABS, 1, 1, 0},       {"ACOS", F_ACOS, 1, 1, 0},     {"ALOG", F_ALOG, 1, 1, 0},
    {"ANGLE", F_ANGLE, 2, 2, 0},   {"ASIN", F_ASIN, 1, 1, 0},     {"ATAN", F_ATAN, 1, 1, 0},
    {"COMB", F_COMB, 2, 2, 0},     {"COS", F_COS, 1, 1, 0},       {"DEG", F_DEG, 1, 1, 0},
    {"EXP", F_EXP, 1, 1, 0},       {"EXPM1", F_EXPM1, 1, 1, 0},   {"FACT", F_FACT, 1, 1, 0},
    {"FP", F_FP, 1, 1, 0},         {"HMS", F_HMS, 1, 1, 0},       {"HR", F_HR, 1, 1, 0},
    {"IDIV", F_IDIV, 2, 2, 0},     {"INT", F_INT, 1, 1, 0},       {"INV", F_INV, 1, 1, 0},
    {"IP", F_IP, 1, 1, 0},         {"LN", F_LN, 1, 1, 0},         {"LNP1", F_LNP1, 1, 1, 0},
    {"LOG", F_LOG, 1, 1, 0},       {"MAX", F_MAX, 2, 2, 0},       {"MIN", F_MIN, 2, 2, 0},
    {"MOD", F_MOD, 2, 2, 0},       {"PERM", F_PERM, 2, 2, 0},     {"PI", F_PI, 0, 0, 0},
    {"RAD", F_RAD, 1, 1, 0},       {"RADIUS", F_RADIUS, 2, 2, 0}, {"RAN#", F_RAN, 0, 0, 0},
    {"RAND", F_RAN, 0, 0, 0},      {"RND", F_RND, 2, 2, 0},       {"SGN", F_SGN, 1, 1, 0},
    {"SIN", F_SIN, 1, 1, 0},       {"SQ", F_SQ, 1, 1, 0},         {"SQRT", F_SQRT, 1, 1, 0},
    {"TAN", F_TAN, 1, 1, 0},       {"TRN", F_TRN, 2, 2, 0},       {"XCOORD", F_XCOORD, 2, 2, 0},
    {"YCOORD", F_YCOORD, 2, 2, 0},
    {"IF", F_IF, 3, 3, A_EXPR},    {"S", F_S, 1, 1, A_VAR},       {"L", F_L, 2, 2, A_VAR},
    {"G", F_G, 1, 1, A_VAR},       {"SIGMA", F_SIGMA, 5, 5, A_COUNTER},
    {"N", F_TVM_N, 6, 6, 0},       {"I%YR", F_TVM_I, 6, 6, 0},    {"PV", F_TVM_PV, 6, 6, 0},
    {"PMT", F_TVM_PMT, 6, 6, 0},   {"FV", F_TVM_FV, 6, 6, 0},     {"SPFV", F_SPFV, 2, 2, 0},
    {"SPPV", F_SPPV, 2, 2, 0},     {"USFV", F_USFV, 2, 2, 0},     {"USPV", F_USPV, 2, 2, 0},
    {"DATE", F_DATE, 2, 2, 0},     {"DDAYS", F_DDAYS, 3, 3, 0},   {"CDATE", F_CDATE, 0, 0, 0},
    {"CTIME", F_CTIME, 0, 0, 0},
    /* #T's third argument is in the Guide's table (19-20) but not the
     * HP-17B's; it is taken and not used. */
    {"FLOW", F_FLOW, 2, 2, A_FILE}, {"#T", F_NT, 2, 3, A_FILE},   {"SIZEC", F_SIZEC, 1, 1, A_FILE},
    {"ITEM", F_ITEM, 2, 3, A_FILE}, {"SIZES", F_SIZES, 1, 1, A_FILE},
};
#define FN_COUNT ((int)(sizeof fns / sizeof fns[0]))

/* Names that can never be variables: the logical words and the 200LX's
 * functions without arguments (those of 1-2-3 and the clock among them,
 * which are not built). */
static const char *const reserved[] = {"NOT", "AND", "OR",   "XOR",   "PI",    "RAN#",
                                       "RAND", "CDATE", "CTIME", "CPCOL", "CPROW"};

static bool same_word(const char *a, size_t n, const char *word)
{
    size_t i = 0;
    for (; i < n && word[i]; i++) {
        char c = a[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != word[i]) return false;
    }
    return i == n && word[i] == '\0';
}

static int find_fn(const char *name, size_t n)
{
    for (int i = 0; i < FN_COUNT; i++)
        if (same_word(name, n, fns[i].name)) return i;
    return -1;
}

static bool is_reserved(const char *name, size_t n)
{
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++)
        if (same_word(name, n, reserved[i])) return true;
    return false;
}

/* A character a name may hold. */
static bool name_char(char c)
{
    if (c <= ' ' || c > '~') return false;
    return strchr("+-*/^()<>=:;!{}[]|,", c) == NULL;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool e200_eq_name_ok(const char *name)
{
    size_t n = strlen(name);
    if (n == 0 || n > E200_EQ_NAME_MAX || digit(name[0]) || name[0] == '.') return false;
    for (size_t i = 0; i < n; i++)
        if (!name_char(name[i])) return false;
    return !is_reserved(name, n);
}

/* ---- The tree -------------------------------------------------------------- */

typedef enum {
    N_NUM, N_VAR, N_NEG, N_ADD, N_SUB, N_MUL, N_DIV, N_POW, N_FN,
    /* S1: comparisons and the logical words, 1 for true and 0 for false */
    N_LT, N_LE, N_GT, N_GE, N_EQ, N_NE, N_AND, N_OR, N_XOR, N_NOT
} node_op;

#define MAX_ARGS 6
/* How deeply functions, powers and the right sides of + - * / may nest:
 * each level is a call when it is evaluated, on the editor's task of 16 KB
 * (about 300 bytes a level on the ESP32-S3). The left side of a run of
 * + - * / is evaluated in a loop and does not count. */
#define MAX_DEPTH 24
/* Operations of such a run taken in one loop. */
#define CHAIN 64

/* Kept out of the functions that recurse, so that each level of an
 * equation costs only their own small frames on the stack: the compiler
 * would otherwise put the locals of every function's arithmetic in each
 * level's frame (704 bytes a level on the ESP32-S3). */
#if defined(__GNUC__)
#define NOINLINE __attribute__((noinline))
#else
#define NOINLINE
#endif

typedef struct {
    uint8_t op, fn, n, depth;
    int16_t k[MAX_ARGS];
    int16_t var;
    e200_dec num;
} node;

struct e200_eq {
    node *nodes;
    int count, cap;
    int left, right; /* the sides; right -1 for none ("= 0") */
    int nvars;
    char (*names)[E200_EQ_NAME_MAX + 1];
    int *uses;
    bool *counter;   /* a SIGMA's counter: no key */
    bool effects;    /* holds L or SIGMA: not solved directly */
    int nfiles;
    char files[E200_EQ_FILES_MAX][E200_EQ_NAME_MAX + 1];
};

void e200_eq_free(e200_eq *eq)
{
    if (!eq) return;
    free(eq->nodes);
    free(eq->names);
    free(eq->uses);
    free(eq->counter);
    free(eq);
}

bool e200_eq_var_hidden(const e200_eq *eq, int i)
{
    return eq && i >= 0 && i < eq->nvars && eq->counter[i];
}

int e200_eq_files(const e200_eq *eq)
{
    return eq ? eq->nfiles : 0;
}

const char *e200_eq_file(const e200_eq *eq, int i)
{
    return eq && i >= 0 && i < eq->nfiles ? eq->files[i] : "";
}

int e200_eq_var_count(const e200_eq *eq)
{
    return eq ? eq->nvars : 0;
}

const char *e200_eq_var_name(const e200_eq *eq, int i)
{
    return eq && i >= 0 && i < eq->nvars ? eq->names[i] : "";
}

int e200_eq_var_uses(const e200_eq *eq, int i)
{
    return eq && i >= 0 && i < eq->nvars ? eq->uses[i] : 0;
}

int e200_eq_lone_left(const e200_eq *eq)
{
    if (!eq || eq->right < 0 || eq->nodes[eq->left].op != N_VAR) return -1;
    return eq->nodes[eq->left].var;
}

/* ---- Reading ---------------------------------------------------------------- */

typedef struct {
    const char *text;
    size_t pos;
    e200_eq *eq;
    bool failed;
    size_t err_at;
    int nest;  /* parentheses, arguments and signs open: calls of the reader */
    int paren; /* parentheses and arguments open: "=" compares inside them */
} parser;

/* How deeply the reader itself may go, for the same reason: each
 * parenthesis or function is about 300 bytes of the editor's stack while
 * it reads. The board measured 14 KB for 38 levels at start-up's 9 KB, so
 * 24 keeps about 6 KB to spare. */
#define MAX_NEST 24

static int fail(parser *p, size_t at)
{
    if (!p->failed) {
        p->failed = true;
        p->err_at = at;
    }
    return -1;
}

/* Past spaces and comments. */
static void skip(parser *p)
{
    for (;;) {
        char c = p->text[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else if (c == '!') {
            const char *end = strchr(p->text + p->pos + 1, '!');
            if (!end) {
                fail(p, p->pos);
                return;
            }
            p->pos = (size_t)(end - p->text) + 1;
        } else {
            return;
        }
    }
}

static char peek(parser *p)
{
    skip(p);
    return p->text[p->pos];
}

static int new_node(parser *p, node_op op)
{
    e200_eq *eq = p->eq;
    if (eq->count >= 30000) return fail(p, p->pos);
    if (eq->count == eq->cap) {
        int cap = eq->cap ? eq->cap * 2 : 32;
        node *n = realloc(eq->nodes, (size_t)cap * sizeof *n);
        if (!n) return fail(p, p->pos);
        eq->nodes = n;
        eq->cap = cap;
    }
    node *n = &eq->nodes[eq->count];
    memset(n, 0, sizeof *n);
    n->op = (uint8_t)op;
    n->var = -1;
    n->depth = 1;
    return eq->count++;
}

/* A node over kids already made; -1 on failure. */
static int join(parser *p, node_op op, int a, int b, size_t at)
{
    bool one = op == N_NEG || op == N_NOT; /* a single operand */
    if (a < 0 || (b < 0 && !one)) return -1;
    int k = new_node(p, op);
    if (k < 0) return -1;
    node *n = &p->eq->nodes[k];
    n->k[0] = (int16_t)a;
    n->k[1] = (int16_t)b;
    n->n = one ? 1 : 2;
    /* The left side of + - * / costs no depth (eval_node's loop). */
    bool run = op == N_ADD || op == N_SUB || op == N_MUL || op == N_DIV;
    int d = p->eq->nodes[a].depth + (run ? 0 : 1);
    if (b >= 0 && p->eq->nodes[b].depth + 1 > d) d = p->eq->nodes[b].depth + 1;
    if (d > MAX_DEPTH) return fail(p, at);
    n->depth = (uint8_t)d;
    return k;
}

static int var_of(parser *p, const char *name, size_t n)
{
    e200_eq *eq = p->eq;
    for (int i = 0; i < eq->nvars; i++)
        if (strlen(eq->names[i]) == n && memcmp(eq->names[i], name, n) == 0) {
            eq->uses[i]++;
            return i;
        }
    if (eq->nvars >= E200_EQ_VARS_MAX) return -1;
    if (eq->nvars % 16 == 0) {
        size_t cap = (size_t)eq->nvars + 16;
        void *nn = realloc(eq->names, cap * sizeof eq->names[0]);
        if (!nn) return -1;
        eq->names = nn;
        int *u = realloc(eq->uses, cap * sizeof *u);
        if (!u) return -1;
        eq->uses = u;
        bool *c = realloc(eq->counter, cap * sizeof *c);
        if (!c) return -1;
        eq->counter = c;
    }
    memcpy(eq->names[eq->nvars], name, n);
    eq->names[eq->nvars][n] = '\0';
    eq->uses[eq->nvars] = 1;
    eq->counter[eq->nvars] = false;
    return eq->nvars++;
}

static int expr(parser *p);
static int lexpr(parser *p);
static int unary(parser *p);
static int name_arg(parser *p, int kind);

/* The word `w` at the reader, standing alone (not the start of a name). */
static bool word_at(parser *p, const char *w)
{
    size_t n = strlen(w);
    const char *t = p->text + p->pos;
    return same_word(t, n, w) && !name_char(t[n]);
}

/* After an operand comes an operator, ")", ",", "=", a comparison, AND,
 * OR, XOR, or the end. */
static int operand_end(parser *p, int k)
{
    if (k < 0) return -1;
    char c = peek(p);
    if (c == '\0' || strchr("+-*/^),=<>", c)) return k;
    if (word_at(p, "AND") || word_at(p, "OR") || word_at(p, "XOR")) return k;
    return fail(p, p->pos);
}

static int primary(parser *p)
{
    char c = peek(p);
    if (p->failed) return -1;
    size_t at = p->pos;
    const char *t = p->text;
    if (digit(c) || c == '.') {
        size_t i = at, digits = 0;
        while (digit(t[i])) i++, digits++;
        if (t[i] == '.') {
            i++;
            while (digit(t[i])) i++, digits++;
        }
        if (digits == 0) return fail(p, at);
        if ((t[i] == 'e' || t[i] == 'E') &&
            (digit(t[i + 1]) || ((t[i + 1] == '-' || t[i + 1] == '+') && digit(t[i + 2])))) {
            i += 2;
            while (digit(t[i])) i++;
        }
        char buf[64];
        if (i - at >= sizeof buf) return fail(p, at);
        memcpy(buf, t + at, i - at);
        buf[i - at] = '\0';
        int k = new_node(p, N_NUM);
        if (k < 0) return -1;
        if (e200_dec_failed(e200_dec_parse(buf, &p->eq->nodes[k].num))) return fail(p, at);
        p->pos = i;
        return operand_end(p, k);
    }
    if (c == '(') {
        if (++p->nest > MAX_NEST) return fail(p, at);
        p->pos++;
        p->paren++;
        int k = lexpr(p);
        p->paren--;
        p->nest--;
        if (k < 0) return -1;
        if (peek(p) != ')') return fail(p, p->pos);
        p->pos++;
        return operand_end(p, k);
    }
    if (!name_char(c)) return fail(p, at);
    size_t i = at;
    while (name_char(t[i])) i++;
    size_t n = i - at;
    p->pos = i;
    int f = find_fn(t + at, n);
    if (peek(p) == '(') {
        if (f < 0 || fns[f].most == 0) return fail(p, at);
        size_t open = p->pos++;
        int args[MAX_ARGS], count = 0, ref = -1;
        if (++p->nest > MAX_NEST) return fail(p, open);
        p->paren++;
        if (fns[f].first != A_EXPR) {
            /* A name: a variable's, a SIGMA's counter or a list's. */
            ref = name_arg(p, fns[f].first);
            if (ref < 0) return -1;
            if (fns[f].first == A_COUNTER) {
                /* The counter is a variable of the equation, with no key. */
                p->eq->counter[ref] = true;
            }
            char sep = peek(p);
            if (fns[f].args > 1 && sep != ',') return fail(p, p->pos);
            if (sep == ',') p->pos++;
        }
        for (int left = fns[f].first != A_EXPR ? fns[f].args - 1 : fns[f].args; left > 0 || peek(p) != ')';) {
            if (count == fns[f].most - (fns[f].first != A_EXPR ? 1 : 0)) return fail(p, p->pos);
            args[count] = lexpr(p);
            if (args[count++] < 0) return -1;
            left--;
            char sep = peek(p);
            if (sep == ')') break;
            if (sep != ',') return fail(p, p->pos);
            p->pos++;
        }
        int given = count + (fns[f].first != A_EXPR ? 1 : 0);
        if (given < fns[f].args || given > fns[f].most) return fail(p, open);
        p->pos++;
        p->paren--;
        p->nest--;
        if (fns[f].id == F_G) {
            /* G(var) is the variable itself. */
            int k = new_node(p, N_VAR);
            if (k < 0) return -1;
            p->eq->nodes[k].var = (int16_t)ref;
            return operand_end(p, k);
        }
        if (fns[f].id == F_L || fns[f].id == F_SIGMA) p->eq->effects = true;
        int k = new_node(p, N_FN);
        if (k < 0) return -1;
        node *nd = &p->eq->nodes[k];
        nd->fn = (uint8_t)fns[f].id;
        nd->n = (uint8_t)count;
        nd->var = (int16_t)ref;
        int d = 0;
        for (int j = 0; j < count; j++) {
            nd->k[j] = (int16_t)args[j];
            if (p->eq->nodes[args[j]].depth > d) d = p->eq->nodes[args[j]].depth;
        }
        if (d + 1 > MAX_DEPTH) return fail(p, at);
        nd->depth = (uint8_t)(d + 1);
        return operand_end(p, k);
    }
    if (f >= 0 && fns[f].most == 0) {
        int k = new_node(p, N_FN);
        if (k < 0) return -1;
        p->eq->nodes[k].fn = (uint8_t)fns[f].id;
        return operand_end(p, k);
    }
    if (n > E200_EQ_NAME_MAX || digit(t[at]) || t[at] == '.' || is_reserved(t + at, n))
        return fail(p, at);
    int v = var_of(p, t + at, n);
    if (v < 0) return fail(p, at);
    int k = new_node(p, N_VAR);
    if (k < 0) return -1;
    p->eq->nodes[k].var = (int16_t)v;
    return operand_end(p, k);
}

/* A name as a function's first argument: a variable (its index), or a
 * list (its index among the equation's lists). */
static int name_arg(parser *p, int kind)
{
    char c = peek(p);
    size_t at = p->pos;
    const char *t = p->text;
    if (!name_char(c) || digit(c) || c == '.') return fail(p, at);
    size_t i = at;
    while (name_char(t[i])) i++;
    size_t n = i - at;
    p->pos = i;
    if (n > E200_EQ_NAME_MAX) return fail(p, at);
    if (kind == A_FILE) {
        e200_eq *eq = p->eq;
        for (int k = 0; k < eq->nfiles; k++)
            if (strlen(eq->files[k]) == n && strncmp(eq->files[k], t + at, n) == 0) return k;
        if (eq->nfiles >= E200_EQ_FILES_MAX) return fail(p, at);
        memcpy(eq->files[eq->nfiles], t + at, n);
        eq->files[eq->nfiles][n] = '\0';
        return eq->nfiles++;
    }
    if (is_reserved(t + at, n)) return fail(p, at);
    int v = var_of(p, t + at, n);
    return v < 0 ? fail(p, at) : v;
}

/* The exponent after ^: signs, then an operand. */
static int exponent(parser *p)
{
    char c = peek(p);
    size_t at = p->pos;
    if (c == '-' || c == '+') {
        if (++p->nest > MAX_NEST) return fail(p, at);
        p->pos++;
        int k = exponent(p);
        p->nest--;
        return c == '-' ? join(p, N_NEG, k, -1, at) : k;
    }
    return primary(p);
}

static int power(parser *p)
{
    int k = primary(p);
    while (k >= 0 && peek(p) == '^') {
        size_t at = p->pos++;
        k = join(p, N_POW, k, exponent(p), at);
    }
    return k;
}

static int unary(parser *p)
{
    char c = peek(p);
    size_t at = p->pos;
    if (c == '-' || c == '+') {
        if (++p->nest > MAX_NEST) return fail(p, at);
        p->pos++;
        int k = unary(p);
        p->nest--;
        return c == '-' ? join(p, N_NEG, k, -1, at) : k;
    }
    return power(p);
}

static int term(parser *p)
{
    int k = unary(p);
    for (;;) {
        char c = peek(p);
        if (k < 0 || (c != '*' && c != '/')) return k;
        size_t at = p->pos++;
        k = join(p, c == '*' ? N_MUL : N_DIV, k, unary(p), at);
    }
}

static int expr(parser *p)
{
    int k = term(p);
    for (;;) {
        char c = peek(p);
        if (k < 0 || (c != '+' && c != '-')) return k;
        size_t at = p->pos++;
        k = join(p, c == '+' ? N_ADD : N_SUB, k, term(p), at);
    }
}

/* S1: comparisons after arithmetic, then NOT, then AND, then OR and XOR
 * (19-22); "=" compares only inside parentheses, being the equation's own
 * outside them. */
static int compare(parser *p)
{
    int k = expr(p);
    if (k < 0) return k;
    char c = peek(p);
    const char *t = p->text + p->pos;
    node_op op;
    size_t len = 1;
    if (c == '<' && t[1] == '=') op = N_LE, len = 2;
    else if (c == '<' && t[1] == '>') op = N_NE, len = 2;
    else if (c == '>' && t[1] == '=') op = N_GE, len = 2;
    else if (c == '<') op = N_LT;
    else if (c == '>') op = N_GT;
    else if (c == '=' && p->paren > 0) op = N_EQ;
    else return k;
    size_t at = p->pos;
    p->pos += len;
    return join(p, op, k, expr(p), at);
}

static int negation(parser *p)
{
    skip(p);
    if (word_at(p, "NOT")) {
        size_t at = p->pos;
        if (++p->nest > MAX_NEST) return fail(p, at);
        p->pos += 3;
        int k = negation(p);
        p->nest--;
        return join(p, N_NOT, k, -1, at);
    }
    return compare(p);
}

static int conjunction(parser *p)
{
    int k = negation(p);
    while (k >= 0) {
        skip(p);
        if (!word_at(p, "AND")) break;
        size_t at = p->pos;
        p->pos += 3;
        k = join(p, N_AND, k, negation(p), at);
    }
    return k;
}

static int lexpr(parser *p)
{
    int k = conjunction(p);
    while (k >= 0) {
        skip(p);
        node_op op;
        size_t len;
        if (word_at(p, "OR")) op = N_OR, len = 2;
        else if (word_at(p, "XOR")) op = N_XOR, len = 3;
        else break;
        size_t at = p->pos;
        p->pos += len;
        k = join(p, op, k, conjunction(p), at);
    }
    return k;
}

e200_eq *e200_eq_compile(const char *text, size_t *err_at)
{
    parser p = {text ? text : "", 0, calloc(1, sizeof(e200_eq)), false, 0, 0, 0};
    if (!p.eq) {
        if (err_at) *err_at = 0;
        return NULL;
    }
    p.eq->right = -1;
    if (strlen(p.text) > E200_EQ_TEXT_MAX) {
        fail(&p, E200_EQ_TEXT_MAX);
    } else {
        p.eq->left = lexpr(&p);
        if (!p.failed && peek(&p) == '=') {
            p.pos++;
            p.eq->right = lexpr(&p);
        }
        if (!p.failed && peek(&p) != '\0') fail(&p, p.pos);
    }
    if (p.failed) {
        if (err_at) *err_at = p.err_at;
        e200_eq_free(p.eq);
        return NULL;
    }
    return p.eq;
}

/* ---- Evaluating ------------------------------------------------------------- */

/* A status from a step: failures win, else the first overflow kept. */
#define STEP(expr)                                   \
    do {                                             \
        e200_dec_status st_ = (expr);                \
        if (e200_dec_failed(st_)) return st_;        \
        if (st_ != E200_DEC_OK && s == E200_DEC_OK) s = st_; \
    } while (0)

static e200_dec num(int64_t v)
{
    return e200_dec_from_int(v);
}

static int sgn(e200_dec a)
{
    return e200_dec_is_zero(a) ? 0 : a.neg ? -1 : 1;
}

/* `a` cut (not rounded) to `keep` significant digits. */
static e200_dec cut_digits(e200_dec a, int keep)
{
    if (keep >= E200_DEC_DIGITS || e200_dec_is_zero(a)) return a;
    if (keep <= 0) return e200_dec_zero;
    uint64_t p = 1;
    for (int i = 0; i < E200_DEC_DIGITS - keep; i++) p *= 10;
    e200_dec r;
    e200_dec_make(a.neg, a.coef / p * p, (long)a.exp - (E200_DEC_DIGITS - 1), &r);
    return r;
}

/* RND (round) and TRN (cut) of x by y: y places from 0 to 15, -y digits
 * from -16 to -1, and 16 for the display's places. */
static e200_dec_status round_by(e200_dec x, e200_dec y, bool cut, const e200_eq_env *env,
                                e200_dec *out)
{
    if (!e200_dec_is_zero(e200_dec_fp(y))) return E200_DEC_BAD_INPUT;
    if (e200_dec_cmp(e200_dec_abs(y), num(16)) > 0) return E200_DEC_BAD_INPUT;
    int n = 0;
    for (int i = -16; i <= 16; i++)
        if (e200_dec_cmp(y, num(i)) == 0) n = i;
    bool sig = n < 0;
    int k = sig ? -n : n;
    if (n == 16) {
        switch (env->style) {
        case E200_DEC_ALL: *out = x; return E200_DEC_OK;
        case E200_DEC_FIX: k = env->places; sig = false; break;
        default: k = env->places + 1; sig = true; break;
        }
    }
    if (e200_dec_is_zero(x)) {
        *out = x;
        return E200_DEC_OK;
    }
    if (sig) {
        if (k > E200_DEC_DIGITS) k = E200_DEC_DIGITS;
        *out = cut ? cut_digits(x, k) : e200_dec_round_sig(x, k);
        return E200_DEC_OK;
    }
    if (cut) {
        *out = cut_digits(x, x.exp + 1 + k);
        return E200_DEC_OK;
    }
    return e200_dec_round_places(x, k, out);
}

static e200_dec_status floor_of(e200_dec x, e200_dec *out)
{
    e200_dec ip = e200_dec_ip(x);
    if (x.neg && !e200_dec_is_zero(e200_dec_fp(x))) return e200_dec_sub(ip, num(1), out);
    *out = ip;
    return E200_DEC_OK;
}

static e200_dec_status eval_node(const e200_eq *eq, int k, e200_dec *vals,
                                 const e200_eq_env *env, e200_dec *out);

/* A whole number as a long, or false (not whole, or beyond ±1e9). */
static bool whole(e200_dec v, long *out)
{
    if (!e200_dec_is_zero(e200_dec_fp(v))) return false;
    if (e200_dec_is_zero(v)) {
        *out = 0;
        return true;
    }
    if (v.exp > 8) return false;
    uint64_t c = v.coef;
    for (int i = 0; i < E200_DEC_DIGITS - 1 - v.exp; i++) c /= 10;
    *out = v.neg ? -(long)c : (long)c;
    return true;
}

/* SIGMA(counter, from, to, step, x): x summed with the counter from
 * `from` by `step` while it has not passed `to`. */
static NOINLINE e200_dec_status sigma(const e200_eq *eq, const node *n, e200_dec *vals,
                                      const e200_eq_env *env, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec from, to, step, span, q, sum = e200_dec_zero, term, at;
    STEP(eval_node(eq, n->k[0], vals, env, &from));
    STEP(eval_node(eq, n->k[1], vals, env, &to));
    STEP(eval_node(eq, n->k[2], vals, env, &step));
    if (e200_dec_is_zero(step)) return E200_DEC_BAD_INPUT;
    STEP(e200_dec_sub(to, from, &span));
    STEP(e200_dec_div(span, step, &q));
    long count = 0;
    if (!q.neg) {
        e200_dec ip = e200_dec_ip(q);
        if (!whole(ip, &count) || count >= E200_EQ_SIGMA_MAX) return E200_DEC_BAD_INPUT;
        count++;
    }
    for (long i = 0; i < count; i++) {
        /* The counter worked out each time, so that steps do not drift. */
        STEP(e200_dec_mul(step, num(i), &at));
        STEP(e200_dec_add(from, at, &vals[n->var]));
        STEP(eval_node(eq, n->k[3], vals, env, &term));
        STEP(e200_dec_add(sum, term, &sum));
    }
    *out = sum;
    return s;
}

/* CDATE (a date, dec.h) and CTIME (H.MMSS) at `now`. */
static e200_dec_status clock_value(bool date, int64_t now, e200_dec *out)
{
    time_t t = (time_t)now;
    struct tm tm;
    if (now <= 0 || !localtime_r(&t, &tm)) return E200_DEC_BAD_INPUT;
    if (date) {
        *out = e200_dec_date_make(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
        return E200_DEC_OK;
    }
    return e200_dec_make(false, (uint64_t)(tm.tm_hour * 10000 + tm.tm_min * 100 + tm.tm_sec), -4,
                         out);
}

/* SPFV (1 + i)^n, SPPV its inverse, USFV ((1 + i)^n - 1) / i and USPV
 * USFV / SPFV, with i the percent over 100, through ln(1 + i) so that a
 * small rate keeps its digits. */
static e200_dec_status series(int fn, e200_dec pct, e200_dec n, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec i, l, sp, us;
    STEP(e200_dec_div(pct, num(100), &i));
    STEP(e200_dec_lnp1(i, &l));
    STEP(e200_dec_mul(n, l, &l));
    STEP(e200_dec_exp(l, &sp));
    if (e200_dec_is_zero(i)) {
        us = n;
    } else {
        STEP(e200_dec_expm1(l, &us));
        STEP(e200_dec_div(us, i, &us));
    }
    switch (fn) {
    case F_SPFV: *out = sp; break;
    case F_SPPV: STEP(e200_dec_div(num(1), sp, out)); break;
    case F_USFV: *out = us; break;
    default: STEP(e200_dec_div(us, sp, out)); break;
    }
    return s;
}

/* The TVM functions: the one value from the other four, P/YR and the mode
 * (1 Begin, 0 End), through TVM's own arithmetic; separate from TVM's
 * values (19-25). */
static NOINLINE e200_dec_status tvm_apply(int fn, const e200_dec a[6], e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_tvm_var which = fn == F_TVM_N     ? E200_TVM_N
                         : fn == F_TVM_I   ? E200_TVM_I
                         : fn == F_TVM_PV  ? E200_TVM_PV
                         : fn == F_TVM_PMT ? E200_TVM_PMT
                                           : E200_TVM_FV;
    e200_tvm t;
    for (int v = 0, j = 0; v < 5; v++) t.v[v] = v == (int)which ? e200_dec_zero : a[j++];
    t.pyr = a[4];
    t.begin = !e200_dec_is_zero(a[5]);
    STEP(e200_dec_tvm(&t, which));
    *out = t.v[which];
    return s;
}

static NOINLINE e200_dec_status tvm_value(const e200_eq *eq, const node *n, e200_dec *vals,
                                          const e200_eq_env *env, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec a[6];
    for (int j = 0; j < 6; j++) STEP(eval_node(eq, n->k[j], vals, env, &a[j]));
    return tvm_apply(n->fn, a, out);
}

/* FLOW, #T and SIZEC of a cash-flow list (the initial flow is 0), ITEM and
 * SIZES of a statistics list (rows from 1, columns 1 and 2). */
static NOINLINE e200_dec_status list_value(const e200_eq *eq, const node *n, e200_dec *vals,
                                           const e200_eq_env *env, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    const e200_list *l = env->lists && n->var >= 0 ? env->lists[n->var] : NULL;
    if (!l) return E200_DEC_NO_DATA;
    e200_dec a[2] = {e200_dec_zero, num(1)};
    for (int j = 0; j < n->n && j < 2; j++) STEP(eval_node(eq, n->k[j], vals, env, &a[j]));
    long r = 0, col = 1;
    if (n->n >= 1 && !whole(a[0], &r)) return E200_DEC_BAD_INPUT;
    switch ((fn_id)n->fn) {
    case F_SIZES: *out = num(l->n); return s;
    case F_ITEM:
        if (n->n >= 2 && (!whole(a[1], &col) || col < 1 || col > 2)) return E200_DEC_BAD_INPUT;
        if (r < 1 || r > l->n || !(l->rows[r - 1].has & (1u << (col - 1)))) return E200_DEC_NO_DATA;
        *out = l->rows[r - 1].v[col - 1];
        return s;
    default: break;
    }
    /* The flows: rows with an amount. */
    long k = 0;
    for (int i = 0; i < l->n; i++) {
        const e200_list_row *row = &l->rows[i];
        if (!(row->has & 1)) continue;
        if (n->fn != F_SIZEC && k == r) {
            *out = n->fn == F_FLOW ? row->v[0] : row->has & 2 ? row->v[1] : num(1);
            return s;
        }
        k++;
    }
    if (n->fn == F_SIZEC) {
        if (k == 0) return E200_DEC_NO_DATA;
        *out = num(k - 1); /* the last flow's number */
        return s;
    }
    return E200_DEC_NO_DATA;
}

/* A function of its arguments' values: no calls back into eval_node. */
static NOINLINE e200_dec_status apply_fn(int fn, const e200_dec arg[3], const e200_eq_env *env,
                                         e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec x = arg[0], y = arg[1], z = arg[2], t, u;
    e200_dec_angle a = env->angle;
    switch ((fn_id)fn) {
    case F_ABS: *out = e200_dec_abs(x); break;
    case F_ACOS: STEP(e200_dec_acos(x, a, out)); break;
    case F_ALOG: STEP(e200_dec_alog(x, out)); break;
    case F_ANGLE: STEP(e200_dec_to_polar(x, y, a, &t, out)); break;
    case F_RADIUS: STEP(e200_dec_to_polar(x, y, a, out, &t)); break;
    case F_XCOORD: STEP(e200_dec_to_rect(x, y, a, out, &t)); break;
    case F_YCOORD: STEP(e200_dec_to_rect(x, y, a, &t, out)); break;
    case F_ASIN: STEP(e200_dec_asin(x, a, out)); break;
    case F_ATAN: STEP(e200_dec_atan(x, a, out)); break;
    case F_COMB: STEP(e200_dec_comb(x, y, out)); break;
    case F_PERM: STEP(e200_dec_perm(x, y, out)); break;
    case F_COS: STEP(e200_dec_cos(x, a, out)); break;
    case F_SIN: STEP(e200_dec_sin(x, a, out)); break;
    case F_TAN: STEP(e200_dec_tan(x, a, out)); break;
    case F_DEG: STEP(e200_dec_to_deg(x, out)); break;
    case F_RAD: STEP(e200_dec_to_rad(x, out)); break;
    case F_HMS: STEP(e200_dec_to_hms(x, out)); break;
    case F_HR: STEP(e200_dec_to_hr(x, out)); break;
    case F_EXP: STEP(e200_dec_exp(x, out)); break;
    case F_EXPM1: STEP(e200_dec_expm1(x, out)); break;
    case F_LN: STEP(e200_dec_ln(x, out)); break;
    case F_LNP1: STEP(e200_dec_lnp1(x, out)); break;
    case F_LOG: STEP(e200_dec_log(x, out)); break;
    case F_FACT: STEP(e200_dec_fact(x, out)); break;
    case F_FP: *out = e200_dec_fp(x); break;
    case F_IP: *out = e200_dec_ip(x); break;
    case F_INT: STEP(floor_of(x, out)); break;
    case F_INV: STEP(e200_dec_div(num(1), x, out)); break;
    case F_SQ: STEP(e200_dec_mul(x, x, out)); break;
    case F_SQRT: STEP(e200_dec_sqrt(x, out)); break;
    case F_SGN: *out = num(sgn(x)); break;
    case F_IDIV:
        STEP(e200_dec_div(x, y, &t));
        *out = e200_dec_ip(t);
        break;
    case F_MOD: /* x - y × INT(x / y) */
        STEP(e200_dec_div(x, y, &t));
        STEP(floor_of(t, &t));
        STEP(e200_dec_mul(y, t, &u));
        STEP(e200_dec_sub(x, u, out));
        break;
    case F_MAX: *out = e200_dec_cmp(x, y) >= 0 ? x : y; break;
    case F_MIN: *out = e200_dec_cmp(x, y) <= 0 ? x : y; break;
    case F_PI: *out = e200_dec_pi(); break;
    case F_RAN: *out = env->rand_state ? e200_calc_random_(env->rand_state) : e200_dec_zero; break;
    case F_RND: STEP(round_by(x, y, false, env, out)); break;
    case F_TRN: STEP(round_by(x, y, true, env, out)); break;
    case F_SPFV:
    case F_SPPV:
    case F_USFV:
    case F_USPV: STEP(series(fn, x, y, out)); break;
    case F_DATE: STEP(e200_dec_date_add(x, y, out)); break;
    case F_DDAYS: {
        int basis = e200_dec_cmp(z, num(1)) == 0   ? 0
                    : e200_dec_cmp(z, num(2)) == 0 ? 1
                    : e200_dec_cmp(z, num(3)) == 0 ? 2
                                                   : -1;
        if (basis < 0) return E200_DEC_BAD_INPUT;
        STEP(e200_dec_date_diff(x, y, basis, out));
        break;
    }
    default: return E200_DEC_BAD_INPUT;
    }
    return s;
}

static NOINLINE e200_dec_status eval_fn(const e200_eq *eq, const node *n, e200_dec *vals,
                                        const e200_eq_env *env, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec arg[3] = {e200_dec_zero, e200_dec_zero, e200_dec_zero}, x;
    /* Those that do not take all their arguments as numbers first. */
    switch ((fn_id)n->fn) {
    case F_IF: /* only the branch taken, so that the other may have no value */
        STEP(eval_node(eq, n->k[0], vals, env, &x));
        STEP(eval_node(eq, n->k[e200_dec_is_zero(x) ? 2 : 1], vals, env, out));
        return s;
    case F_S: *out = num(env->solving == n->var ? 1 : 0); return s;
    case F_L:
        STEP(eval_node(eq, n->k[0], vals, env, out));
        vals[n->var] = *out;
        return s;
    case F_SIGMA: return sigma(eq, n, vals, env, out);
    case F_CDATE:
    case F_CTIME: return clock_value(n->fn == F_CDATE, env->now, out);
    case F_FLOW:
    case F_NT:
    case F_SIZEC:
    case F_ITEM:
    case F_SIZES: return list_value(eq, n, vals, env, out);
    case F_TVM_N:
    case F_TVM_I:
    case F_TVM_PV:
    case F_TVM_PMT:
    case F_TVM_FV: return tvm_value(eq, n, vals, env, out);
    default: break;
    }
    for (int j = 0; j < n->n && j < 3; j++) STEP(eval_node(eq, n->k[j], vals, env, &arg[j]));
    return apply_fn(n->fn, arg, env, out);
}

static bool is_run(const node *n)
{
    return n->op == N_ADD || n->op == N_SUB || n->op == N_MUL || n->op == N_DIV;
}

/* A run of + - * /: down its left side in a loop, then back up. */
static NOINLINE e200_dec_status eval_run(const e200_eq *eq, int k, e200_dec *vals,
                                         const e200_eq_env *env, e200_dec *out)
{
    e200_dec_status s = E200_DEC_OK;
    e200_dec x, y;
    int16_t spine[CHAIN];
    int count = 0, bottom = k;
    while (count < CHAIN && is_run(&eq->nodes[bottom])) {
        spine[count++] = (int16_t)bottom;
        bottom = eq->nodes[bottom].k[0];
    }
    STEP(eval_node(eq, bottom, vals, env, &x));
    for (int i = count - 1; i >= 0; i--) {
        const node *m = &eq->nodes[spine[i]];
        STEP(eval_node(eq, m->k[1], vals, env, &y));
        switch ((node_op)m->op) {
        case N_ADD: STEP(e200_dec_add(x, y, &x)); break;
        case N_SUB: STEP(e200_dec_sub(x, y, &x)); break;
        case N_MUL: STEP(e200_dec_mul(x, y, &x)); break;
        default: STEP(e200_dec_div(x, y, &x)); break;
        }
    }
    *out = x;
    return s;
}

/* x ^ y, XOR and the comparisons of two values. */
static NOINLINE e200_dec_status binary(int op, const e200_dec *x, const e200_dec *y, e200_dec *out)
{
    if (op == N_POW) return e200_dec_pow(*x, *y, out);
    if (op == N_XOR) {
        *out = num(e200_dec_is_zero(*x) != e200_dec_is_zero(*y) ? 1 : 0);
        return E200_DEC_OK;
    }
    int c = e200_dec_cmp(*x, *y);
    bool r = op == N_LT   ? c < 0
             : op == N_LE ? c <= 0
             : op == N_GT ? c > 0
             : op == N_GE ? c >= 0
             : op == N_EQ ? c == 0
                          : c != 0;
    *out = num(r ? 1 : 0);
    return E200_DEC_OK;
}

static e200_dec_status eval_node(const e200_eq *eq, int k, e200_dec *vals,
                                 const e200_eq_env *env, e200_dec *out)
{
    const node *n = &eq->nodes[k];
    e200_dec_status s = E200_DEC_OK;
    e200_dec x, y;
    switch ((node_op)n->op) {
    case N_NUM: *out = n->num; return s;
    case N_VAR: *out = vals[n->var]; return s;
    case N_FN: return eval_fn(eq, n, vals, env, out);
    case N_NEG:
        STEP(eval_node(eq, n->k[0], vals, env, &x));
        *out = e200_dec_neg(x);
        return s;
    case N_POW:
    case N_XOR:
    case N_LT:
    case N_LE:
    case N_GT:
    case N_GE:
    case N_EQ:
    case N_NE:
        STEP(eval_node(eq, n->k[0], vals, env, &x));
        STEP(eval_node(eq, n->k[1], vals, env, &y));
        return binary(n->op, &x, &y, out);
    case N_NOT:
        STEP(eval_node(eq, n->k[0], vals, env, &x));
        *out = num(e200_dec_is_zero(x) ? 1 : 0);
        return s;
    case N_AND:
    case N_OR: {
        /* The right side only when it decides. */
        STEP(eval_node(eq, n->k[0], vals, env, &x));
        bool l = !e200_dec_is_zero(x);
        if (n->op == N_AND ? !l : l) {
            *out = num(l ? 1 : 0);
            return s;
        }
        STEP(eval_node(eq, n->k[1], vals, env, &y));
        *out = num(e200_dec_is_zero(y) ? 0 : 1);
        return s;
    }
    default: break;
    }
    return eval_run(eq, k, vals, env, out);
}

e200_dec_status e200_eq_eval(const e200_eq *eq, e200_dec *vals, const e200_eq_env *env,
                             e200_dec *left, e200_dec *right)
{
    e200_dec_status s = E200_DEC_OK;
    STEP(eval_node(eq, eq->left, vals, env, left));
    if (eq->right < 0) *right = e200_dec_zero;
    else STEP(eval_node(eq, eq->right, vals, env, right));
    return s;
}

/* ---- Solving directly ---------------------------------------------------- */

/* Whether the tree under k holds variable `var`; a walk with a stack of
 * its own rather than calls, as a long run of + - * / is deep. */
static bool holds(const e200_eq *eq, int k, int var)
{
    int *todo = malloc((size_t)eq->count * MAX_ARGS * sizeof *todo + sizeof *todo);
    if (!todo) return true; /* then nothing is undone directly */
    int n = 0;
    bool found = false;
    todo[n++] = k;
    while (n > 0 && !found) {
        const node *nd = &eq->nodes[todo[--n]];
        if (nd->op == N_VAR) found = nd->var == var;
        for (int i = 0; i < nd->n; i++) todo[n++] = nd->k[i];
    }
    free(todo);
    return found;
}

static bool ok(e200_dec_status s)
{
    return !e200_dec_failed(s) && s != E200_DEC_OVERFLOW;
}

/* t^(1/b), keeping the sign of t for an odd whole b. */
static bool root_of(e200_dec t, e200_dec b, e200_dec *out)
{
    if (e200_dec_is_zero(b)) return false;
    if (e200_dec_cmp(b, num(2)) == 0) return !t.neg && ok(e200_dec_sqrt(t, out));
    e200_dec inv, half;
    if (!ok(e200_dec_div(num(1), b, &inv))) return false;
    if (!t.neg) return ok(e200_dec_pow(t, inv, out));
    if (!e200_dec_is_zero(e200_dec_fp(b))) return false;
    if (!ok(e200_dec_div(b, num(2), &half)) || e200_dec_is_zero(e200_dec_fp(half))) return false;
    if (!ok(e200_dec_pow(e200_dec_neg(t), inv, out))) return false;
    *out = e200_dec_neg(*out);
    return true;
}

static bool direct(const e200_eq *eq, e200_dec *vals, const e200_eq_env *env, int unknown,
                   e200_dec *out);

bool e200_eq_solve_direct(const e200_eq *eq, const e200_dec *vals, const e200_eq_env *env,
                          int unknown, e200_dec *out)
{
    /* L and SIGMA change values as they go: searched for, not undone. */
    if (!eq || eq->effects || unknown < 0 || unknown >= eq->nvars || eq->uses[unknown] != 1)
        return false;
    e200_dec *w = malloc((size_t)(eq->nvars ? eq->nvars : 1) * sizeof *w);
    if (!w) return false;
    memcpy(w, vals, (size_t)eq->nvars * sizeof *w);
    e200_eq_env e = *env;
    e.solving = unknown;
    bool r = direct(eq, w, &e, unknown, out);
    free(w);
    return r;
}

static bool direct(const e200_eq *eq, e200_dec *vals, const e200_eq_env *env, int unknown,
                   e200_dec *out)
{
    e200_dec t;
    int k;
    if (holds(eq, eq->left, unknown)) {
        k = eq->left;
        if (eq->right < 0) t = e200_dec_zero;
        else if (!ok(eval_node(eq, eq->right, vals, env, &t))) return false;
    } else {
        k = eq->right;
        if (k < 0 || !ok(eval_node(eq, eq->left, vals, env, &t))) return false;
    }
    e200_dec_angle a = env->angle;
    for (;;) {
        const node *n = &eq->nodes[k];
        if (n->op == N_VAR) break;
        if (n->op == N_NEG) {
            t = e200_dec_neg(t);
            k = n->k[0];
            continue;
        }
        if (n->op == N_FN) {
            if (n->n != 1) return false;
            e200_dec r;
            e200_dec_status s;
            switch ((fn_id)n->fn) {
            case F_SQRT:
                if (t.neg) return false;
                s = e200_dec_mul(t, t, &r);
                break;
            case F_SQ:
                if (t.neg) return false;
                s = e200_dec_sqrt(t, &r);
                break;
            case F_EXP: s = e200_dec_ln(t, &r); break;
            case F_LN: s = e200_dec_exp(t, &r); break;
            case F_ALOG: s = e200_dec_log(t, &r); break;
            case F_LOG: s = e200_dec_alog(t, &r); break;
            case F_EXPM1: s = e200_dec_lnp1(t, &r); break;
            case F_LNP1: s = e200_dec_expm1(t, &r); break;
            case F_INV: s = e200_dec_div(num(1), t, &r); break;
            case F_SIN: s = e200_dec_asin(t, a, &r); break;
            case F_COS: s = e200_dec_acos(t, a, &r); break;
            case F_TAN: s = e200_dec_atan(t, a, &r); break;
            case F_ASIN: s = e200_dec_sin(t, a, &r); break;
            case F_ACOS: s = e200_dec_cos(t, a, &r); break;
            case F_ATAN: s = e200_dec_tan(t, a, &r); break;
            case F_DEG: s = e200_dec_to_rad(t, &r); break;
            case F_RAD: s = e200_dec_to_deg(t, &r); break;
            case F_HR: s = e200_dec_to_hms(t, &r); break;
            case F_HMS: s = e200_dec_to_hr(t, &r); break;
            default: return false;
            }
            if (!ok(s)) return false;
            t = r;
            k = n->k[0];
            continue;
        }
        bool in_a = holds(eq, n->k[0], unknown);
        e200_dec o; /* the other side's value */
        if (!ok(eval_node(eq, n->k[in_a ? 1 : 0], vals, env, &o))) return false;
        e200_dec r, l1, l2;
        e200_dec_status s = E200_DEC_OK;
        switch ((node_op)n->op) {
        case N_ADD: s = e200_dec_sub(t, o, &r); break;
        case N_SUB: s = in_a ? e200_dec_add(t, o, &r) : e200_dec_sub(o, t, &r); break;
        case N_MUL: s = e200_dec_div(t, o, &r); break;
        case N_DIV: s = in_a ? e200_dec_mul(t, o, &r) : e200_dec_div(o, t, &r); break;
        default: /* POW */
            if (in_a) {
                if (!root_of(t, o, &r)) return false;
            } else {
                if (!ok(e200_dec_ln(t, &l1)) || !ok(e200_dec_ln(o, &l2))) return false;
                s = e200_dec_div(l1, l2, &r);
            }
            break;
        }
        if (!ok(s)) return false;
        t = r;
        k = n->k[in_a ? 0 : 1];
    }
    /* It must give both sides a value. */
    e200_dec *v = malloc((size_t)(eq->nvars ? eq->nvars : 1) * sizeof *v);
    if (!v) return false;
    memcpy(v, vals, (size_t)eq->nvars * sizeof *v);
    v[unknown] = t;
    e200_dec l, r;
    bool good = !e200_dec_failed(e200_eq_eval(eq, v, env, &l, &r));
    free(v);
    if (good) *out = t;
    return good;
}

/* ---- Searching ------------------------------------------------------------------ */

enum { P_INIT_A, P_INIT_B, P_FIX, P_HUNT, P_BRACKET, P_DONE };

static bool same(e200_dec a, e200_dec b)
{
    return e200_dec_cmp(a, b) == 0;
}

static bool abs_less(e200_dec x, e200_dec y)
{
    return e200_dec_cmp(e200_dec_abs(x), e200_dec_abs(y)) < 0;
}

static e200_dec half(e200_dec a)
{
    e200_dec r;
    e200_dec_div(a, num(2), &r);
    return r;
}

static e200_dec mid(e200_dec a, e200_dec b)
{
    e200_dec s;
    if (e200_dec_add(a, b, &s) != E200_DEC_OK) e200_dec_add(half(a), half(b), &s);
    return half(s);
}

/* No 12-digit number lies between them. */
static bool neighbours(e200_dec a, e200_dec b)
{
    e200_dec m = mid(a, b);
    return same(m, a) || same(m, b);
}

static bool huge(e200_dec a)
{
    return !e200_dec_is_zero(a) && a.exp >= 98;
}

/* Left - Right at x. */
static bool eval_at(e200_solve *s, e200_dec x, e200_dec *f)
{
    s->evals++;
    if (s->fn) return s->fn(s->ctx, x, f);
    s->vals[s->unknown] = x;
    e200_dec l, r;
    if (e200_dec_failed(e200_eq_eval(s->eq, s->vals, &s->env, &l, &r))) return false;
    return !e200_dec_failed(e200_dec_sub(l, r, f));
}

static void finish(e200_solve *s, e200_solve_result r, e200_dec x)
{
    s->result = r;
    s->phase = P_DONE;
    s->answer = r == E200_SOLVE_ROOT || r == E200_SOLVE_EXTREMUM ? x : s->g1;
    if (s->vals) s->vals[s->unknown] = s->answer;
}

/* The secant step from (a, fa) and (b, fb): where their line meets 0. In
 * the hunt a flat line steps on away from a, and no step goes more than
 * 64 times the last. */
static bool secant(e200_dec a, e200_dec fa, e200_dec b, e200_dec fb, bool limit, e200_dec *out)
{
    e200_dec d, df, q, step;
    if (e200_dec_sub(b, a, &d) != E200_DEC_OK || e200_dec_is_zero(d)) return false;
    if (e200_dec_sub(fb, fa, &df) != E200_DEC_OK) return false;
    if (e200_dec_is_zero(df)) {
        if (!limit) return false;
        if (e200_dec_mul(d, num(4), &step) != E200_DEC_OK) return false;
    } else {
        if (e200_dec_failed(e200_dec_div(d, df, &q))) return false;
        if (e200_dec_mul(fb, q, &step) != E200_DEC_OK) return false;
        step = e200_dec_neg(step);
    }
    if (limit) {
        e200_dec most;
        if (e200_dec_mul(e200_dec_abs(d), num(64), &most) == E200_DEC_OK &&
            e200_dec_cmp(e200_dec_abs(step), most) > 0)
            step = step.neg ? e200_dec_neg(most) : most;
    }
    return e200_dec_add(b, step, out) == E200_DEC_OK;
}

/* The lowest (or highest) point of the parabola through three points. */
static bool vertex(e200_dec x0, e200_dec y0, e200_dec x1, e200_dec y1, e200_dec x2, e200_dec y2,
                   e200_dec *out)
{
    e200_dec d0, d2, e0, e2, p, q, r, n, m;
    if (e200_dec_sub(x1, x0, &d0) || e200_dec_sub(x1, x2, &d2) || e200_dec_sub(y1, y2, &e0) ||
        e200_dec_sub(y1, y0, &e2))
        return false;
    /* x1 - ((x1-x0)^2 (y1-y2) - (x1-x2)^2 (y1-y0)) / (2 ((x1-x0)(y1-y2) - (x1-x2)(y1-y0))) */
    if (e200_dec_mul(d0, e0, &p) || e200_dec_mul(d2, e2, &q) || e200_dec_sub(p, q, &m)) return false;
    if (e200_dec_is_zero(m)) return false;
    if (e200_dec_mul(p, d0, &p) || e200_dec_mul(q, d2, &q) || e200_dec_sub(p, q, &n)) return false;
    if (e200_dec_mul(m, num(2), &m) || e200_dec_div(n, m, &r)) return false;
    return e200_dec_sub(x1, r, out) == E200_DEC_OK;
}

static bool between(e200_dec v, e200_dec a, e200_dec b)
{
    return (e200_dec_cmp(v, a) > 0 && e200_dec_cmp(v, b) < 0) ||
           (e200_dec_cmp(v, b) > 0 && e200_dec_cmp(v, a) < 0);
}

static void start_bracket(e200_solve *s, e200_dec a, e200_dec fa, e200_dec b, e200_dec fb)
{
    s->a = a;
    s->fa = fa;
    s->b = b;
    s->fb = fb;
    s->phase = P_BRACKET;
    s->shrink_steps = 0;
    e200_dec_sub(b, a, &s->width);
    s->width = e200_dec_abs(s->width);
}

/* Both guesses have values: on to the hunt or the bracket. */
static void begin(e200_solve *s)
{
    if (sgn(s->fa) == 0) { finish(s, E200_SOLVE_ROOT, s->a); return; }
    if (sgn(s->fb) == 0) { finish(s, E200_SOLVE_ROOT, s->b); return; }
    if (sgn(s->fa) != sgn(s->fb)) { start_bracket(s, s->a, s->fa, s->b, s->fb); return; }
    if (abs_less(s->fa, s->fb)) {
        e200_dec t = s->a, ft = s->fa;
        s->a = s->b;
        s->fa = s->fb;
        s->b = t;
        s->fb = ft;
    }
    s->phase = P_HUNT;
}

/* The numbers next to b (one unit of its 12th digit either way). */
static e200_dec next_to(e200_dec b, int dir)
{
    e200_dec u, r;
    if (e200_dec_is_zero(b)) {
        e200_dec_make(dir < 0, 1, -E200_DEC_EXP_MAX - 11, &r);
        return r;
    }
    e200_dec_make(dir < 0, 1, (long)b.exp - (E200_DEC_DIGITS - 1), &u);
    e200_dec_add(b, u, &r);
    return r;
}

/* The search has closed in on b, where Left - Right is not 0: a root if
 * the sign changes beside it, or when secant steps (rather than a
 * parabola's) brought it there; otherwise the least |Left - Right|. */
static void settle(e200_solve *s)
{
    for (int dir = -1; dir <= 1; dir += 2) {
        e200_dec x = next_to(s->b, dir), fx;
        if (eval_at(s, x, &fx) && sgn(fx) != sgn(s->fb)) {
            finish(s, E200_SOLVE_ROOT, abs_less(fx, s->fb) ? x : s->b);
            return;
        }
    }
    finish(s, s->stall == 0 ? E200_SOLVE_ROOT : E200_SOLVE_EXTREMUM, s->b);
}

/* A point with a value from b toward c, halving the way when there is
 * none; then the same the other way. */
static bool reach(e200_solve *s, e200_dec *c, e200_dec *fc)
{
    e200_dec start = *c;
    for (int way = 0; way < 2; way++) {
        for (int tries = 0; tries <= 40; tries++) {
            if (eval_at(s, *c, fc)) return true;
            e200_dec m = mid(s->b, *c);
            if (same(m, s->b) || same(m, *c)) break;
            *c = m;
        }
        e200_dec d;
        if (e200_dec_sub(s->b, start, &d) != E200_DEC_OK ||
            e200_dec_add(s->b, d, c) != E200_DEC_OK)
            return false;
    }
    return false;
}

static void hunt(e200_solve *s)
{
    e200_dec c, fc;
    bool have, from_vertex = s->have_vertex;
    if (s->have_vertex) {
        c = s->vertex;
        s->have_vertex = false;
        have = true;
    } else {
        have = secant(s->a, s->fa, s->b, s->fb, true, &c);
    }
    if (have && same(c, s->b) && !from_vertex) {
        settle(s); /* the secant has converged */
        return;
    }
    if (!have || same(c, s->b) || same(c, s->a)) {
        if (neighbours(s->a, s->b)) {
            settle(s);
            return;
        }
        c = mid(s->a, s->b);
    }
    bool flat = same(s->fa, s->fb);
    if (!reach(s, &c, &fc)) {
        finish(s, E200_SOLVE_NOT_FOUND, s->b);
        return;
    }
    if (sgn(fc) == 0) { finish(s, E200_SOLVE_ROOT, c); return; }
    if (sgn(fc) != sgn(s->fb)) { start_bracket(s, c, fc, s->b, s->fb); return; }
    if (abs_less(fc, s->fb) || ((flat || !from_vertex) && same(fc, s->fb))) {
        /* Better, or a level stretch to step on along. */
        s->a = s->b;
        s->fa = s->fb;
        s->b = c;
        s->fb = fc;
        s->stall = 0;
    } else {
        /* Worse: near a lowest point of |Left - Right|. Level with the
         * best means the lowest point is found at 12 digits. */
        if (same(fc, s->fb)) { finish(s, E200_SOLVE_EXTREMUM, s->b); return; }
        s->stall++;
        e200_dec v;
        bool vok = vertex(s->a, s->fa, s->b, s->fb, c, fc, &v);
        if (vok && same(v, s->b)) { finish(s, E200_SOLVE_EXTREMUM, s->b); return; }
        e200_dec lo = s->a, hi = s->a;
        if (e200_dec_cmp(s->b, lo) < 0) lo = s->b;
        if (e200_dec_cmp(c, lo) < 0) lo = c;
        if (e200_dec_cmp(s->b, hi) > 0) hi = s->b;
        if (e200_dec_cmp(c, hi) > 0) hi = c;
        s->vertex = vok && between(v, lo, hi) ? v : mid(s->b, c);
        s->have_vertex = true;
        s->a = c;
        s->fa = fc;
    }
    if (huge(s->b) || huge(s->a)) finish(s, E200_SOLVE_NOT_FOUND, s->b);
}

static e200_dec bracket_best(const e200_solve *s)
{
    return abs_less(s->fa, s->fb) ? s->a : s->b;
}

static void bracket(e200_solve *s)
{
    if (neighbours(s->a, s->b)) { finish(s, E200_SOLVE_ROOT, bracket_best(s)); return; }
    e200_dec c;
    bool bisect = s->shrink_steps >= 3;
    if (bisect || !secant(s->a, s->fa, s->b, s->fb, false, &c) || !between(c, s->a, s->b)) {
        c = mid(s->a, s->b);
        bisect = true;
    }
    e200_dec fc;
    if (!eval_at(s, c, &fc)) {
        e200_dec m = mid(s->a, s->b);
        if (same(m, c) || !eval_at(s, m, &fc)) { finish(s, E200_SOLVE_ROOT, bracket_best(s)); return; }
        c = m;
        bisect = true;
    }
    if (sgn(fc) == 0) { finish(s, E200_SOLVE_ROOT, c); return; }
    if (sgn(fc) == sgn(s->fa)) {
        s->a = c;
        s->fa = fc;
    } else {
        s->b = c;
        s->fb = fc;
    }
    e200_dec w;
    e200_dec_sub(s->b, s->a, &w);
    w = e200_dec_abs(w);
    if (bisect || e200_dec_cmp(w, half(s->width)) <= 0) {
        s->width = w;
        s->shrink_steps = 0;
    } else {
        s->shrink_steps++;
    }
}

void e200_solve_start(e200_solve *s, const e200_eq *eq, e200_dec *vals, const e200_eq_env *env,
                      int unknown, e200_dec g1, e200_dec g2)
{
    memset(s, 0, sizeof *s);
    s->eq = eq;
    s->vals = vals;
    s->env = *env;
    s->env.solving = unknown;
    s->unknown = unknown;
    s->g1 = g1;
    if (same(g1, g2)) {
        /* The second guess, a little away from the first. */
        e200_dec k;
        if (e200_dec_is_zero(g1)) {
            e200_dec_parse("0.001", &g2);
        } else {
            e200_dec_parse("1.001", &k);
            e200_dec_mul(g1, k, &g2);
        }
        if (same(g1, g2)) e200_dec_add(g1, num(1), &g2);
    }
    s->g2 = g2;
    s->phase = P_INIT_A;
    s->result = E200_SOLVE_RUNNING;
}

void e200_solve_start_fn(e200_solve *s, bool (*fn)(void *ctx, e200_dec x, e200_dec *f), void *ctx,
                         e200_dec g1, e200_dec g2)
{
    e200_eq_env none = {E200_DEC_DEG, NULL, E200_DEC_FIX, 2, -1, 0, NULL};
    e200_solve_start(s, NULL, NULL, &none, 0, g1, g2);
    s->fn = fn;
    s->ctx = ctx;
}

e200_solve_result e200_solve_run(e200_solve *s, int evals)
{
    int stop = s->evals + evals;
    while (s->phase != P_DONE && s->evals < stop) {
        if (s->evals >= E200_SOLVE_MAX_EVALS) {
            finish(s, E200_SOLVE_NOT_FOUND, s->b);
            break;
        }
        switch (s->phase) {
        case P_INIT_A:
            s->a = s->g1;
            if (!eval_at(s, s->a, &s->fa)) s->bad_is_a = true;
            s->phase = P_INIT_B;
            break;
        case P_INIT_B: {
            s->b = s->g2;
            bool b_ok = eval_at(s, s->b, &s->fb);
            if (s->bad_is_a && !b_ok) {
                finish(s, E200_SOLVE_BAD_GUESSES, s->g1);
            } else if (s->bad_is_a || !b_ok) {
                s->bad_is_a = !b_ok ? false : true;
                s->bad = s->bad_is_a ? s->a : s->b;
                s->good = s->bad_is_a ? s->b : s->a;
                s->fgood = s->bad_is_a ? s->fb : s->fa;
                s->phase = P_FIX;
            } else {
                begin(s);
            }
            break;
        }
        case P_FIX: {
            /* Move the guess with no value toward the other. */
            e200_dec x = mid(s->bad, s->good), fx;
            if (same(x, s->bad) || same(x, s->good) || ++s->fixes > 40) {
                finish(s, E200_SOLVE_BAD_GUESSES, s->g1);
                break;
            }
            if (!eval_at(s, x, &fx)) {
                s->bad = x;
                break;
            }
            s->a = x;
            s->fa = fx;
            s->b = s->good;
            s->fb = s->fgood;
            begin(s);
            break;
        }
        case P_HUNT: hunt(s); break;
        case P_BRACKET: bracket(s); break;
        default: break;
        }
    }
    return s->phase == P_DONE ? s->result : E200_SOLVE_RUNNING;
}

e200_dec e200_solve_best(const e200_solve *s)
{
    switch (s->phase) {
    case P_INIT_A:
    case P_INIT_B: return s->g1;
    case P_FIX: return s->good;
    case P_HUNT: return s->b;
    case P_BRACKET: return bracket_best(s);
    default: return s->answer;
    }
}

void e200_solve_points(const e200_solve *s, e200_dec *x1, int *sign1, e200_dec *x2, int *sign2)
{
    switch (s->phase) {
    case P_INIT_A:
    case P_INIT_B:
        *x1 = s->g1;
        *x2 = s->g2;
        *sign1 = *sign2 = 2;
        break;
    case P_FIX:
        *x1 = s->good;
        *sign1 = sgn(s->fgood);
        *x2 = s->bad;
        *sign2 = 2;
        break;
    default:
        *x1 = s->a;
        *sign1 = sgn(s->fa);
        *x2 = s->b;
        *sign2 = sgn(s->fb);
        break;
    }
}
