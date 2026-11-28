/* Tests for Cash Flows and List Stat: the arithmetic (dec.h's cash flows,
 * stats.h), the lists and their files (lists.h), and both applications in
 * the calculator app. Expected values are the User's Guide's (chapters 15
 * and 17) and HP Calc's in DOSBox. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "e200/calc_app.h"
#include "e200/lists.h"
#include "e200/stats.h"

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

/* Cash flows from "amount:count ..." (count 1 when left out). */
static int flows(const char *text, e200_cflow *f)
{
    char buf[512];
    snprintf(buf, sizeof buf, "%s", text);
    int n = 0;
    for (char *t = strtok(buf, " "); t; t = strtok(NULL, " ")) {
        char *colon = strchr(t, ':');
        if (colon) *colon = '\0';
        f[n].amount = num(t);
        f[n].count = num(colon ? colon + 1 : "1");
        n++;
    }
    return n;
}

/* A value at an annual rate over P/YR. */
static const char *cf(const char *text, const char *pyr, const char *iyr, e200_cflow_value which,
                      int places)
{
    e200_cflow f[32];
    int n = flows(text, f);
    e200_dec per, r;
    e200_dec_div(num(iyr), num(pyr), &per);
    if (e200_dec_failed(e200_dec_cflow(f, n, per, which, &r))) return "fails";
    return fix(r, places);
}

static const char *irr(const char *text, const char *pyr, int places)
{
    e200_cflow f[32];
    int n = flows(text, f);
    e200_dec r;
    e200_dec_status s = e200_dec_irr(f, n, &r);
    if (s == E200_DEC_NO_SOLUTION) return "no solution";
    if (e200_dec_failed(s)) return "fails";
    e200_dec_mul(r, num(pyr), &r);
    return fix(r, places);
}

static void test_cash_flows(void)
{
    /* 15-4: IRR 11.93, and at 10.5% NPV 4,774.63, NUS 1,275.66, NFV
     * 7,865.95; then flow 4 at 1,000, NPV 2,762.43. */
    const char *inv = "-80000 5000 4500 5500 4000 115000";
    CHECK_STR(irr(inv, "1", 2), "11.93");
    CHECK_STR(cf(inv, "1", "10.5", E200_CFLOW_NPV, 2), "4774.63");
    CHECK_STR(cf(inv, "1", "10.5", E200_CFLOW_NUS, 2), "1275.66");
    CHECK_STR(cf(inv, "1", "10.5", E200_CFLOW_NFV, 2), "7865.95");
    CHECK_STR(cf("-80000 5000 4500 5500 1000 115000", "1", "10.5", E200_CFLOW_NPV, 2), "2762.43");
    /* The same at P/YR 12, as HP Calc gave in DOSBox. */
    CHECK_STR(irr(inv, "12", 3), "143.115");
    CHECK_STR(cf(inv, "12", "10.5", E200_CFLOW_NPV, 1), "48698.2");
    CHECK_STR(cf(inv, "12", "10.5", E200_CFLOW_NUS, 2), "9996.79");
    CHECK_STR(cf(inv, "12", "10.5", E200_CFLOW_NFV, 1), "50866.4");
    /* 15-5, grouped: IRR 11.30, NPV at 9% 6,728.63. */
    const char *grouped = "-50000 5000:3 10000:4 0:1 15000:3";
    CHECK_STR(irr(grouped, "1", 2), "11.30");
    CHECK_STR(cf(grouped, "1", "9", E200_CFLOW_NPV, 2), "6728.63");
    /* 15-6, quarterly: 9.72% a year. */
    CHECK_STR(irr("-20000 500:4 1000:4 2000:4 3000:4", "4", 2), "9.72");
    /* 15-7: monthly deposits of 182.30 for four withdrawals. */
    CHECK_STR(cf("0 0:143 15000 0:11 15000 0:11 15000 0:11 15000", "12", "9", E200_CFLOW_NUS, 2),
              "182.30");
    /* No sign change, a count that is not whole, a rate at -100%. */
    CHECK_STR(irr("100 200 300", "1", 2), "no solution");
    CHECK_STR(cf("-100 50:1.5", "1", "5", E200_CFLOW_NPV, 2), "fails");
    CHECK_STR(cf("-100 50", "1", "-100", E200_CFLOW_NPV, 2), "fails");
    /* At 0% NPV is the sum and NUS shares it over the periods. */
    CHECK_STR(cf("-100 50:4", "1", "0", E200_CFLOW_NPV, 2), "100.00");
    CHECK_STR(cf("-100 50:4", "1", "0", E200_CFLOW_NUS, 2), "25.00");
}

