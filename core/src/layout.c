#include "e200/layout.h"

#include <string.h>

#include "e200/indicator.h"

#define SHORT_SCREEN_ROWS 14
#define TITLE_KEEP_CELLS 8 /* a title is cut for the info down to this */
#define NARROW_SCREEN_COLS 64
#define INFO_FIELD_CELLS 16
#define GROUP_GAP_MIN 2 /* blank cells between groups, beyond a key's own one */

static void place_keys(const e200_grid *g, e200_layout *out, bool narrow)
{
    int avail = g->cols - out->info_cells;
    if (narrow) {
        /* Two rows of four keys, a gap, then one key at the right edge:
         * 5 boxes, 3 blank cells inside the group and the gap. */
        int w = (avail - 3 - 1 - GROUP_GAP_MIN) / 5;
        out->key_w = (uint8_t)w;
        for (int i = 0; i < 8; i++) {
            out->key_col[i] = (uint16_t)((i % 4) * (w + 1));
            out->key_row[i] = (uint16_t)(out->keys.row + i / 4);
        }
        for (int i = 8; i < 10; i++) {
            out->key_col[i] = (uint16_t)(avail - w);
            out->key_row[i] = (uint16_t)(out->keys.row + i - 8);
        }
        return;
    }
    /* One row: 10 boxes, 7 blank cells inside the groups (3 + 3 + 1) and
     * two gaps, which take what is left over. */
    int w = (avail - 7 - 2 * (1 + GROUP_GAP_MIN)) / 10;
    int gap = (avail - 10 * w - 7) / 2; /* includes the blank cell after a key */
    out->key_w = (uint8_t)w;
    static const int group_of[E200_KEYBAR_MAX_KEYS] = {0, 0, 0, 0, 1, 1, 1, 1, 2, 2};
    static const int first_of[3] = {0, 4, 8};
    for (int i = 0; i < E200_KEYBAR_MAX_KEYS; i++) {
        int grp = group_of[i];
        int start = grp == 0 ? 0 : grp == 1 ? 4 * (w + 1) - 1 + gap : 8 * (w + 1) - 2 + 2 * gap;
        out->key_col[i] = (uint16_t)(start + (i - first_of[grp]) * (w + 1));
        out->key_row[i] = out->keys.row;
    }
}

static bool compute(const e200_grid *g, e200_layout *out, bool keys)
{
    if (!g || !out) return false;
    memset(out, 0, sizeof *out);
    if (g->cols < E200_GRID_MIN_COLS || g->rows < E200_GRID_MIN_ROWS) return false;

    bool merged = keys && g->rows < SHORT_SCREEN_ROWS;
    bool narrow = g->cols < NARROW_SCREEN_COLS;
    int status_rows = merged ? 0 : 1;
    int key_rows = !keys ? 0 : narrow ? 2 : 1;

    out->status = (e200_region){0, 0, g->cols, (uint16_t)status_rows};
    out->keys = (e200_region){0, (uint16_t)(g->rows - key_rows), g->cols, (uint16_t)key_rows};
    out->content = (e200_region){0, (uint16_t)status_rows, g->cols,
                                 (uint16_t)(g->rows - status_rows - key_rows)};
    if (!keys) return true;

    out->info_cells = (merged && !narrow && g->cols >= 80) ? INFO_FIELD_CELLS : 0;
    place_keys(g, out, narrow);
    return true;
}

bool e200_layout_compute(const e200_grid *g, e200_layout *out)
{
    return compute(g, out, true);
}

bool e200_layout_compute_no_keys(const e200_grid *g, e200_layout *out)
{
    return compute(g, out, false);
}

/* The title in at most `max` cells. One that is cut keeps a trailing " *"
 * (the editor's mark for unsaved changes), cutting the name before it. */
static void put_title(const e200_grid *g, int row, const char *title, int width, int max)
{
    size_t len = strlen(title);
    bool mark = len >= 2 && strcmp(title + len - 2, " *") == 0;
    if (width <= max || !mark || max < 4 || len - 2 >= 256) {
        e200_grid_put(g, 1, row, title, max, E200_ATTR_INVERSE);
        return;
    }
    char name[256];
    memcpy(name, title, len - 2);
    name[len - 2] = '\0';
    int used = e200_grid_put(g, 1, row, name, max - 2, E200_ATTR_INVERSE);
    e200_grid_put(g, 1 + used, row, " *", 2, E200_ATTR_INVERSE);
}

void e200_status_draw(const e200_grid *g, const e200_layout *l, const char *title,
                      const char *info)
{
    if (!g || !l) return;
    int icons = e200_indicator_cells();
    if (l->status.rows > 0) {
        /* From the right: the network icons, the info, then the title in
         * what is left, cut short rather than hiding the info. */
        int row = l->status.row;
        e200_grid_fill(g, 0, row, g->cols, 1, E200_ATTR_INVERSE);
        int right = g->cols - 1; /* the first cell past the info */
        if (icons > 0 && icons + 2 <= g->cols / 2) {
            right -= icons;
            e200_indicator_draw(g, right, row, E200_ATTR_INVERSE);
            right--;
        }
        int title_w = title ? e200_text_cells(g->font, title) : 0;
        int info_w = info ? e200_text_cells(g->font, info) : 0;
        int info_col = right - info_w;
        int title_max = right - 1;
        if (info_w > 0) {
            int keep = title_w < TITLE_KEEP_CELLS ? title_w : TITLE_KEEP_CELLS;
            if (info_col > 1 + keep)
                title_max = info_col - 2;
            else
                info_w = 0;
        }
        if (title && title_max > 0) put_title(g, row, title, title_w, title_max);
        if (info_w > 0) e200_grid_put(g, info_col, row, info, info_w, E200_ATTR_INVERSE);
    } else if (l->info_cells > 0) {
        int col = g->cols - l->info_cells;
        int row = l->keys.row + l->keys.rows - 1;
        e200_grid_fill(g, col, row, l->info_cells, 1, E200_ATTR_INVERSE);
        int w = info ? e200_grid_put(g, col + 1, row, info, l->info_cells - 2, E200_ATTR_INVERSE)
                     : 0;
        /* The icons at the field's right end, when the info leaves room. */
        int icon_col = g->cols - 1 - icons;
        if (icons > 0 && icon_col > col + 1 + w) e200_indicator_draw(g, icon_col, row, E200_ATTR_INVERSE);
    }
}

void e200_keybar_draw(const e200_grid *g, const e200_layout *l,
                      const char *const labels[E200_KEYBAR_MAX_KEYS])
{
    if (!g || !l || l->keys.rows == 0 || l->key_w == 0) return;
    e200_grid_fill(g, 0, l->keys.row, g->cols - l->info_cells, l->keys.rows, E200_ATTR_NORMAL);

    int w = l->key_w;
    for (int i = 0; i < E200_KEYBAR_MAX_KEYS; i++) {
        int col = l->key_col[i], row = l->key_row[i];
        e200_grid_fill(g, col, row, w, 1, E200_ATTR_INVERSE);
        const char *label = labels ? labels[i] : NULL;
        if (!label || !*label) continue;
        int cells = e200_text_cells(g->font, label);
        int pad = cells < w ? (w - cells) / 2 : 0;
        e200_grid_put(g, col + pad, row, label, w - pad, E200_ATTR_INVERSE);
    }

    /* On two rows, a blank pixel line keeps a box from running into the
     * one below it. */
    if (l->keys.rows == 2 && g->fb) {
        e200_rect r = e200_grid_rect(g, 0, l->keys.row, g->cols, 1);
        e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, 0);
    }
}
