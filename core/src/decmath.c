/* The calculator's functions on decimal numbers (dec.h, "Functions").
 *
 * They work in a wider decimal of 18 digits (`w_t` below) with an exponent
 * that cannot overflow, and round once to 12 at the end. Only 64-bit
 * integers are used: the ESP32-S3's compiler has no 128-bit type.
 *
 * With every step of a function rounded at the 18th digit, the error in
 * the 18-digit result is a few units of its 16th or 17th digit, so the
 * 12-digit result is the true value correctly rounded except when that
 * lies within about 10^-4 of a unit of the 12th digit from half a unit,
 * and is then off by one unit at most. Where the true value has 12 digits
 * or fewer, the 18-digit result is within far less than half a unit of it
 * and rounds to it exactly.
 *
 * The ways in:
 *  - ln: x = 10^k × 2^j × r with r in [0.75, 1.5), and ln r = 2 atanh s,
 *    s = (r - 1)/(r + 1), by its series. Near 1 nothing is taken out, so
 *    a result near 0 keeps its digits.
 *  - exp: x = k ln 10 + j ln 2 + r, the products of k and j taken with
 *    ln 10 and ln 2 split into a head of 15 digits (so that k × head is
 *    exact) and a tail, then the series for r in [0, ln 2).
 *  - sin, cos, tan: the angle is taken to quarter turns, q + g with g in
 *    [0, 1), keeping both g and 1 - g with all their digits, so that the
 *    series is only ever summed below π/4. Degrees and grads are reduced
 *    exactly in decimal (so sin 180° is 0); radians by multiplying by
 *    2/π to 210 digits, kept below, which is enough for any argument up to
 *    10^99 to keep 40 digits after the leading zeros of g.
 *  - atan: atan x = π/2 - atan(1/x) above 1, then x/(1 + sqrt(1 + x²))
 *    twice to below tan(π/16), and the series; asin and acos through it.
 */
#include <string.h>

#include "e200/dec.h"

/* The value c × 10^(e - 17): c is 0 or has exactly 18 digits, and e is the
 * power of ten of the first digit. Zero has c 0. */
typedef struct {
    uint64_t c;
    int e;
    bool neg;
} w_t;

#define W_MIN 100000000000000000ULL   /* 10^17 */
#define W_LIMIT 1000000000000000000ULL /* 10^18 */

static const uint64_t p10[20] = {
    1ULL,
    10ULL,
    100ULL,
    1000ULL,
    10000ULL,
    100000ULL,
    1000000ULL,
    10000000ULL,
    100000000ULL,
    1000000000ULL,
    10000000000ULL,
    100000000000ULL,
    1000000000000ULL,
    10000000000000ULL,
    100000000000000ULL,
    1000000000000000ULL,
    10000000000000000ULL,
    100000000000000000ULL,
    1000000000000000000ULL,
    10000000000000000000ULL,
};

/* Constants to 18 digits, from mpmath. The _HI parts have 15 digits, so
 * that a product with a whole number of 3 digits is exact; _LO is the
 * rest. */
static const w_t W_ONE = {W_MIN, 0, false};
static const w_t W_PI = {314159265358979324ULL, 0, false};
static const w_t W_PI_2 = {157079632679489662ULL, 0, false};
static const w_t W_PI_4 = {785398163397448310ULL, -1, false};
static const w_t W_PI_180 = {174532925199432958ULL, -2, false};
static const w_t W_PI_200 = {157079632679489662ULL, -2, false};
static const w_t W_D180_PI = {572957795130823209ULL, 1, false};
static const w_t W_D200_PI = {636619772367581343ULL, 1, false};
static const w_t W_LN10 = {230258509299404568ULL, 0, false};
static const w_t W_LN2 = {693147180559945309ULL, -1, false};
static const w_t W_LN10_HI = {230258509299404000ULL, 0, false};
static const w_t W_LN10_LO = {568401799145468436ULL, -15, false};
static const w_t W_LN2_HI = {693147180559945000ULL, -1, false};
static const w_t W_LN2_LO = {309417232121458177ULL, -16, false};

/* 2/π = 0.636619..., to 210 digits (mpmath). */
static const char two_over_pi[] =
    "636619772367581343075535053490057448137838582961825794990669376235587190536906140360455211"
    "065012343824291370907031832147571647384458314611511869642926799356916959867749636310292310"
    "985587701230754869571584869591";

/* ---- The wide numbers ------------------------------------------------------ */

static int ndigits(uint64_t c)
{
    int n = 1;
    while (n < 20 && c >= p10[n]) n++;
    return n;
}

/* c × 10^k, rounded half up to 18 digits. */
static w_t w_make(bool neg, uint64_t c, long k)
{
    w_t r = {0, 0, false};
    if (c == 0) return r;
    int n = ndigits(c);
    long e = k + n - 1;
    if (n > 18) {
        uint64_t p = p10[n - 18];
        uint64_t rem = c % p;
        c /= p;
        if (rem >= p - rem) c++;
        if (c == W_LIMIT) {
            c = W_MIN;
            e++;
        }
    } else {
        c *= p10[18 - n];
    }
    r.c = c;
    r.e = (int)e;
    r.neg = neg;
    return r;
}

static w_t w_int(int64_t v)
{
    bool neg = v < 0;
    uint64_t m = neg ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    return w_make(neg, m, 0);
}

static w_t w_dec(e200_dec d)
{
    w_t r = {d.coef * 1000000u, d.exp, d.neg && d.coef != 0};
    if (d.coef == 0) r.e = 0;
    return r;
}

static e200_dec_status w_out(w_t a, e200_dec *out)
{
    return e200_dec_make(a.neg, a.c, (long)a.e - 17, out);
}

static w_t w_negate(w_t a)
{
    if (a.c != 0) a.neg = !a.neg;
    return a;
}

static w_t w_abs(w_t a)
{
    a.neg = false;
    return a;
}

static int w_cmp_mag(w_t a, w_t b)
{
    if (a.c == 0 || b.c == 0) return (a.c != 0) - (b.c != 0);
    if (a.e != b.e) return a.e < b.e ? -1 : 1;
    if (a.c != b.c) return a.c < b.c ? -1 : 1;
    return 0;
}

static int w_cmp(w_t a, w_t b)
{
    bool an = a.neg && a.c != 0, bn = b.neg && b.c != 0;
    if (an != bn) return an ? -1 : 1;
    int m = w_cmp_mag(a, b);
    return an ? -m : m;
}

/* A sum keeps one guard digit when the signs differ, which makes it exact
 * whenever the result is much smaller than the operands: that needs them
 * within a factor of ten, so the smaller is moved at most one place. */
static w_t w_add(w_t a, w_t b)
{
    if (b.c == 0) return a;
    if (a.c == 0) return b;
    if (w_cmp_mag(a, b) < 0) {
        w_t t = a;
        a = b;
        b = t;
    }
    long d = (long)a.e - b.e;
    if (a.neg == b.neg) {
        uint64_t small = d > 18 ? 0 : b.c / p10[d];
        return w_make(a.neg, a.c + small, (long)a.e - 17);
    }
    uint64_t big = a.c * 10u;
    uint64_t small = d > 19 ? 0 : d == 0 ? b.c * 10u : b.c / p10[d - 1];
    return w_make(a.neg, big - small, (long)a.e - 18);
}

