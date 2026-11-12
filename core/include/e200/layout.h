/* Screen layout as docked regions, measured in cells, plus the two bars
 * every app shares.
 *
 * This is a first rule set. It will change once the editor exists and real
 * screens have been tried. */
#ifndef E200_LAYOUT_H
#define E200_LAYOUT_H

#include <stdbool.h>

#include "e200/grid.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_KEYBAR_MAX_KEYS 10

typedef struct {
    uint16_t col, row, cols, rows;
} e200_region;

typedef struct {
    e200_region status;  /* title bar at the top; rows == 0 when merged away */
    e200_region content; /* everything between the bars */
    e200_region keys;    /* function-key bar at the bottom */
    uint8_t key_slots;   /* labelled keys shown per bar: 8 to 10 */
    uint8_t key_slot_w;  /* width of one key slot in cells */
    uint8_t info_cells;  /* width of the info field inside the key bar, or 0 */
} e200_layout;

/* Rules:
 *  - 14 rows or more: a status row at the top and a key bar at the bottom.
 *  - Fewer than 14 rows: no status row. On a grid of 80 columns or more the
 *    key bar gives its right-hand 16 cells to an info field.
 *  - Fewer than 64 columns: the key bar takes two rows of five keys.
 *  - Otherwise key slots are at least 8 cells wide and as many as fit, up
 *    to ten.
 * Returns false if the grid is smaller than the supported minimum. */
bool e200_layout_compute(const e200_grid *g, e200_layout *out);

/* Draw the status row: title on the left, info on the right. When the
 * layout has no status row, info goes to the key bar's info field (if any)
 * and the title is not shown. */
void e200_status_draw(const e200_grid *g, const e200_layout *l, const char *title,
                      const char *info);

/* Draw the key bar. labels[i] belongs to function key i + 1; NULL or ""
 * shows only the key number. */
void e200_keybar_draw(const e200_grid *g, const e200_layout *l,
                      const char *const labels[E200_KEYBAR_MAX_KEYS]);

#ifdef __cplusplus
}
#endif

#endif
