/* Tests for the decimal numbers (dec.h) and the RPN calculator (calc.h).
 * The expected results of arithmetic come from Python's decimal module at
 * 12 digits, rounding half up. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/calc.h"
#include "e200/calc_app.h"
#include "e200/conv.h"
#include "e200/dec.h"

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

/* Every digit, without commas. */
static const char *all(e200_dec d)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_dec_format(d, E200_DEC_ALL, 0, false, buf[k], sizeof buf[k]);
    return buf[k];
}

static const char *fmt(e200_dec d, e200_dec_style style, int places)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_dec_format(d, style, places, true, buf[k], sizeof buf[k]);
    return buf[k];
}

typedef e200_dec_status (*binop)(e200_dec, e200_dec, e200_dec *);

static const char *op(binop f, const char *a, const char *b)
{
    e200_dec r = e200_dec_zero;
    f(num(a), num(b), &r);
    return all(r);
}

/* ---- dec.h ------------------------------------------------------------- */

static void test_parse(void)
{
    CHECK_STR(all(num("0")), "0");
    CHECK_STR(all(num("-0")), "0");
    CHECK_STR(all(num("007.50")), "7.5");
    CHECK_STR(all(num(".25")), "0.25");
    CHECK_STR(all(num("1.5e3")), "1500");
    CHECK_STR(all(num("1.5E-3")), "0.0015");
    CHECK_STR(all(num("+12e+2")), "1200");
    /* Past 12 digits: rounded, half away from zero. */
    CHECK_STR(all(num("1234567890125")), "1.23456789013e12");
    CHECK_STR(all(num("-0.12345678901250")), "-0.123456789013");
    CHECK_STR(all(num("123456789012345678901234")), "1.23456789012e23");

    e200_dec d = e200_dec_from_int(7);
    const char *bad[] = {"", ".", "-", "1..2", "1e", "e5", "--1", "1x", " 1", "1e+", "1.2.3"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(e200_dec_parse(bad[i], &d), E200_DEC_INVALID);
        CHECK_STR(all(d), "7");
    }
    CHECK_EQ(e200_dec_parse("1e100", &d), E200_DEC_OVERFLOW);
    CHECK_STR(all(d), "9.99999999999e99");
    CHECK_EQ(e200_dec_parse("-1e999999999", &d), E200_DEC_OVERFLOW);
    CHECK_STR(all(d), "-9.99999999999e99");
    CHECK_EQ(e200_dec_parse("1e-100", &d), E200_DEC_UNDERFLOW);
    CHECK_STR(all(d), "0");
    CHECK_EQ(e200_dec_parse("9.99999999999e99", &d), E200_DEC_OK);
    CHECK_EQ(e200_dec_parse("1e-99", &d), E200_DEC_OK);
    CHECK_EQ(e200_dec_parse("9.999999999995e99", &d), E200_DEC_OVERFLOW);

    CHECK_STR(all(e200_dec_from_int(-1234)), "-1234");
    CHECK_STR(all(e200_dec_from_int(INT64_MIN)), "-9.22337203685e18");
}

static void test_to_string(void)
{
    const char *cases[] = {"0", "1", "-1.5e3", "1.23456789012e-5", "9.99999999999e99",
                           "1e-99", "3e-1", "1.2e1"};
    char out[E200_DEC_TEXT_MAX];
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        e200_dec_to_string(num(cases[i]), out, sizeof out);
        CHECK_STR(out, cases[i]);
    }
    e200_dec_to_string(num("1500"), out, sizeof out);
    CHECK_STR(out, "1.5e3");
    /* A short buffer is cut, never overrun. */
    char small[4] = "xxx";
    e200_dec_to_string(num("-1.5e3"), small, sizeof small);
    CHECK_STR(small, "-1.");
}

static void test_add(void)
{
    CHECK_STR(op(e200_dec_add, "0.1", "0.2"), "0.3");
    CHECK_STR(op(e200_dec_add, "54.69", "28.33"), "83.02");
    CHECK_STR(op(e200_dec_sub, "0.3", "0.1"), "0.2");
    CHECK_STR(op(e200_dec_sub, "5", "5"), "0");
    CHECK_STR(op(e200_dec_add, "-5", "5"), "0");
    CHECK_STR(op(e200_dec_add, "999999999999", "1"), "1e12");
    CHECK_STR(op(e200_dec_add, "999999999999", "0.5"), "1e12");
    CHECK_STR(op(e200_dec_add, "999999999999", "0.4"), "999999999999");
    CHECK_STR(op(e200_dec_add, "1e11", "0.5"), "100000000001");
    CHECK_STR(op(e200_dec_sub, "1", "1e-12"), "0.999999999999");
    CHECK_STR(op(e200_dec_sub, "1", "1e-13"), "1");
    CHECK_STR(op(e200_dec_sub, "1", "6e-13"), "0.999999999999");
    CHECK_STR(op(e200_dec_sub, "1", "5e-13"), "1");
    CHECK_STR(op(e200_dec_sub, "1", "5.0000001e-13"), "0.999999999999");
    CHECK_STR(op(e200_dec_add, "1", "5e-12"), "1.00000000001");
    CHECK_STR(op(e200_dec_add, "-1", "-5e-12"), "-1.00000000001");
    CHECK_STR(op(e200_dec_sub, "100000000000", "99999999999.5"), "0.5");
    CHECK_STR(op(e200_dec_add, "1e90", "1e-90"), "1e90");
    CHECK_STR(op(e200_dec_sub, "1e90", "1e-90"), "1e90");
    CHECK_STR(op(e200_dec_sub, "1e-90", "1e90"), "-1e90");
    CHECK_STR(op(e200_dec_add, "0", "-2.5"), "-2.5");

    e200_dec r;
    CHECK_EQ(e200_dec_add(num("9.99999999999e99"), num("1e88"), &r), E200_DEC_OVERFLOW);
    CHECK_STR(all(r), "9.99999999999e99");
}

static void test_mul_div(void)
{
    CHECK_STR(op(e200_dec_mul, "123456789012", "987654321098"), "1.21932631137e23");
    CHECK_STR(op(e200_dec_mul, "1.00000000001", "0.99999999999"), "1");
    CHECK_STR(op(e200_dec_mul, "123.456", "-0.001"), "-0.123456");
    CHECK_STR(op(e200_dec_mul, "3.5e90", "2e-45"), "7e45");
    CHECK_STR(op(e200_dec_mul, "-4", "-2.5"), "10");
    CHECK_STR(op(e200_dec_mul, "0", "-2.5"), "0");
    CHECK_STR(op(e200_dec_div, "1", "7"), "0.142857142857");
    CHECK_STR(op(e200_dec_div, "2", "3"), "0.666666666667");
    CHECK_STR(op(e200_dec_div, "10", "3"), "3.33333333333");
    CHECK_STR(op(e200_dec_div, "98765.4321", "0.0123"), "8029709.92683");
    CHECK_STR(op(e200_dec_div, "-1", "8"), "-0.125");
    CHECK_STR(op(e200_dec_div, "1", "3e5"), "3.33333333333e-6");

    e200_dec r = num("42");
    CHECK_EQ(e200_dec_div(num("1"), e200_dec_zero, &r), E200_DEC_DIV_ZERO);
    CHECK_STR(all(r), "42");
    CHECK_EQ(e200_dec_mul(num("1e99"), num("-10"), &r), E200_DEC_OVERFLOW);
    CHECK_STR(all(r), "-9.99999999999e99");
    CHECK_EQ(e200_dec_div(num("1e-99"), num("10"), &r), E200_DEC_UNDERFLOW);
    CHECK_STR(all(r), "0");
    CHECK_EQ(e200_dec_mul(num("1e-50"), num("1e-49"), &r), E200_DEC_OK);
    CHECK_STR(all(r), "1e-99");
}

