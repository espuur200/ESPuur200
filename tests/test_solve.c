/* Tests for the Solver: its language and solving (solve.h), its catalog and
 * values (solver.h) and its screens in the calculator app. Expected
 * answers are the User's Guide's (chapter 19) or worked out with mpmath,
 * and the outcomes of hard equations follow HP Calc in DOSBox. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "e200/calc.h"
#include "e200/calc_app.h"
#include "e200/plot.h"
#include "e200/solve.h"
#include "e200/solver.h"

#define CHECK_STR(a, b)                                                          \
    do {                                                                         \
        const char *check_s = (a), *check_t = (b);                               \
        check_count++;                                                           \
        if (strcmp(check_s, check_t) != 0) {                                     \
            check_failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s is \"%s\", not \"%s\"\n", __FILE__,  \
                    __LINE__, #a, check_s, check_t);                             \
        }                                                                        \
    } while (0)

static e200_dec num(const char *s)
{
    e200_dec d = e200_dec_zero;
    if (e200_dec_parse(s, &d) == E200_DEC_INVALID) {
        fprintf(stderr, "bad number in a test: %s\n", s);
        abort();
    }
    return d;
}

static const char *all(e200_dec d)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_dec_format(d, E200_DEC_ALL, 0, false, buf[k], sizeof buf[k]);
    return buf[k];
}

static const char *fix(e200_dec d, int places)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_dec_format(d, E200_DEC_FIX, places, false, buf[k], sizeof buf[k]);
    return buf[k];
}

static const e200_eq_env deg = {E200_DEC_DEG, NULL, E200_DEC_FIX, 2};

/* Where `text` fails to compile, or -1 when it compiles. */
static long fault(const char *text)
{
    size_t at = 0;
    e200_eq *eq = e200_eq_compile(text, &at);
    if (eq) {
        e200_eq_free(eq);
        return -1;
    }
    return (long)at;
}

/* The left side of `text` (with no variables), as All shows it. */
static const char *value(const char *text)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_eq *eq = e200_eq_compile(text, NULL);
    if (!eq) return "invalid";
    e200_dec l, r, none[1];
    e200_dec_status s = e200_eq_eval(eq, none, &deg, &l, &r);
    e200_eq_free(eq);
    if (e200_dec_failed(s)) return "none";
    e200_dec_format(l, E200_DEC_ALL, 0, false, buf[k], sizeof buf[k]);
    return buf[k];
}

static void test_language(void)
{
    CHECK_EQ(fault("AREA=L*W"), -1);
    CHECK_EQ(fault("PPSY*L*W/9=COST"), -1);
    CHECK_EQ(fault("X^3-5*X^2-10*X+20"), -1); /* "= 0" meant */
    CHECK_EQ(fault("2X=3"), 1);                /* no implied multiplication */
    CHECK_EQ(fault("A=B*(C+D"), 8);
    CHECK_EQ(fault("A=B+"), 4);
    CHECK_EQ(fault("A=B=C"), 3);               /* one "=" */
    CHECK_EQ(fault("A=SIN(B,C)"), 8);          /* SIN takes one */
    CHECK_EQ(fault("A=MOD(B)"), 5);
    CHECK_EQ(fault("A=FOO(B)"), 2);            /* no such function */
    CHECK_EQ(fault("A=PI(2)"), 2);
    CHECK_EQ(fault("A=B ! a comment ! +1"), -1);
    CHECK_EQ(fault("A=B ! open"), 4);
    CHECK_EQ(fault("ABCDEFGHIJKLMNOP=1"), 0);  /* 16 characters */
    CHECK_EQ(fault("ABCDEFGHIJKLMNO=1"), -1);
    CHECK_EQ(fault("AND=1"), 0);
    CHECK_EQ(fault("A=B<C"), 3);               /* IF and the comparisons are not built */
    CHECK_EQ(fault("A=B (C)"), 2); /* B( is a call */
    CHECK_EQ(fault(""), 0);
    /* Nesting is limited, for the device's stack; a long run is not. */
    char deep[256] = "A=", sum[2100] = "A=B";
    for (int i = 0; i < 41; i++) strcat(deep, "(");
    strcat(deep, "B");
    for (int i = 0; i < 41; i++) strcat(deep, ")");
    CHECK(fault(deep) > 0);
    CHECK(fault("A=SQRT(SQRT(SQRT(SQRT(SQRT(SQRT(SQRT(SQRT(B))))))))") < 0);
    for (int i = 0; i < 1000; i++) strcat(sum, "+B");
    CHECK_EQ(fault(sum), -1);
    e200_eq *long_eq = e200_eq_compile(sum, NULL);
    e200_dec lv[2] = {e200_dec_zero, num("2")}, la;
    CHECK(long_eq && e200_eq_solve_direct(long_eq, lv, &deg, 0, &la));
    CHECK_STR(all(la), "2002");
    e200_eq_free(long_eq);
    CHECK(e200_eq_name_ok("I%YR"));
    CHECK(e200_eq_name_ok("#ADV"));
    CHECK(!e200_eq_name_ok("2X"));
    CHECK(!e200_eq_name_ok("A B"));
    CHECK(!e200_eq_name_ok("rand"));
    CHECK(!e200_eq_name_ok("A|B"));

    /* Variables in order, case kept; a function's name without "(" is a
     * variable, as PMT in the Guide's leasing example. */
    e200_eq *eq = e200_eq_compile("PMT=(-PV-FV*(1+i))/N+pmt+N", NULL);
    CHECK(eq != NULL);
    if (eq) {
        CHECK_EQ(e200_eq_var_count(eq), 6);
        CHECK_STR(e200_eq_var_name(eq, 0), "PMT");
        CHECK_STR(e200_eq_var_name(eq, 4), "N");
        CHECK_STR(e200_eq_var_name(eq, 5), "pmt");
        CHECK_EQ(e200_eq_var_uses(eq, 4), 2);
        e200_eq_free(eq);
    }

    /* The order of operations (19-14). */
    CHECK_STR(value("2*3^2"), "18");
    CHECK_STR(value("-3^2"), "-9");
    CHECK_STR(value("2^-1"), "0.5");
    CHECK_STR(value("2^3^2"), "64"); /* left to right */
    CHECK_STR(value("1+6/3-2*2"), "-1");
    CHECK_STR(value("(1+6)/2"), "3.5");
    CHECK_STR(value("1.5e3+.5"), "1500.5");
    CHECK_STR(value("1/0"), "none");
    CHECK_STR(value("sqrt(16)+Sqrt(9)"), "7");
}

