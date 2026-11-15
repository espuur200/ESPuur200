#include "e200/ime_ui.h"

#include <stdio.h>

#define CAND_ROW_MAX 9     /* candidates on one row, picked with 1 to 9 */
#define CAND_COUNT_CELLS 9 /* room for the "12/100" at the end of the row */

/* The candidate list is shown a row at a time: as many as fit in `cols`
 * cells, nine at most. Find the row that holds the candidate in use. */
static void cand_page(const e200_ime *ime, const e200_font *font, int cols, int *first,
                      int *count)
{
    int sel = 0, total = e200_ime_candidates(ime, &sel);
    int avail = cols - CAND_COUNT_CELLS;
    *first = *count = 0;
    for (int i = 0; i < total;) {
        int start = i, used = 0, n = 0;
        while (i < total && n < CAND_ROW_MAX) {
            /* A digit, a space, the text and a space after it. */
            int w = 3 + e200_text_cells(font, e200_ime_candidate(ime, i));
            if (n > 0 && used + w > avail) break;
            used += w;
            n++;
            i++;
        }
        if (sel < i) {
            *first = start;
            *count = n;
            return;
        }
    }
}

bool e200_cand_key(e200_ime *ime, const e200_key_event *ev, const e200_font *font, int cols)
{
    int total = e200_ime_candidates(ime, NULL);
    if (total == 0 || (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT))) return false;
    int first, count;
    cand_page(ime, font, cols, &first, &count);
    if (ev->key == E200_KEY_CHAR && ev->ch >= '1' && ev->ch <= '9') {
        int i = (int)(ev->ch - '1');
        if (i < count) e200_ime_pick(ime, first + i);
        return true;
    }
    if (ev->key == E200_KEY_PAGE_DOWN) {
        e200_ime_pick(ime, first + count < total ? first + count : 0);
        return true;
    }
    if (ev->key == E200_KEY_PAGE_UP) {
        e200_ime_pick(ime, first > 0 ? first - 1 : total - 1);
        return true;
    }
    return false;
}

void e200_cand_draw(const e200_ime *ime, const e200_grid *g, int col, int row, int cols)
{
    int sel = 0, total = e200_ime_candidates(ime, &sel);
    if (total == 0) return;
    int first, count;
    cand_page(ime, g->font, cols, &first, &count);
    e200_grid_fill(g, col, row, cols, 1, E200_ATTR_INVERSE);
    int x = 0, avail = cols - CAND_COUNT_CELLS;
    for (int i = 0; i < count && x + 3 <= avail; i++) {
        unsigned attrs = first + i == sel ? E200_ATTR_NORMAL : E200_ATTR_INVERSE;
        char num[3] = {(char)('1' + i), ' ', '\0'};
        x += e200_grid_put(g, col + x, row, num, 2, attrs);
        x += e200_grid_put(g, col + x, row, e200_ime_candidate(ime, first + i), avail - x - 1,
                           attrs);
        x += 1;
    }
    char place[16];
    int n = snprintf(place, sizeof place, "%d/%d", sel + 1, total);
    e200_grid_put(g, col + cols - n - 1, row, place, n, E200_ATTR_INVERSE);
}