static void test_sqrt(void)
{
    e200_dec r;
    const char *cases[][2] = {
        {"2", "1.41421356237"},  {"10", "3.16227766017"},          {"0.5", "0.707106781187"},
        {"16", "4"},             {"0.09", "0.3"},                  {"1e-10", "0.00001"},
        {"0", "0"},              {"1e-99", "3.16227766017e-50"}, {"9.99999999999e99", "9.99999999999e49"},
        {"144e10", "1200000"},   {"999999999999", "999999.999999"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        CHECK_EQ(e200_dec_sqrt(num(cases[i][0]), &r), E200_DEC_OK);
        CHECK_STR(all(r), cases[i][1]);
    }
    r = num("5");
    CHECK_EQ(e200_dec_sqrt(num("-1"), &r), E200_DEC_INVALID);
    CHECK_STR(all(r), "5");
}

static void test_round_cmp(void)
{
    e200_dec r;
    e200_dec_round_places(num("2.675"), 2, &r);
    CHECK_STR(all(r), "2.68");
    e200_dec_round_places(num("-2.675"), 2, &r);
    CHECK_STR(all(r), "-2.68");
    e200_dec_round_places(num("7.2781"), 2, &r);
    CHECK_STR(all(r), "7.28");
    e200_dec_round_places(num("0.004"), 2, &r);
    CHECK_STR(all(r), "0");
    e200_dec_round_places(num("0.005"), 2, &r);
    CHECK_STR(all(r), "0.01");
    e200_dec_round_places(num("9.995"), 2, &r);
    CHECK_STR(all(r), "10");
    e200_dec_round_places(num("1e-20"), 2, &r);
    CHECK_STR(all(r), "0");
    e200_dec_round_places(num("123456"), 2, &r);
    CHECK_STR(all(r), "123456");
    e200_dec_round_places(num("0.5"), 0, &r);
    CHECK_STR(all(r), "1");

    CHECK_EQ(e200_dec_cmp(num("1"), num("2")), -1);
    CHECK_EQ(e200_dec_cmp(num("-1"), num("-2")), 1);
    CHECK_EQ(e200_dec_cmp(num("-1"), num("0")), -1);
    CHECK_EQ(e200_dec_cmp(num("0"), num("-0")), 0);
    CHECK_EQ(e200_dec_cmp(num("1e5"), num("99999")), 1);
    CHECK_EQ(e200_dec_cmp(num("2.5"), num("2.5")), 0);
    CHECK(e200_dec_is_zero(e200_dec_neg(e200_dec_zero)));
    CHECK_STR(all(e200_dec_neg(e200_dec_zero)), "0");
    CHECK_STR(all(e200_dec_abs(num("-3"))), "3");
}

static void test_format(void)
{
    /* FIX: the 200LX's examples. */
    CHECK_STR(fmt(num("298.12"), E200_DEC_FIX, 2), "298.12");
    CHECK_STR(fmt(num("1623"), E200_DEC_FIX, 2), "1,623.00");
    CHECK_STR(fmt(num("1337.5"), E200_DEC_FIX, 2), "1,337.50");
    CHECK_STR(fmt(num("0"), E200_DEC_FIX, 2), "0.00");
    /* Not zero but too small for the places: its first digit shows, as
     * the 200LX's Calculator does it; past 11 places, SCI. */
    CHECK_STR(fmt(num("0.001"), E200_DEC_FIX, 2), "0.001");
    CHECK_STR(fmt(num("0.0012345"), E200_DEC_FIX, 2), "0.001");
    CHECK_STR(fmt(num("-0.004"), E200_DEC_FIX, 2), "-0.004");
    CHECK_STR(fmt(num("0.00096"), E200_DEC_FIX, 2), "0.0010");
    CHECK_STR(fmt(num("0.4"), E200_DEC_FIX, 0), "0.4");
    CHECK_STR(fmt(num("1e-11"), E200_DEC_FIX, 2), "0.00000000001");
    CHECK_STR(fmt(num("1e-12"), E200_DEC_FIX, 2), "1.00e-12");
    CHECK_STR(fmt(num("1e-20"), E200_DEC_FIX, 2), "1.00e-20");
    CHECK_STR(fmt(num("-0.005"), E200_DEC_FIX, 2), "-0.01");
    CHECK_STR(fmt(num("0.05"), E200_DEC_FIX, 2), "0.05");
    CHECK_STR(fmt(num("2"), E200_DEC_FIX, 4), "2.0000");
    CHECK_STR(fmt(num("0.666666666667"), E200_DEC_FIX, 4), "0.6667");
    /* With no places the point stays, as on the 200LX. */
    CHECK_STR(fmt(num("1234.5"), E200_DEC_FIX, 0), "1,235.");
    CHECK_STR(fmt(num("2.5"), E200_DEC_FIX, 0), "3.");
    CHECK_STR(fmt(num("0"), E200_DEC_FIX, 0), "0.");
    CHECK_STR(fmt(num("-1234567.891"), E200_DEC_FIX, 2), "-1,234,567.89");
    /* At most 12 digits: fewer places, then SCI past 12 whole digits. */
    CHECK_STR(fmt(num("123456789.123456"), E200_DEC_FIX, 11), "123,456,789.123");
    CHECK_STR(fmt(num("123456789012"), E200_DEC_FIX, 2), "123,456,789,012.");
    CHECK_STR(fmt(num("12345678901.25"), E200_DEC_FIX, 2), "12,345,678,901.3");
    CHECK_STR(fmt(num("999999999999.5"), E200_DEC_FIX, 2), "1.00e12");
    CHECK_STR(fmt(num("1e12"), E200_DEC_FIX, 2), "1.00e12");
    CHECK_STR(fmt(num("-1.5e20"), E200_DEC_FIX, 4), "-1.5000e20");
    CHECK_STR(fmt(num("1e-12"), E200_DEC_FIX, 11), "1.00000000000e-12");
    /* The largest number cannot round up past the range. */
    CHECK_STR(fmt(num("9.99999999999e99"), E200_DEC_FIX, 2), "9.99e99");

    CHECK_STR(fmt(num("13246.5798"), E200_DEC_SCI, 3), "1.325e4");
    CHECK_STR(fmt(num("-0.000123"), E200_DEC_SCI, 2), "-1.23e-4");
    CHECK_STR(fmt(num("9.996"), E200_DEC_SCI, 2), "1.00e1");
    CHECK_STR(fmt(num("0"), E200_DEC_SCI, 2), "0.00e0");
    CHECK_STR(fmt(num("5"), E200_DEC_SCI, 0), "5e0");

    CHECK_STR(fmt(num("13246.5789"), E200_DEC_ENG, 3), "13.25e3");
    CHECK_STR(fmt(num("0.00123"), E200_DEC_ENG, 2), "1.23e-3");
    CHECK_STR(fmt(num("0.000123"), E200_DEC_ENG, 2), "123e-6");
    CHECK_STR(fmt(num("123456"), E200_DEC_ENG, 2), "123e3");
    CHECK_STR(fmt(num("123456"), E200_DEC_ENG, 0), "100e3");
    CHECK_STR(fmt(num("-1.5"), E200_DEC_ENG, 3), "-1.500e0");

    CHECK_STR(fmt(num("1234567.5"), E200_DEC_ALL, 0), "1,234,567.5");
    CHECK_STR(fmt(num("0.333333333333"), E200_DEC_ALL, 0), "0.333333333333");
    CHECK_STR(fmt(num("0.0333333333333"), E200_DEC_ALL, 0), "3.33333333333e-2");
    CHECK_STR(fmt(num("0.000123"), E200_DEC_ALL, 0), "0.000123");
    CHECK_STR(fmt(num("-1e12"), E200_DEC_ALL, 0), "-1e12");
    CHECK_STR(fmt(num("-9.99999999999e-99"), E200_DEC_ALL, 0), "-9.99999999999e-99");
}

/* ---- Functions (decmath.c) --------------------------------------------
 * Values from mpmath, rounded to 12 digits; tools/dec_check.py compares
 * many more at random. */

typedef e200_dec_status (*fn1)(e200_dec, e200_dec *);
typedef e200_dec_status (*fna)(e200_dec, e200_dec_angle, e200_dec *);

static const char *f1(fn1 f, const char *a)
{
    e200_dec r = e200_dec_zero;
    if (e200_dec_failed(f(num(a), &r))) return "failed";
    return all(r);
}

static const char *fa(fna f, const char *a, e200_dec_angle mode)
{
    e200_dec r = e200_dec_zero;
    if (e200_dec_failed(f(num(a), mode, &r))) return "failed";
    return all(r);
}

static void test_logs(void)
{
    e200_dec r;
    CHECK_STR(f1(e200_dec_ln, "2"), "0.69314718056");
    CHECK_STR(f1(e200_dec_ln, "1"), "0");
    CHECK_STR(f1(e200_dec_ln, "1e-99"), "-227.955924206");
    CHECK_STR(f1(e200_dec_ln, "9.99999999999e99"), "230.258509299");
    CHECK_STR(f1(e200_dec_log, "1000"), "3");
    CHECK_STR(f1(e200_dec_log, "1e-99"), "-99");
    CHECK_STR(f1(e200_dec_log, "2"), "0.301029995664");
    CHECK_EQ(e200_dec_ln(e200_dec_zero, &r), E200_DEC_LOG_ZERO);
    CHECK_EQ(e200_dec_log(num("-1"), &r), E200_DEC_LOG_NEG);

    CHECK_STR(f1(e200_dec_exp, "1"), "2.71828182846");
    CHECK_STR(f1(e200_dec_exp, "0"), "1");
    CHECK_STR(f1(e200_dec_exp, "230"), "7.72201849998e99");
    CHECK_EQ(e200_dec_exp(num("231"), &r), E200_DEC_OVERFLOW);
    CHECK_STR(all(r), "9.99999999999e99");
    CHECK_EQ(e200_dec_exp(num("-228"), &r), E200_DEC_UNDERFLOW);
    CHECK_STR(all(r), "0");
    CHECK_EQ(e200_dec_exp(num("-1e50"), &r), E200_DEC_UNDERFLOW);

    CHECK_STR(f1(e200_dec_alog, "2.5"), "316.227766017");
    CHECK_STR(f1(e200_dec_alog, "99"), "1e99");
    CHECK_STR(f1(e200_dec_alog, "-99"), "1e-99");
    CHECK_EQ(e200_dec_alog(num("100"), &r), E200_DEC_OVERFLOW);
    CHECK_EQ(e200_dec_alog(num("-100"), &r), E200_DEC_UNDERFLOW);

    /* Small arguments keep their digits. */
    CHECK_STR(f1(e200_dec_lnp1, "1e-20"), "1e-20");
    CHECK_STR(f1(e200_dec_expm1, "1e-20"), "1e-20");
    CHECK_STR(f1(e200_dec_ln, "1.00000000001"), "9.99999999995e-12");
    CHECK_EQ(e200_dec_lnp1(num("-1"), &r), E200_DEC_LOG_ZERO);
}

static void test_pow(void)
{
    e200_dec r;
    CHECK_STR(op(e200_dec_pow, "2", "10"), "1024");
    CHECK_STR(op(e200_dec_pow, "2", "-3"), "0.125");
    CHECK_STR(op(e200_dec_pow, "-2", "3"), "-8");
    CHECK_STR(op(e200_dec_pow, "-2", "4"), "16");
    CHECK_STR(op(e200_dec_pow, "4", "0.5"), "2");
    CHECK_STR(op(e200_dec_pow, "2", "0.5"), "1.41421356237");
    CHECK_STR(op(e200_dec_pow, "1.0001", "10000"), "2.71814592683");
    CHECK_STR(op(e200_dec_pow, "0", "2"), "0");
    CHECK_STR(op(e200_dec_pow, "7", "0"), "1");
    CHECK_STR(op(e200_dec_pow, "-7", "0"), "1");
    CHECK_EQ(e200_dec_pow(e200_dec_zero, e200_dec_zero, &r), E200_DEC_POW_ZERO_ZERO);
    CHECK_EQ(e200_dec_pow(e200_dec_zero, num("-1"), &r), E200_DEC_POW_ZERO_NEG);
    CHECK_EQ(e200_dec_pow(num("-8"), num("0.333333333333"), &r), E200_DEC_POW_NEG_FRAC);
    CHECK_EQ(e200_dec_pow(num("10"), num("100"), &r), E200_DEC_OVERFLOW);
    CHECK_EQ(e200_dec_pow(num("-10"), num("101"), &r), E200_DEC_OVERFLOW);
    CHECK_STR(all(r), "-9.99999999999e99");
    CHECK_EQ(e200_dec_pow(num("10"), num("-100"), &r), E200_DEC_UNDERFLOW);
    CHECK_STR(e200_dec_message(E200_DEC_POW_NEG_FRAC),
              "Can't raise negative number to a noninteger power");
}

static void test_trig(void)
{
    e200_dec r;
    const e200_dec_angle D = E200_DEC_DEG, R = E200_DEC_RAD, G = E200_DEC_GRAD;
    /* Exact in degrees and grads. */
    CHECK_STR(fa(e200_dec_sin, "30", D), "0.5");
    CHECK_STR(fa(e200_dec_sin, "-30", D), "-0.5");
    CHECK_STR(fa(e200_dec_sin, "180", D), "0");
    CHECK_STR(fa(e200_dec_sin, "-720", D), "0");
    CHECK_STR(fa(e200_dec_cos, "90", D), "0");
    CHECK_STR(fa(e200_dec_cos, "60", D), "0.5");
    CHECK_STR(fa(e200_dec_cos, "30", D), "0.866025403784");
    CHECK_STR(fa(e200_dec_tan, "45", D), "1");
    CHECK_STR(fa(e200_dec_tan, "-135", D), "1");
    CHECK_EQ(e200_dec_tan(num("90"), D, &r), E200_DEC_BAD_INPUT);
    CHECK_EQ(e200_dec_tan(num("-270"), D, &r), E200_DEC_BAD_INPUT);
    CHECK_STR(fa(e200_dec_sin, "1e99", D), "-0.984807753012");
    CHECK_STR(fa(e200_dec_sin, "100", G), "1");
    CHECK_STR(fa(e200_dec_cos, "200", G), "-1");
    CHECK_EQ(e200_dec_tan(num("300"), G, &r), E200_DEC_BAD_INPUT);
    /* Radians, reduced with 2/π to 210 digits. */
    CHECK_STR(fa(e200_dec_sin, "1", R), "0.841470984808");
    CHECK_STR(fa(e200_dec_tan, "1", R), "1.55740772465");
    CHECK_STR(fa(e200_dec_sin, "3.14159265359", R), "-2.06761537357e-13");
    CHECK_STR(fa(e200_dec_sin, "1e22", R), "-0.852200849767");
    CHECK_STR(fa(e200_dec_cos, "1e22", R), "0.523214785395");
    CHECK_STR(fa(e200_dec_sin, "1e-50", R), "1e-50");

    CHECK_STR(fa(e200_dec_asin, "1", D), "90");
    CHECK_STR(fa(e200_dec_asin, "0.5", D), "30");
    CHECK_STR(fa(e200_dec_asin, "-1", R), "-1.57079632679");
    CHECK_STR(fa(e200_dec_acos, "-1", D), "180");
    CHECK_STR(fa(e200_dec_acos, "0", G), "100");
    CHECK_STR(fa(e200_dec_acos, "1", R), "0");
    CHECK_STR(fa(e200_dec_acos, "0.5", D), "60");
    CHECK_STR(fa(e200_dec_atan, "1", D), "45");
    CHECK_STR(fa(e200_dec_atan, "0.5", R), "0.463647609001");
    CHECK_STR(fa(e200_dec_atan, "-1e99", D), "-90");
    CHECK_EQ(e200_dec_asin(num("1.00000000001"), D, &r), E200_DEC_BAD_INPUT);
    CHECK_EQ(e200_dec_acos(num("-2"), D, &r), E200_DEC_BAD_INPUT);
    CHECK_STR(e200_dec_message(E200_DEC_BAD_INPUT), "Invalid Input");

    CHECK_STR(all(e200_dec_pi()), "3.14159265359");
    CHECK_STR(f1(e200_dec_to_deg, "3.14159265359"), "180");
    CHECK_STR(f1(e200_dec_to_rad, "180"), "3.14159265359");
    CHECK_STR(f1(e200_dec_to_hr, "1.3"), "1.5");
    CHECK_STR(f1(e200_dec_to_hms, "1.5"), "1.3");
    CHECK_STR(f1(e200_dec_to_hr, "2.453"), "2.75833333333");
    CHECK_STR(f1(e200_dec_to_hms, "-2.75"), "-2.45");

    e200_dec rad, ang, x, y;
    e200_dec_to_polar(num("3"), num("4"), D, &rad, &ang);
    CHECK_STR(all(rad), "5");
    CHECK_STR(all(ang), "53.1301023542");
    e200_dec_to_polar(num("-1"), e200_dec_zero, D, &rad, &ang);
    CHECK_STR(all(ang), "180");
    e200_dec_to_polar(e200_dec_zero, num("-2"), G, &rad, &ang);
    CHECK_STR(all(rad), "2");
    CHECK_STR(all(ang), "-100");
    e200_dec_to_rect(num("2"), num("90"), D, &x, &y);
    CHECK_STR(all(x), "0");
    CHECK_STR(all(y), "2");
    e200_dec_to_rect(num("1"), num("30"), D, &x, &y);
    CHECK_STR(all(x), "0.866025403784");
    CHECK_STR(all(y), "0.5");
}

static void test_whole(void)
{
    e200_dec r;
    CHECK_STR(all(e200_dec_ip(num("-3.7"))), "-3");
    CHECK_STR(all(e200_dec_fp(num("-3.7"))), "-0.7");
    CHECK_STR(all(e200_dec_ip(num("1e-5"))), "0");
    CHECK_STR(all(e200_dec_fp(num("123456789012"))), "0");
    CHECK_STR(f1(e200_dec_fact, "0"), "1");
    CHECK_STR(f1(e200_dec_fact, "5"), "120");
    CHECK_STR(f1(e200_dec_fact, "69"), "1.71122452428e98");
    CHECK_EQ(e200_dec_fact(num("70"), &r), E200_DEC_OVERFLOW);
    CHECK_EQ(e200_dec_fact(num("1e50"), &r), E200_DEC_OVERFLOW);
    CHECK_EQ(e200_dec_fact(num("3.5"), &r), E200_DEC_FACT_BAD);
    CHECK_EQ(e200_dec_fact(num("-1"), &r), E200_DEC_FACT_BAD);
    CHECK_STR(op(e200_dec_comb, "52", "5"), "2598960");
    CHECK_STR(op(e200_dec_comb, "52", "47"), "2598960");
    CHECK_STR(op(e200_dec_perm, "10", "3"), "720");
    CHECK_STR(op(e200_dec_perm, "1e20", "2"), "1e40");
    CHECK_EQ(e200_dec_comb(num("5"), num("6"), &r), E200_DEC_BAD_INPUT);
    CHECK_EQ(e200_dec_perm(num("5"), num("2.5"), &r), E200_DEC_BAD_INPUT);
    CHECK_EQ(e200_dec_comb(num("1000"), num("500"), &r), E200_DEC_OVERFLOW);
}

/* ---- calc.h ------------------------------------------------------------ */

static void type(e200_calc *c, const char *s)
{
    for (; *s; s++) e200_calc_type(c, *s);
}

static const char *x_of(const e200_calc *c)
{
    return all(c->x);
}

static void test_calc_arith(void)
{
    e200_calc c;
    e200_calc_init(&c);
    CHECK_STR(x_of(&c), "0");
    CHECK_EQ(c.style, E200_DEC_FIX);
    CHECK_EQ(c.places, 2);

    /* 54.69 Enter 28.33 + */
    type(&c, "54.69");
    CHECK(c.entering);
    CHECK_STR(c.entry, "54.69");
    CHECK_STR(x_of(&c), "54.69");
    e200_calc_do(&c, E200_CALC_ENTER);
    CHECK_STR(all(c.y), "54.69");
    type(&c, "28.33");
    CHECK_STR(all(c.y), "54.69"); /* replaced X, no push */
    e200_calc_do(&c, E200_CALC_ADD);
    CHECK_STR(x_of(&c), "83.02");
    CHECK_STR(all(c.last_x), "28.33");
    CHECK(!c.entering);

    /* A number after a result pushes: × 6, − 200. */
    type(&c, "6");
    CHECK_STR(all(c.y), "83.02");
    e200_calc_do(&c, E200_CALC_MUL);
    type(&c, "200");
    e200_calc_do(&c, E200_CALC_SUB);
    CHECK_STR(x_of(&c), "298.12");

    /* 4 × 7³ + 5 × 7² + 6, as on the 200LX's page 12-5, without y^x:
     * 7 Enter Enter × 7 × 4 × ... checks the drop keeps T. */
    e200_calc_init(&c);
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ENTER); /* 7 in X, Y, Z and T */
    e200_calc_do(&c, E200_CALC_MUL);   /* 49, T kept as 7 */
    CHECK_STR(all(c.t), "7");
    CHECK_STR(all(c.z), "7");
    e200_calc_do(&c, E200_CALC_MUL); /* 343 */
    CHECK_STR(x_of(&c), "343");
    type(&c, "4");
    e200_calc_do(&c, E200_CALC_MUL); /* 1372 */
    CHECK_STR(x_of(&c), "1372");
    CHECK_STR(all(c.y), "7");
    e200_calc_do(&c, E200_CALC_SWAP); /* 7, 1372 */
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_MUL); /* 49 */
    type(&c, "5");
    e200_calc_do(&c, E200_CALC_MUL); /* 245 */
    e200_calc_do(&c, E200_CALC_ADD); /* 1617 */
    type(&c, "6");
    e200_calc_do(&c, E200_CALC_ADD);
    CHECK_STR(x_of(&c), "1623");

    /* Percent: 27% of 85.3, Y kept. */
    e200_calc_init(&c);
    type(&c, "85.3");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "27");
    e200_calc_do(&c, E200_CALC_PERCENT);
    CHECK_STR(x_of(&c), "23.031");
    CHECK_STR(all(c.y), "85.3");
    CHECK_STR(all(c.last_x), "27");
    /* 1250 + 7%: 1,337.50. */
    e200_calc_init(&c);
    type(&c, "1250");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_PERCENT);
    e200_calc_do(&c, E200_CALC_ADD);
    CHECK_STR(x_of(&c), "1337.5");

    /* One-number operations. */
    e200_calc_init(&c);
    type(&c, "4");
    e200_calc_do(&c, E200_CALC_INVERSE);
    CHECK_STR(x_of(&c), "0.25");
    CHECK_STR(all(c.last_x), "4");
    type(&c, "20");
    CHECK_STR(all(c.y), "0.25");
    e200_calc_do(&c, E200_CALC_SQRT);
    CHECK_STR(x_of(&c), "4.472135955");
    e200_calc_do(&c, E200_CALC_LAST_X);
    CHECK_STR(x_of(&c), "20");
    CHECK_STR(all(c.y), "4.472135955");
}