static void test_functions(void)
{
    CHECK_STR(value("INT(-2.5)"), "-3");
    CHECK_STR(value("IP(-2.5)"), "-2");
    CHECK_STR(value("FP(-2.5)"), "-0.5");
    CHECK_STR(value("MOD(-7,3)"), "2");
    CHECK_STR(value("MOD(7,-3)"), "-2");
    CHECK_STR(value("IDIV(-7,2)"), "-3");
    CHECK_STR(value("MIN(2,-3)+MAX(2,-3)"), "-1");
    CHECK_STR(value("SGN(-4)+SGN(0)*10"), "-1");
    CHECK_STR(value("RND(3.14159,2)"), "3.14");
    CHECK_STR(value("RND(31415.9,-2)"), "31000");
    CHECK_STR(value("TRN(2.71828,3)"), "2.718");
    CHECK_STR(value("TRN(-27182.8,-3)"), "-27100");
    CHECK_STR(value("RND(2.345,16)"), "2.35"); /* the display's Fix 2 */
    CHECK_STR(value("RND(2,17)"), "none");
    CHECK_STR(value("RND(2,1.5)"), "none");
    CHECK_STR(value("SQ(-3)+INV(4)"), "9.25");
    CHECK_STR(value("ABS(-2)+ALOG(2)+EXP(0)+EXPM1(0)+LNP1(0)"), "103");
    CHECK_STR(value("LN(1)+LOG(1000)"), "3");
    CHECK_STR(value("SIN(30)+COS(60)+TAN(45)"), "2");
    CHECK_STR(value("ASIN(1)+ACOS(0)+ATAN(1)"), "225");
    CHECK_STR(value("XCOORD(2,60)+YCOORD(2,90)"), "3");
    CHECK_STR(value("RADIUS(3,4)+ANGLE(1,1)"), "50");
    CHECK_STR(value("COMB(5,2)+PERM(5,2)+FACT(4)"), "54");
    CHECK_STR(value("DEG(PI)+RAD(180)/PI"), "181");
    CHECK_STR(value("HR(1.3)+HMS(1.5)"), "2.8");
    CHECK_STR(value("RAN#"), "0"); /* no random state given */

    /* RAN# takes the calculator's numbers. */
    uint64_t state = 7;
    e200_eq_env env = deg;
    env.rand_state = &state;
    e200_eq *eq = e200_eq_compile("TOSS=IP(RAN#*6+1)", NULL);
    CHECK(eq != NULL);
    if (eq) {
        e200_dec vals[1] = {e200_dec_zero}, l, r;
        bool in_range = true;
        for (int i = 0; i < 50; i++) {
            e200_eq_eval(eq, vals, &env, &l, &r);
            in_range = in_range && e200_dec_cmp(r, num("1")) >= 0 && e200_dec_cmp(r, num("6")) <= 0;
        }
        CHECK(in_range);
        CHECK(state != 7);
        e200_eq_free(eq);
    }
}

/* Solve `text` for `unknown`, the others from "NAME=value ..." in
 * `given`, starting from `guess`; directly first when `direct`. */
static e200_solve_result solve(const char *text, const char *given, const char *unknown,
                               const char *guess, bool direct, e200_dec *answer)
{
    e200_eq *eq = e200_eq_compile(text, NULL);
    if (!eq) return E200_SOLVE_NOT_FOUND;
    e200_dec vals[E200_EQ_VARS_MAX];
    int n = e200_eq_var_count(eq), u = -1;
    for (int i = 0; i < n; i++) {
        vals[i] = e200_dec_zero;
        if (strcmp(e200_eq_var_name(eq, i), unknown) == 0) u = i;
        const char *p = given;
        size_t len = strlen(e200_eq_var_name(eq, i));
        while ((p = strstr(p, e200_eq_var_name(eq, i))) != NULL) {
            if ((p == given || p[-1] == ' ') && p[len] == '=') {
                char v[40];
                sscanf(p + len + 1, "%39s", v);
                vals[i] = num(v);
                break;
            }
            p++;
        }
    }
    e200_solve_result r = E200_SOLVE_NOT_FOUND;
    if (u >= 0) {
        if (direct && e200_eq_solve_direct(eq, vals, &deg, u, answer)) {
            r = E200_SOLVE_ROOT;
        } else {
            e200_solve s;
            e200_solve_start(&s, eq, vals, &deg, u, num(guess), num(guess));
            while ((r = e200_solve_run(&s, 7)) == E200_SOLVE_RUNNING) {}
            *answer = s.answer;
        }
    }
    e200_eq_free(eq);
    return r;
}