static w_t w_sub(w_t a, w_t b)
{
    return w_add(a, w_negate(b));
}

static w_t w_mul(w_t a, w_t b)
{
    w_t zero = {0, 0, false};
    if (a.c == 0 || b.c == 0) return zero;
    /* The 36-digit product in two halves of 18, from halves of 9. */
    const uint64_t m9 = 1000000000u;
    uint64_t ah = a.c / m9, al = a.c % m9, bh = b.c / m9, bl = b.c % m9;
    uint64_t mid = ah * bl + al * bh;         /* < 2 × 10^18 */
    uint64_t low = al * bl + (mid % m9) * m9; /* < 2 × 10^18 */
    uint64_t high = ah * bh + mid / m9 + low / W_LIMIT;
    low %= W_LIMIT;
    /* high has 17 or 18 digits; one more from low decides the rounding. */
    uint64_t c = high * 10u + low / W_MIN;
    return w_make(a.neg != b.neg, c, (long)a.e + b.e - 17);
}

static w_t w_div(w_t a, w_t b)
{
    w_t zero = {0, 0, false};
    if (a.c == 0 || b.c == 0) return zero;
    uint64_t r = a.c, q = 0;
    for (int i = 0; i < 19; i++) {
        q = q * 10u + r / b.c;
        r = (r % b.c) * 10u;
    }
    return w_make(a.neg != b.neg, q, (long)a.e - b.e - 18);
}

static w_t w_div_int(w_t a, int64_t n)
{
    return w_div(a, w_int(n));
}

static w_t w_mul_int(w_t a, int64_t n)
{
    return w_mul(a, w_int(n));
}

/* The largest whole number not above a, for |a| below 10^15. */
static long w_floor(w_t a)
{
    if (a.c == 0) return 0;
    if (a.e < 0) return a.neg ? -1 : 0;
    uint64_t p = p10[17 - a.e];
    long v = (long)(a.c / p);
    bool frac = a.c % p != 0;
    if (a.neg) v = frac ? -v - 1 : -v;
    return v;
}

/* Whether a is a whole number. */
static bool w_is_int(w_t a)
{
    if (a.c == 0 || a.e >= 17) return true;
    if (a.e < 0) return false;
    return a.c % p10[17 - a.e] == 0;
}

/* The square root of a >= 0: 12 digits from dec.c, then one Newton step. */
static w_t w_sqrt(w_t a)
{
    if (a.c == 0) return a;
    int half = a.e >= 0 ? a.e / 2 : -((-a.e + 1) / 2);
    w_t m = a;
    m.e = a.e - 2 * half; /* 0 or 1 */
    e200_dec dm, dr;
    e200_dec_make(false, m.c, (long)m.e - 17, &dm);
    e200_dec_sqrt(dm, &dr);
    w_t g = w_dec(dr);
    g = w_div_int(w_add(g, w_div(m, g)), 2);
    g.e += half;
    return g;
}

/* ---- Logarithms and powers ------------------------------------------------- */

/* Whether the series has reached digits that no longer matter. */
static bool negligible(w_t term, w_t sum)
{
    return term.c == 0 || (sum.c != 0 && term.e < sum.e - 19);
}

/* ln a, for a > 0. */
static w_t w_ln(w_t a)
{
    w_t r = a;
    long k = 0;
    int j = 0;
    w_t lo = w_make(false, 75, -2), hi = w_make(false, 15, -1);
    if (w_cmp(a, lo) < 0 || w_cmp(a, hi) >= 0) {
        k = a.e;
        r.e = 0; /* in [1, 10) */
        if (w_cmp(r, w_make(false, 6, 0)) >= 0) j = 3;
        else if (w_cmp(r, w_make(false, 3, 0)) >= 0) j = 2;
        else if (w_cmp(r, hi) >= 0) j = 1;
        if (j > 0) r = w_div_int(r, 1 << j);
    }
    w_t s = w_div(w_sub(r, W_ONE), w_add(r, W_ONE));
    w_t s2 = w_mul(s, s), term = s, sum = s;
    for (int n = 3; n < 99; n += 2) {
        term = w_mul(term, s2);
        w_t t = w_div_int(term, n);
        if (negligible(t, sum)) break;
        sum = w_add(sum, t);
    }
    sum = w_mul_int(sum, 2);
    w_t rest = w_add(w_mul_int(W_LN10, k), w_mul_int(W_LN2, j));
    return w_add(rest, sum);
}

/* e^a, for |a| below about 240. */
static w_t w_exp(w_t a)
{
    if (a.c == 0) return W_ONE;
    long k = w_floor(w_div(a, W_LN10));
    w_t r = w_sub(w_sub(a, w_mul_int(W_LN10_HI, k)), w_mul_int(W_LN10_LO, k));
    long j = w_floor(w_div(r, W_LN2));
    r = w_sub(w_sub(r, w_mul_int(W_LN2_HI, j)), w_mul_int(W_LN2_LO, j));
    w_t term = W_ONE, sum = W_ONE;
    for (int n = 1; n < 60; n++) {
        term = w_div_int(w_mul(term, r), n);
        if (negligible(term, sum)) break;
        sum = w_add(sum, term);
    }
    if (j > 0) sum = w_mul_int(sum, (int64_t)1 << j);
    else if (j < 0) sum = w_div_int(sum, (int64_t)1 << -j);
    sum.e += (int)k;
    return sum;
}

/* e^a - 1, keeping the digits of a small result. */
static w_t w_expm1(w_t a)
{
    if (w_cmp_mag(a, w_make(false, 5, -1)) >= 0) return w_sub(w_exp(a), W_ONE);
    w_t term = a, sum = a;
    for (int n = 2; n < 60; n++) {
        term = w_div_int(w_mul(term, a), n);
        if (negligible(term, sum)) break;
        sum = w_add(sum, term);
    }
    return sum;
}

static e200_dec_status log_domain(e200_dec a)
{
    if (a.coef == 0) return E200_DEC_LOG_ZERO;
    if (a.neg) return E200_DEC_LOG_NEG;
    return E200_DEC_OK;
}

e200_dec_status e200_dec_ln(e200_dec a, e200_dec *out)
{
    e200_dec_status s = log_domain(a);
    if (s != E200_DEC_OK) return s;
    return w_out(w_ln(w_dec(a)), out);
}

e200_dec_status e200_dec_log(e200_dec a, e200_dec *out)
{
    e200_dec_status s = log_domain(a);
    if (s != E200_DEC_OK) return s;
    if (a.coef == p10[11]) { /* a power of ten */
        *out = e200_dec_from_int(a.exp);
        return E200_DEC_OK;
    }
    return w_out(w_div(w_ln(w_dec(a)), W_LN10), out);
}

/* The overflow or underflow of e^a when |a| is too large to work out. */
static e200_dec_status exp_out_of_range(bool neg, e200_dec *out)
{
    if (neg) return e200_dec_make(false, 1, -1000, out);
    return e200_dec_make(false, 1, 1000, out);
}

