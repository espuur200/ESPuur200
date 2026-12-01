#define _POSIX_C_SOURCE 200809L /* localtime_r */
/* Dates and times as a person reads and types them (datefmt.h). */
#include "e200/datefmt.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "e200/dec.h"

static e200_date_style style_now = E200_DF_ISO;
static bool h12_now;

static const char *const style_names[E200_DF_COUNT] = {
    "YYYY-MM-DD", "YYYY/MM/DD", "DD/MM/YYYY", "MM/DD/YYYY", "DD.MM.YYYY", "DD-MMM-YYYY",
};

static const char *const months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

const char *e200_datefmt_name(e200_date_style style)
{
    return (unsigned)style < E200_DF_COUNT ? style_names[style] : style_names[0];
}

static bool same_word(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return *a == *b;
}

bool e200_datefmt_parse_style(const char *name, e200_date_style *out)
{
    for (int i = 0; i < E200_DF_COUNT; i++)
        if (same_word(name, style_names[i])) {
            *out = (e200_date_style)i;
            return true;
        }
    return false;
}

void e200_datefmt_set(e200_date_style style, bool h12)
{
    style_now = (unsigned)style < E200_DF_COUNT ? style : E200_DF_ISO;
    h12_now = h12;
    e200_date_order order = E200_DATE_YMD;
    if (style_now == E200_DF_MDY_SLASH)
        order = E200_DATE_MDY;
    else if (style_now == E200_DF_DMY_SLASH || style_now == E200_DF_DMY_DOT ||
             style_now == E200_DF_DMY_MON)
        order = E200_DATE_DMY;
    e200_dec_set_date_order(order);
}

e200_date_style e200_datefmt_style(void)
{
    return style_now;
}

bool e200_datefmt_12h(void)
{
    return h12_now;
}

static void put_date(char *out, size_t cap, int y, int m, int d, bool short_year)
{
    if (m < 1 || m > 12) m = 1;
    int yy = short_year ? y % 100 : y;
    const char *yf = short_year ? "%02d" : "%04d";
    char ys[8];
    snprintf(ys, sizeof ys, yf, yy);
    switch (style_now) {
    case E200_DF_YMD_SLASH: snprintf(out, cap, "%s/%02d/%02d", ys, m, d); break;
    case E200_DF_DMY_SLASH: snprintf(out, cap, "%02d/%02d/%s", d, m, ys); break;
    case E200_DF_MDY_SLASH: snprintf(out, cap, "%02d/%02d/%s", m, d, ys); break;
    case E200_DF_DMY_DOT: snprintf(out, cap, "%02d.%02d.%s", d, m, ys); break;
    case E200_DF_DMY_MON: snprintf(out, cap, "%02d-%s-%s", d, months[m - 1], ys); break;
    default: snprintf(out, cap, "%s-%02d-%02d", ys, m, d); break;
    }
}

void e200_datefmt_date(char *out, size_t cap, int year, int month, int day)
{
    put_date(out, cap, year, month, day, false);
}

void e200_datefmt_date_short(char *out, size_t cap, int year, int month, int day)
{
    put_date(out, cap, year, month, day, true);
}

int e200_datefmt_date_short_cells(void)
{
    return style_now == E200_DF_DMY_MON ? 9 : 8;
}

void e200_datefmt_time(char *out, size_t cap, int hour, int minute)
{
    if (!h12_now) {
        snprintf(out, cap, "%02d:%02d", hour, minute);
        return;
    }
    int h = hour % 12 == 0 ? 12 : hour % 12;
    snprintf(out, cap, "%d:%02d %s", h, minute, hour < 12 ? "am" : "pm");
}

void e200_datefmt_time_short(char *out, size_t cap, int hour, int minute)
{
    if (!h12_now) {
        snprintf(out, cap, "%02d:%02d", hour, minute);
        return;
    }
    int h = hour % 12 == 0 ? 12 : hour % 12;
    snprintf(out, cap, "%2d:%02d%c", h, minute, hour < 12 ? 'a' : 'p');
}

int e200_datefmt_time_short_cells(void)
{
    return h12_now ? 6 : 5;
}