static void test_statistics(void)
{
    /* 17-3: Nimrod Archery's phone bills, population deviation 211.37. */
    e200_dec x[6] = {num("340"), num("175"), num("450"), num("780"), num("625"), num("245")}, r;
    CHECK_EQ(e200_stat_mean(x, 6, &r), E200_DEC_OK);
    CHECK_STR(fix(r, 2), "435.83");
    e200_stat_stdev(x, 6, false, &r);
    CHECK_STR(fix(r, 2), "211.37");
    e200_stat_min(x, 6, &r);
    CHECK_STR(all(r), "175");
    e200_stat_median(x, 6, &r);
    CHECK_STR(all(r), "395");
    e200_stat_max(x, 6, &r);
    CHECK_STR(all(r), "780");
    e200_stat_median(x, 5, &r);
    CHECK_STR(all(r), "450");
    /* Weighted, as HP Calc in DOSBox: 469.688, grouped 87.3839 (sample)
     * and 87.3475 (population); sample deviation 143.730. */
    e200_dec a[3] = {num("340"), num("450"), num("625")}, w[3] = {num("175"), num("780"), num("245")};
    e200_stat_stdev(a, 3, true, &r);
    CHECK_STR(fix(r, 3), "143.730");
    e200_stat_wmean(a, w, 3, &r);
    CHECK_STR(all(r), "469.6875");
    e200_stat_gstdev(a, w, 3, true, &r);
    CHECK_STR(fix(r, 4), "87.3839");
    e200_stat_gstdev(a, w, 3, false, &r);
    CHECK_STR(fix(r, 4), "87.3475");
    /* Too few. */
    CHECK_EQ(e200_stat_mean(x, 0, &r), E200_DEC_NO_DATA);
    CHECK_EQ(e200_stat_stdev(x, 1, true, &r), E200_DEC_NO_DATA);
    CHECK_EQ(e200_stat_stdev(x, 1, false, &r), E200_DEC_OK);
    CHECK_STR(e200_dec_message(E200_DEC_NO_DATA), "Insufficient data");

    /* 17-6: the pet store, linear: CORR 0.90, SLOPE 425.88, INTRCPT
     * 376.25, and 7 minutes give 3,357.38. */
    e200_dec px[6] = {num("2"), num("1"), num("3"), num("5"), num("5"), num("4")};
    e200_dec py[6] = {num("1400"), num("920"), num("1100"), num("2265"), num("2890"), num("2200")};
    e200_fit f;
    CHECK_EQ(e200_stat_fit(px, py, 6, E200_FIT_LINEAR, &f), E200_DEC_OK);
    CHECK_STR(fix(f.corr, 6), "0.899531");
    CHECK_STR(all(f.slope), "425.875");
    CHECK_STR(all(f.b), "376.25");
    e200_fit_y(&f, num("7"), &r);
    CHECK_STR(all(r), "3357.375");
    e200_fit_x(&f, num("3357.375"), &r);
    CHECK_STR(all(r), "7");
    /* The other models go back and forth, to a unit or two of the 12th
     * digit. */
    for (int m = E200_FIT_LOG; m <= E200_FIT_POWER; m++) {
        CHECK_EQ(e200_stat_fit(px, py, 6, (e200_fit_model)m, &f), E200_DEC_OK);
        e200_fit_y(&f, num("7"), &r);
        e200_fit_x(&f, r, &r);
        CHECK_STR(fix(r, 9), "7.000000000");
    }
    /* y = 3 e^(0.5 x) exactly, and y = 2 x^3. */
    e200_dec ex[3] = {num("0"), num("2"), num("4")}, ey[3], pw[3] = {num("1"), num("2"), num("4")},
             pz[3] = {num("2"), num("16"), num("128")};
    for (int i = 0; i < 3; i++) {
        e200_dec t;
        e200_dec_mul(ex[i], num("0.5"), &t);
        e200_dec_exp(t, &t);
        e200_dec_mul(t, num("3"), &ey[i]);
    }
    e200_stat_fit(ex, ey, 3, E200_FIT_EXP, &f);
    CHECK_STR(fix(f.slope, 9), "0.500000000");
    CHECK_STR(fix(f.b, 9), "3.000000000");
    CHECK_STR(fix(f.corr, 9), "1.000000000");
    e200_stat_fit(pw, pz, 3, E200_FIT_POWER, &f);
    CHECK_STR(fix(f.slope, 9), "3.000000000");
    CHECK_STR(fix(f.b, 9), "2.000000000");
    /* A logarithm of 0, and every x the same. */
    e200_dec zx[2] = {num("0"), num("1")}, same[2] = {num("2"), num("2")};
    CHECK(e200_dec_failed(e200_stat_fit(zx, zx, 2, E200_FIT_LOG, &f)));
    CHECK_EQ(e200_stat_fit(same, zx, 2, E200_FIT_LINEAR, &f), E200_DEC_NO_DATA);
    /* 17-8's sums. */
    e200_stat_sum_xy(px, py, 6, &r);
    CHECK_STR(all(r), "41595");
    e200_stat_sum_xy(py, py, 6, &r);
    CHECK_STR(all(r), "22338725");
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

static void test_list_files(void)
{
    char path[256], text[512];
    path_in(path, sizeof path, "l/calc/stat.txt");
    e200_list l;
    e200_list_init(&l);
    CHECK(e200_list_load(&l, path)); /* missing: empty */
    CHECK_EQ(l.n, 0);
    CHECK(e200_list_set(&l, 0, 0, num("2")));
    CHECK(e200_list_set(&l, 0, 1, num("1400")));
    CHECK(e200_list_set(&l, 1, 0, num("-1.5")));
    CHECK(e200_list_set(&l, 2, 1, num("7")));
    CHECK(!e200_list_set(&l, 9, 0, num("1"))); /* past the end */
    CHECK(e200_list_save(&l, path));           /* makes its folder */
    read_text(path, text, sizeof text);
    CHECK_STR(text, "2 1.4e3\n-1.5\n- 7\n");
    /* Written by hand: comments, blank lines, a row not understood. */
    write_text(path, "# pet store\n2 1400\n\n1   920  # week 2\nweek 3\n3 1100\n");
    CHECK(e200_list_load(&l, path));
    CHECK_EQ(l.n, 3);
    CHECK_STR(all(l.rows[1].v[1]), "920");
    CHECK_EQ(l.rows[2].has, 3);
    /* Insert, delete, swap, sort (pairs kept, blanks last). */
    CHECK(e200_list_insert(&l, 1));
    CHECK_EQ(l.n, 4);
    CHECK_EQ(l.rows[1].has, 0);
    e200_list_delete(&l, 1);
    e200_list_sort(&l, 0);
    CHECK_STR(all(l.rows[0].v[0]), "1");
    CHECK_STR(all(l.rows[0].v[1]), "920");
    e200_list_sort(&l, 1);
    CHECK_STR(all(l.rows[2].v[1]), "1400");
    e200_list_swap(&l);
    CHECK_STR(all(l.rows[0].v[0]), "920");
    e200_dec col[8];
    CHECK_EQ(e200_list_column(&l, 1, false, col), 3);
    CHECK_STR(all(col[2]), "2");
    /* Read again only when changed. */
    CHECK(e200_list_reload(&l, path));
    CHECK_STR(all(l.rows[0].v[0]), "920"); /* unchanged on disk: kept as it is */
    sleep(1);
    write_text(path, "5\n");
    CHECK(e200_list_reload(&l, path));
    CHECK_EQ(l.n, 1);
    e200_list_free(&l);
}

/* The app, key by key. */
static e200_calc_app app;

static void press(e200_key k, uint32_t ch, unsigned mods)
{
    e200_key_event ev = {k, ch, (uint8_t)mods};
    e200_calc_host_app.key(&app, &ev);
}

/* Typed: digits and '.', 'L' changes the sign, '\n' is Enter. */
static void type(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') press(E200_KEY_ENTER, 0, 0);
        else press(E200_KEY_CHAR, (uint32_t)(unsigned char)*s, 0);
    }
}

