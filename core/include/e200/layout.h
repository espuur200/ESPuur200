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
    e200_region keys;    /* function-key bar at the bottom; rows == 0 for none */
    uint8_t key_w;       /* width of one key's label box in cells */
    uint8_t info_cells;  /* width of the info field inside the key bar, or 0 */
    /* Where the label box of function key i + 1 starts. */
    uint16_t key_col[E200_KEYBAR_MAX_KEYS];
    uint16_t key_row[E200_KEYBAR_MAX_KEYS];
} e200_layout;

/* Rules:
 *  - 14 rows or more: a status row at the top and a key bar at the bottom.
 *  - Fewer than 14 rows: no status row. On a grid of 80 columns or more the
 *    key bar gives its right-hand 16 cells to an info field.
 *  - The key bar shows F1-F10 as boxes without numbers, grouped as on the
 *    HP 200LX so that a key is known by its place: one blank cell between
 *    the keys of a group, a wider gap between groups.
 *  - Fewer than 64 columns: two rows, F1-F4 then F9 at the right, under
 *    them F5-F8 then F10.
 *  - Otherwise one row in groups of F1-F4, F5-F8 and F9-F10.
 * Returns false if the grid is smaller than the supported minimum. */
bool e200_layout_compute(const e200_grid *g, e200_layout *out);

/* The same without a key bar, for a screen whose function keys go
 * elsewhere (the terminal while a session runs). The status row is always
 * shown, as nothing else would carry the info. */
bool e200_layout_compute_no_keys(const e200_grid *g, e200_layout *out);

/* Draw the status row: title on the left, info on the right, and the
 * network icons (indicator.h) at the right end. The icons get their room
 * first and the info next; a title too long for both is cut, down to 8
 * cells, before the info is left out. When the layout has no status row,
 * info goes to the key bar's info field (if any), the icons to the field's
 * right end when the info leaves room, and the title is not shown. */
void e200_status_draw(const e200_grid *g, const e200_layout *l, const char *title,
                      const char *info);

/* Draw the key bar. labels[i] belongs to function key i + 1, centred in its
 * box; NULL or "" leaves the box empty, so that the groups keep their
 * shape. */
void e200_keybar_draw(const e200_grid *g, const e200_layout *l,
                      const char *const labels[E200_KEYBAR_MAX_KEYS]);

#ifdef __cplusplus
}
#endif

#endif