static void test_calc_errors(void)
{
    e200_calc c;
    e200_calc_init(&c);
    type(&c, "5");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "0");
    CHECK_EQ(e200_calc_do(&c, E200_CALC_DIV), E200_DEC_DIV_ZERO);
    CHECK_STR(x_of(&c), "0");
    CHECK_STR(all(c.y), "5");
    CHECK(!c.entering);
    /* The number typed next pushes the 0 that was kept. */
    type(&c, "2");
    CHECK_STR(all(c.y), "0");
    CHECK_STR(all(c.z), "5");

    e200_calc_init(&c);
    type(&c, "9");
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_EQ(e200_calc_do(&c, E200_CALC_SQRT), E200_DEC_INVALID);
    CHECK_STR(x_of(&c), "-9");
    CHECK_EQ(e200_calc_do(&c, E200_CALC_CLEAR_X), E200_DEC_OK);
    CHECK_EQ(e200_calc_do(&c, E200_CALC_INVERSE), E200_DEC_DIV_ZERO);

    /* Overflow keeps the largest number and says so. */
    e200_calc_init(&c);
    type(&c, "1e99");
    e200_calc_do(&c, E200_CALC_ENTER);
    CHECK_EQ(e200_calc_do(&c, E200_CALC_MUL), E200_DEC_OVERFLOW);
    CHECK_STR(x_of(&c), "9.99999999999e99");
}

