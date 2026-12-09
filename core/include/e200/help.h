/* Help after the HP 200LX's: topics with cross-references, an index and
 * Back, as in Memo and the Calculator of the Connectivity Pack.
 *
 * An app's help is a book of pages, static text. In a page's text, a
 * cross-reference is written {label|id}, where id names another page of
 * the book; a line ends at '\n'. Lines are wrapped to the window at
 * spaces; a line that has two spaces or more after its first word (a key
 * and what it does) goes on under the text after them, so that a list of
 * keys keeps its columns when it wraps.
 *
 * Keys: Tab or Right goes to the next cross-reference, Shift+Tab or Left
 * to the one before; Enter follows it; Up and Down scroll a line, PgUp and
 * PgDn (also F6 and F7) a page, Home and End to the ends; F1 is the index
 * (the book's first page), F3 the page on using help (id "help") when the
 * book has one, F8 or Backspace goes back; Esc or F9 closes. */
#ifndef E200_HELP_H
#define E200_HELP_H

#include <stdbool.h>

#include "e200/grid.h"
#include "e200/hal.h"
#include "e200/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *id;
    const char *title;
    const char *text;
} e200_help_page;

typedef struct {
    const char *name; /* on the status row: "Notes help" */
    const e200_help_page *pages;
    int count; /* pages[0] is the index */
} e200_help_book;

#define E200_HELP_BACK 16

typedef struct {
    const e200_help_book *book;
    int page;
    int top;  /* the first row shown */
    int link; /* the cross-reference chosen on the page, or -1 */
    int rows; /* rows of text at the last draw, for paging */
    int width;                /* and its width in cells */
    const e200_font *font;    /* and its font */
    int back_page[E200_HELP_BACK], back_top[E200_HELP_BACK];
    int nback;
} e200_help;

/* A page whose text is this one shows the notice of the smoothed fonts in
 * use instead (e200_font_notice), and this text when there is none. */
extern const char e200_help_fonts_notice[];

/* Open the page with `id` (NULL or unknown: the index). */
void e200_help_open(e200_help *h, const e200_help_book *book, const char *id);

/* Take a key. Returns false when help is closed. */
bool e200_help_key(e200_help *h, const e200_key_event *ev);

/* Draw the page over the layout's content, with the status row and the
 * key bar. */
void e200_help_draw(e200_help *h, const e200_grid *g, const e200_layout *l);

/* The id of the page shown. */
const char *e200_help_page_id(const e200_help *h);

/* The apps' books (help_text.c). */
extern const e200_help_book e200_notes_help;
extern const e200_help_book e200_calc_help;
extern const e200_help_book e200_term_help;
extern const e200_help_book e200_launcher_help;
extern const e200_help_book e200_filer_help;
extern const e200_help_book e200_setup_help;

#ifdef __cplusplus
}
#endif

#endif
