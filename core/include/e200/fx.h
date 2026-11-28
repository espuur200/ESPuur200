/* Currency rates from the net for HP Calc's Currency conversions: the
 * European Central Bank's daily reference rates (eurofxref-daily.xml,
 * about 30 currencies against the euro), or a file of the same form at
 * another URL (E200_FX_URL).
 *
 * The euro area's former currencies are not in it; they are worked out
 * from the euro by the rates fixed for good in 1999 and 2001 (a Mark is
 * 1/1.95583 euro), so HP Calc's Mark, Franc, Lira and the rest follow the
 * euro.
 *
 * A fetch runs on a worker thread (net.h): one GET, following one
 * redirect, the answer at most 64 KB. The request carries nothing but a
 * generic User-Agent. */
#ifndef E200_FX_H
#define E200_FX_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_FX_RATES_MAX 64
#define E200_FX_DEFAULT_URL "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"

typedef struct {
    char code[4];    /* ISO 4217: "USD" */
    e200_dec per_eur; /* how many of it a euro buys */
} e200_fx_rate;

typedef struct {
    char date[11]; /* the rates' day, YYYY-MM-DD */
    e200_fx_rate r[E200_FX_RATES_MAX];
    int n;
} e200_fx_table;

/* Read the rates from the file's text: its date and each currency with a
 * rate above 0, the euro (1) added. False for anything not of that form:
 * no date, no rate, a code not of three capitals, a rate not a number. */
bool e200_fx_parse(const char *text, size_t len, e200_fx_table *out);

/* How many of `code` a euro buys: from the table, or for a former euro
 * currency from its fixed rate. False when neither has it. */
bool e200_fx_per_eur(const e200_fx_table *t, const char *code, e200_dec *out);

/* A fetch under way. */
typedef struct e200_fx e200_fx;

/* Start fetching `url` on a worker. NULL if the URL is not http(s) or
 * memory or threads ran out. */
e200_fx *e200_fx_start(const char *url);
/* 0 while it runs; 1 when it gave a table (in `out`); -1 when it failed,
 * with the reason in `why` ("no answer", "HTTP 404", "not rates"). */
int e200_fx_poll(e200_fx *f, e200_fx_table *out, char *why, size_t cap);
/* Let it go: freed now if it has ended, else by the worker when it does. */
void e200_fx_free(e200_fx *f);

#ifdef __cplusplus
}
#endif

#endif
