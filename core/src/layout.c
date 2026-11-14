#include "e200/layout.h"

#include <stdio.h>
#include <string.h>

#define SHORT_SCREEN_ROWS 14
#define NARROW_SCREEN_COLS 64
#define INFO_FIELD_CELLS 16
#define KEY_SLOT_MIN_W 8

bool e200_layout_compute(const e200_grid *g, e200_layout *out)
{
    if (!g || !out) return false;
    memset(out, 0, sizeof *out);
    if (g->cols < E200_GRID_MIN_COLS || g->rows < E200_GRID_MIN_ROWS) return false;

    bool merged = g->rows < SHORT_SCREEN_ROWS;
    bool narrow = g->cols < NARROW_SCREEN_COLS;
    int status_rows = merged ? 0 : 1;
    int key_rows = narrow ? 2 : 1;

    out->status = (e200_region){0, 0, g->cols, (uint16_t)status_rows};
    out->keys = (e200_region){0, (uint16_t)(g->rows - key_rows), g->cols, (uint16_t)key_rows};
    out->content = (e200_region){0, (uint16_t)status_rows, g->cols,
                                 (uint16_t)(g->rows - status_rows - key_rows)};

    if (narrow) {
        out->key_slots = E200_KEYBAR_MAX_KEYS;
        out->key_slot_w = (uint8_t)(g->cols / 5);
        out->info_cells = 0;
    } else {
        out->info_cells = (merged && g->cols >= 80) ? INFO_FIELD_CELLS : 0;
        int avail = g->cols - out->info_cells;
        int slots = avail / KEY_SLOT_MIN_W;
        if (slots > E200_KEYBAR_MAX_KEYS) slots = E200_KEYBAR_MAX_KEYS;
        out->key_slots = (uint8_t)slots;
        out->key_slot_w = (uint8_t)(avail / slots);
    }
    return true;
}

void e200_status_draw(const e200_grid *g, const e200_layout *l, const char *title,
                      const char *info)
{
    if (!g || !l) return;
    if (l->status.rows > 0) {
        int row = l->status.row;
        e200_grid_fill(g, 0, row, g->cols, 1, E200_ATTR_INVERSE);
        if (title) e200_grid_put(g, 1, row, title, g->cols - 2, E200_ATTR_INVERSE);
        if (info) {
            int w = e200_text_cells(g->font, info);
            int col = g->cols - 1 - w;
            int title_end = 1 + (title ? e200_text_cells(g->font, title) : 0);
            if (col > title_end) e200_grid_put(g, col, row, info, w, E200_ATTR_INVERSE);
        }
    } else if (l->info_cells > 0) {
        int col = g->cols - l->info_cells;
        int row = l->keys.row + l->keys.rows - 1;
        e200_grid_fill(g, col, row, l->info_cells, 1, E200_ATTR_INVERSE);
        if (info) e200_grid_put(g, col + 1, row, info, l->info_cells - 2, E200_ATTR_INVERSE);
    }
}

void e200_keybar_draw(const e200_grid *g, const e200_layout *l,
                      const char *const labels[E200_KEYBAR_MAX_KEYS])
{
    if (!g || !l || l->key_slots == 0) return;
    int per_row = l->keys.rows == 2 ? 5 : l->key_slots;
    int keys_cols = g->cols - l->info_cells;

    for (int r = 0; r < l->keys.rows; r++)
        e200_grid_fill(g, 0, l->keys.row + r, keys_cols, 1, E200_ATTR_NORMAL);

    for (int i = 0; i < l->key_slots; i++) {
        int row = l->keys.row + i / per_row;
        int col = (i % per_row) * l->key_slot_w;
        char num[4];
        snprintf(num, sizeof num, "%d", i + 1);
        int nw = e200_grid_put(g, col, row, num, l->key_slot_w, E200_ATTR_NORMAL);
        /* The label fills the slot except for a one-cell gap on the right. */
        int label_w = l->key_slot_w - nw - 1;
        const char *label = labels ? labels[i] : NULL;
        if (label_w > 0 && label && *label) {
            /* A wide slot starts the label one cell in, so that a glyph with
             * no left margin does not merge with the key number. */
            int pad = l->key_slot_w >= 12 ? 1 : 0;
            if (pad) e200_grid_fill(g, col + nw, row, 1, 1, E200_ATTR_INVERSE);
            e200_grid_put_field(g, col + nw + pad, row, label_w - pad, label,
                                E200_ATTR_INVERSE);
        }
    }
}
