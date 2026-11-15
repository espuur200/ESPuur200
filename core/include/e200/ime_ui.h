/* The candidate row of the input method, shared by the apps that take
 * Japanese input: drawing it, and the keys that act on it by what it shows. */
#ifndef E200_IME_UI_H
#define E200_IME_UI_H

#include <stdbool.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/hal.h"
#include "e200/ime.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The candidate list as one inverse row of `cols` cells: numbered
 * candidates, the one in use standing out, and its place in the whole list
 * at the right. Nothing is drawn while the list is not showing. */
void e200_cand_draw(const e200_ime *ime, const e200_grid *g, int col, int row, int cols);

/* Keys that act on the list by what the row of `cols` cells shows: a digit
 * picks from it, PgUp and PgDn change the row. Returns true if the key was
 * used up. */
bool e200_cand_key(e200_ime *ime, const e200_key_event *ev, const e200_font *font, int cols);

#ifdef __cplusplus
}
#endif

#endif