static void test_app(void)
{
    e200_display_profile p;
    e200_profile_parse("320x240", &p);
    e200_calc_app_init(&app, &p);
    char cpath[256], spath[256], text[512];
    path_in(cpath, sizeof cpath, "app/calc/cashflow.txt");
    path_in(spath, sizeof spath, "app/calc/stat.txt");
    e200_calc_app_set_list_files(&app, cpath, spath);
    e200_calc *c = &app.calc;

    /* Cash Flows, from Arithmetic's F3: the Guide's 15-4. */
    press(E200_KEY_F3, 0, 0);
    CHECK_EQ(c->screen, E200_CALC_CFLOW);
    type("1");
    press(E200_KEY_F9, 0, 0); /* P/YR */
    type("80000L\n5000\n4500\n5500\n4000\n115000\n");
    CHECK_EQ(app.cflow.n, 6);
    CHECK_EQ(app.list_row, 6);
    read_text(cpath, text, sizeof text);
    CHECK_STR(text, "-8e4 1\n5e3 1\n4.5e3 1\n5.5e3 1\n4e3 1\n1.15e5 1\n");
    press(E200_KEY_F4, 0, 0);
    CHECK_STR(app.note, "IRR%/YR = 11.93");
    type("10.5");
    press(E200_KEY_F8, 0, 0);
    press(E200_KEY_F5, 0, 0);
    CHECK_STR(app.note, "NPV = 4,774.63");
    press(E200_KEY_F6, 0, 0);
    CHECK_STR(app.note, "NUS = 1,275.66");
    press(E200_KEY_F7, 0, 0);
    CHECK_STR(app.note, "NFV = 7,865.95");
    /* Flow 4 to 1,000: Up twice from the empty row at the end. */
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_UP, 0, 0);
    CHECK_EQ(app.list_row, 4);
    type("1000\n");
    press(E200_KEY_F5, 0, 0);
    CHECK_STR(app.note, "NPV = 2,762.43");
    /* A count: Right, 3, Enter; a count of 1.5 is refused. */
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_RIGHT, 0, 0);
    type("1.5\n");
    CHECK_EQ(app.box, E200_CALC_BOX_ERROR);
    press(E200_KEY_ENTER, 0, 0);
    type("3\n");
    CHECK_STR(all(app.cflow.rows[4].v[1]), "3");
    /* P/YR of 0 is refused. */
    type("0");
    press(E200_KEY_F9, 0, 0);
    CHECK_STR(app.box_text, "Invalid P/YR");
    press(E200_KEY_ENTER, 0, 0);
    /* Del clears X, not a row; F3 deletes the highlighted row and F2
     * inserts a blank one. */
    app.list_row = 4;
    press(E200_KEY_DELETE, 0, 0);
    CHECK_EQ(app.cflow.n, 6);
    press(E200_KEY_F3, 0, 0); /* Delete the row with the count of 3 */
    CHECK_EQ(app.cflow.n, 5);
    type("4000");
    press(E200_KEY_F2, 0, 0); /* Insert, then the flow typed */
    press(E200_KEY_ENTER, 0, 0);
    CHECK_STR(all(app.cflow.rows[4].v[0]), "4000");
    /* Plot: NPV against I%YR; Solve on the graph finds the IRR. */
    press(E200_KEY_F10, 0, 0);
    CHECK(c->plot_open);
    c->plot.xmin = num("0");
    c->plot.xmax = num("20");
    press(E200_KEY_F3, 0, 0); /* Auto */
    CHECK(app.graph);
    press(E200_KEY_CHAR, ' ', 0);
    CHECK(strncmp(app.graph_note, "ROOT X=11.93", 12) == 0);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK(!c->plot_open);
    /* Clear Data: the list goes, P/YR is 12 again. */
    press(E200_KEY_MENU, 0, 0);
    type("cd");
    CHECK_EQ(app.mode, E200_CALC_APP_DIALOG);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK_EQ(app.cflow.n, 0);
    CHECK_STR(all(c->cf_pyr), "12");
    read_text(cpath, text, sizeof text);
    CHECK_STR(text, "");

    /* List Stat: the Guide's 17-6 in two columns. */
    press(E200_KEY_CHAR, 'l', E200_MOD_CTRL);
    CHECK_EQ(c->screen, E200_CALC_STAT);
    press(E200_KEY_F4, 0, 0);
    CHECK(c->stat_two);
    type("2\n1400\n1\n920\n3\n1100\n5\n2265\n5\n2890\n4\n2200\n");
    CHECK_EQ(app.stat.n, 6);
    press(E200_KEY_F7, 0, 0); /* SUM of X */
    CHECK_STR(app.note, "SUM = 20.00");
    press(E200_KEY_F8, 0, 0); /* Frcast */
    CHECK_EQ(c->stat_view, E200_STAT_FCAST);
    type("7");
    press(E200_KEY_F2, 0, 0);
    press(E200_KEY_F3, 0, 0);
    CHECK_STR(app.note, "YVALUE = 3,357.38");
    press(E200_KEY_F2, 0, 0); /* back from YVALUE */
    CHECK_STR(app.note, "XVALUE = 7.00");
    press(E200_KEY_F4, 0, 0);
    CHECK_STR(app.note, "CORR = 0.90");
    /* The model box: Exp. */
    press(E200_KEY_F7, 0, 0);
    press(E200_KEY_CHAR, 'e', 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK_EQ(c->stat_model, E200_FIT_EXP);
    press(E200_KEY_F3, 0, 0);
    CHECK_STR(app.note, "YVALUE = 4,177.40");
    /* Sums, Esc back to Forecast and to the list. */
    press(E200_KEY_F8, 0, 0);
    CHECK_EQ(c->stat_view, E200_STAT_SUMS);
    press(E200_KEY_F5, 0, 0);
    CHECK_STR(app.note, "Sum XY = 41,595.00");
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(c->stat_view, E200_STAT_FCAST);
    /* Plot: Auto from the data, as HP Calc's 0.8 to 5.2, 821.5 to
     * 2,988.5. */
    press(E200_KEY_F9, 0, 0);
    CHECK(c->plot_open);
    press(E200_KEY_F3, 0, 0);
    CHECK(app.graph);
    CHECK_STR(all(c->plot.xmin), "0.8");
    CHECK_STR(all(c->plot.xmax), "5.2");
    CHECK_STR(all(c->plot.ymin), "821.5");
    CHECK_STR(all(c->plot.ymax), "2988.5");
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK(!c->plot_open);
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(c->stat_view, E200_STAT_EDIT);
    /* Stats of X, sample then population. */
    press(E200_KEY_F9, 0, 0);
    press(E200_KEY_F3, 0, 0);
    CHECK_STR(app.note, "STDEV = 1.63");
    press(E200_KEY_F9, 0, 0);
    CHECK(c->stat_popul);
    press(E200_KEY_F3, 0, 0);
    CHECK_STR(app.note, "STDEV = 1.49");
    press(E200_KEY_F7, 0, 0);
    CHECK_STR(app.note, "W.MEAN = 3.86");
    press(E200_KEY_F10, 0, 0);
    CHECK_EQ(c->stat_view, E200_STAT_EDIT);
    /* One column: W.MEAN has no key, SwapVar and Sort keep pairs. */
    press(E200_KEY_F5, 0, 0);
    CHECK_STR(all(app.stat.rows[0].v[0]), "1400");
    press(E200_KEY_F6, 0, 0);
    CHECK_STR(all(app.stat.rows[0].v[0]), "920");
    CHECK_STR(all(app.stat.rows[0].v[1]), "1");
    read_text(spath, text, sizeof text);
    CHECK(strncmp(text, "9.2e2 1\n1.1e3 3\n", 16) == 0);

    /* Kept with the calculator. */
    char kpath[256];
    path_in(kpath, sizeof kpath, "calc.txt");
    CHECK(e200_calc_save(c, kpath));
    e200_calc back;
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, kpath));
    CHECK(back.stat_two);
    CHECK(back.stat_popul);
    CHECK_EQ(back.stat_model, E200_FIT_EXP);
    CHECK_STR(all(back.stat_x), "7");
    CHECK_EQ(back.screen, E200_CALC_STAT);
    /* An empty list: HP Calc's box. */
    press(E200_KEY_MENU, 0, 0);
    type("cd");
    press(E200_KEY_CHAR, 'y', 0);
    press(E200_KEY_F9, 0, 0);
    press(E200_KEY_F2, 0, 0);
    CHECK_EQ(app.box, E200_CALC_BOX_ERROR);
    CHECK_STR(app.box_text, "Insufficient data");
}

int main(void)
{
    snprintf(tmpdir, sizeof tmpdir, "/tmp/e200-lists-XXXXXX");
    if (!mkdtemp(tmpdir)) {
        perror("mkdtemp");
        return 1;
    }
    test_cash_flows();
    test_statistics();
    test_list_files();
    test_app();
    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -rf %s", tmpdir);
    if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", tmpdir);
    return check_report("test_lists");
}