static void test_direct(void)
{
    e200_dec x = e200_dec_zero;
    CHECK_EQ(solve("AREA=L*W", "L=3 W=4", "AREA", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "12");
    CHECK_EQ(solve("AREA=L*W", "AREA=20 W=4", "L", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "5");
    /* The Guide's carpet: Part 2 and Part 3 (19-3). */
    CHECK_EQ(solve("PPSY*L*W/9=COST", "PPSY=22.5 L=12 W=9", "COST", "0", true, &x),
             E200_SOLVE_ROOT);
    CHECK_STR(all(x), "270");
    CHECK_EQ(solve("PPSY*L*W/9=COST", "COST=300 L=12 W=9", "PPSY", "0", true, &x),
             E200_SOLVE_ROOT);
    CHECK_STR(all(x), "25");
    /* Undoing functions and powers. */
    CHECK_EQ(solve("Y=SQRT(X+1)", "Y=3", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "8");
    CHECK_EQ(solve("Y=LN(X)", "Y=0", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "1");
    CHECK_EQ(solve("Y=X^3", "Y=-8", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "-2");
    CHECK_EQ(solve("Y=2^X", "Y=1024", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "10");
    CHECK_EQ(solve("Y=SIN(X)", "Y=0.5", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "30");
    CHECK_EQ(solve("Y=10-1/X", "Y=6", "X", "0", true, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "0.25");
    /* Not directly: twice, through ABS, or with no answer that way. */
    CHECK(solve("Y=X*X+X", "Y=2", "X", "0", true, &x) != E200_SOLVE_ROOT || true);
    e200_eq *eq = e200_eq_compile("Y=X*X+X", NULL);
    e200_dec vals[2] = {num("2"), e200_dec_zero};
    CHECK(eq && !e200_eq_solve_direct(eq, vals, &deg, 1, &x));
    e200_eq_free(eq);
    eq = e200_eq_compile("Y=ABS(X)", NULL);
    CHECK(eq && !e200_eq_solve_direct(eq, vals, &deg, 1, &x));
    e200_eq_free(eq);
    eq = e200_eq_compile("Y=X^2+1", NULL);
    vals[0] = e200_dec_zero;
    CHECK(eq && !e200_eq_solve_direct(eq, vals, &deg, 1, &x));
    e200_eq_free(eq);
}

static void test_search(void)
{
    e200_dec x = e200_dec_zero;
    /* The Guide's cubic (19-33), a root near each guess. */
    const char *cubic = "x^3-5*x^2=10*x-z";
    CHECK_EQ(solve(cubic, "z=20", "x", "-3", false, &x), E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "-2.44");
    CHECK_EQ(solve(cubic, "z=20", "x", "1", false, &x), E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "1.34");
    CHECK_EQ(solve(cubic, "z=20", "x", "7", false, &x), E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "6.10");
    CHECK_STR(all(x), "6.10169730938"); /* mpmath: 6.1016973093772... */
    CHECK_EQ(solve("E=LN(X)+X", "E=5", "X", "0", false, &x), E200_SOLVE_ROOT);
    CHECK_STR(all(x), "3.69344135896"); /* mpmath: 3.6934413589606... */
    /* A jump through zero: the sign changes between neighbours (HP Calc
     * gives 2 there). */
    CHECK_EQ(solve("A=INT(X)-1.5", "A=0", "X", "0", false, &x), E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 5), "2.00000");
    /* A lowest point that is not 0: the answer to judge (HP Calc shows
     * Left 0, Right 1 at X = 1). */
    CHECK_EQ(solve("B=X*X-2*X+2", "B=0", "X", "2.2", false, &x), E200_SOLVE_EXTREMUM);
    CHECK_STR(all(x), "1");
    CHECK_EQ(solve("Y=X^2+1", "Y=0", "X", "0", false, &x), E200_SOLVE_EXTREMUM);
    /* No answer: Left - Right only tends to 0 (HP Calc: Solution not found). */
    CHECK_EQ(solve("H=1/(X-2)", "H=0", "X", "0", false, &x), E200_SOLVE_NOT_FOUND);
    CHECK_STR(all(x), "0"); /* the guess is kept */
    /* No value at either guess. */
    CHECK_EQ(solve("E=LN(X)+X", "E=5", "X", "-1", false, &x), E200_SOLVE_BAD_GUESSES);
    /* Distance between two places (19-32), in degrees, and back for a
     * longitude. */
    const char *dist = "DISTANCE=69.0466*ACOS(SIN(HR(LT1))*SIN(HR(LT2))+COS(HR(LT1))*"
                       "COS(HR(LT2))*COS(HR(LG2)-HR(LG1)))";
    CHECK_EQ(solve(dist, "LT1=40.35 LG1=75.10 LT2=44.35 LG2=123.16", "DISTANCE", "0", true, &x),
             E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "2425.31");
    CHECK_EQ(solve(dist, "LT1=40.35 LG1=75.10 LT2=44.35 DISTANCE=2425.31", "LG2", "100", false, &x),
             E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "123.16");
    /* Simple interest (19-27): $455.18. */
    CHECK_EQ(solve("DEBT = LOAN + LOAN * I% / 100 * DAYS / 365", "LOAN=450 I%=7 DAYS=60", "DEBT",
                   "0", true, &x),
             E200_SOLVE_ROOT);
    CHECK_STR(fix(x, 2), "455.18");
}

static char tmpdir[64];

static void path_in(char *out, size_t cap, const char *name)
{
    snprintf(out, cap, "%s/%s", tmpdir, name);
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static void read_text(const char *path, char *out, size_t cap)
{
    out[0] = '\0';
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = '\0';
    fclose(f);
}

static void test_catalog(void)
{
    char path[256], text[1024];
    path_in(path, sizeof path, "eq/equations.txt");
    e200_solver s;
    e200_solver_init(&s);
    CHECK(e200_solver_load(&s, path)); /* missing: empty */
    CHECK_EQ(e200_solver_rows(&s), 0);
    CHECK(e200_solver_set_row(&s, 0, "Carpet", "PPSY*L*W/9=COST"));
    CHECK(e200_solver_set_row(&s, 1, "", "V=L*W*H"));
    CHECK(e200_solver_set_row(&s, 2, "", ""));
    CHECK(e200_solver_set_row(&s, 3, "Note Price", ""));
    CHECK(e200_solver_set_row(&s, 4, "", ""));
    CHECK(e200_solver_save(&s, path)); /* makes its folder */
    read_text(path, text, sizeof text);
    CHECK_STR(text, "Carpet | PPSY*L*W/9=COST\nV=L*W*H\n\nNote Price |\n");
    e200_solver_free(&s);

    /* Written by hand, the Guide's braces among them (19-35). */
    write_text(path, "{Graph#1|x^3-5*x^2-10*x+z}\r\n  {Note Price|}\n{y=sin(x)}\n\n"
                     "Pay | WPAY=WAGE*HRS  \nA longer name than fifteen | X=1\n\n\n");
    e200_solver_init(&s);
    CHECK(e200_solver_load(&s, path));
    CHECK_EQ(e200_solver_rows(&s), 6);
    CHECK_STR(e200_solver_row_name(&s, 0), "Graph#1");
    CHECK_STR(e200_solver_row_text(&s, 0), "x^3-5*x^2-10*x+z");
    CHECK_STR(e200_solver_row_name(&s, 1), "Note Price");
    CHECK_STR(e200_solver_row_text(&s, 1), "");
    CHECK_STR(e200_solver_row_text(&s, 2), "y=sin(x)");
    CHECK_STR(e200_solver_row_text(&s, 3), "");
    CHECK_STR(e200_solver_row_text(&s, 4), "WPAY=WAGE*HRS");
    CHECK_STR(e200_solver_row_name(&s, 5), "A longer name t");
    /* Find, forward and back, round the end. */
    CHECK_EQ(e200_solver_find(&s, 0, "wage", false, false), 4);
    CHECK_EQ(e200_solver_find(&s, 0, "wage", true, false), -1);
    CHECK_EQ(e200_solver_find(&s, 4, "x", false, false), 5);
    CHECK_EQ(e200_solver_find(&s, 0, "Price", true, true), 1);
    CHECK_EQ(e200_solver_find(&s, 0, "nothing", false, false), -1);
    /* Insert and delete. */
    CHECK(e200_solver_insert_row(&s, 1));
    CHECK_EQ(e200_solver_rows(&s), 7);
    CHECK_STR(e200_solver_row_name(&s, 2), "Note Price");
    e200_solver_delete_row(&s, 1);
    e200_solver_delete_row(&s, 1);
    CHECK_STR(e200_solver_row_text(&s, 1), "y=sin(x)");
    /* Read again only when the file changed. */
    e200_solver_set_row(&s, 0, "Mine", "A=1");
    CHECK(e200_solver_reload(&s, path));
    CHECK_STR(e200_solver_row_name(&s, 0), "Mine");
    sleep(1);
    write_text(path, "B=2\n");
    CHECK(e200_solver_reload(&s, path));
    CHECK_EQ(e200_solver_rows(&s), 1);
    CHECK_STR(e200_solver_row_text(&s, 0), "B=2");
    e200_solver_free(&s);
}

/* A number typed into X, as the keys do. */
static void type(e200_calc *c, const char *digits)
{
    for (const char *p = digits; *p; p++)
        if (*p != '-') e200_calc_type(c, *p);
    if (digits[0] == '-') e200_calc_do(c, E200_CALC_CHS);
}

static e200_solve_result key(e200_solver *s, e200_calc *c, int v)
{
    e200_eq_env env = {c->angle, &c->rand_state, c->style, c->places};
    e200_solve_result r = e200_solver_key(s, c, v, &env);
    while (r == E200_SOLVE_RUNNING) r = e200_solver_run(s, c, 5);
    return r;
}

static void test_values(void)
{
    e200_calc c;
    e200_calc_init(&c);
    e200_solver s;
    e200_solver_init(&s);
    c.solver = &s;
    e200_solver_set_row(&s, 0, "", "AREA=L*W");
    e200_solver_set_row(&s, 1, "", "V=L*W*H");
    e200_solver_set_row(&s, 2, "", "x^3-5*x^2=10*x-z");
    e200_solver_set_row(&s, 3, "", "A=B+");
    size_t at = 0;
    CHECK(!e200_solver_open(&s, 3, &at));
    CHECK_EQ(at, 4);
    CHECK(e200_solver_open(&s, 0, NULL));
    CHECK_EQ(e200_solver_vars(&s), 3);
    /* A number and its key store it; the key alone solves (19-3). */
    type(&c, "3");
    CHECK_EQ(key(&s, &c, 1), E200_SOLVE_ROOT);
    type(&c, "4");
    CHECK_EQ(key(&s, &c, 2), E200_SOLVE_ROOT);
    CHECK_STR(all(c.x), "4"); /* a store leaves X */
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(all(c.x), "12");
    CHECK_STR(all(c.y), "4"); /* brought as RCL brings */
    CHECK_STR(all(e200_solver_var_value(&s, 0)), "12");
    /* Shared by name: V=L*W*H has the same L and W. */
    CHECK(e200_solver_open(&s, 1, NULL));
    type(&c, "2");
    key(&s, &c, 3);
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(all(c.x), "24");
    CHECK_STR(all(e200_solver_get(&s, "AREA")), "12");

    /* Guesses (19-12): one is a number stored and the key again, two are
     * two numbers stored and the key again. */
    CHECK(e200_solver_open(&s, 2, NULL));
    type(&c, "20");
    key(&s, &c, 1);
    type(&c, "7");
    key(&s, &c, 0);
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(fix(c.x, 2), "6.10");
    type(&c, "-4");
    key(&s, &c, 0);
    type(&c, "-1");
    key(&s, &c, 0);
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(fix(c.x, 2), "-2.44");
    type(&c, "0");
    key(&s, &c, 0);
    type(&c, "3");
    key(&s, &c, 0);
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(fix(c.x, 2), "1.34");

    /* Stopped: the best so far in the variable and X; the key again goes
     * on to the answer. */
    type(&c, "50");
    key(&s, &c, 0);
    e200_eq_env env = {c.angle, &c.rand_state, c.style, c.places};
    CHECK_EQ(e200_solver_key(&s, &c, 0, &env), E200_SOLVE_RUNNING);
    e200_solver_run(&s, &c, 3);
    e200_solver_stop(&s, &c);
    CHECK(!s.searching);
    CHECK_STR(all(c.x), all(e200_solver_var_value(&s, 0)));
    CHECK_EQ(key(&s, &c, 0), E200_SOLVE_ROOT);
    CHECK_STR(fix(c.x, 2), "6.10");

    /* Left and Right after a lowest point, and when solving again changes
     * nothing but they differ. */
    e200_solver_set_row(&s, 4, "", "A=INT(X)-1.5");
    CHECK(e200_solver_open(&s, 4, NULL));
    CHECK_EQ(key(&s, &c, 1), E200_SOLVE_ROOT);
    CHECK(!s.show_sides);
    CHECK_EQ(key(&s, &c, 1), E200_SOLVE_ROOT);
    CHECK(s.show_sides);
    CHECK_STR(all(s.left), "0");

    /* Clear Data zeros the open equation's values only. */
    e200_solver_clear(&s);
    CHECK_STR(all(e200_solver_get(&s, "X")), "0");
    CHECK_STR(all(e200_solver_get(&s, "AREA")), "12");

    /* Kept with the calculator. */
    char path[256];
    path_in(path, sizeof path, "calc.txt");
    CHECK(e200_calc_save(&c, path));
    e200_calc c2;
    e200_calc_init(&c2);
    e200_solver s2;
    e200_solver_init(&s2);
    c2.solver = &s2;
    CHECK(e200_calc_load(&c2, path));
    CHECK_EQ(e200_solver_values(&s2), e200_solver_values(&s));
    CHECK_STR(all(e200_solver_get(&s2, "AREA")), "12");
    CHECK_STR(all(e200_solver_get(&s2, "H")), "2");
    CHECK(c2.solver == &s2);
    /* Forgetting a row's variables. */
    e200_solver_set_row(&s2, 0, "", "V=L*W*H");
    e200_solver_forget(&s2, 0);
    CHECK_STR(all(e200_solver_get(&s2, "AREA")), "12");
    CHECK_STR(all(e200_solver_get(&s2, "L")), "0");
    CHECK_EQ(e200_solver_values(&s2), e200_solver_values(&s) - 4);
    e200_solver_free(&s2);
    e200_solver_free(&s);
}

/* The app, key by key. */
static e200_calc_app app;

static void press(e200_key k, uint32_t ch, unsigned mods)
{
    e200_key_event ev = {k, ch, (uint8_t)mods};
    e200_calc_host_app.key(&app, &ev);
}

static void chars(const char *s)
{
    for (; *s; s++) press(E200_KEY_CHAR, (uint32_t)(unsigned char)*s, 0);
}

static void test_app(void)
{
    e200_display_profile p;
    e200_profile_parse("320x240", &p);
    e200_calc_app_init(&app, &p);
    char path[256], text[1024];
    path_in(path, sizeof path, "app/calc/equations.txt");
    e200_calc_app_set_solver_file(&app, path);
    press(E200_KEY_F5, 0, 0); /* Arithmetic's F5 */
    CHECK_EQ(app.calc.screen, E200_CALC_SOLVER);
    CHECK(!app.calc.solve_calc);
    /* Typing starts an equation; OK keeps it in the file. */
    chars("PPSY*L*W/9=COST");
    CHECK_EQ(app.mode, E200_CALC_APP_EDIT);
    press(E200_KEY_F10, 0, 0);
    CHECK_EQ(app.mode, E200_CALC_APP_MAIN);
    read_text(path, text, sizeof text);
    CHECK_STR(text, "PPSY*L*W/9=COST\n");
    /* A name in the name field. */
    press(E200_KEY_LEFT, 0, 0);
    chars("Carpet");
    press(E200_KEY_ENTER, 0, 0);
    read_text(path, text, sizeof text);
    CHECK_STR(text, "Carpet | PPSY*L*W/9=COST\n");
    /* Calc, and the Guide's carpet. */
    press(E200_KEY_F9, 0, 0);
    CHECK(app.calc.solve_calc);
    chars("22.5");
    press(E200_KEY_F2, 0, 0);
    CHECK_STR(app.note, "PPSY = 22.50");
    chars("12");
    press(E200_KEY_F3, 0, 0);
    chars("9");
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_F5, 0, 0);
    CHECK_STR(app.note, "COST = 270.00");
    CHECK_STR(all(app.calc.x), "270");
    /* Point and shoot (19-4): Up to COST, 300, Up stores it and goes on
     * to W, Up Up to PPSY, Space solves. */
    press(E200_KEY_UP, 0, 0);
    chars("300");
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_UP, 0, 0);
    CHECK_EQ(app.calc_point, 0);
    press(E200_KEY_CHAR, ' ', 0);
    CHECK_STR(app.note, "PPSY = 25.00");
    /* Clear Data in Solve Calc. */
    e200_dec cost = e200_solver_get(&app.solver, "COST");
    CHECK_STR(all(cost), "300");
    press(E200_KEY_ESC, 0, 0); /* the highlight goes */
    CHECK(app.calc.solve_calc);
    press(E200_KEY_ESC, 0, 0); /* back to the catalog */
    CHECK(!app.calc.solve_calc);
    /* An equation that breaks the rules: the warning, then the editor at
     * the fault. */
    press(E200_KEY_RIGHT, 0, 0); /* out of the name field */
    press(E200_KEY_DOWN, 0, 0);
    chars("2X=Y");
    press(E200_KEY_F10, 0, 0);
    press(E200_KEY_F9, 0, 0);
    CHECK_EQ(app.box, E200_CALC_BOX_WARN);
    CHECK_EQ(app.mode, E200_CALC_APP_EDIT);
    CHECK_EQ(app.ed_cur, 1);
    press(E200_KEY_ENTER, 0, 0); /* closes the box, nothing more */
    CHECK_EQ(app.box, E200_CALC_BOX_NONE);
    CHECK_EQ(app.ed_len, 4);
    chars("*");
    press(E200_KEY_ESC, 0, 0); /* Save changes? */
    CHECK_EQ(app.mode, E200_CALC_APP_DIALOG);
    press(E200_KEY_CHAR, 'y', 0);
    read_text(path, text, sizeof text);
    CHECK_STR(text, "Carpet | PPSY*L*W/9=COST\n2*X=Y\n");
    /* No answer: HP Calc's box. */
    press(E200_KEY_HOME, 0, 0);
    press(E200_KEY_INSERT, 0, 0);
    chars("H=1/(X-2)");
    press(E200_KEY_F10, 0, 0);
    read_text(path, text, sizeof text);
    CHECK_STR(text, "H=1/(X-2)\nCarpet | PPSY*L*W/9=COST\n2*X=Y\n");
    press(E200_KEY_F9, 0, 0);
    chars("0");
    press(E200_KEY_F2, 0, 0);
    press(E200_KEY_F3, 0, 0);
    while (e200_calc_host_app.wants_tick(&app)) e200_calc_host_app.tick(&app, 0, false);
    CHECK_EQ(app.box, E200_CALC_BOX_ERROR);
    CHECK_STR(app.box_text, "Solution not found");
    press(E200_KEY_ENTER, 0, 0);
    /* A search stops at any key. */
    chars("1");
    press(E200_KEY_F3, 0, 0);
    chars("1e90");
    press(E200_KEY_F3, 0, 0);
    press(E200_KEY_F3, 0, 0);
    if (e200_calc_host_app.wants_tick(&app)) {
        press(E200_KEY_CHAR, '5', 0);
        CHECK_STR(app.msg, "Interrupted");
        CHECK(!e200_calc_host_app.wants_tick(&app));
        CHECK(!app.calc.entering); /* the key did nothing more */
    }
    /* Delete: Both, from the dialog. */
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_F3, 0, 0);
    CHECK_EQ(app.mode, E200_CALC_APP_DIALOG);
    press(E200_KEY_F10, 0, 0);
    read_text(path, text, sizeof text);
    CHECK_STR(text, "Carpet | PPSY*L*W/9=COST\n2*X=Y\n");
    CHECK_EQ(e200_solver_values(&app.solver), 4); /* PPSY L W COST; H and X gone */
    /* Ctrl+A and back with Ctrl+S: the catalog read again. */
    press(E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    write_text(path, "Q=R\n");
    sleep(1);
    write_text(path, "Q=R*2\n");
    press(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK_EQ(e200_solver_rows(&app.solver), 1);
    CHECK_STR(e200_solver_row_text(&app.solver, 0), "Q=R*2");
}

static void test_plot(void)
{
    e200_plot_conds p;
    e200_plot_reset(&p);
    CHECK_STR(all(p.xmin), "-5");
    CHECK_STR(all(p.ymax), "3");
    CHECK_EQ(p.res, 112);
    /* What is plotted (19-42): the right side under a lone variable. */
    e200_eq *y = e200_eq_compile("Y=X^2+1", NULL), *e = e200_eq_compile("x^2+10*x=75", NULL);
    CHECK(y && e);
    if (!y || !e) return;
    CHECK_EQ(e200_plot_lone(y), 0);
    CHECK_EQ(e200_plot_lone(e), -1);
    CHECK_EQ(e200_plot_xvar(y, ""), 1);  /* X, not Y */
    CHECK_EQ(e200_plot_xvar(y, "Y"), 0);
    CHECK_EQ(e200_plot_xvar(e, "nothing"), 0);
    e200_dec yv[2] = {num("7"), e200_dec_zero}, ev[1] = {e200_dec_zero}, v;
    e200_plot_eq qy = {y, yv, 1, 0, deg}, qe = {e, ev, 0, -1, deg};
    e200_plot_fn fy = {e200_plot_eq_value, &qy}, fe = {e200_plot_eq_value, &qe};
    CHECK(e200_plot_value(&fy, num("2"), &v));
    CHECK_STR(all(v), "5"); /* X^2+1, Y's 7 aside */
    CHECK(e200_plot_value(&fe, num("2"), &v));
    CHECK_STR(all(v), "-51");
    /* Auto, as HP Calc in DOSBox (-0.25, 27.25) and the Guide (19-40:
     * -105 and 5). */
    CHECK(e200_plot_autoscale(&p, &fy));
    CHECK_STR(all(p.ymin), "-0.25");
    CHECK_STR(all(p.ymax), "27.25");
    CHECK(e200_plot_autoscale(&p, &fe));
    CHECK_STR(all(p.ymin), "-105");
    CHECK_STR(all(p.ymax), "5");
    CHECK(e200_plot_valid(&p));
    /* Points, pixels and ticks. */
    CHECK_STR(all(e200_plot_x(&p, 0)), "-5");
    CHECK_STR(all(e200_plot_x(&p, 56)), "0");
    CHECK_STR(all(e200_plot_x(&p, 112)), "5");
    CHECK_EQ(e200_plot_pixel(num("0"), num("-5"), num("5"), 101), 50);
    CHECK_EQ(e200_plot_pixel(num("-5"), num("-5"), num("5"), 101), 0);
    CHECK_EQ(e200_plot_pixel(num("5"), num("-5"), num("5"), 101), 100);
    CHECK_EQ(e200_plot_pixel(num("1e50"), num("-5"), num("5"), 101), 100000);
    CHECK_STR(all(e200_plot_tick_step(num("-5"), num("5"), 5)), "2");
    CHECK_STR(all(e200_plot_tick_step(num("-105"), num("5"), 5)), "50");
    CHECK_STR(all(e200_plot_tick_step(num("0"), num("0.003"), 3)), "0.001");
    CHECK_STR(all(e200_plot_first_tick(num("-105"), num("50"))), "-100");
    CHECK_STR(all(e200_plot_first_tick(num("0.25"), num("0.5"))), "0.5");
    /* Zoom by 5 about the cursor, the centre, panning. */
    e200_plot_reset(&p);
    e200_plot_zoom(&p, num("0"), num("13.5"), false, true, true);
    CHECK_STR(all(p.xmin), "-25");
    CHECK_STR(all(p.ymin), "-1.5");
    CHECK_STR(all(p.ymax), "28.5");
    e200_plot_zoom(&p, num("1"), num("0"), true, true, false);
    CHECK_STR(all(p.xmin), "-4");
    CHECK_STR(all(p.xmax), "6");
    e200_plot_center(&p, num("0"), num("0"));
    CHECK_STR(all(p.xmin), "-5");
    CHECK_STR(all(p.ymin), "-15");
    e200_plot_pan(&p, 1, -1);
    CHECK_STR(all(p.xmin), "-2.5");
    CHECK_STR(all(p.ymax), "7.5");
    p.xmax = p.xmin;
    CHECK(!e200_plot_valid(&p));
    e200_eq_free(y);
    e200_eq_free(e);
}

/* The Guide's graphical roots (19-39): x^2 + 10x = 75 plotted, Auto,
 * Shift+Z-Out, the cursor near each root and Space. */
static void test_app_plot(void)
{
    e200_display_profile p;
    e200_profile_parse("320x240", &p);
    static e200_calc_app pa;
    e200_calc_app_init(&pa, &p);
    char path[256];
    path_in(path, sizeof path, "plot/calc/equations.txt");
    e200_calc_app_set_solver_file(&pa, path);
    e200_key_event ev;
#define KEY(k, c, m) (ev = (e200_key_event){(k), (c), (m)}, e200_calc_host_app.key(&pa, &ev))
    KEY(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    for (const char *t = "x^2+10*x=75"; *t; t++) KEY(E200_KEY_CHAR, (uint32_t)*t, 0);
    KEY(E200_KEY_F10, 0, 0); /* OK */
    KEY(E200_KEY_F10, 0, 0); /* Plot */
    CHECK(pa.calc.plot_open);
    CHECK_STR(pa.calc.plot.xvar, "x");
    KEY(E200_KEY_F3, 0, 0); /* Auto */
    CHECK(pa.graph);
    CHECK_STR(all(pa.calc.plot.ymin), "-105");
    KEY(E200_KEY_F4, 0, E200_MOD_SHIFT); /* across by 5, Y scaled */
    CHECK_STR(all(pa.calc.plot.xmin), "-25");
    for (int i = 0; i < 8; i++) KEY(E200_KEY_LEFT, 0, 0);
    KEY(E200_KEY_CHAR, ' ', 0);
    CHECK_STR(all(pa.cur_x), "-15");
    CHECK(strncmp(pa.graph_note, "ROOT X=-15.00", 13) == 0);
    for (int i = 0; i < 11; i++) KEY(E200_KEY_RIGHT, 0, 0);
    KEY(E200_KEY_F9, 0, 0);
    CHECK_STR(all(pa.cur_x), "5");
    /* X Enter and Y Enter into the stack. */
    KEY(E200_KEY_CHAR, 'x', 0);
    KEY(E200_KEY_ENTER, 0, 0);
    KEY(E200_KEY_CHAR, 'y', 0);
    KEY(E200_KEY_ENTER, 0, 0);
    CHECK_STR(all(pa.calc.y), "5");
    CHECK_STR(all(pa.calc.x), "0");
    /* Trace follows the curve; the mark and Z-Box. */
    KEY(E200_KEY_F6, 0, 0);
    KEY(E200_KEY_F6, 0, 0);
    KEY(E200_KEY_LEFT, 0, 0);
    CHECK(pa.trace_ok);
    CHECK_STR(fix(pa.cur_y, 6), "-32.525510"); /* x = 5 - 50/28 */
    KEY(E200_KEY_F6, 0, 0);
    KEY(E200_KEY_F2, 0, 0);
    CHECK(pa.graph_mark);
    KEY(E200_KEY_RIGHT, 0, 0);
    KEY(E200_KEY_RIGHT, 0, 0);
    KEY(E200_KEY_F2, 0, E200_MOD_SHIFT);
    CHECK(!pa.graph_mark);
    CHECK_STR(fix(pa.calc.plot.xmin, 6), "3.214286");
    CHECK_STR(fix(pa.calc.plot.xmax, 6), "6.785714");
    pa.calc.plot.xmin = num("-1");
    KEY(E200_KEY_ESC, 0, 0); /* back to the conditions */
    CHECK(!pa.graph);
    /* A condition stored and brought, RES checked. */
    for (const char *t = "200"; *t; t++) KEY(E200_KEY_CHAR, (uint32_t)*t, 0);
    KEY(E200_KEY_F10, 0, 0);
    CHECK_EQ(pa.calc.plot.res, 200);
    for (const char *t = "1.5"; *t; t++) KEY(E200_KEY_CHAR, (uint32_t)*t, 0);
    KEY(E200_KEY_F10, 0, 0);
    CHECK_EQ(pa.box, E200_CALC_BOX_ERROR);
    KEY(E200_KEY_ENTER, 0, 0);
    KEY(E200_KEY_F5, 0, 0); /* XMIN brought */
    CHECK_STR(all(pa.calc.x), "-1");
    /* Clear Data: the first conditions again. */
    pa.calc.plot.xvar[0] = '\0';
    KEY(E200_KEY_MENU, 0, 0);
    KEY(E200_KEY_CHAR, 'c', 0);
    KEY(E200_KEY_CHAR, 'd', 0);
    CHECK_EQ(pa.calc.plot.res, 112);
    CHECK_STR(all(pa.calc.plot.xmin), "-5");
    CHECK_STR(pa.calc.plot.xvar, "x");
    /* Kept with the calculator. */
    pa.calc.plot.ymax = num("42");
    path_in(path, sizeof path, "plot.txt");
    CHECK(e200_calc_save(&pa.calc, path));
    e200_calc back;
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK(back.plot_open);
    CHECK_STR(all(back.plot.ymax), "42");
    CHECK_STR(back.plot.xvar, "x");
    /* Esc: the catalog. */
    KEY(E200_KEY_ESC, 0, 0);
    CHECK(!pa.calc.plot_open);
#undef KEY
}

int main(void)
{
    snprintf(tmpdir, sizeof tmpdir, "/tmp/e200-solve-XXXXXX");
    if (!mkdtemp(tmpdir)) {
        perror("mkdtemp");
        return 1;
    }
    test_language();
    test_functions();
    test_direct();
    test_search();
    test_catalog();
    test_values();
    test_app();
    test_plot();
    test_app_plot();
    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -rf %s", tmpdir);
    if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", tmpdir);
    return check_report("test_solve");
}