/* |a| at least 240 (ln 10^100 is 230.3). */
static bool exp_too_large(w_t a)
{
    return w_cmp_mag(a, w_make(false, 240, 0)) >= 0;
}

e200_dec_status e200_dec_exp(e200_dec a, e200_dec *out)
{
    w_t w = w_dec(a);
    if (exp_too_large(w)) return exp_out_of_range(w.neg, out);
    return w_out(w_exp(w), out);
}

e200_dec_status e200_dec_expm1(e200_dec a, e200_dec *out)
{
    w_t w = w_dec(a);
    if (exp_too_large(w)) {
        if (w.neg) {
            *out = e200_dec_from_int(-1);
            return E200_DEC_OK;
        }
        return exp_out_of_range(false, out);
    }
    return w_out(w_expm1(w), out);
}

/* ln(1 + x) for x > -1, keeping the digits of a small x. */
static w_t w_lnp1(w_t x)
{
    if (w_cmp_mag(x, w_make(false, 5, -1)) >= 0) return w_ln(w_add(W_ONE, x));
    /* 2 atanh(x / (2 + x)), with no 1 + x to lose the digits of a small x. */
    w_t s = w_div(x, w_add(w_int(2), x));
    w_t s2 = w_mul(s, s), term = s, sum = s;
    for (int n = 3; n < 99; n += 2) {
        term = w_mul(term, s2);
        w_t t = w_div_int(term, n);
        if (negligible(t, sum)) break;
        sum = w_add(sum, t);
    }
    return w_mul_int(sum, 2);
}

e200_dec_status e200_dec_lnp1(e200_dec a, e200_dec *out)
{
    w_t x = w_dec(a);
    w_t one_plus = w_add(W_ONE, x);
    if (one_plus.c == 0) return E200_DEC_LOG_ZERO;
    if (one_plus.neg) return E200_DEC_LOG_NEG;
    return w_out(w_lnp1(x), out);
}

e200_dec_status e200_dec_alog(e200_dec a, e200_dec *out)
{
    w_t w = w_dec(a);
    if (w_cmp_mag(w, w_int(102)) >= 0) return exp_out_of_range(w.neg, out);
    long k = w_floor(w);
    w_t f = w_sub(w, w_int(k)); /* exact, in [0, 1) */
    w_t r = W_ONE;
    if (f.c != 0) r = w_exp(w_mul(f, W_LN10));
    r.e += (int)k;
    return w_out(r, out);
}

/* Whether a whole number a is odd. */
static bool w_is_odd(w_t a)
{
    if (a.c == 0 || a.e >= 18 || a.e < 0) return false;
    return (a.c / p10[17 - a.e]) % 2 != 0;
}

