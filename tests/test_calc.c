/* Tests for the decimal numbers (dec.h) and the RPN calculator (calc.h).
 * The expected results of arithmetic come from Python's decimal module at
 * 12 digits, rounding half up. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "e200/calc.h"
#include "e200/calc_app.h"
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
    c.screen = E200_CALC_MATH;
    c.math_page = 3;
    c.show_regs = false;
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
    CHECK_EQ(back.screen, E200_CALC_MATH);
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
    CHECK_EQ(a.note_var, E200_CALC_XCOORD);
    CHECK_STR(all(a.calc.var[E200_CALC_XCOORD]), "3");
    CHECK_STR(all(a.calc.x), "3");
    app_keys(&a, "4");
    fkey(&a, 7); /* YCOORD */
    CHECK_STR(all(a.calc.y), "3");
    fkey(&a, 8); /* RADIUS, worked out, and ANGLE with it */
    CHECK_EQ(a.note_var, E200_CALC_RADIUS);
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
    /* Applications: Math, and TVM cannot be chosen yet. */
    calc_press(&a, E200_KEY_CHAR, 'a', E200_MOD_ALT);
    calc_press(&a, E200_KEY_CHAR, 't', 0);
    CHECK_EQ(a.calc.screen, E200_CALC_ARITH);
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
    test_calc_typing();
    test_calc_stack();
    test_calc_registers();
    test_calc_file();
    test_app_boxes();
    test_app_menus();
    test_app_math();
    return check_report("calc");
}