static void test_calc_math(void)
{
    e200_calc c;
    e200_calc_init(&c);
    CHECK_EQ(c.angle, E200_DEC_DEG);

    /* 4 × 7³ + 5 × 7² + 6 with y^x (the 200LX's page 12-5). */
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "3");
    CHECK_EQ(e200_calc_do(&c, E200_CALC_POW), E200_DEC_OK);
    CHECK_STR(x_of(&c), "343");
    CHECK_STR(all(c.last_x), "3");
    type(&c, "4");
    e200_calc_do(&c, E200_CALC_MUL);
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_SQUARE);
    CHECK_STR(x_of(&c), "49");
    CHECK_STR(all(c.y), "1372");
    type(&c, "5");
    e200_calc_do(&c, E200_CALC_MUL);
    e200_calc_do(&c, E200_CALC_ADD);
    type(&c, "6");
    e200_calc_do(&c, E200_CALC_ADD);
    CHECK_STR(x_of(&c), "1623");

    /* A failed function changes nothing; T stays through a power. */
    e200_calc_init(&c);
    type(&c, "9");
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "2");
    e200_calc_do(&c, E200_CALC_POW);
    CHECK_STR(x_of(&c), "81");
    CHECK_STR(all(c.y), "9");
    CHECK_STR(all(c.t), "9");
    type(&c, "0");
    CHECK_EQ(e200_calc_do(&c, E200_CALC_LN), E200_DEC_LOG_ZERO);
    CHECK_STR(x_of(&c), "0");
    CHECK_STR(all(c.y), "81");
    CHECK(!c.entering);

    /* The angle mode. */
    e200_calc_init(&c);
    type(&c, "30");
    e200_calc_do(&c, E200_CALC_SIN);
    CHECK_STR(x_of(&c), "0.5");
    CHECK_STR(all(c.last_x), "30");
    e200_calc_do(&c, E200_CALC_ASIN);
    CHECK_STR(x_of(&c), "30");
    c.angle = E200_DEC_RAD;
    e200_calc_do(&c, E200_CALC_PI);
    CHECK_STR(all(c.y), "30"); /* pushed, as RCL */
    e200_calc_do(&c, E200_CALC_TO_DEG);
    CHECK_STR(x_of(&c), "180");
    e200_calc_do(&c, E200_CALC_TO_RAD);
    e200_calc_do(&c, E200_CALC_COS);
    CHECK_STR(x_of(&c), "-1");
    c.angle = E200_DEC_GRAD;
    type(&c, "100");
    e200_calc_do(&c, E200_CALC_TAN); /* a quarter turn */
    CHECK_STR(x_of(&c), "100");
    CHECK_STR(e200_dec_message(E200_DEC_BAD_INPUT), "Invalid Input");

    /* The others on X. */
    e200_calc_init(&c);
    type(&c, "1000");
    e200_calc_do(&c, E200_CALC_LOG);
    CHECK_STR(x_of(&c), "3");
    e200_calc_do(&c, E200_CALC_ALOG);
    CHECK_STR(x_of(&c), "1000");
    e200_calc_do(&c, E200_CALC_LN);
    CHECK_STR(x_of(&c), "6.90775527898");
    e200_calc_do(&c, E200_CALC_EXP); /* of ln 1000 to 12 digits */
    CHECK_STR(x_of(&c), "999.999999998");
    type(&c, "5");
    e200_calc_do(&c, E200_CALC_FACT);
    CHECK_STR(x_of(&c), "120");
    type(&c, "1.3");
    e200_calc_do(&c, E200_CALC_TO_HR);
    CHECK_STR(x_of(&c), "1.5");
    e200_calc_do(&c, E200_CALC_TO_HMS);
    CHECK_STR(x_of(&c), "1.3");
    type(&c, "2.75");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_do(&c, E200_CALC_IP);
    CHECK_STR(x_of(&c), "-2");
    e200_calc_do(&c, E200_CALC_LAST_X);
    e200_calc_do(&c, E200_CALC_FP);
    CHECK_STR(x_of(&c), "-0.75");
    e200_calc_do(&c, E200_CALC_ABS);
    CHECK_STR(x_of(&c), "0.75");

    /* RND as it is shown. */
    e200_calc_init(&c);
    type(&c, "2");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "3");
    e200_calc_do(&c, E200_CALC_DIV);
    e200_calc_do(&c, E200_CALC_RND);
    CHECK_STR(x_of(&c), "0.67"); /* Fix 2 */
    c.style = E200_DEC_SCI;
    c.places = 3;
    e200_calc_do(&c, E200_CALC_LAST_X);
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_MUL);
    e200_calc_do(&c, E200_CALC_RND);
    CHECK_STR(x_of(&c), "4.667"); /* 0.666666666667 × 7 to 4 digits */
    c.style = E200_DEC_ALL;
    type(&c, "0.12345678901");
    e200_calc_do(&c, E200_CALC_RND);
    CHECK_STR(x_of(&c), "0.12345678901");

    /* RAND: numbers in [0, 1) that a seed repeats. */
    e200_calc_init(&c);
    type(&c, "42");
    e200_calc_do(&c, E200_CALC_SEED);
    CHECK_STR(x_of(&c), "42");
    e200_calc_do(&c, E200_CALC_RAND);
    CHECK_STR(all(c.y), "42");
    char first[E200_DEC_TEXT_MAX];
    snprintf(first, sizeof first, "%s", x_of(&c));
    CHECK(c.x.exp < 0 && !c.x.neg);
    e200_calc_do(&c, E200_CALC_RAND);
    CHECK(strcmp(x_of(&c), first) != 0);
    type(&c, "42");
    e200_calc_do(&c, E200_CALC_SEED);
    e200_calc_do(&c, E200_CALC_RAND);
    CHECK_STR(x_of(&c), first);
}

/* ---- HP Calc's business applications (calcapps.c), with the User's
 * Guide's examples ----------------------------------------------------- */

/* Type a number, then do `key` with it fresh. */
#define WITH(c, text, call) (type((c), (text)), (call))

static void test_bus(void)
{
    e200_calc c;
    e200_calc_init(&c);
    WITH(&c, "100", e200_calc_bus_key(&c, E200_BUS_OLD));
    WITH(&c, "110", e200_calc_bus_key(&c, E200_BUS_NEW));
    CHECK_EQ(e200_calc_bus_key(&c, E200_BUS_PCHG), E200_DEC_OK);
    CHECK_STR(x_of(&c), "10");
    CHECK_STR(all(c.y), "110"); /* brought as RCL brings */
    WITH(&c, "20", e200_calc_bus_key(&c, E200_BUS_PCHG));
    e200_calc_bus_key(&c, E200_BUS_NEW);
    CHECK_STR(x_of(&c), "120");
    e200_calc_bus_key(&c, E200_BUS_OLD);
    CHECK_STR(x_of(&c), "100");
    /* Percent of total (the Guide's figures, chapter 13). */
    WITH(&c, "675840", e200_calc_bus_key(&c, E200_BUS_TOTAL));
    WITH(&c, "234576", e200_calc_bus_key(&c, E200_BUS_PART));
    e200_calc_bus_key(&c, E200_BUS_PTOTAL);
    CHECK_STR(x_of(&c), "34.7088068182");
    /* Markup and margin are kept in step. */
    WITH(&c, "49", e200_calc_bus_key(&c, E200_BUS_COST));
    WITH(&c, "78.4", e200_calc_bus_key(&c, E200_BUS_PRICE));
    e200_calc_bus_key(&c, E200_BUS_MARKUP);
    CHECK_STR(x_of(&c), "60");
    CHECK_STR(all(c.bus[E200_BUS_MARGIN]), "37.5");
    WITH(&c, "50", e200_calc_bus_key(&c, E200_BUS_MARGIN));
    CHECK_STR(all(c.bus[E200_BUS_MARKUP]), "100");
    e200_calc_bus_key(&c, E200_BUS_PRICE);
    CHECK_STR(x_of(&c), "98");
    e200_calc_bus_key(&c, E200_BUS_COST);
    CHECK_STR(x_of(&c), "49");
    /* No old value: nothing to divide by, and nothing changes. */
    WITH(&c, "0", e200_calc_bus_key(&c, E200_BUS_OLD));
    CHECK_EQ(e200_calc_bus_key(&c, E200_BUS_PCHG), E200_DEC_DIV_ZERO);
    CHECK_STR(all(c.bus[E200_BUS_PCHG]), "20");
}

static void tvm_store(e200_calc *c, const char *text, e200_tvm_var v)
{
    type(c, text);
    e200_calc_tvm_key(c, v);
}

static void test_tvm(void)
{
    e200_calc c;
    e200_calc_init(&c);
    CHECK_STR(all(c.tvm[0].pyr), "12");
    /* A car loan: 3 years monthly at 10.5% on 8,750. */
    WITH(&c, "3", e200_calc_tvm_years(&c));
    CHECK_STR(all(c.tvm[0].v[E200_TVM_N]), "36");
    tvm_store(&c, "10.5", E200_TVM_I);
    tvm_store(&c, "8750", E200_TVM_PV);
    tvm_store(&c, "0", E200_TVM_FV);
    CHECK_EQ(e200_calc_tvm_key(&c, E200_TVM_PMT), E200_DEC_OK);
    CHECK_STR(x_of(&c), "-284.396380666");
    /* The rate back from the payment, then the other case is empty. */
    e200_calc_tvm_key(&c, E200_TVM_I);
    CHECK_STR(x_of(&c), "10.5");
    e200_calc_tvm_case(&c, 1);
    CHECK_STR(all(c.tvm[1].v[E200_TVM_PV]), "0");
    e200_calc_tvm_case(&c, 0);

    /* A mortgage with a balloon after 4 years. */
    e200_calc_tvm_clear(&c);
    WITH(&c, "25", e200_calc_tvm_years(&c));
    tvm_store(&c, "13.8", E200_TVM_I);
    tvm_store(&c, "75250", E200_TVM_PV);
    tvm_store(&c, "0", E200_TVM_FV);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    CHECK_STR(x_of(&c), "-894.330557971");
    type(&c, "894.33");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    WITH(&c, "4", e200_calc_tvm_years(&c));
    e200_calc_tvm_key(&c, E200_TVM_FV);
    CHECK_STR(x_of(&c), "-73408.8116234");

    /* No rate makes 100 grow to -200 with nothing paid. */
    e200_calc_tvm_clear(&c);
    tvm_store(&c, "10", E200_TVM_N);
    tvm_store(&c, "100", E200_TVM_PV);
    tvm_store(&c, "200", E200_TVM_FV);
    CHECK_EQ(e200_calc_tvm_key(&c, E200_TVM_I), E200_DEC_NO_SOLUTION);
    CHECK_STR(e200_dec_message(E200_DEC_NO_SOLUTION), "No solution");
    /* P/YR: a whole number from 1 to 999. */
    type(&c, "0");
    CHECK_EQ(e200_calc_tvm_pyr(&c, false), E200_DEC_BAD_PYR);
    type(&c, "2.5");
    CHECK_EQ(e200_calc_tvm_pyr(&c, false), E200_DEC_BAD_PYR);
    CHECK_STR(all(c.tvm[0].pyr), "12");

    /* Penny's savings: 5% compounded daily, deposits monthly at the start
     * (the Guide's 14-17): the rate through Interest Rate Conversion. */
    e200_calc_init(&c);
    WITH(&c, "365", e200_calc_tvm_pyr(&c, true));
    WITH(&c, "5", e200_calc_rate_key(&c, E200_RATE_NOM));
    e200_dec r;
    e200_calc_rate_value(&c, E200_RATE_EFF, &r);
    CHECK_STR(all(r), "5.12674964675");
    WITH(&c, "12", e200_calc_tvm_pyr(&c, true));
    CHECK_STR(all(c.tvm[0].v[E200_TVM_I]), "5.01008728512");
    e200_calc_tvm_toggle_begin(&c);
    WITH(&c, "7", e200_calc_tvm_years(&c));
    type(&c, "25");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    tvm_store(&c, "0", E200_TVM_PV);
    e200_calc_tvm_key(&c, E200_TVM_FV);
    CHECK_STR(x_of(&c), "2519.61495818");
    /* A Canadian mortgage: 11.5% compounded twice a year, paid monthly. */
    e200_calc_init(&c);
    WITH(&c, "2", e200_calc_tvm_pyr(&c, true));
    WITH(&c, "11.5", e200_calc_rate_key(&c, E200_RATE_NOM));
    WITH(&c, "12", e200_calc_tvm_pyr(&c, true));
    WITH(&c, "30", e200_calc_tvm_years(&c));
    tvm_store(&c, "300000", E200_TVM_PV);
    tvm_store(&c, "0", E200_TVM_FV);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    CHECK_STR(x_of(&c), "-2910.09024181");
}