e200_dec_status e200_dec_pow(e200_dec y, e200_dec x, e200_dec *out)
{
    w_t wy = w_dec(y), wx = w_dec(x);
    if (wy.c == 0) {
        if (wx.c == 0) return E200_DEC_POW_ZERO_ZERO;
        if (wx.neg) return E200_DEC_POW_ZERO_NEG;
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    bool whole = w_is_int(wx);
    if (wy.neg && !whole) return E200_DEC_POW_NEG_FRAC;
    bool neg = wy.neg && w_is_odd(wx);
    wy.neg = false;
    w_t r;
    if (wx.c == 0) {
        r = W_ONE;
    } else if (whole && w_cmp_mag(wx, w_int(1024)) <= 0) {
        /* By squaring: exact while the powers fit in 18 digits. */
        uint64_t n = (uint64_t)w_floor(w_abs(wx));
        w_t base = wy;
        r = W_ONE;
        while (n > 0) {
            if (n & 1u) r = w_mul(r, base);
            n >>= 1;
            if (n > 0) base = w_mul(base, base);
        }
        if (wx.neg) r = w_div(W_ONE, r);
    } else {
        w_t p = w_mul(wx, w_ln(wy));
        if (exp_too_large(p)) {
            e200_dec_status s = exp_out_of_range(p.neg, out);
            out->neg = neg && out->coef != 0;
            return s;
        }
        r = w_exp(p);
    }
    r.neg = neg;
    return w_out(r, out);
}

/* ---- Angles ---------------------------------------------------------------- */

/* An angle of `quad` + g quarter turns, with s = g × π/2 and c = (1 - g) ×
 * π/2 in radians, each with all its digits; low when g <= 1/2. */
typedef struct {
    int quad;
    w_t s, c;
    bool low;
} turn;

static int pi_digit(long i)
{
    if (i < 1 || i > (long)sizeof two_over_pi - 1) return 0;
    return two_over_pi[i - 1] - '0';
}

/* 66 digits after the point, most significant limb first, as w. */
#define FRAC_LIMBS 11

static w_t limbs_to_w(const uint64_t f[FRAC_LIMBS])
{
    uint64_t c = 0;
    int got = 0;
    long last = 0; /* the place of the last digit taken, 10^-last */
    for (int l = 0; l < FRAC_LIMBS && got < 19; l++) {
        for (int d = 5; d >= 0 && got < 19; d--) {
            uint64_t digit = f[l] / p10[d] % 10u;
            if (got == 0 && digit == 0) continue;
            c = c * 10u + digit;
            got++;
            last = (long)l * 6 + (6 - d);
        }
    }
    return w_make(false, c, -last);
}

/* a >= 0 in radians, at least π/4: times 2/π to quarter turns (Payne and
 * Hanek's way). With a = coef × 10^K, a × 2/π is coef × T, where T is 2/π
 * moved K places; only T's last two whole digits matter (mod 4), and its
 * first 66 digits after the point, as coef has 12. */
static void reduce_rad(e200_dec a, turn *t)
{
    long K = (long)a.exp - 11;
    unsigned tint = (unsigned)(10 * pi_digit(K - 1) + pi_digit(K)) % 4u;
    uint64_t f[FRAC_LIMBS]; /* T's fraction, most significant first */
    for (int l = 0; l < FRAC_LIMBS; l++) {
        uint64_t v = 0;
        for (int d = 1; d <= 6; d++) v = v * 10u + (uint64_t)pi_digit(K + (long)l * 6 + d);
        f[l] = v;
    }
    /* coef × f, least significant limb first in `p`; p[11], p[12] whole. */
    uint64_t ch = a.coef / 1000000u, cl = a.coef % 1000000u;
    uint64_t p[FRAC_LIMBS + 2];
    memset(p, 0, sizeof p);
    for (int i = 0; i < FRAC_LIMBS; i++) {
        uint64_t limb = f[FRAC_LIMBS - 1 - i];
        p[i] += limb * cl;
        p[i + 1] += limb * ch;
    }
    for (int i = 0; i < FRAC_LIMBS + 1; i++) {
        p[i + 1] += p[i] / 1000000u;
        p[i] %= 1000000u;
    }
    uint64_t whole = p[FRAC_LIMBS] + p[FRAC_LIMBS + 1] * 1000000u;
    t->quad = (int)(((a.coef % 4u) * tint + whole) % 4u);
    uint64_t g[FRAC_LIMBS], cg[FRAC_LIMBS];
    bool any = false;
    for (int l = 0; l < FRAC_LIMBS; l++) {
        g[l] = p[FRAC_LIMBS - 1 - l];
        any = any || g[l] != 0;
    }
    w_t gs = {0, 0, false}, gc = W_ONE;
    if (any) {
        /* 1 - g: the nines' complement plus one at the end. */
        uint64_t carry = 1;
        for (int l = FRAC_LIMBS - 1; l >= 0; l--) {
            uint64_t v = 999999u - g[l] + carry;
            carry = v / 1000000u;
            cg[l] = v % 1000000u;
        }
        gs = limbs_to_w(g);
        gc = limbs_to_w(cg);
    }
    t->low = w_cmp(gs, gc) <= 0;
    t->s = w_mul(gs, W_PI_2);
    t->c = w_mul(gc, W_PI_2);
}

/* a >= 0 in degrees or grads: reduced exactly, as these are decimal. */
static void reduce_decimal(e200_dec a, e200_dec_angle mode, turn *t)
{
    uint64_t full = mode == E200_DEC_DEG ? 360u : 400u, quarter = full / 4u;
    w_t m;
    if (w_cmp(w_dec(a), w_int((int64_t)full)) < 0) {
        m = w_dec(a);
    } else {
        long K = (long)a.exp - 11; /* -9 or more, as a >= 360 */
        if (K >= 0) {
            uint64_t pk = 1;
            for (long i = 0; i < K; i++) pk = pk * 10u % full;
            m = w_int((int64_t)(a.coef % full * pk % full));
        } else {
            m = w_make(false, a.coef % (full * p10[-K]), K);
        }
    }
    int q = 0;
    while (q < 3 && w_cmp(m, w_int((int64_t)(quarter * (uint64_t)(q + 1)))) >= 0) q++;
    w_t rem = w_sub(m, w_int((int64_t)(quarter * (uint64_t)q)));
    w_t crem = w_sub(w_int((int64_t)quarter), rem);
    w_t unit = mode == E200_DEC_DEG ? W_PI_180 : W_PI_200;
    t->quad = q;
    t->low = w_cmp(rem, crem) <= 0;
    t->s = w_mul(rem, unit);
    t->c = w_mul(crem, unit);
}

static void reduce(e200_dec a, e200_dec_angle mode, turn *t)
{
    if (mode != E200_DEC_RAD) {
        reduce_decimal(a, mode, t);
        return;
    }
    w_t w = w_dec(a);
    if (w_cmp(w, W_PI_4) < 0) {
        t->quad = 0;
        t->low = true;
        t->s = w;
        t->c = w_sub(W_PI_2, w);
        return;
    }
    reduce_rad(a, t);
}

/* sin and cos of a in [0, π/4] by their series. */
static w_t sin_k(w_t a)
{
    if (a.c == 0) return a;
    w_t a2 = w_mul(a, a), term = a, sum = a;
    for (int n = 1; n < 40; n++) {
        term = w_negate(w_div_int(w_mul(term, a2), (int64_t)(2 * n) * (2 * n + 1)));
        if (negligible(term, sum)) break;
        sum = w_add(sum, term);
    }
    return sum;
}

static w_t cos_k(w_t a)
{
    w_t a2 = w_mul(a, a), term = W_ONE, sum = W_ONE;
    if (a.c == 0) return sum;
    for (int n = 1; n < 40; n++) {
        term = w_negate(w_div_int(w_mul(term, a2), (int64_t)(2 * n - 1) * (2 * n)));
        if (negligible(term, sum)) break;
        sum = w_add(sum, term);
    }
    return sum;
}

static void sin_cos(e200_dec a, e200_dec_angle mode, w_t *sn, w_t *cs)
{
    bool neg = a.neg && a.coef != 0;
    a.neg = false;
    turn t;
    reduce(a, mode, &t);
    w_t S = t.low ? sin_k(t.s) : cos_k(t.c); /* sin and cos of g quarter turns */
    w_t C = t.low ? cos_k(t.s) : sin_k(t.c);
    switch (t.quad) {
    case 0: *sn = S; *cs = C; break;
    case 1: *sn = C; *cs = w_negate(S); break;
    case 2: *sn = w_negate(S); *cs = w_negate(C); break;
    default: *sn = w_negate(C); *cs = S; break;
    }
    if (neg) *sn = w_negate(*sn);
}

e200_dec_status e200_dec_sin(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    w_t s, c;
    sin_cos(a, mode, &s, &c);
    return w_out(s, out);
}

e200_dec_status e200_dec_cos(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    w_t s, c;
    sin_cos(a, mode, &s, &c);
    return w_out(c, out);
}

e200_dec_status e200_dec_tan(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    w_t s, c;
    sin_cos(a, mode, &s, &c);
    if (c.c == 0) return E200_DEC_BAD_INPUT;
    return w_out(w_div(s, c), out);
}

/* atan in radians. */
static w_t w_atan(w_t x)
{
    bool neg = x.neg;
    x.neg = false;
    if (x.c == 0) return x;
    bool inv = w_cmp(x, W_ONE) > 0;
    if (inv) x = w_div(W_ONE, x);
    for (int i = 0; i < 2; i++) x = w_div(x, w_add(W_ONE, w_sqrt(w_add(W_ONE, w_mul(x, x)))));
    w_t x2 = w_mul(x, x), term = x, sum = x;
    for (int n = 3; n < 99; n += 2) {
        term = w_negate(w_mul(term, x2));
        w_t t = w_div_int(term, n);
        if (negligible(t, sum)) break;
        sum = w_add(sum, t);
    }
    sum = w_mul_int(sum, 4);
    if (inv) sum = w_sub(W_PI_2, sum);
    if (neg) sum = w_negate(sum);
    return sum;
}

/* Radians to `mode`. */
static w_t from_rad(w_t r, e200_dec_angle mode)
{
    if (mode == E200_DEC_DEG) return w_mul(r, W_D180_PI);
    if (mode == E200_DEC_GRAD) return w_mul(r, W_D200_PI);
    return r;
}

/* `n` quarter turns in `mode`, exactly where the mode allows. */
static w_t quarters(int n, e200_dec_angle mode)
{
    if (mode == E200_DEC_DEG) return w_int(90 * n);
    if (mode == E200_DEC_GRAD) return w_int(100 * n);
    return w_mul_int(W_PI_2, n);
}

e200_dec_status e200_dec_atan(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    return w_out(from_rad(w_atan(w_dec(a)), mode), out);
}

/* -1, 0 or 1 for |a| against 1; the caller has the rest. */
static int cmp_one(e200_dec a)
{
    return w_cmp_mag(w_dec(a), W_ONE);
}

e200_dec_status e200_dec_asin(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    int c = cmp_one(a);
    if (c > 0) return E200_DEC_BAD_INPUT;
    if (c == 0) return w_out(quarters(a.neg ? -1 : 1, mode), out);
    if (a.coef == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    w_t x = w_dec(a), ax = w_abs(x);
    /* sqrt(1 - x²) as sqrt((1 - x)(1 + x)), which keeps its digits near 1. */
    w_t den = w_sqrt(w_mul(w_sub(W_ONE, ax), w_add(W_ONE, ax)));
    return w_out(from_rad(w_atan(w_div(x, den)), mode), out);
}

e200_dec_status e200_dec_acos(e200_dec a, e200_dec_angle mode, e200_dec *out)
{
    int c = cmp_one(a);
    if (c > 0) return E200_DEC_BAD_INPUT;
    if (c == 0) {
        if (!a.neg) {
            *out = e200_dec_zero;
            return E200_DEC_OK;
        }
        return w_out(quarters(2, mode), out);
    }
    if (a.coef == 0) return w_out(quarters(1, mode), out);
    /* 2 atan(sqrt((1 - x)/(1 + x))), good over the whole range. */
    w_t x = w_dec(a);
    w_t r = w_sqrt(w_div(w_sub(W_ONE, x), w_add(W_ONE, x)));
    return w_out(from_rad(w_mul_int(w_atan(r), 2), mode), out);
}

e200_dec e200_dec_pi(void)
{
    e200_dec d;
    w_out(W_PI, &d);
    return d;
}

e200_dec_status e200_dec_to_rad(e200_dec a, e200_dec *out)
{
    return w_out(w_mul(w_dec(a), W_PI_180), out);
}

e200_dec_status e200_dec_to_deg(e200_dec a, e200_dec *out)
{
    return w_out(w_mul(w_dec(a), W_D180_PI), out);
}

/* ---- Hours, minutes and seconds ---------------------------------------- */

e200_dec_status e200_dec_to_hr(e200_dec a, e200_dec *out)
{
    w_t x = w_abs(w_dec(a));
    long h = 0;
    w_t hours = {0, 0, false};
    if (x.e >= 15) return w_out(w_dec(a), out); /* no minutes left to see */
    h = w_floor(x);
    w_t t = w_mul_int(w_sub(x, w_int(h)), 100); /* MM.SS... */
    long mm = w_floor(t);
    w_t ss = w_mul_int(w_sub(t, w_int(mm)), 100);
    hours = w_add(w_int(h), w_div_int(w_add(w_int(mm), w_div_int(ss, 60)), 60));
    if (a.neg) hours = w_negate(hours);
    return w_out(hours, out);
}

e200_dec_status e200_dec_to_hms(e200_dec a, e200_dec *out)
{
    w_t x = w_abs(w_dec(a));
    if (x.e >= 15) return w_out(w_dec(a), out);
    long h = w_floor(x);
    w_t t = w_mul_int(w_sub(x, w_int(h)), 60); /* minutes */
    long mm = w_floor(t);
    w_t ss = w_mul_int(w_sub(t, w_int(mm)), 60);
    w_t r = w_add(w_int(h), w_add(w_div_int(w_int(mm), 100), w_div_int(ss, 10000)));
    if (a.neg) r = w_negate(r);
    return w_out(r, out);
}

/* ---- Rectangular and polar ------------------------------------------------- */

e200_dec_status e200_dec_to_polar(e200_dec x, e200_dec y, e200_dec_angle mode, e200_dec *radius,
                                  e200_dec *angle)
{
    w_t wx = w_dec(x), wy = w_dec(y);
    w_t r = w_sqrt(w_add(w_mul(wx, wx), w_mul(wy, wy)));
    w_t th;
    if (wx.c == 0) {
        th = wy.c == 0 ? wy : quarters(wy.neg ? -1 : 1, mode);
    } else if (wy.c == 0) {
        th = wx.neg ? quarters(2, mode) : wy;
    } else {
        w_t a = w_atan(w_div(w_abs(wy), w_abs(wx)));
        if (wx.neg) a = w_sub(W_PI, a);
        if (wy.neg) a = w_negate(a);
        th = from_rad(a, mode);
    }
    e200_dec_status s = w_out(r, radius);
    w_out(th, angle);
    return s;
}

e200_dec_status e200_dec_to_rect(e200_dec radius, e200_dec angle, e200_dec_angle mode,
                                 e200_dec *x, e200_dec *y)
{
    w_t s, c, r = w_dec(radius);
    sin_cos(angle, mode, &s, &c);
    e200_dec_status sx = w_out(w_mul(r, c), x);
    e200_dec_status sy = w_out(w_mul(r, s), y);
    return sx != E200_DEC_OK ? sx : sy;
}

/* ---- Whole numbers --------------------------------------------------------- */

e200_dec e200_dec_ip(e200_dec a)
{
    if (a.coef == 0 || a.exp >= 11) return a;
    if (a.exp < 0) return e200_dec_zero;
    e200_dec r;
    e200_dec_make(a.neg, a.coef / p10[11 - a.exp], 0, &r);
    return r;
}

e200_dec e200_dec_fp(e200_dec a)
{
    e200_dec r;
    e200_dec_sub(a, e200_dec_ip(a), &r); /* exact */
    return r;
}

/* Whether a is a whole number from 0 up. */
static bool whole_of(e200_dec a, w_t *w)
{
    *w = w_dec(a);
    return !w->neg && w_is_int(*w);
}

/* from × (from - 1) × ... for `count` factors, each divided by its place
 * (1, 2, ...) when `comb`, which makes the steps C(from, 1), C(from, 2)
 * and so on: whole numbers, so the division is exact while they fit. The
 * product only grows (count <= from, and count <= from/2 for comb), so it
 * stops at overflow, after a few hundred steps at most. */
static e200_dec_status falling(w_t from, w_t count, bool comb, e200_dec *out)
{
    w_t r = W_ONE;
    for (w_t i = {0, 0, false}; w_cmp(i, count) < 0; i = w_add(i, W_ONE)) {
        r = w_mul(r, w_sub(from, i));
        if (comb) r = w_div(r, w_add(i, W_ONE));
        if (r.e > E200_DEC_EXP_MAX) break;
    }
    return w_out(r, out);
}

e200_dec_status e200_dec_fact(e200_dec n, e200_dec *out)
{
    w_t v;
    if (!whole_of(n, &v)) return E200_DEC_FACT_BAD;
    if (w_cmp(v, w_int(100)) > 0) return exp_out_of_range(false, out);
    return falling(v, v, false, out);
}

e200_dec_status e200_dec_perm(e200_dec n, e200_dec k, e200_dec *out)
{
    w_t vn, vk;
    if (!whole_of(n, &vn) || !whole_of(k, &vk) || w_cmp(vk, vn) > 0) return E200_DEC_BAD_INPUT;
    return falling(vn, vk, false, out);
}

e200_dec_status e200_dec_comb(e200_dec n, e200_dec k, e200_dec *out)
{
    w_t vn, vk;
    if (!whole_of(n, &vn) || !whole_of(k, &vk) || w_cmp(vk, vn) > 0) return E200_DEC_BAD_INPUT;
    w_t other = w_sub(vn, vk);
    if (w_cmp(other, vk) < 0) vk = other;
    return falling(vn, vk, true, out);
}

/* ---- Money ----------------------------------------------------------------- */

/* For a periodic rate r > -1 over n periods: v = (1 + r)^-n and
 * a = (1 - v) / r (n when r is 0), through ln(1 + r) and e^x - 1 so that
 * a small rate keeps its digits. */
static void tvm_parts(w_t r, w_t n, w_t *v, w_t *a)
{
    if (r.c == 0) {
        *v = W_ONE;
        *a = n;
        return;
    }
    w_t l = w_mul(w_negate(n), w_lnp1(r));
    w_t big = w_int(1000000);
    if (w_cmp(l, big) > 0) l = big; /* (1 + r)^-n beyond any number kept */
    if (w_cmp(l, w_negate(big)) < 0) l = w_negate(big);
    /* v directly, as 1 + (v - 1) would lose a small v's digits; v - 1
     * through e^x - 1 for a, which would lose them the other way. */
    *v = w_exp(l);
    *a = w_div(w_negate(w_expm1(l)), r);
}

/* A function of a periodic rate whose zero is searched for: the TVM
 * equation, or a list of cash flows' net present value. */
typedef w_t (*rate_fn)(const void *ctx, w_t r);

typedef struct {
    const w_t *x;
    bool begin;
} tvm_ctx;

/* The TVM equation's value at periodic rate r: zero at the answer. */
static w_t tvm_f(const w_t x[5], bool begin, w_t r)
{
    w_t v, a;
    tvm_parts(r, x[E200_TVM_N], &v, &a);
    w_t b = begin ? w_add(W_ONE, r) : W_ONE;
    w_t pay = w_mul(w_mul(b, x[E200_TVM_PMT]), a);
    return w_add(w_add(x[E200_TVM_PV], pay), w_mul(x[E200_TVM_FV], v));
}

static w_t tvm_at(const void *ctx, w_t r)
{
    const tvm_ctx *t = ctx;
    return tvm_f(t->x, t->begin, r);
}

static int w_sign(w_t a)
{
    return a.c == 0 ? 0 : a.neg ? -1 : 1;
}

/* Secant steps from `guess`, as HP's calculators search from the rate
 * held: the root they find is the one a user expects when there are two. */
static bool rate_secant(rate_fn fn, const void *ctx, w_t guess, w_t *out)
{
    w_t minus_one = w_int(-1);
    w_t r0 = guess, step = w_abs(guess);
    step.e -= 3;
    w_t tiny = w_make(false, 1, -6);
    if (w_cmp(step, tiny) < 0) step = tiny;
    w_t r1 = w_add(r0, step);
    w_t f0 = fn(ctx, r0), f1 = fn(ctx, r1);
    if (f0.c == 0) {
        *out = r0;
        return true;
    }
    for (int it = 0; it < 100; it++) {
        if (f1.c == 0) {
            *out = r1;
            return true;
        }
        w_t df = w_sub(f1, f0);
        if (df.c == 0) return false;
        w_t r2 = w_sub(r1, w_div(w_mul(f1, w_sub(r1, r0)), df));
        if (w_cmp(r2, minus_one) <= 0) r2 = w_div_int(w_add(r1, minus_one), 2);
        w_t diff = w_abs(w_sub(r2, r1)), scale = w_abs(r2);
        scale.e -= 16;
        if (diff.c == 0 || w_cmp(diff, scale) <= 0 || diff.e < -40) {
            *out = r2;
            return true;
        }
        r0 = r1;
        f0 = f1;
        r1 = r2;
        f1 = fn(ctx, r1);
    }
    return false;
}

/* The periodic rate that balances the equation: from the rate held by
 * secant steps, or else the bracket nearest it on a grid of rates from -99%
 * to 10,000% a period (four a decade each way), narrowed by false
 * position (the Illinois way, which never stalls on one side). */
static bool rate_search(rate_fn fn, const void *ctx, w_t guess, w_t *out)
{
    if (rate_secant(fn, ctx, guess, out)) return true;
    enum { COUNT = 1 + 24 + 1 + 33 };
    w_t r[COUNT], f[COUNT];
    int count = 0;
    /* -0.99, -10^(-1/4) ... -10^-6, 0, 10^-6 ... 10^2 in steps of a
     * quarter decade. */
    r[count++] = w_make(true, 99, -2);
    for (int j = 1; j <= 24; j++)
        r[count++] = w_negate(w_exp(w_mul(w_div_int(w_int(-j), 4), W_LN10)));
    r[count++] = w_int(0);
    for (int j = -24; j <= 8; j++) r[count++] = w_exp(w_mul(w_div_int(w_int(j), 4), W_LN10));
    for (int k = 0; k < count; k++) f[k] = fn(ctx, r[k]);
    int best = -1; /* k for the bracket from r[k], or -2 - k for a root at r[k] */
    bool found = false;
    w_t best_dist = {0, 0, false};
    for (int k = 0; k < count; k++) {
        bool root = w_sign(f[k]) == 0;
        bool change = k + 1 < count && w_sign(f[k]) * w_sign(f[k + 1]) < 0;
        if (!root && !change) continue;
        /* How far the guess is from this bracket (0 inside it). */
        w_t lo = r[k], hi = root ? r[k] : r[k + 1], dist = {0, 0, false};
        if (w_cmp(guess, lo) < 0) dist = w_sub(lo, guess);
        else if (w_cmp(guess, hi) > 0) dist = w_sub(guess, hi);
        if (!found || w_cmp(dist, best_dist) < 0) {
            best = root ? -2 - k : k;
            best_dist = dist;
            found = true;
        }
    }
    if (!found) return false;
    if (best <= -2) {
        *out = r[-2 - best];
        return true;
    }
    w_t lo = r[best], hi = r[best + 1], flo = f[best], fhi = f[best + 1];
    w_t c = lo;
    int side = 0;
    for (int it = 0; it < 300; it++) {
        w_t c_new = w_sub(hi, w_div(w_mul(fhi, w_sub(hi, lo)), w_sub(fhi, flo)));
        /* Stay strictly inside the bracket. */
        if (w_cmp(c_new, lo) <= 0 || w_cmp(c_new, hi) >= 0)
            c_new = w_div_int(w_add(lo, hi), 2);
        if (it > 0 && w_cmp(c_new, c) == 0) break;
        c = c_new;
        w_t fc = fn(ctx, c);
        if (fc.c == 0) break;
        if (w_sign(fc) == w_sign(fhi)) {
            hi = c;
            fhi = fc;
            if (side == -1) flo = w_div_int(flo, 2);
            side = -1;
        } else {
            lo = c;
            flo = fc;
            if (side == 1) fhi = w_div_int(fhi, 2);
            side = 1;
        }
        w_t width = w_sub(hi, lo), scale = w_abs(c);
        scale.e -= 17;
        if (w_cmp_mag(width, scale) <= 0 || width.e < -40) break;
    }
    *out = c;
    return true;
}

e200_dec_status e200_dec_tvm(e200_tvm *t, e200_tvm_var which)
{
    w_t x[5];
    for (int k = 0; k < 5; k++) x[k] = w_dec(t->v[k]);
    w_t p = w_dec(t->pyr);
    if (p.c == 0 || p.neg) return E200_DEC_BAD_PYR;
    w_t hundred_p = w_mul_int(p, 100);
    w_t r = w_div(x[E200_TVM_I], hundred_p);
    w_t zero = {0, 0, false};
    if (which != E200_TVM_I && w_cmp(r, w_int(-1)) <= 0) return E200_DEC_NO_SOLUTION;
    w_t b = t->begin ? w_add(W_ONE, r) : W_ONE;
    w_t pv = x[E200_TVM_PV], pmt = x[E200_TVM_PMT], fv = x[E200_TVM_FV];
    w_t v, a, res = zero;
    switch (which) {
    case E200_TVM_PV:
        tvm_parts(r, x[E200_TVM_N], &v, &a);
        res = w_negate(w_add(w_mul(w_mul(b, pmt), a), w_mul(fv, v)));
        break;
    case E200_TVM_PMT: {
        tvm_parts(r, x[E200_TVM_N], &v, &a);
        w_t num = w_add(pv, w_mul(fv, v)), den = w_mul(b, a);
        if (den.c == 0) {
            if (num.c != 0) return E200_DEC_NO_SOLUTION;
        } else {
            res = w_negate(w_div(num, den));
        }
        break;
    }
    case E200_TVM_FV:
        tvm_parts(r, x[E200_TVM_N], &v, &a);
        if (v.c == 0) return E200_DEC_NO_SOLUTION;
        res = w_negate(w_div(w_add(pv, w_mul(w_mul(b, pmt), a)), v));
        break;
    case E200_TVM_N:
        if (r.c == 0) {
            if (pmt.c == 0) return E200_DEC_NO_SOLUTION;
            res = w_negate(w_div(w_add(pv, fv), pmt));
        } else {
            /* PV + k (1 - v) + FV v = 0 with k = b PMT / r. */
            w_t k = w_div(w_mul(b, pmt), r);
            w_t den = w_sub(fv, k);
            if (den.c == 0) return E200_DEC_NO_SOLUTION;
            /* v - 1 = -(PV + FV) / (FV - k), kept whole for a v near 1. */
            w_t vm1 = w_div(w_negate(w_add(pv, fv)), den);
            if (w_cmp(vm1, w_int(-1)) <= 0) return E200_DEC_NO_SOLUTION;
            res = w_negate(w_div(w_lnp1(vm1), w_lnp1(r)));
        }
        break;
    case E200_TVM_I: {
        if (w_cmp(r, w_int(-1)) <= 0) r = zero;
        w_t root;
        tvm_ctx ctx = {x, t->begin};
        if (!rate_search(tvm_at, &ctx, r, &root)) return E200_DEC_NO_SOLUTION;
        res = w_mul(root, hundred_p);
        break;
    }
    }
    return w_out(res, &t->v[which]);
}

/* ---- Cash flows -------------------------------------------------------------- */

typedef struct {
    const e200_cflow *f;
    int n;
} cflow_ctx;

/* The net present value at periodic rate r, and the periods in all. Each
 * group of k equal flows after t periods is CF (1 + r)^-t a(k). */
static w_t npv_at(const e200_cflow *f, int n, w_t r, w_t *periods)
{
    w_t sum = w_dec(f[0].amount), disc = W_ONE, t = {0, 0, false};
    for (int j = 1; j < n; j++) {
        w_t k = w_dec(f[j].count), v, a;
        tvm_parts(r, k, &v, &a);
        sum = w_add(sum, w_mul(w_mul(w_dec(f[j].amount), disc), a));
        disc = w_mul(disc, v);
        t = w_add(t, k);
    }
    if (periods) *periods = t;
    return sum;
}

static w_t npv_fn(const void *ctx, w_t r)
{
    const cflow_ctx *c = ctx;
    return npv_at(c->f, c->n, r, NULL);
}

/* Counts must be whole numbers from 1. */
static bool counts_ok(const e200_cflow *f, int n)
{
    for (int j = 1; j < n; j++) {
        w_t k = w_dec(f[j].count);
        if (!w_is_int(k) || k.neg || k.c == 0) return false;
    }
    return n >= 1;
}

e200_dec_status e200_dec_cflow(const e200_cflow *f, int n, e200_dec rate_pct, e200_cflow_value which,
                               e200_dec *out)
{
    if (!counts_ok(f, n)) return E200_DEC_BAD_INPUT;
    w_t r = w_div_int(w_dec(rate_pct), 100);
    if (w_cmp(r, w_int(-1)) <= 0) return E200_DEC_NO_SOLUTION;
    w_t periods;
    w_t npv = npv_at(f, n, r, &periods);
    w_t v, a;
    tvm_parts(r, periods, &v, &a);
    switch (which) {
    case E200_CFLOW_NUS:
        if (a.c == 0) return E200_DEC_NO_SOLUTION;
        return w_out(w_div(npv, a), out); /* the payment whose present value is NPV */
    case E200_CFLOW_NFV:
        if (v.c == 0) return E200_DEC_NO_SOLUTION;
        return w_out(w_div(npv, v), out);
    default: return w_out(npv, out);
    }
}

e200_dec_status e200_dec_irr(const e200_cflow *f, int n, e200_dec *out)
{
    if (!counts_ok(f, n) || n < 2) return E200_DEC_BAD_INPUT;
    cflow_ctx ctx = {f, n};
    w_t root;
    w_t guess = w_make(false, 1, -2); /* 1% a period */
    if (!rate_search(npv_fn, &ctx, guess, &root)) return E200_DEC_NO_SOLUTION;
    return w_out(w_mul_int(root, 100), out);
}

/* ---- Ratios ------------------------------------------------------------------- */

static int64_t gcd64(int64_t a, int64_t b)
{
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) {
        int64_t t = a % b;
        a = b;
        b = t;
    }
    return a ? a : 1;
}

e200_dec_status e200_dec_ratio(e200_dec v, int64_t a, int64_t b, int64_t c, int64_t d, e200_dec *out)
{
    if (b == 0 || c == 0) return E200_DEC_DIV_ZERO;
    /* Cancelled first, so that a ratio like 1/20 is exact and a tie rounds
     * as one. */
    int64_t g = gcd64(a, c);
    a /= g;
    c /= g;
    g = gcd64(d, b);
    d /= g;
    b /= g;
    w_t t = w_mul(w_mul(w_dec(v), w_int(a)), w_int(d));
    return w_out(w_div(t, w_mul(w_int(b), w_int(c))), out);
}

e200_dec_status e200_dec_affine(e200_dec v, e200_dec add, int64_t a, int64_t b, e200_dec sub,
                                e200_dec *out)
{
    if (b == 0) return E200_DEC_DIV_ZERO;
    w_t t = w_div(w_mul(w_add(w_dec(v), w_dec(add)), w_int(a)), w_int(b));
    return w_out(w_sub(t, w_dec(sub)), out);
}

e200_dec_status e200_dec_muldiv(e200_dec a, e200_dec b, e200_dec c, e200_dec *out)
{
    if (e200_dec_is_zero(c)) return E200_DEC_DIV_ZERO;
    return w_out(w_div(w_mul(w_dec(a), w_dec(b)), w_dec(c)), out);
}

/* A rate as the fraction compounded continuously over a year, and back. */
static bool rate_to_cont(w_t x, e200_rate from, w_t p, w_t *c)
{
    w_t base;
    switch (from) {
    case E200_RATE_NOM: base = w_div(x, w_mul_int(p, 100)); break;
    case E200_RATE_EFF: base = w_div_int(x, 100); break;
    case E200_RATE_PER: base = w_div_int(x, 100); break;
    case E200_RATE_CONT: *c = w_div_int(x, 100); return true;
    default: base = w_div_int(x, 36000); break;
    }
    if (w_cmp(base, w_int(-1)) <= 0) return false;
    w_t l = w_lnp1(base);
    if (from == E200_RATE_NOM || from == E200_RATE_PER) l = w_mul(l, p);
    if (from == E200_RATE_360) l = w_mul_int(l, 365);
    *c = l;
    return true;
}

static w_t rate_from_cont(w_t c, e200_rate to, w_t p)
{
    switch (to) {
    case E200_RATE_NOM: return w_mul(w_expm1(w_div(c, p)), w_mul_int(p, 100));
    case E200_RATE_EFF: return w_mul_int(w_expm1(c), 100);
    case E200_RATE_PER: return w_mul_int(w_expm1(w_div(c, p)), 100);
    case E200_RATE_CONT: return w_mul_int(c, 100);
    default: return w_mul_int(w_expm1(w_div_int(c, 365)), 36000);
    }
}

e200_dec_status e200_dec_rate_pyr(e200_dec value, e200_rate from, e200_dec from_pyr, e200_rate to,
                                  e200_dec to_pyr, e200_dec *out)
{
    w_t p1 = w_dec(from_pyr), p2 = w_dec(to_pyr), c;
    if (p1.c == 0 || p1.neg || p2.c == 0 || p2.neg) return E200_DEC_BAD_PYR;
    if (!rate_to_cont(w_dec(value), from, p1, &c)) return E200_DEC_BAD_INPUT;
    if (w_cmp_mag(c, w_int(100000)) > 0) return exp_out_of_range(c.neg, out);
    return w_out(rate_from_cont(c, to, p2), out);
}

e200_dec_status e200_dec_rate(e200_dec value, e200_rate from, e200_rate to, e200_dec pyr,
                              e200_dec *out)
{
    return e200_dec_rate_pyr(value, from, pyr, to, pyr, out);
}

/* ---- Dates ----------------------------------------------------------------- */

/* Days since 1970-01-01 in the Gregorian calendar (Howard Hinnant's). */
static long days_from_civil(long y, int m, int d)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(long z, int *y, int *m, int *d)
{
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static bool leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int month_days(int y, int m)
{
    static const int len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leap(y) ? 29 : len[m - 1];
}

static const long first_day = -141427;  /* 1582-10-15 */
static const long last_day = 2932896;   /* 9999-12-31 */

static e200_date_order date_order = E200_DATE_YMD;

void e200_dec_set_date_order(e200_date_order order)
{
    date_order = order;
}

e200_date_order e200_dec_date_order(void)
{
    return date_order;
}

e200_dec e200_dec_date_reorder(e200_dec d, e200_date_order from)
{
    e200_date_order now = date_order;
    if (from == now) return d;
    int y, m, dd;
    date_order = from;
    bool ok = e200_dec_date_split(d, &y, &m, &dd);
    date_order = now;
    return ok ? e200_dec_date_make(y, m, dd) : e200_dec_zero;
}

bool e200_dec_date_split(e200_dec dd, int *year, int *month, int *day)
{
    w_t x = w_dec(dd);
    if (x.neg || x.c == 0 || x.e > 3) return false;
    long ip = w_floor(x);
    /* What follows the point: MMDD, or MMYYYY and DDYYYY. */
    long scale = date_order == E200_DATE_YMD ? 10000 : 1000000;
    w_t fr = w_mul_int(w_sub(x, w_int(ip)), scale);
    if (!w_is_int(fr)) return false;
    long rest = w_floor(fr);
    long y, m, d;
    if (date_order == E200_DATE_YMD) {
        y = ip, m = rest / 100, d = rest % 100;
    } else if (date_order == E200_DATE_DMY) {
        d = ip, m = rest / 10000, y = rest % 10000;
    } else {
        m = ip, d = rest / 10000, y = rest % 10000;
    }
    if (y < 1582 || y > 9999 || m < 1 || m > 12 || d < 1 || d > month_days((int)y, (int)m))
        return false;
    long z = days_from_civil(y, (int)m, (int)d);
    if (z < first_day) return false;
    *year = (int)y;
    *month = (int)m;
    *day = (int)d;
    return true;
}

e200_dec e200_dec_date_make(int year, int month, int day)
{
    e200_dec r;
    uint64_t y = (uint64_t)year, m = (uint64_t)month, d = (uint64_t)day;
    if (date_order == E200_DATE_DMY)
        e200_dec_make(false, d * 1000000u + m * 10000u + y, -6, &r);
    else if (date_order == E200_DATE_MDY)
        e200_dec_make(false, m * 1000000u + d * 10000u + y, -6, &r);
    else
        e200_dec_make(false, y * 10000u + m * 100u + d, -4, &r);
    return r;
}

static bool date_days(e200_dec d, long *z)
{
    int y, m, dd;
    if (!e200_dec_date_split(d, &y, &m, &dd)) return false;
    *z = days_from_civil(y, m, dd);
    return true;
}

e200_dec_status e200_dec_date_add(e200_dec d, e200_dec days, e200_dec *out)
{
    long z;
    if (!date_days(d, &z)) return E200_DEC_BAD_DATE;
    w_t n = w_dec(days);
    if (w_cmp_mag(n, w_int(10000000)) > 0) return E200_DEC_BAD_DATE;
    long k = w_floor(w_abs(n));
    z += n.neg ? -k : k;
    if (z < first_day || z > last_day) return E200_DEC_BAD_DATE;
    int y, m, dd;
    civil_from_days(z, &y, &m, &dd);
    *out = e200_dec_date_make(y, m, dd);
    return E200_DEC_OK;
}

/* A day in the 365-day calendar: every year has 365 days, and February
 * 29th is the same day as March 1st (HP Calc's 365/YR: from the 28th to the
 * 29th is one day, from the 29th to March 1st none). */
static long day365(int y, int m, int d)
{
    static const int before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    return (long)y * 365 + before[m - 1] + d;
}

e200_dec_status e200_dec_date_diff(e200_dec d1, e200_dec d2, int basis, e200_dec *out)
{
    int y1, m1, a1, y2, m2, a2;
    if (!e200_dec_date_split(d1, &y1, &m1, &a1) || !e200_dec_date_split(d2, &y2, &m2, &a2))
        return E200_DEC_BAD_DATE;
    long n;
    if (basis == 2) {
        /* 30-day months: a 31st is the 30th; so is a 31st after a 30th. */
        if (a1 == 31) a1 = 30;
        if (a2 == 31 && a1 >= 30) a2 = 30;
        n = (long)(y2 - y1) * 360 + (long)(m2 - m1) * 30 + (a2 - a1);
    } else if (basis == 1) {
        n = day365(y2, m2, a2) - day365(y1, m1, a1);
    } else {
        n = days_from_civil(y2, m2, a2) - days_from_civil(y1, m1, a1);
    }
    *out = e200_dec_from_int(n);
    return E200_DEC_OK;
}

int e200_dec_date_weekday(e200_dec d)
{
    long z;
    if (!date_days(d, &z)) return -1;
    long w = (z + 4) % 7; /* 1970-01-01 was a Thursday */
    return (int)(w < 0 ? w + 7 : w);
}
