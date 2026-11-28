/* Decimal numbers (dec.h).
 *
 * Each operation works on whole numbers wide enough to hold at least 13
 * digits of the exact result, then rounds once to 12 in pack(). Rounding
 * half away from zero needs only the digits dropped, never what lies
 * beyond them: the exact result is at least what is kept plus the dropped
 * digits, and less than one more unit of the last dropped digit, so it is
 * at least half exactly when the dropped digits are. */
#include "e200/dec.h"

#include <string.h>

#define COEF_MIN 100000000000ULL   /* 10^11 */
#define COEF_LIMIT 1000000000000ULL /* 10^12 */

const e200_dec e200_dec_zero = {0, 0, false};

static const uint64_t pow10_table[20] = {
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

static int digit_count(uint64_t c)
{
    int n = 1;
    while (n < 20 && c >= pow10_table[n]) n++;
    return n;
}

static e200_dec largest(bool neg)
{
    e200_dec d = {COEF_LIMIT - 1, E200_DEC_EXP_MAX, neg};
    return d;
}

/* The number c × 10^e, rounded to 12 digits. */
static e200_dec_status pack(bool neg, uint64_t c, long e, e200_dec *out)
{
    if (c == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    int n = digit_count(c);
    long sci = e + n - 1;
    if (n > E200_DEC_DIGITS) {
        uint64_t p = pow10_table[n - E200_DEC_DIGITS];
        uint64_t rem = c % p;
        c /= p;
        if (rem >= p - rem) c++;
        if (c == COEF_LIMIT) {
            c = COEF_MIN;
            sci++;
        }
    } else {
        c *= pow10_table[E200_DEC_DIGITS - n];
    }
    if (sci > E200_DEC_EXP_MAX) {
        *out = largest(neg);
        return E200_DEC_OVERFLOW;
    }
    if (sci < -E200_DEC_EXP_MAX) {
        *out = e200_dec_zero;
        return E200_DEC_UNDERFLOW;
    }
    out->coef = c;
    out->exp = (int16_t)sci;
    out->neg = neg;
    return E200_DEC_OK;
}

e200_dec_status e200_dec_make(bool neg, uint64_t c, long e, e200_dec *out)
{
    return pack(neg, c, e, out);
}

bool e200_dec_failed(e200_dec_status s)
{
    return s >= E200_DEC_DIV_ZERO;
}

const char *e200_dec_message(e200_dec_status s)
{
    switch (s) {
    case E200_DEC_OVERFLOW: return "Overflow";
    case E200_DEC_DIV_ZERO: return "Can't divide by 0";
    case E200_DEC_INVALID: return "Can't take square root of a negative number";
    case E200_DEC_LOG_ZERO: return "Can't take logarithm of 0";
    case E200_DEC_LOG_NEG: return "Can't take logarithm of negative number";
    case E200_DEC_POW_ZERO_ZERO: return "Can't raise 0 to 0 power";
    case E200_DEC_POW_ZERO_NEG: return "Can't raise 0 to a negative power";
    case E200_DEC_POW_NEG_FRAC: return "Can't raise negative number to a noninteger power";
    case E200_DEC_FACT_BAD: return "Can't take factorial of negative number or noninteger";
    case E200_DEC_BAD_INPUT: return "Invalid Input";
    case E200_DEC_NO_SOLUTION: return "No solution";
    case E200_DEC_BAD_PYR: return "Invalid P/YR";
    case E200_DEC_BAD_DATE: return "Invalid date";
    case E200_DEC_NO_DATA: return "Insufficient data";
    default: return NULL;
    }
}

e200_dec e200_dec_from_int(int64_t v)
{
    bool neg = v < 0;
    uint64_t m = neg ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    e200_dec d;
    pack(neg, m, 0, &d);
    return d;
}

bool e200_dec_is_zero(e200_dec a)
{
    return a.coef == 0;
}

e200_dec e200_dec_neg(e200_dec a)
{
    if (a.coef != 0) a.neg = !a.neg;
    return a;
}

e200_dec e200_dec_abs(e200_dec a)
{
    a.neg = false;
    return a;
}

/* -1, 0, 1 for |a| against |b|. */
static int cmp_mag(e200_dec a, e200_dec b)
{
    if (a.coef == 0 || b.coef == 0) return (a.coef != 0) - (b.coef != 0);
    if (a.exp != b.exp) return a.exp < b.exp ? -1 : 1;
    if (a.coef != b.coef) return a.coef < b.coef ? -1 : 1;
    return 0;
}

int e200_dec_cmp(e200_dec a, e200_dec b)
{
    bool an = a.neg && a.coef != 0, bn = b.neg && b.coef != 0;
    if (an != bn) return an ? -1 : 1;
    int m = cmp_mag(a, b);
    return an ? -m : m;
}

e200_dec_status e200_dec_add(e200_dec a, e200_dec b, e200_dec *out)
{
    if (b.coef == 0) {
        *out = a;
        return E200_DEC_OK;
    }
    if (a.coef == 0) {
        *out = b;
        return E200_DEC_OK;
    }
    if (cmp_mag(a, b) < 0) {
        e200_dec t = a;
        a = b;
        b = t;
    }
    /* Both with six more digits; b moved right to a's scale, keeping
     * whether anything fell off. */
    int d = a.exp - b.exp;
    uint64_t big = a.coef * 1000000u;
    uint64_t small = b.coef * 1000000u;
    bool lost = false;
    if (d >= 19) {
        small = 0;
        lost = true;
    } else if (d > 0) {
        lost = small % pow10_table[d] != 0;
        small /= pow10_table[d];
    }
    uint64_t sum;
    if (a.neg == b.neg) {
        sum = big + small;
    } else {
        sum = big - small;
        /* What fell off made b a little bigger: take one unit, and the
         * part of it left over only ever rounds as the digits kept say
         * (see the top of the file). Anything lost means d > 6, so the
         * difference keeps at least 17 digits. */
        if (lost) sum--;
    }
    return pack(a.neg, sum, (long)a.exp - 17, out);
}

e200_dec_status e200_dec_sub(e200_dec a, e200_dec b, e200_dec *out)
{
    return e200_dec_add(a, e200_dec_neg(b), out);
}

e200_dec_status e200_dec_mul(e200_dec a, e200_dec b, e200_dec *out)
{
    if (a.coef == 0 || b.coef == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    /* The 24-digit product in two halves of 12 digits, from halves of 6. */
    const uint64_t m6 = 1000000u;
    uint64_t ah = a.coef / m6, al = a.coef % m6;
    uint64_t bh = b.coef / m6, bl = b.coef % m6;
    uint64_t mid = ah * bl + al * bh;            /* < 2 × 10^12 */
    uint64_t low = al * bl + (mid % m6) * m6;    /* < 2 × 10^12 */
    uint64_t high = ah * bh + mid / m6 + low / COEF_LIMIT;
    low %= COEF_LIMIT;
    /* high has 11 or 12 digits; with six of low that is at least 17. */
    uint64_t c = high * m6 + low / m6;
    bool neg = a.neg != b.neg;
    return pack(neg, c, (long)a.exp + b.exp - 22 + 6, out);
}

e200_dec_status e200_dec_div(e200_dec a, e200_dec b, e200_dec *out)
{
    if (b.coef == 0) return E200_DEC_DIV_ZERO;
    if (a.coef == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    /* 18 digits of the quotient of the coefficients by long division:
     * the first is 0 to 9, as both have 12 digits. */
    uint64_t r = a.coef, q = 0;
    for (int i = 0; i < 18; i++) {
        q = q * 10 + r / b.coef;
        r = (r % b.coef) * 10;
    }
    bool neg = a.neg != b.neg;
    return pack(neg, q, (long)a.exp - b.exp - 17, out);
}

e200_dec_status e200_dec_sqrt(e200_dec a, e200_dec *out)
{
    if (a.coef == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    if (a.neg) return E200_DEC_INVALID;
    /* a = M × 10^(a.exp - 11 - s), with M the coefficient followed by s
     * zeros, s chosen to make the power even and M at least 26 digits, so
     * that its root has 13 or more. The root is found digit by digit, two
     * digits of M at a time, as by hand. */
    int s = 14;
    if ((a.exp - 11 - s) % 2 != 0) s = 15;
    int total = E200_DEC_DIGITS + s;
    char digits[E200_DEC_DIGITS + 15];
    uint64_t c = a.coef;
    for (int i = E200_DEC_DIGITS - 1; i >= 0; i--) {
        digits[i] = (char)(c % 10);
        c /= 10;
    }
    memset(digits + E200_DEC_DIGITS, 0, (size_t)s);
    uint64_t root = 0, rem = 0;
    int i = 0;
    while (i < total) {
        uint64_t group;
        if (i == 0 && total % 2 != 0) {
            group = (uint64_t)digits[0];
            i = 1;
        } else {
            group = (uint64_t)digits[i] * 10u + (uint64_t)digits[i + 1];
            i += 2;
        }
        rem = rem * 100u + group;
        uint64_t x = 0;
        while (x < 9 && (20u * root + x + 1) * (x + 1) <= rem) x++;
        rem -= (20u * root + x) * x;
        root = root * 10u + x;
    }
    return pack(false, root, ((long)a.exp - 11 - s) / 2, out);
}

e200_dec_status e200_dec_round_places(e200_dec a, int places, e200_dec *out)
{
    if (a.coef == 0) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    long unit = (long)a.exp - 11; /* the power of ten of the last digit */
    long target = -(long)places;
    if (unit >= target) {
        *out = a;
        return E200_DEC_OK;
    }
    long k = target - unit;
    if (k > E200_DEC_DIGITS) {
        *out = e200_dec_zero;
        return E200_DEC_OK;
    }
    uint64_t p = pow10_table[k];
    uint64_t q = a.coef / p, rem = a.coef % p;
    if (rem >= p - rem) q++;
    return pack(a.neg, q, target, out);
}

e200_dec_status e200_dec_parse(const char *s, e200_dec *out)
{
    if (!s) return E200_DEC_INVALID;
    const char *p = s;
    bool neg = false;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    uint64_t c = 0;
    int kept = 0;       /* significant digits in c */
    long scale = 0;     /* the value is c × 10^scale */
    bool any = false, point = false;
    for (;; p++) {
        if (*p == '.') {
            if (point) return E200_DEC_INVALID;
            point = true;
            continue;
        }
        if (*p < '0' || *p > '9') break;
        any = true;
        int dgt = *p - '0';
        if (kept < 18) {
            if (c != 0 || dgt != 0) {
                c = c * 10u + (uint64_t)dgt;
                kept++;
            }
            if (point) scale--;
        } else if (!point) {
            scale++; /* a digit past those kept, before the point */
        }
    }
    if (!any) return E200_DEC_INVALID;
    if (*p == 'e' || *p == 'E') {
        p++;
        bool eneg = false;
        if (*p == '+' || *p == '-') eneg = *p++ == '-';
        if (*p < '0' || *p > '9') return E200_DEC_INVALID;
        long e = 0;
        for (; *p >= '0' && *p <= '9'; p++)
            if (e < 100000) e = e * 10 + (*p - '0');
        scale += eneg ? -e : e;
    }
    if (*p != '\0') return E200_DEC_INVALID;
    return pack(neg, c, scale, out);
}

/* The 12 digits of a coefficient as characters. */
static void coef_digits(uint64_t c, char d[E200_DEC_DIGITS])
{
    for (int i = E200_DEC_DIGITS - 1; i >= 0; i--) {
        d[i] = (char)('0' + c % 10);
        c /= 10;
    }
}

/* Digits that matter: 12 less the trailing zeros, at least 1. */
static int significant(const char d[E200_DEC_DIGITS])
{
    int n = E200_DEC_DIGITS;
    while (n > 1 && d[n - 1] == '0') n--;
    return n;
}

/* A small string builder that never overruns. */
typedef struct {
    char *buf;
    size_t cap, len;
} text;

static void put(text *t, char ch)
{
    if (t->len + 1 < t->cap) t->buf[t->len++] = ch;
    if (t->cap > 0) t->buf[t->len < t->cap ? t->len : t->cap - 1] = '\0';
}

static void put_str(text *t, const char *s)
{
    while (*s) put(t, *s++);
}

static void put_exp(text *t, long e)
{
    char tmp[8];
    int n = 0;
    put(t, 'e');
    if (e < 0) {
        put(t, '-');
        e = -e;
    }
    do {
        tmp[n++] = (char)('0' + e % 10);
        e /= 10;
    } while (e > 0 && n < (int)sizeof tmp);
    while (n > 0) put(t, tmp[--n]);
}

/* The whole part: `n` digits from d (zeros past the 12th), with commas. */
static void put_whole(text *t, const char d[E200_DEC_DIGITS], int n, bool commas)
{
    for (int i = 0; i < n; i++) {
        put(t, i < E200_DEC_DIGITS ? d[i] : '0');
        int left = n - 1 - i;
        if (commas && left > 0 && left % 3 == 0) put(t, ',');
    }
}

void e200_dec_to_string(e200_dec a, char *out, size_t cap)
{
    text t = {out, cap, 0};
    if (cap > 0) out[0] = '\0';
    if (a.coef == 0) {
        put(&t, '0');
        return;
    }
    char d[E200_DEC_DIGITS];
    coef_digits(a.coef, d);
    int n = significant(d);
    if (a.neg) put(&t, '-');
    put(&t, d[0]);
    if (n > 1) {
        put(&t, '.');
        for (int i = 1; i < n; i++) put(&t, d[i]);
    }
    if (a.exp != 0) put_exp(&t, a.exp);
}

/* d.ddd with `places` digits after the point, then the exponent. */
static void put_sci(text *t, e200_dec a, int places)
{
    char d[E200_DEC_DIGITS];
    coef_digits(a.coef, d);
    if (a.neg && a.coef != 0) put(t, '-');
    put(t, d[0]);
    if (places > 0) put(t, '.');
    for (int i = 1; i <= places; i++) put(t, d[i]);
    put_exp(t, a.coef == 0 ? 0 : a.exp);
}

e200_dec e200_dec_round_sig(e200_dec a, int sig)
{
    if (sig < 1) sig = 1;
    if (a.coef == 0 || sig >= E200_DEC_DIGITS) return a;
    uint64_t p = pow10_table[E200_DEC_DIGITS - sig];
    uint64_t q = a.coef / p, rem = a.coef % p;
    if (rem >= p - rem) q++;
    e200_dec r;
    pack(a.neg, q, (long)a.exp - 11 + (E200_DEC_DIGITS - sig), &r);
    return r;
}

static void format_all(text *t, e200_dec a, bool commas)
{
    if (a.coef == 0) {
        put(t, '0');
        return;
    }
    char d[E200_DEC_DIGITS];
    coef_digits(a.coef, d);
    int n = significant(d);
    if (a.exp >= 0 && a.exp < E200_DEC_DIGITS) {
        if (a.neg) put(t, '-');
        put_whole(t, d, a.exp + 1, commas);
        if (n > a.exp + 1) {
            put(t, '.');
            for (int i = a.exp + 1; i < n; i++) put(t, d[i]);
        }
    } else if (a.exp < 0 && -a.exp - 1 + n <= E200_DEC_DIGITS) {
        if (a.neg) put(t, '-');
        put_str(t, "0.");
        for (int i = 0; i < -a.exp - 1; i++) put(t, '0');
        for (int i = 0; i < n; i++) put(t, d[i]);
    } else {
        put_sci(t, a, n - 1);
    }
}

/* `a` with `places` digits after the point, the whole part from r. */
static void put_fixed(text *t, e200_dec r, int places, bool commas)
{
    char d[E200_DEC_DIGITS];
    coef_digits(r.coef, d);
    if (r.neg && r.coef != 0) put(t, '-');
    if (r.coef != 0 && r.exp >= 0)
        put_whole(t, d, r.exp + 1, commas);
    else
        put(t, '0');
    put(t, '.');
    for (int i = 1; i <= places; i++) {
        long k = r.coef == 0 ? -1 : (long)r.exp + i; /* the digit for 10^-i */
        put(t, k >= 0 && k < E200_DEC_DIGITS ? d[k] : '0');
    }
}

static void format_fix(text *t, e200_dec a, int places, bool commas)
{
    const int asked = places;
    e200_dec r;
    e200_dec_round_places(a, places, &r);
    if (a.coef != 0 && r.coef == 0) {
        /* Too small for the places: as many as its first digit needs. */
        int need = -a.exp;
        if (need > E200_DEC_DIGITS - 1) {
            put_sci(t, e200_dec_round_sig(a, places + 1), places);
            return;
        }
        e200_dec_round_places(a, need, &r);
        put_fixed(t, r, need, commas);
        return;
    }
    /* No more than 12 digits in all: fewer places for a long whole part. */
    if (r.coef != 0 && r.exp >= 0 && r.exp + 1 + places > E200_DEC_DIGITS) {
        places = E200_DEC_DIGITS - (r.exp + 1);
        if (places < 0) places = 0;
        e200_dec_round_places(a, places, &r);
    }
    if (r.coef != 0 && r.exp >= E200_DEC_DIGITS) {
        put_sci(t, e200_dec_round_sig(a, asked + 1), asked);
        return;
    }
    put_fixed(t, r, places, commas);
}

static void format_eng(text *t, e200_dec a, int places)
{
    e200_dec r = e200_dec_round_sig(a, places + 1);
    if (r.coef == 0) {
        put_sci(t, r, places);
        return;
    }
    long e3 = r.exp >= 0 ? r.exp / 3 * 3 : -((-(long)r.exp + 2) / 3 * 3);
    int whole = (int)(r.exp - e3) + 1; /* 1 to 3 */
    int shown = places + 1 > whole ? places + 1 : whole;
    char d[E200_DEC_DIGITS];
    coef_digits(r.coef, d);
    if (r.neg) put(t, '-');
    for (int i = 0; i < whole; i++) put(t, d[i]);
    if (shown > whole) put(t, '.');
    for (int i = whole; i < shown; i++) put(t, i < E200_DEC_DIGITS ? d[i] : '0');
    put_exp(t, e3);
}

void e200_dec_format(e200_dec a, e200_dec_style style, int places, bool commas, char *out,
                     size_t cap)
{
    text t = {out, cap, 0};
    if (cap > 0) out[0] = '\0';
    if (places < 0) places = 0;
    if (places > E200_DEC_PLACES_MAX) places = E200_DEC_PLACES_MAX;
    switch (style) {
    case E200_DEC_FIX: format_fix(&t, a, places, commas); break;
    case E200_DEC_SCI: put_sci(&t, e200_dec_round_sig(a, places + 1), places); break;
    case E200_DEC_ENG: format_eng(&t, a, places); break;
    case E200_DEC_ALL:
    default: format_all(&t, a, commas); break;
    }
}
