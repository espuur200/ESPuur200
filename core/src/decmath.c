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

e200_dec_status e200_dec_lnp1(e200_dec a, e200_dec *out)
{
    w_t x = w_dec(a);
    w_t one_plus = w_add(W_ONE, x);
    if (one_plus.c == 0) return E200_DEC_LOG_ZERO;
    if (one_plus.neg) return E200_DEC_LOG_NEG;
    if (w_cmp_mag(x, w_make(false, 5, -1)) >= 0) return w_out(w_ln(one_plus), out);
    /* 2 atanh(x / (2 + x)), with no 1 + x to lose the digits of a small x. */
    w_t s = w_div(x, w_add(w_int(2), x));
    w_t s2 = w_mul(s, s), term = s, sum = s;
    for (int n = 3; n < 99; n += 2) {
        term = w_mul(term, s2);
        w_t t = w_div_int(term, n);
        if (negligible(t, sum)) break;
        sum = w_add(sum, t);
    }
    return w_out(w_mul_int(sum, 2), out);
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