void e200_datefmt_when(char *out, size_t cap, int64_t unix_s)
{
    time_t t = (time_t)unix_s;
    struct tm tm;
    if (unix_s <= 0 || !localtime_r(&t, &tm)) {
        snprintf(out, cap, "--");
        return;
    }
    char d[24], h[16];
    e200_datefmt_date(d, sizeof d, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    e200_datefmt_time(h, sizeof h, tm.tm_hour, tm.tm_min);
    snprintf(out, cap, "%s %s", d, h);
}

/* ---- Reading ----------------------------------------------------------------- */

/* The numbers and month names of `text`, in order: a number's value and
 * digit count, or a month (1-12) with digits 0. */
typedef struct {
    long value;
    int digits;
} token;

static int tokens(const char *p, token *out, int max)
{
    int n = 0;
    while (*p) {
        if (isdigit((unsigned char)*p)) {
            long v = 0;
            int k = 0;
            while (isdigit((unsigned char)*p)) {
                if (k < 6) v = v * 10 + (*p - '0');
                k++;
                p++;
            }
            if (n == max) return -1;
            out[n++] = (token){v, k};
        } else if (isalpha((unsigned char)*p)) {
            char w[16];
            size_t k = 0;
            while (isalpha((unsigned char)*p)) {
                if (k + 1 < sizeof w) w[k++] = (char)tolower((unsigned char)*p);
                p++;
            }
            w[k] = '\0';
            int m = 0;
            for (int i = 0; i < 12 && !m && k >= 3; i++)
                if (w[0] == tolower((unsigned char)months[i][0]) && w[1] == months[i][1] &&
                    w[2] == months[i][2])
                    m = i + 1;
            if (!m || n == max) return -1;
            out[n++] = (token){m, 0};
        } else {
            p++;
        }
    }
    return n;
}

static bool leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static bool on_calendar(int y, int m, int d)
{
    static const int len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1970 || y > 2099 || m < 1 || m > 12 || d < 1) return false;
    return d <= (m == 2 && leap(y) ? 29 : len[m - 1]);
}

bool e200_datefmt_parse_date(const char *text, int *year, int *month, int *day)
{
    token t[4];
    int n = tokens(text, t, 4);
    if (n != 3) return false;
    /* Which token is the year, the month and the day. */
    int yi = 0, mi = 1, di = 2;
    if (t[0].digits != 4) {
        switch (style_now) {
        case E200_DF_DMY_SLASH:
        case E200_DF_DMY_DOT:
        case E200_DF_DMY_MON: di = 0, mi = 1, yi = 2; break;
        case E200_DF_MDY_SLASH: mi = 0, di = 1, yi = 2; break;
        default: break;
        }
    }
    /* A month's name is a month wherever it is. */
    if (t[di].digits == 0 || t[yi].digits == 0) return false;
    if (t[mi].digits > 2 || t[di].digits > 2) return false;
    if (t[yi].digits != 2 && t[yi].digits != 4) return false;
    int y = (int)t[yi].value + (t[yi].digits == 2 ? 2000 : 0);
    int m = (int)t[mi].value, d = (int)t[di].value;
    if (!on_calendar(y, m, d)) return false;
    *year = y;
    *month = m;
    *day = d;
    return true;
}

bool e200_datefmt_parse_time(const char *text, int *hour, int *minute)
{
    const char *p = text;
    long part[3] = {0, 0, 0};
    int n = 0;
    int half = 0; /* 1 am, 2 pm */
    while (*p) {
        if (isdigit((unsigned char)*p)) {
            if (n == 3 || half) return false;
            long v = 0;
            int k = 0;
            while (isdigit((unsigned char)*p)) {
                v = v * 10 + (*p - '0');
                if (++k > 2) return false;
                p++;
            }
            part[n++] = v;
        } else if (isalpha((unsigned char)*p)) {
            char c = (char)tolower((unsigned char)*p++);
            if (half || n == 0) return false;
            if (c == 'a')
                half = 1;
            else if (c == 'p')
                half = 2;
            else
                return false;
            if (tolower((unsigned char)*p) == 'm') p++;
            if (isalpha((unsigned char)*p)) return false;
        } else {
            p++;
        }
    }
    if (n < 2) return false;
    long h = part[0], m = part[1];
    if (m > 59 || part[2] > 59) return false;
    if (half) {
        if (h < 1 || h > 12) return false;
        h = h % 12 + (half == 2 ? 12 : 0);
    } else if (h > 23) {
        return false;
    }
    *hour = (int)h;
    *minute = (int)m;
    return true;
}

const char *e200_datefmt_time_pattern(void)
{
    return h12_now ? "H:MM am/pm" : "HH:MM";
}