static void test_amort(void)
{
    /* A 30-year mortgage of 65,000 at 12.5% (the Guide's 14-10), Fix 2. */
    e200_calc c;
    e200_calc_init(&c);
    WITH(&c, "30", e200_calc_tvm_years(&c));
    tvm_store(&c, "12.5", E200_TVM_I);
    tvm_store(&c, "65000", E200_TVM_PV);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    e200_calc_amort_start(&c);
    CHECK_EQ(e200_calc_amort_go(&c, false), E200_DEC_OK);
    CHECK_STR(all(c.amort.v[E200_AM_INT]), "-8113.16");
    CHECK_STR(all(c.amort.v[E200_AM_PRIN]), "-211.48");
    CHECK_STR(all(c.amort.v[E200_AM_BAL]), "64788.52");
    CHECK_EQ(c.amort.group, 1);
    type(&c, "30");
    e200_calc_amort_go(&c, false);
    CHECK_STR(all(c.amort.v[E200_AM_BAL]), "64129.05");
    CHECK_EQ(c.amort.done, 42);
    CHECK_EQ(c.amort.per_group, 30);
    CHECK_STR(all(c.amort.v[E200_AM_N]), "318");

    /* An adjustable-rate mortgage (14-11): the second year at 8.75%. */
    e200_calc_init(&c);
    WITH(&c, "20", e200_calc_tvm_years(&c));
    tvm_store(&c, "8.25", E200_TVM_I);
    tvm_store(&c, "100000", E200_TVM_PV);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    CHECK_STR(x_of(&c), "-852.065652311");
    e200_calc_amort_start(&c);
    e200_calc_amort_go(&c, false);
    CHECK_STR(all(c.amort.v[E200_AM_BAL]), "97948.74");
    type(&c, "8.75");
    e200_calc_amort_key(&c, E200_AM_I);
    e200_calc_amort_key(&c, E200_AM_PMT);
    CHECK_STR(x_of(&c), "-882.6246975");
    CHECK_STR(all(c.amort.v[E200_AM_N]), "228");
    e200_calc_amort_go(&c, false);
    CHECK_STR(all(c.amort.v[E200_AM_INT]), "-8487.46");

    /* A graduated payment mortgage (14-12): 875 for two years, then the
     * payment that pays it off. */
    e200_calc_init(&c);
    WITH(&c, "15", e200_calc_tvm_years(&c));
    tvm_store(&c, "12.5", E200_TVM_I);
    tvm_store(&c, "95000", E200_TVM_PV);
    type(&c, "875");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_tvm_key(&c, E200_TVM_PMT);
    e200_calc_amort_start(&c);
    type(&c, "24");
    e200_calc_amort_go(&c, false);
    CHECK_STR(all(c.amort.v[E200_AM_BAL]), "98106.01");
    e200_calc_amort_key(&c, E200_AM_PMT);
    CHECK_STR(x_of(&c), "-1275.14863333");
    /* Two more groups of 24 at once, then the adjustment screen's FV'. */
    type(&c, "2");
    e200_calc_amort_go(&c, true);
    CHECK_EQ(c.amort.done, 72);
    CHECK_EQ(c.amort.group, 3);
    e200_calc_adjust_key(&c, E200_AM_FV);
    CHECK(c.x.exp <= 0); /* paid off within rounding */
}

static void test_dates(void)
{
    e200_calc c;
    e200_calc_init(&c);
    e200_calc_date_clear(&c, e200_dec_date_make(2026, 11, 28));
    CHECK_STR(all(c.date[E200_DATE1]), "2026.1128");
    /* The Guide's 18-2: 4 July 1996 is a Thursday; to 23 September 1997
     * is 446 days. */
    WITH(&c, "1996.0704", e200_calc_date_key(&c, E200_DATE1));
    CHECK_EQ(e200_dec_date_weekday(c.date[E200_DATE1]), 4);
    WITH(&c, "1997.0923", e200_calc_date_key(&c, E200_DATE2));
    e200_calc_date_key(&c, E200_DDAYS);
    CHECK_STR(x_of(&c), "446");
    e200_calc_date_key(&c, E200_D360);
    CHECK_STR(x_of(&c), "439");
    e200_calc_date_key(&c, E200_D365);
    CHECK_STR(x_of(&c), "446");
    /* 365/YR around a leap day, as HP Calc counts it (DOSBox, 2026-11-28):
     * February 29th is March 1st. */
    static const struct {
        const char *d1, *d2, *days;
    } leap[] = {
        {"1992.0228", "1992.0229", "1"},
        {"1992.0229", "1992.0301", "0"},
        {"1992.0229", "1993.0612", "468"},
        {"1992.0228", "1992.0301", "1"},
        {"1991.0101", "1993.0101", "730"},
    };
    for (size_t i = 0; i < sizeof leap / sizeof leap[0]; i++) {
        e200_dec d1, d2, n;
        CHECK(!e200_dec_failed(e200_dec_parse(leap[i].d1, &d1)));
        CHECK(!e200_dec_failed(e200_dec_parse(leap[i].d2, &d2)));
        CHECK_EQ(e200_dec_date_diff(d1, d2, 1, &n), E200_DEC_OK);
        CHECK_STR(all(n), leap[i].days);
    }
    /* 90 days after, 180 before. */
    WITH(&c, "90", e200_calc_date_key(&c, E200_DDAYS));
    e200_calc_date_key(&c, E200_DATE2);
    CHECK_STR(x_of(&c), "1996.1002");
    type(&c, "180");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_date_key(&c, E200_DDAYS);
    e200_calc_date_key(&c, E200_DATE2);
    CHECK_STR(x_of(&c), "1996.0106");
    /* Not dates. */
    type(&c, "1997.0231");
    CHECK_EQ(e200_calc_date_key(&c, E200_DATE1), E200_DEC_BAD_DATE);
    type(&c, "1582.1014");
    CHECK_EQ(e200_calc_date_key(&c, E200_DATE1), E200_DEC_BAD_DATE);
    CHECK_STR(all(c.date[E200_DATE1]), "1996.0704");
    CHECK_STR(e200_dec_message(E200_DEC_BAD_DATE), "Invalid date");
    /* TODAY is as typed: DATE2 stores it. */
    e200_calc_date_today(&c, e200_dec_date_make(2026, 11, 28));
    e200_calc_date_key(&c, E200_DATE2);
    CHECK_STR(all(c.date[E200_DATE2]), "2026.1128");
}

/* With Setup's date format day first (D.MMYYYY) or month first
 * (M.DDYYYY), as HP Calc takes dates from the 200LX's Setup. */
static void test_date_orders(void)
{
    e200_calc c;
    e200_calc_init(&c);
    e200_dec_set_date_order(E200_DATE_DMY);
    CHECK_STR(all(e200_dec_date_make(1996, 7, 4)), "4.071996");
    WITH(&c, "4.071996", e200_calc_date_key(&c, E200_DATE1));
    CHECK_EQ(e200_dec_date_weekday(c.date[E200_DATE1]), 4);
    WITH(&c, "23.091997", e200_calc_date_key(&c, E200_DATE2));
    e200_calc_date_key(&c, E200_DDAYS);
    CHECK_STR(x_of(&c), "446");
    WITH(&c, "90", e200_calc_date_key(&c, E200_DDAYS));
    e200_calc_date_key(&c, E200_DATE2);
    CHECK_STR(x_of(&c), "2.101996");
    type(&c, "1996.0704"); /* year first is no date now */
    CHECK_EQ(e200_calc_date_key(&c, E200_DATE1), E200_DEC_BAD_DATE);
    type(&c, "31.021997");
    CHECK_EQ(e200_calc_date_key(&c, E200_DATE1), E200_DEC_BAD_DATE);

    e200_dec_set_date_order(E200_DATE_MDY);
    CHECK_STR(all(e200_dec_date_make(1996, 7, 4)), "7.041996");
    int y, m, d;
    e200_dec x;
    CHECK(!e200_dec_failed(e200_dec_parse("12.311999", &x)));
    CHECK(e200_dec_date_split(x, &y, &m, &d));
    CHECK(y == 1999 && m == 12 && d == 31);
    CHECK(!e200_dec_failed(e200_dec_parse("13.011999", &x)));
    CHECK(!e200_dec_date_split(x, &y, &m, &d));

    e200_dec_set_date_order(E200_DATE_YMD);
    CHECK_STR(all(e200_dec_date_make(1996, 7, 4)), "1996.0704");
}

static void test_calc_typing(void)
{
    e200_calc c;
    e200_calc_init(&c);
    /* A point first is "0."; a second point and a 13th digit are refused. */
    CHECK(e200_calc_type(&c, '.'));
    CHECK_STR(c.entry, "0.");
    CHECK(!e200_calc_type(&c, '.'));
    type(&c, "123456789012");
    CHECK(!e200_calc_type(&c, '3'));
    CHECK_STR(c.entry, "0.12345678901");
    CHECK(!e200_calc_type(&c, 'x'));

    /* An exponent: "1e" with no digit before it, its sign by CHS, at most
     * two digits, as on the 200LX. */
    e200_calc_init(&c);
    type(&c, "e");
    CHECK_STR(c.entry, "1e");
    CHECK_STR(x_of(&c), "1");
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_STR(c.entry, "1e-");
    CHECK_STR(x_of(&c), "1");
    type(&c, "123");
    CHECK_STR(c.entry, "1e-12");
    CHECK_STR(x_of(&c), "0.000000000001");
    CHECK(!e200_calc_type(&c, 'e'));
    CHECK(!e200_calc_type(&c, '.'));
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_STR(c.entry, "1e12");

    /* CHS before the exponent changes the number's sign while typing. */
    e200_calc_init(&c);
    type(&c, "12");
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_STR(c.entry, "-12");
    CHECK(c.entering);
    type(&c, "5");
    CHECK_STR(x_of(&c), "-125");
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_STR(x_of(&c), "125");

    /* Backspace takes characters back, then clears X without a push. */
    e200_calc_init(&c);
    type(&c, "7");
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ADD); /* 14, lift on */
    type(&c, "-");                   /* not a typing character */
    type(&c, "25");
    CHECK_STR(all(c.y), "14");
    e200_calc_do(&c, E200_CALC_CHS);
    e200_calc_backspace(&c);
    CHECK_STR(c.entry, "-2");
    e200_calc_backspace(&c);
    CHECK(!c.entering);
    CHECK_STR(x_of(&c), "0");
    type(&c, "3"); /* replaces the cleared X */
    CHECK_STR(all(c.y), "14");
    e200_calc_do(&c, E200_CALC_ADD);
    CHECK_STR(x_of(&c), "17");
    e200_calc_backspace(&c); /* nothing typed: Clear X */
    CHECK_STR(x_of(&c), "0");
    CHECK(!c.lift);

    /* CHS on a result changes its sign and nothing else. */
    e200_calc_init(&c);
    type(&c, "3");
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_do(&c, E200_CALC_ADD);
    e200_calc_do(&c, E200_CALC_CHS);
    CHECK_STR(x_of(&c), "-6");
    CHECK_STR(all(c.last_x), "3");
    type(&c, "1");
    CHECK_STR(all(c.y), "-6");
}

static void test_calc_stack(void)
{
    e200_calc c;
    e200_calc_init(&c);
    type(&c, "1");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "2");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "3");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "4");
    CHECK_STR(all(c.t), "1");
    type(&c, "");
    e200_calc_do(&c, E200_CALC_ROLL_DOWN);
    CHECK_STR(x_of(&c), "3");
    CHECK_STR(all(c.y), "2");
    CHECK_STR(all(c.z), "1");
    CHECK_STR(all(c.t), "4");
    for (int i = 0; i < 3; i++) e200_calc_do(&c, E200_CALC_ROLL_DOWN);
    CHECK_STR(x_of(&c), "4");
    CHECK_STR(all(c.t), "1");
    e200_calc_do(&c, E200_CALC_SWAP);
    CHECK_STR(x_of(&c), "3");
    CHECK_STR(all(c.y), "4");
    /* A fifth number loses T. */
    type(&c, "5");
    CHECK_STR(all(c.t), "2");
    e200_calc_do(&c, E200_CALC_CLEAR_STACK);
    CHECK_STR(x_of(&c), "0");
    CHECK_STR(all(c.t), "0");
    CHECK_STR(all(c.last_x), "0");
}

