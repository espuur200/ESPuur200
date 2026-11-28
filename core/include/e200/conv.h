/* HP Calc's Conversions (User's Guide, chapter 16) without a screen: the
 * units of length, area, volume, mass and temperature with the 200LX's
 * labels, and the currencies with their rates.
 *
 * Each unit is an exact fraction of the SI unit (the US survey foot is
 * 1200/3937 m), and a conversion is one multiplication and one division
 * at 18 digits, rounded once; temperatures are one step of (v + offset) ×
 * scale too. Each result is the true value correctly rounded to 12 digits
 * (but for ties beyond the 18th). A currency's rate is how much of
 * it a unit of the first is worth; a rate of 0 leaves it out. */
#ifndef E200_CONV_H
#define E200_CONV_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_CONV_CURRENCY = 0,
    E200_CONV_LENGTH,
    E200_CONV_AREA,
    E200_CONV_VOLUME,
    E200_CONV_MASS,
    E200_CONV_TEMP,
    E200_CONV_KINDS
} e200_conv_kind;

typedef struct {
    const char *label; /* HP Calc's long label: "nautical miles" */
    const char *name;  /* its key: "mi NAUT" */
    int64_t num, den;  /* the SI unit's num / den of it (temperatures: unused) */
} e200_unit;

/* The units of a kind other than currency, and how many to a page. */
int e200_conv_units(e200_conv_kind k);
const e200_unit *e200_conv_unit(e200_conv_kind k, int i);
int e200_conv_per_page(e200_conv_kind k);
/* `v` of unit `from` in unit `to`. */
e200_dec_status e200_conv(e200_conv_kind k, int from, int to, e200_dec v, e200_dec *out);

#define E200_CURRENCIES 21
#define E200_CURRENCY_NAME_MAX 15
#define E200_CURRENCIES_PER_PAGE 7

typedef struct {
    char name[E200_CURRENCY_NAME_MAX + 1]; /* "" for an empty place */
    e200_dec rate;                         /* 0: left out */
} e200_currency;

/* HP Calc's sixteen, with its rates of 1993, and five empty places. */
void e200_currency_defaults(e200_currency c[E200_CURRENCIES]);
/* `v` of currency `from` in currency `to`; E200_DEC_DIV_ZERO when either
 * rate is 0. */
e200_dec_status e200_currency_convert(const e200_currency *c, int from, int to, e200_dec v,
                                      e200_dec *out);

#ifdef __cplusplus
}
#endif

#endif
