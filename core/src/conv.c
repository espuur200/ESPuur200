/* HP Calc's Conversions without a screen (conv.h). */
#include "e200/conv.h"

#include <stdio.h>
#include <string.h>

#define SQ "\xC2\xB2"
#define CU "\xC2\xB3"
#define DEG "\xC2\xB0"

/* Metres. A US survey foot is 1200/3937 m; chains and rods are of them. */
static const e200_unit length[] = {
    {"miles", "mile", 1609344, 1000},
    {"yards", "yard", 9144, 10000},
    {"feet", "foot", 3048, 10000},
    {"inches", "inch", 254, 10000},
    {"kilometers", "km", 1000, 1},
    {"meters", "meter", 1, 1},
    {"centimeters", "cm", 1, 100},
    {"millimeters", "mm", 1, 1000},
    {"nautical miles", "mi NAUT", 1852, 1},
    {"US survey miles", "mi US", 6336000, 3937},
    {"chains", "chain", 79200, 3937},
    {"rods", "rod", 19800, 3937},
    {"US survey feet", "ft US", 1200, 3937},
    {"fathoms", "fathom", 18288, 10000},
};

/* Square metres: the squares of the lengths; the acre the international. */
static const e200_unit area[] = {
    {"square miles", "mile" SQ, 2589988110336LL, 1000000},
    {"square yards", "yard" SQ, 83612736, 100000000},
    {"square feet", "foot" SQ, 9290304, 100000000},
    {"square inches", "inch" SQ, 64516, 100000000},
    {"square kilometers", "km" SQ, 1000000, 1},
    {"hectares", "ha", 10000, 1},
    {"square meters", "m" SQ, 1, 1},
    {"square centimeters", "cm" SQ, 1, 10000},
    {"acres", "acre", 40468564224LL, 10000000},
    {"square US survey feet", "ft US" SQ, 1440000, 15499969},
    {"square US survey miles", "mi US" SQ, 40144896000000LL, 15499969},
    {"square rods", "rod" SQ, 392040000, 15499969},
    {"square chains", "chain" SQ, 6272640000LL, 15499969},
};

/* Cubic metres: US liquid gallons and their parts, the US bushel of
 * 2150.42 cubic inches. */
static const e200_unit volume[] = {
    {"gallons", "gallon", 3785411784LL, 1000000000000LL},
    {"quarts", "quart", 946352946, 1000000000000LL},
    {"pints", "pint", 473176473, 1000000000000LL},
    {"liters", "liter", 1, 1000},
    {"cubic yards", "yard" CU, 764554857984LL, 1000000000000LL},
    {"cubic feet", "foot" CU, 28316846592LL, 1000000000000LL},
    {"cubic inches", "inch" CU, 16387064, 1000000000000LL},
    {"cubic meters", "m" CU, 1, 1},
    {"cups", "cup", 473176473, 2000000000000LL},
    {"fluid ounces", "oz FL", 3785411784LL, 128000000000000LL},
    {"tablespoons", "tbsp", 3785411784LL, 256000000000000LL},
    {"teaspoons", "tsp", 3785411784LL, 768000000000000LL},
    {"milliliters", "ml", 1, 1000000},
    {"imperial gal", "gal IMP", 454609, 100000000},
    {"bushels", "bushel", 3523907016688LL, 100000000000000LL},
    {"pecks", "peck", 3523907016688LL, 400000000000000LL},
};

/* Kilograms: the avoirdupois pound; tons and hundredweights the US short. */
static const e200_unit mass[] = {
    {"pounds", "lb", 45359237, 100000000},
    {"ounces", "oz", 45359237, 1600000000},
    {"troy ounces", "oz T", 311034768, 10000000000LL},
    {"kilograms", "kg", 1, 1},
    {"grams", "g", 1, 1000},
    {"milligrams", "mg", 1, 1000000},
    {"tons", "ton", 90718474, 100000},
    {"hundredweight", "100wt", 45359237, 1000000},
    {"metric tons", "ton M", 1000, 1},
};

static const e200_unit temp[] = {
    {"Degrees Fahrenheit", DEG "F", 0, 1},
    {"Degrees Celsius", DEG "C", 0, 1},
    {"Degrees Rankine", DEG "R", 0, 1},
    {"Kelvins", "K", 0, 1},
};

static const struct {
    const e200_unit *u;
    int n, per_page;
} kinds[E200_CONV_KINDS] = {
    {NULL, 0, E200_CURRENCIES_PER_PAGE},
    {length, (int)(sizeof length / sizeof length[0]), 8},
    {area, (int)(sizeof area / sizeof area[0]), 8},
    {volume, (int)(sizeof volume / sizeof volume[0]), 8},
    {mass, (int)(sizeof mass / sizeof mass[0]), 9},
    {temp, (int)(sizeof temp / sizeof temp[0]), 4},
};