static void test_calc_registers(void)
{
    e200_calc c;
    e200_calc_init(&c);
    /* The 200LX's page 12-10: 45.7 STO 3, 2.5 STO × 3, RCL 3. */
    type(&c, "45.7");
    CHECK_EQ(e200_calc_store(&c, 3, 0), E200_DEC_OK);
    CHECK_STR(all(c.reg[3]), "45.7");
    type(&c, "2.5");
    CHECK_STR(all(c.y), "45.7"); /* STO leaves the lift on */
    e200_calc_store(&c, 3, '*');
    CHECK_STR(all(c.reg[3]), "114.25");
    CHECK_STR(x_of(&c), "2.5");
    e200_calc_recall(&c, 3);
    CHECK_STR(x_of(&c), "114.25");
    CHECK_STR(all(c.y), "2.5");

    e200_calc_store(&c, 0, 0);
    type(&c, "4");
    e200_calc_store(&c, 0, '+');
    e200_calc_store(&c, 0, '-');
    e200_calc_store(&c, 0, '-');
    CHECK_STR(all(c.reg[0]), "110.25");
    e200_calc_store(&c, 0, '/');
    CHECK_STR(all(c.reg[0]), "27.5625");
    e200_calc_do(&c, E200_CALC_CLEAR_X);
    CHECK_EQ(e200_calc_store(&c, 0, '/'), E200_DEC_DIV_ZERO);
    CHECK_STR(all(c.reg[0]), "27.5625");
    CHECK_EQ(e200_calc_store(&c, 10, 0), E200_DEC_INVALID);
    CHECK_EQ(e200_calc_recall(&c, -1), E200_DEC_INVALID);

    /* Recall after Enter replaces X, as a typed number does. */
    e200_calc_init(&c);
    c.reg[5] = num("9");
    type(&c, "1");
    e200_calc_do(&c, E200_CALC_ENTER);
    e200_calc_recall(&c, 5);
    CHECK_STR(x_of(&c), "9");
    CHECK_STR(all(c.y), "1");
    CHECK_STR(all(c.z), "0");

    e200_calc_do(&c, E200_CALC_CLEAR_REGS);
    CHECK_STR(all(c.reg[5]), "0");
}

static void test_calc_file(void)
{
    char dir[] = "/tmp/e200calcXXXXXX";
    if (!mkdtemp(dir)) {
        CHECK(false);
        return;
    }
    char path[64];
    snprintf(path, sizeof path, "%s/calc.txt", dir);

    e200_calc c, back;
    e200_calc_init(&c);
    e200_calc_init(&back);
    CHECK(!e200_calc_load(&back, path)); /* nothing kept yet */
    type(&c, "1.5");
    e200_calc_do(&c, E200_CALC_ENTER);
    type(&c, "2");
    e200_calc_do(&c, E200_CALC_CHS);
    type(&c, "e");
    e200_calc_do(&c, E200_CALC_CHS);
    type(&c, "30"); /* still being typed */
    c.reg[9] = num("123456789012");
    c.last_x = num("0.1");
    c.style = E200_DEC_ENG;
    c.places = 4;
    c.angle = E200_DEC_GRAD;
    c.rand_state = 0x0123456789abcdefULL;
    c.var[E200_CALC_RADIUS] = num("-2.5e-7");
    c.screen = E200_CALC_TVM;
    c.math_page = 3;
    c.show_regs = false;
    c.tvm_case = 1;
    c.tvm[1].v[E200_TVM_PMT] = num("-894.33");
    c.tvm[1].begin = true;
    c.tvm[0].pyr = num("365");
    c.bus[E200_BUS_MARGIN] = num("37.5");
    c.date[E200_DATE2] = num("1996.0704");
    CHECK(e200_calc_save(&c, path));
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(all(back.x), "-2e-30");
    CHECK_STR(all(back.y), "1.5");
    CHECK_STR(all(back.reg[9]), "123456789012");
    CHECK_STR(all(back.last_x), "0.1");
    CHECK_EQ(back.style, E200_DEC_ENG);
    CHECK_EQ(back.places, 4);
    CHECK_EQ(back.angle, E200_DEC_GRAD);
    CHECK(back.rand_state == 0x0123456789abcdefULL);
    CHECK_STR(all(back.var[E200_CALC_RADIUS]), "-0.00000025");
    CHECK_EQ(back.screen, E200_CALC_TVM);
    CHECK_EQ(back.tvm_case, 1);
    CHECK_STR(all(back.tvm[1].v[E200_TVM_PMT]), "-894.33");
    CHECK(back.tvm[1].begin && !back.tvm[0].begin);
    CHECK_STR(all(back.tvm[0].pyr), "365");
    CHECK_STR(all(back.tvm[1].pyr), "12");
    CHECK_STR(all(back.bus[E200_BUS_MARGIN]), "37.5");
    CHECK_STR(all(back.date[E200_DATE2]), "1996.0704");
    CHECK_EQ(back.math_page, 3);
    CHECK(!back.show_regs);
    CHECK(back.show_stack);
    CHECK(!back.entering);
    CHECK(back.lift);

    /* Lines not understood are skipped. */
    FILE *f = fopen(path, "w");
    if (f) {
        fputs("x 12\ny oops\nr7 3\nr12 4\nplaces 99\nstyle odd\nnonsense\n", f);
        fclose(f);
    }
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(all(back.x), "12");
    CHECK_STR(all(back.y), "0");
    CHECK_STR(all(back.reg[7]), "3");
    CHECK_EQ(back.places, 2);
    CHECK_EQ(back.style, E200_DEC_FIX);

    /* Dates saved year first come back in the order set since (Setup's
     * date format changed between runs); a file without its order is
     * year first, as files were before it was kept. */
    e200_calc_init(&c);
    c.date[E200_DATE1] = e200_dec_date_make(2026, 11, 28);
    c.date[E200_DATE2] = e200_dec_date_make(1996, 7, 4);
    CHECK(!e200_dec_failed(e200_dec_parse("12", &c.date[E200_DDAYS]))); /* days: kept */
    CHECK(e200_calc_save(&c, path));
    e200_dec_set_date_order(E200_DATE_DMY);
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(all(back.date[E200_DATE1]), "28.112026");
    CHECK_STR(all(back.date[E200_DATE2]), "4.071996");
    CHECK_STR(all(back.date[E200_DDAYS]), "12");
    CHECK(e200_calc_save(&back, path));
    e200_dec_set_date_order(E200_DATE_MDY);
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(all(back.date[E200_DATE1]), "11.282026");
    f = fopen(path, "w");
    if (f) {
        fputs("date1 2026.1128\n", f);
        fclose(f);
    }
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(all(back.date[E200_DATE1]), "11.282026");
    e200_dec_set_date_order(E200_DATE_YMD);

    remove(path);
    rmdir(dir);
}

/* ---- The app's message boxes and register note ---------------------------- */

static void app_keys(e200_calc_app *a, const char *keys)
{
    for (const char *k = keys; *k; k++) {
        e200_key_event ev = {E200_KEY_CHAR, (uint32_t)(unsigned char)*k, 0};
        if (*k == 'E') ev = (e200_key_event){E200_KEY_ENTER, 0, 0};
        if (*k == 'Q') ev = (e200_key_event){E200_KEY_ESC, 0, 0};
        if (*k == 'O') ev = (e200_key_event){E200_KEY_F10, 0, 0};
        e200_calc_host_app.key(a, &ev);
    }
}

static void test_app_boxes(void)
{
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;

    /* An error box waits for Enter, Esc or F10; Enter only closes it. */
    e200_calc_app_init(&a, &p);
    app_keys(&a, "5E0/");
    CHECK_EQ(a.box, E200_CALC_BOX_ERROR);
    CHECK_STR(a.box_text, "Can't divide by 0");
    app_keys(&a, "7+");
    CHECK_EQ(a.box, E200_CALC_BOX_ERROR);
    CHECK_STR(all(a.calc.x), "0");
    app_keys(&a, "E");
    CHECK_EQ(a.box, E200_CALC_BOX_NONE);
    CHECK_STR(all(a.calc.x), "0");
    CHECK_STR(all(a.calc.y), "5");
    app_keys(&a, "x");
    CHECK_STR(a.box_text, "Can't divide by 0");
    app_keys(&a, "Q");
    CHECK_EQ(a.box, E200_CALC_BOX_NONE);
    app_keys(&a, "2Lz");
    CHECK_STR(a.box_text, "Can't take square root of a negative number");
    app_keys(&a, "O");
    CHECK_EQ(a.box, E200_CALC_BOX_NONE);

    /* An overflow box closes on any key, which then does its work; an
     * underflow says nothing. */
    e200_calc_app_init(&a, &p);
    app_keys(&a, "9e99E*");
    CHECK_EQ(a.box, E200_CALC_BOX_INFO);
    CHECK_STR(a.box_text, "Overflow");
    CHECK_STR(all(a.calc.x), "9.99999999999e99");
    app_keys(&a, "7");
    CHECK_EQ(a.box, E200_CALC_BOX_NONE);
    CHECK_STR(all(a.calc.x), "7");
    CHECK_STR(all(a.calc.y), "9.99999999999e99");
    e200_calc_app_init(&a, &p);
    app_keys(&a, "1eL99E*");
    CHECK_EQ(a.box, E200_CALC_BOX_NONE);
    CHECK_STR(all(a.calc.x), "0");

    /* A STO notes the register until the next key; a failed one does not. */
    e200_calc_app_init(&a, &p);
    app_keys(&a, "42n7");
    CHECK_EQ(a.note_reg, 7);
    app_keys(&a, "1");
    CHECK_EQ(a.note_reg, -1);
    app_keys(&a, "E0n/3");
    CHECK_EQ(a.note_reg, -1);
    CHECK_EQ(a.box, E200_CALC_BOX_ERROR);
}


/* HP Calc's menus, Number Format and help pages. */
static void calc_press(e200_calc_app *a, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    e200_calc_host_app.key(a, &ev);
}

static void fkey(e200_calc_app *a, int n)
{
    calc_press(a, (e200_key)(E200_KEY_F1 + n - 1), 0, 0);
}

