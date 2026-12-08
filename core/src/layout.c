#include "e200/layout.h"

#include <string.h>

#include "e200/indicator.h"

#define SHORT_SCREEN_ROWS 14
#define TITLE_KEEP_CELLS 8 /* a title is cut for the info down to this */
#define NARROW_SCREEN_COLS 64
#define INFO_FIELD_CELLS 16
#define GROUP_GAP_MIN_PX 6 /* between groups and before the info field */

/* The boxes in pixels, as HP Calc's: two pixels apart inside a group, a
 * wider gap between groups (2 and 8 between boxes of 61 on its 640-wide
 * screen), so that a key is known by its place. The minimum of 6 lets
 * Cancel fit a box beside the info field on 640x200 at 16 dots. */
static void place_keys(const e200_grid *g, e200_layout *out, bool narrow)
{
    int cw = g->font->cell_w;
    int group = GROUP_GAP_MIN_PX;
    int k = E200_KEYBAR_KEY_GAP;
    int left = g->origin_x;
    int avail = (g->cols - out->info_cells) * cw - (out->info_cells ? group : 0);
    if (narrow) {
        /* Two rows of four keys, a gap, then one key at the right edge. */
        int w = (avail - 3 * k - group) / 5;
        out->key_px = (uint16_t)w;
        for (int i = 0; i < 8; i++) {
            out->key_x[i] = (int16_t)(left + (i % 4) * (w + k));
            out->key_row[i] = (uint16_t)(out->keys.row + i / 4);
        }
        for (int i = 8; i < 10; i++) {
            out->key_x[i] = (int16_t)(left + avail - w);
            out->key_row[i] = (uint16_t)(out->keys.row + i - 8);
        }
        return;
    }
    /* One row: 10 boxes, 7 small gaps inside the groups (3 + 3 + 1), and
     * the two group gaps share what is left over. */
    int w = (avail - 7 * k - 2 * group) / 10;
    int spare = avail - 10 * w - 7 * k;
    int gap[2] = {spare / 2, spare - spare / 2};
    out->key_px = (uint16_t)w;
    int x = left;
    for (int i = 0; i < E200_KEYBAR_MAX_KEYS; i++) {
        out->key_x[i] = (int16_t)x;
        out->key_row[i] = out->keys.row;
        x += w + (i == 3 ? gap[0] : i == 7 ? gap[1] : k);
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
    if (!g || !l || l->keys.rows == 0 || l->key_px == 0) return;
    e200_grid_fill(g, 0, l->keys.row, g->cols - l->info_cells, l->keys.rows, E200_ATTR_NORMAL);

    int w = l->key_px, cw = g->font->cell_w;
    for (int i = 0; i < E200_KEYBAR_MAX_KEYS; i++) {
        e200_rect box = e200_grid_rect(g, 0, l->key_row[i], 1, 1);
        box.x = l->key_x[i];
        box.w = (int16_t)w;
        e200_fb_fill_rect(g->fb, box, E200_BLACK);
        const char *label = labels ? labels[i] : NULL;
        if (!label || !*label) continue;
        /* Centred to the pixel: the text is drawn through a grid whose
         * cell (0, row) starts where the label does. */
        int cells = e200_text_cells(g->font, label);
        if (cells > w / cw) cells = w / cw;
        e200_grid at = *g;
        at.origin_x = (int16_t)(box.x + (w - cells * cw) / 2);
        e200_grid_put(&at, 0, l->key_row[i], label, cells, E200_ATTR_INVERSE);
    }

    /* On two rows, a blank pixel line keeps a box from running into the
     * one below it. */
    if (l->keys.rows == 2 && g->fb) {
        e200_rect r = e200_grid_rect(g, 0, l->keys.row, g->cols, 1);
        e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_WHITE);
    }
}