int e200_conv_units(e200_conv_kind k)
{
    return (unsigned)k < E200_CONV_KINDS ? kinds[k].n : 0;
}

const e200_unit *e200_conv_unit(e200_conv_kind k, int i)
{
    return i >= 0 && i < e200_conv_units(k) ? &kinds[k].u[i] : NULL;
}

int e200_conv_per_page(e200_conv_kind k)
{
    return (unsigned)k < E200_CONV_KINDS ? kinds[k].per_page : 1;
}

/* Temperatures: kelvins are (v + offset) × scale, the scale 5/9 for °F and
 * °R and 1 for °C and K; from one to another in one step, rounded once. */
static void temp_unit(int i, e200_dec *offset, int64_t *scale_num, int64_t *scale_den)
{
    static const char *const offsets[4] = {"459.67", "273.15", "0", "0"};
    e200_dec_parse(offsets[i], offset);
    *scale_num = i == 0 || i == 2 ? 5 : 1;
    *scale_den = i == 0 || i == 2 ? 9 : 1;
}

e200_dec_status e200_conv(e200_conv_kind k, int from, int to, e200_dec v, e200_dec *out)
{
    const e200_unit *a = e200_conv_unit(k, from), *b = e200_conv_unit(k, to);
    if (!a || !b) return E200_DEC_BAD_INPUT;
    if (from == to) {
        *out = v;
        return E200_DEC_OK;
    }
    if (k == E200_CONV_TEMP) {
        e200_dec oi, oj;
        int64_t ni, di, nj, dj;
        temp_unit(from, &oi, &ni, &di);
        temp_unit(to, &oj, &nj, &dj);
        /* v_to = (v + o_from) × s_from / s_to - o_to */
        return e200_dec_affine(v, oi, ni * dj, di * nj, oj, out);
    }
    return e200_dec_ratio(v, a->num, a->den, b->num, b->den, out);
}

void e200_currency_defaults(e200_currency c[E200_CURRENCIES])
{
    static const struct {
        const char *name, *rate, *code;
    } d[] = {
        {"Dollar", "1", "USD"},          {"Yen", "123", "JPY"},        {"Mark", "1.58", "DEM"},
        {"Franc", "5.33", "FRF"},        {"Lira", "1450", "ITL"},      {"Pound", "0.642", "GBP"},
        {"Canadian $", "1.28", "CAD"},   {"Peseta", "112", "ESP"},     {"Escudo", "142", "PTE"},
        {"Guilder", "1.77", "NLG"},      {"Swiss Franc", "1.45", "CHF"},
        {"Belgian Franc", "32.4", "BEF"}, {"Krona", "7.08", "SEK"},    {"Australian $", "1.48", "AUD"},
        {"Peso", "3.1", "MXN"},          {"Rupee", "28.7", "INR"},
    };
    memset(c, 0, sizeof(e200_currency) * E200_CURRENCIES);
    for (int i = 0; i < E200_CURRENCIES; i++) c[i].rate = c[i].fetched = e200_dec_zero;
    for (size_t i = 0; i < sizeof d / sizeof d[0]; i++) {
        snprintf(c[i].name, sizeof c[i].name, "%s", d[i].name);
        snprintf(c[i].code, sizeof c[i].code, "%s", d[i].code);
        e200_dec_parse(d[i].rate, &c[i].rate);
    }
}

int e200_currency_apply(e200_currency *c, const e200_fx_table *t)
{
    e200_dec base, p;
    if (!c[0].code[0] || !e200_fx_per_eur(t, c[0].code, &base)) return -1;
    int found = 0;
    for (int i = 0; i < E200_CURRENCIES; i++) {
        if (!c[i].code[0] || !e200_fx_per_eur(t, c[i].code, &p)) continue;
        e200_dec r;
        if (e200_dec_failed(e200_dec_muldiv(p, e200_dec_from_int(1), base, &r))) continue;
        c[i].fetched = r;
        if (!c[i].typed) c[i].rate = r;
        found++;
    }
    return found;
}

e200_dec_status e200_currency_convert(const e200_currency *c, int from, int to, e200_dec v,
                                      e200_dec *out)
{
    if (from < 0 || from >= E200_CURRENCIES || to < 0 || to >= E200_CURRENCIES)
        return E200_DEC_BAD_INPUT;
    if (e200_dec_is_zero(c[from].rate) || e200_dec_is_zero(c[to].rate)) return E200_DEC_DIV_ZERO;
    if (from == to) {
        *out = v;
        return E200_DEC_OK;
    }
    return e200_dec_muldiv(v, c[to].rate, c[from].rate, out);
}