static void test_app_math(void)
{
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;
    e200_calc_app_init(&a, &p);
    calc_press(&a, E200_KEY_CHAR, 'm', E200_MOD_CTRL);
    CHECK_EQ(a.calc.screen, E200_CALC_MATH);
    CHECK_EQ(a.calc.math_page, 0);

    /* Page 1: 10^X, LN; y^x is ^ on every page. */
    app_keys(&a, "2");
    fkey(&a, 9);
    CHECK_STR(all(a.calc.x), "100");
    fkey(&a, 6);
    CHECK_STR(all(a.calc.x), "4.60517018599");
    app_keys(&a, "2E10^");
    CHECK_STR(all(a.calc.x), "1024");
    app_keys(&a, "0");
    fkey(&a, 6);
    CHECK_EQ(a.box, E200_CALC_BOX_ERROR);
    CHECK_STR(a.box_text, "Can't take logarithm of 0");
    app_keys(&a, "E");

    /* Page 2: SIN in degrees. */
    fkey(&a, 10);
    CHECK_EQ(a.calc.math_page, 1);
    app_keys(&a, "30");
    fkey(&a, 3);
    CHECK_STR(all(a.calc.x), "0.5");

    /* Page 3: a typed number is stored; the next key works out its pair. */
    fkey(&a, 10);
    app_keys(&a, "3");
    fkey(&a, 6); /* XCOORD */
    CHECK_STR(a.note, "XCOORD = 3.00");
    CHECK_STR(all(a.calc.var[E200_CALC_XCOORD]), "3");
    CHECK_STR(all(a.calc.x), "3");
    app_keys(&a, "4");
    fkey(&a, 7); /* YCOORD */
    CHECK_STR(all(a.calc.y), "3");
    fkey(&a, 8); /* RADIUS, worked out, and ANGLE with it */
    CHECK_STR(a.note, "RADIUS = 5.00");
    CHECK_STR(all(a.calc.x), "5");
    CHECK_STR(all(a.calc.y), "4"); /* pushed, as RCL */
    CHECK_STR(all(a.calc.var[E200_CALC_ANGLE]), "53.1301023542");
    app_keys(&a, "10");
    fkey(&a, 8); /* RADIUS stored */
    CHECK_STR(all(a.calc.var[E200_CALC_RADIUS]), "10");
    fkey(&a, 6); /* XCOORD worked out, and YCOORD; ANGLE has 12 digits */
    CHECK_STR(all(a.calc.x), "5.99999999999");
    CHECK_STR(all(a.calc.var[E200_CALC_YCOORD]), "8");
    /* A result of an operation is stored too. */
    app_keys(&a, "2E3+");
    fkey(&a, 9);
    CHECK_STR(all(a.calc.var[E200_CALC_ANGLE]), "5");
    CHECK_STR(all(a.calc.x), "5");

    /* Page 4: X and Y store, Cx,y and Px,y always work out. */
    fkey(&a, 10);
    app_keys(&a, "10");
    fkey(&a, 2);
    app_keys(&a, "3");
    fkey(&a, 3);
    fkey(&a, 4);
    CHECK_STR(all(a.calc.x), "120");
    fkey(&a, 5);
    CHECK_STR(all(a.calc.x), "720");
    app_keys(&a, "7");
    fkey(&a, 4);
    CHECK_STR(all(a.calc.x), "120");
    CHECK_STR(all(a.calc.y), "7");
    fkey(&a, 2); /* X stores even after a value was worked out */
    CHECK_STR(all(a.calc.var[E200_CALC_N]), "120");
    app_keys(&a, "5");
    fkey(&a, 6); /* N! */
    CHECK_STR(all(a.calc.x), "120");
    app_keys(&a, "3.5");
    fkey(&a, 6);
    CHECK_STR(a.box_text, "Can't take factorial of negative number or noninteger");
    app_keys(&a, "E");
    fkey(&a, 10);
    CHECK_EQ(a.calc.math_page, 0);

    /* Arithmetic's keys are back with Ctrl+A: F6 is %. */
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    app_keys(&a, "200E15");
    fkey(&a, 6);
    CHECK_STR(all(a.calc.x), "30");
}

static int64_t fixed_clock(void)
{
    return 1795867200; /* 2026-11-28 12:00 UTC */
}

static void test_app_business(void)
{
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;
    e200_calc_app_init(&a, &p);
    a.clock = fixed_clock;
    setenv("TZ", "UTC0", 1);
    tzset();

    /* Arithmetic's F2 is TVM, F4 Business%. */
    fkey(&a, 2);
    CHECK_EQ(a.calc.screen, E200_CALC_TVM);
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    fkey(&a, 4);
    CHECK_EQ(a.calc.screen, E200_CALC_BUS);
    app_keys(&a, "100");
    fkey(&a, 3);
    app_keys(&a, "110");
    fkey(&a, 4);
    fkey(&a, 5);
    CHECK_STR(a.note, "%CHG = 10.00");
    fkey(&a, 10);
    CHECK_EQ(a.calc.bus_page, 1);

    /* TVM: Shift+F6 is N in years; PMT worked out. */
    calc_press(&a, E200_KEY_CHAR, 't', E200_MOD_CTRL);
    app_keys(&a, "3");
    calc_press(&a, E200_KEY_F6, 0, E200_MOD_SHIFT);
    CHECK_STR(all(a.calc.tvm[0].v[E200_TVM_N]), "36");
    CHECK_STR(a.note, "N = 36.00");
    app_keys(&a, "10.5");
    fkey(&a, 7);
    app_keys(&a, "8750");
    fkey(&a, 8);
    fkey(&a, 9);
    CHECK_STR(a.note, "PMT = -284.40");
    /* B/E, and the other case with Right. */
    fkey(&a, 4);
    CHECK(a.calc.tvm[0].begin);
    calc_press(&a, E200_KEY_RIGHT, 0, 0);
    CHECK_EQ(a.calc.tvm_case, 1);
    calc_press(&a, E200_KEY_LEFT, 0, 0);
    CHECK_EQ(a.calc.tvm_case, 0);
    fkey(&a, 4);
    /* Amortization, its adjustment, and back with Esc. */
    fkey(&a, 2);
    CHECK_EQ(a.calc.tvm_view, E200_TVM_AMORT);
    fkey(&a, 2); /* GO: a year */
    CHECK_EQ(a.calc.amort.done, 12);
    fkey(&a, 3);
    CHECK_EQ(a.calc.tvm_view, E200_TVM_ADJUST);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.tvm_view, E200_TVM_AMORT);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.tvm_view, E200_TVM_MAIN);
    /* Iconv: P/YR 1 keeps the effective rate. */
    fkey(&a, 3);
    CHECK_EQ(a.calc.tvm_view, E200_TVM_ICONV);
    app_keys(&a, "1");
    fkey(&a, 3);
    CHECK_STR(all(a.calc.tvm[0].v[E200_TVM_I]), "11.0203450452");
    calc_press(&a, E200_KEY_ESC, 0, 0);
    /* P/YR 0 is refused in a box. */
    app_keys(&a, "0");
    fkey(&a, 5);
    CHECK_STR(a.box_text, "Invalid P/YR");
    app_keys(&a, "E");
    /* Clear, Data: the case's values. */
    calc_press(&a, E200_KEY_MENU, 0, 0);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_CHAR, 'd', 0);
    CHECK_STR(all(a.calc.tvm[0].v[E200_TVM_PV]), "0");
    CHECK_STR(all(a.calc.tvm[0].pyr), "12");

    /* Dates: today to start, TODAY, a date's day on the calc line. */
    calc_press(&a, E200_KEY_CHAR, 'd', E200_MOD_CTRL);
    CHECK_STR(all(a.calc.date[E200_DATE1]), "2026.1128");
    app_keys(&a, "1996.0704");
    fkey(&a, 3);
    CHECK_STR(a.note, "DATE1 = Thu 1996-07-04");
    fkey(&a, 10);
    CHECK_STR(a.note, "TODAY = Sat 2026-11-28");
    fkey(&a, 4);
    fkey(&a, 5);
    CHECK_STR(a.note, "DDAYS = 11,104");
    app_keys(&a, "1997.0231");
    fkey(&a, 3);
    CHECK_STR(a.box_text, "Invalid date");
    app_keys(&a, "E");
    /* Clear Data is not there in Arithmetic. */
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    app_keys(&a, "5");
    calc_press(&a, E200_KEY_MENU, 0, 0);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_CHAR, 'd', 0);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_STR(all(a.calc.x), "5");
}

static void test_app_menus(void)
{
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;
    e200_calc_app_init(&a, &p);
    app_keys(&a, "1E2E3");
    /* Alt alone (the menu key), then Clear, Stack. */
    calc_press(&a, E200_KEY_MENU, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MENU);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_CHAR, 's', 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    CHECK_STR(all(a.calc.x), "0");
    CHECK_STR(all(a.calc.y), "0");
    /* Letters typed while the menu shows are not digits or operations. */
    app_keys(&a, "4");
    calc_press(&a, E200_KEY_MENU, 0, 0);
    app_keys(&a, "z");
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    CHECK_STR(all(a.calc.x), "4");
    /* Alt+O: Options; Number Format: Scientific, 3 places. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    CHECK(a.menu.open && a.menu.down);
    calc_press(&a, E200_KEY_CHAR, 'n', 0);
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    calc_press(&a, E200_KEY_CHAR, 's', 0); /* Scientific: not a field, so its letter */
    calc_press(&a, E200_KEY_CHAR, 'd', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, '3', 0);
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    CHECK_EQ(a.calc.style, E200_DEC_SCI);
    CHECK_EQ(a.calc.places, 3);
    /* Cancel leaves the format; places past 11 are 11. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'n', 0);
    calc_press(&a, E200_KEY_CHAR, 'a', 0);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.style, E200_DEC_SCI);
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'n', 0);
    calc_press(&a, E200_KEY_CHAR, 'f', 0);
    calc_press(&a, E200_KEY_CHAR, 'd', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, '9', 0);
    calc_press(&a, E200_KEY_CHAR, '9', 0);
    calc_press(&a, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.calc.style, E200_DEC_FIX);
    CHECK_EQ(a.calc.places, 11);
    /* Calculator Modes: Radians, Show Stack off; Cancel changes nothing. */
    calc_press(&a, E200_KEY_MENU, 0, 0);
    calc_press(&a, E200_KEY_CHAR, 'o', 0);
    calc_press(&a, E200_KEY_CHAR, 'm', 0);
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    CHECK(a.dlg.checked[0] && a.dlg.checked[3] && a.dlg.checked[4]);
    calc_press(&a, E200_KEY_CHAR, 'r', 0);
    calc_press(&a, E200_KEY_CHAR, 't', 0);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.angle, E200_DEC_DEG);
    CHECK(a.calc.show_stack);
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'm', 0);
    calc_press(&a, E200_KEY_CHAR, 'r', 0);
    calc_press(&a, E200_KEY_CHAR, 't', 0);
    calc_press(&a, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    CHECK_EQ(a.calc.angle, E200_DEC_RAD);
    CHECK(!a.calc.show_stack);
    CHECK(a.calc.show_regs);
    /* Applications: all ten can be chosen; Custom, then Math. */
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'u', 0);
    CHECK_EQ(a.calc.screen, E200_CALC_CUSTOM);
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'm', 0);
    CHECK_EQ(a.calc.screen, E200_CALC_MATH);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    CHECK_EQ(a.calc.screen, E200_CALC_ARITH);
    calc_press(&a, E200_KEY_F1, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_HELP);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    /* Quit on the bar closes the app. */
    calc_press(&a, E200_KEY_MENU, 0, 0);
    e200_key_event q = {E200_KEY_CHAR, 'q', 0};
    CHECK_EQ(e200_calc_host_app.key(&a, &q), E200_HOST_EXIT);
}

/* Conversions: the units (all checked against exact fractions by
 * tools/dec_check.py conv), the currencies, and the app's screens. */
static const char *conv(e200_conv_kind k, int from, int to, const char *v)
{
    e200_dec r;
    if (e200_dec_failed(e200_conv(k, from, to, num(v), &r))) return "fails";
    return all(r);
}

static void test_conversions(void)
{
    CHECK_STR(conv(E200_CONV_LENGTH, 0, 5, "1"), "1609.344");       /* mile, the Guide's 16-4 */
    CHECK_STR(conv(E200_CONV_LENGTH, 12, 2, "3937"), "3937.00787402"); /* US survey feet */
    CHECK_STR(conv(E200_CONV_LENGTH, 8, 5, "1"), "1852");
    CHECK_STR(conv(E200_CONV_AREA, 0, 8, "1"), "640");               /* acres in a square mile */
    CHECK_STR(conv(E200_CONV_AREA, 5, 6, "1"), "10000");
    CHECK_STR(conv(E200_CONV_VOLUME, 0, 3, "1"), "3.785411784");     /* gallon in liters */
    CHECK_STR(conv(E200_CONV_VOLUME, 0, 9, "1"), "128");             /* fluid ounces */
    CHECK_STR(conv(E200_CONV_VOLUME, 15, 14, "4"), "1");             /* pecks to a bushel */
    CHECK_STR(conv(E200_CONV_MASS, 6, 0, "1"), "2000");              /* a ton in pounds */
    CHECK_STR(conv(E200_CONV_MASS, 7, 6, "9.00614354909e-9"), "4.50307177455e-10"); /* a tie */
    CHECK_STR(conv(E200_CONV_MASS, 2, 4, "1"), "31.1034768");
    /* As HP Calc showed in DOSBox (7.40174e6): 3,357.375 metric tons. */
    CHECK_STR(conv(E200_CONV_MASS, 8, 0, "3357.375"), "7401744.87503");
    CHECK_STR(conv(E200_CONV_TEMP, 1, 0, "100"), "212");
    CHECK_STR(conv(E200_CONV_TEMP, 0, 1, "-40"), "-40");
    CHECK_STR(conv(E200_CONV_TEMP, 3, 0, "0"), "-459.67");
    CHECK_STR(conv(E200_CONV_TEMP, 1, 2, "0"), "491.67");
    CHECK_STR(conv(E200_CONV_TEMP, 1, 3, "0"), "273.15");
    CHECK_STR(conv(E200_CONV_LENGTH, 0, 99, "1"), "fails");
    CHECK_EQ(e200_conv_units(E200_CONV_LENGTH), 14);
    CHECK_STR(e200_conv_unit(E200_CONV_VOLUME, 13)->name, "gal IMP");

    e200_currency cur[E200_CURRENCIES];
    e200_currency_defaults(cur);
    CHECK_STR(cur[6].name, "Canadian $");
    CHECK_STR(cur[15].name, "Rupee");
    CHECK_STR(cur[16].name, "");
    e200_dec r;
    CHECK_EQ(e200_currency_convert(cur, 5, 0, num("20"), &r), E200_DEC_OK);
    CHECK_STR(all(r), "31.1526479751"); /* 20 Pounds in Dollars */
    e200_currency_convert(cur, 5, 1, num("20"), &r);
    CHECK_STR(all(r), "3831.77570093");
    CHECK_EQ(e200_currency_convert(cur, 0, 16, num("1"), &r), E200_DEC_DIV_ZERO);

    /* The app: the Select Conversion box, a unit, RCL and a unit. */
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;
    e200_calc_app_init(&a, &p);
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_CTRL);
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    CHECK_EQ(a.calc.screen, E200_CALC_ARITH);
    calc_press(&a, E200_KEY_CHAR, 'l', 0);
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.calc.screen, E200_CALC_CONV);
    CHECK_EQ(a.calc.conv_kind, E200_CONV_LENGTH);
    app_keys(&a, "1");
    fkey(&a, 2);
    CHECK_STR(a.note, "mile = 1.00");
    calc_press(&a, E200_KEY_CHAR, 'm', 0); /* RCL */
    fkey(&a, 7);                            /* meter */
    CHECK_STR(all(a.calc.x), "1609.344");
    CHECK_STR(a.note, "meter = 1,609.34");
    fkey(&a, 10); /* More: nautical miles first */
    CHECK_EQ(a.calc.conv_page[E200_CONV_LENGTH], 1);
    calc_press(&a, E200_KEY_CHAR, 'm', 0);
    fkey(&a, 2);
    CHECK_STR(fmt(a.calc.x, E200_DEC_FIX, 6), "0.868976");
    /* Clear Data; Esc to the box, which Cancel leaves. */
    calc_press(&a, E200_KEY_MENU, 0, 0);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_CHAR, 'd', 0);
    CHECK(e200_dec_is_zero(a.calc.conv_val[E200_CONV_LENGTH]));
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.screen, E200_CALC_CONV);
    /* Currencies: a rate of 0 cannot be converted from, the Edit screen
     * sets rates and names. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_CTRL);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    app_keys(&a, "20");
    fkey(&a, 8); /* Pound */
    CHECK_STR(a.note, "Pound = 20.00");
    fkey(&a, 10);
    fkey(&a, 10);
    app_keys(&a, "5");
    fkey(&a, 6); /* an empty place */
    CHECK_EQ(a.box, E200_CALC_BOX_ERROR);
    CHECK_STR(a.box_text, "Currency rate can't equal 0");
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    fkey(&a, 10); /* back to the first page */
    fkey(&a, 2);  /* Edit */
    CHECK(a.calc.cur_edit);
    CHECK_EQ(a.calc.cur_row, 0);
    calc_press(&a, E200_KEY_DOWN, 0, 0);
    app_keys(&a, "0.9");
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_STR(all(a.calc.cur[1].rate), "0.9");
    CHECK_EQ(a.calc.cur_row, 1);
    fkey(&a, 2); /* Name */
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    app_keys(&a, "euro"); /* app_keys takes E for Enter */
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_STR(a.calc.cur[1].name, "euro");
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK(!a.calc.cur_edit);
    app_keys(&a, "10");
    fkey(&a, 4); /* Euro */
    e200_dec v;
    e200_currency_convert(a.calc.cur, 1, 0, a.calc.conv_val[0], &v);
    CHECK_STR(fmt(v, E200_DEC_FIX, 5), "11.11111");
    /* Kept with the calculator. */
    char path[] = "/tmp/e200-conv-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    CHECK(e200_calc_save(&a.calc, path));
    e200_calc back;
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(back.cur[1].name, "euro");
    CHECK_STR(back.cur[6].name, "Canadian $");
    CHECK_STR(all(back.cur[1].rate), "0.9");
    CHECK_EQ(back.conv_kind, E200_CONV_CURRENCY);
    CHECK_EQ(back.conv_unit[0], 1);
    CHECK_STR(all(back.conv_val[0]), "10");
    CHECK_EQ(back.conv_page[E200_CONV_LENGTH], 1);
    unlink(path);
}

/* Custom and the Startup Application (Guide, chapter 20). */
static void test_custom(void)
{
    static e200_calc_app a;
    e200_display_profile p;
    memset(&p, 0, sizeof p);
    p.default_font_px = 16;
    e200_calc_app_init(&a, &p);
    CHECK_EQ(a.calc.custom[0], E200_CALC_CHOICE_HELP);
    /* Options, Custom Application: F2 CFlows, F3 Solver, F5 PI, F6 RND
     * (r twice: RM, then RND), then OK starts Custom. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    CHECK_EQ(a.mode, E200_CALC_APP_KEYS);
    calc_press(&a, E200_KEY_TAB, 0, 0);
    app_keys(&a, "c");
    calc_press(&a, E200_KEY_TAB, 0, 0);
    app_keys(&a, "s");
    calc_press(&a, E200_KEY_TAB, 0, 0);
    calc_press(&a, E200_KEY_TAB, 0, 0);
    app_keys(&a, "p");
    calc_press(&a, E200_KEY_RIGHT, 0, 0); /* F5 to F10 */
    calc_press(&a, E200_KEY_UP, 0, 0);    /* the list's last: Help */
    calc_press(&a, E200_KEY_LEFT, 0, 0);
    calc_press(&a, E200_KEY_TAB, 0, 0);   /* F6 */
    app_keys(&a, "rr");
    calc_press(&a, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_CALC_APP_MAIN);
    CHECK_EQ(a.calc.screen, E200_CALC_CUSTOM);
    CHECK_EQ(a.calc.custom[9], E200_CALC_CHOICE_HELP);
    /* Its keys do what they hold. */
    fkey(&a, 5); /* PI */
    CHECK_STR(fmt(a.calc.x, E200_DEC_FIX, 5), "3.14159");
    fkey(&a, 6); /* RND, to the Fix 2 shown */
    CHECK_STR(all(a.calc.x), "3.14");
    fkey(&a, 2); /* CFlows */
    CHECK_EQ(a.calc.screen, E200_CALC_CFLOW);
    calc_press(&a, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    CHECK_EQ(a.calc.screen, E200_CALC_CUSTOM);
    /* F3 Clear in the box, and Cancel keeps the keys as they were. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 'c', 0);
    calc_press(&a, E200_KEY_TAB, 0, 0);
    fkey(&a, 3);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK(a.calc.custom[1] != 0);
    /* The Startup Application: TVM; Esc with nothing else to do goes
     * there, and so does opening the calculator again. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 's', 0);
    CHECK_EQ(a.mode, E200_CALC_APP_STARTUP);
    app_keys(&a, "t");
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.calc.startup, 1);
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_CTRL);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.calc.screen, E200_CALC_TVM);
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_CTRL); /* the Select Conversion box */
    calc_press(&a, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.calc.screen, E200_CALC_CONV);
    calc_press(&a, E200_KEY_ESC, 0, 0); /* Conversions' own: the box again */
    CHECK_EQ(a.mode, E200_CALC_APP_DIALOG);
    calc_press(&a, E200_KEY_ESC, 0, 0);
    calc_press(&a, E200_KEY_CHAR, 'm', E200_MOD_CTRL);
    e200_calc_host_app.reopen(&a);
    CHECK_EQ(a.calc.screen, E200_CALC_TVM);
    /* A conversion as the Startup Application: Temperature. */
    calc_press(&a, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 's', 0);
    app_keys(&a, "t"); /* from TVM, the next starting with t */
    calc_press(&a, E200_KEY_F10, 0, 0);
    e200_calc_host_app.reopen(&a);
    CHECK_EQ(a.calc.screen, E200_CALC_CONV);
    CHECK_EQ(a.calc.conv_kind, E200_CONV_TEMP);
    /* Kept with the calculator. */
    char path[] = "/tmp/e200-custom-XXXXXX";
    int fd = mkstemp(path);
    if (fd >= 0) close(fd);
    CHECK(e200_calc_save(&a.calc, path));
    e200_calc back;
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK_EQ(back.startup, a.calc.startup);
    for (int i = 0; i < E200_CALC_CUSTOM_KEYS; i++) CHECK_EQ(back.custom[i], a.calc.custom[i]);
    unlink(path);
}

int main(void)
{
    test_parse();
    test_to_string();
    test_add();
    test_mul_div();
    test_sqrt();
    test_round_cmp();
    test_format();
    test_logs();
    test_pow();
    test_trig();
    test_whole();
    test_calc_arith();
    test_calc_errors();
    test_calc_math();
    test_bus();
    test_tvm();
    test_amort();
    test_dates();
    test_date_orders();
    test_calc_typing();
    test_calc_stack();
    test_calc_registers();
    test_calc_file();
    test_app_boxes();
    test_app_menus();
    test_app_math();
    test_app_business();
    test_conversions();
    test_custom();
    return check_report("calc");
}
