/* A menu bar with pull-down menus, after the HP 200LX's: the bar takes the
 * top row of the screen while it is open, the menu under the chosen title
 * drops down in a framed box with a shadow, and every title and item has
 * a letter that chooses it, drawn underlined. Items show their shortcut at
 * the right, a check mark at the left, and dimmed when they cannot be
 * chosen now.
 *
 * The app keeps the tables (static data) and an e200_menu_state, opens the
 * menu on E200_KEY_MENU (Alt alone or the Menu key, hal.h) and passes keys
 * to e200_menu_key while it is open. A chosen item comes back as its
 * command number, which the app carries out. */
#ifndef E200_MENU_H
#define E200_MENU_H

#include <stdbool.h>

#include "e200/grid.h"
#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* The text, with '&' before the letter that chooses it; NULL makes a
     * separator. */
    const char *label;
    const char *keys; /* the shortcut shown at the right, or NULL */
    int cmd;          /* given back when chosen; greater than 0 */
} e200_menu_item;

typedef struct {
    const char *title; /* with '&' before its letter */
    const e200_menu_item *items;
    int count; /* 0: the title is a command of its own, `cmd` (Memo's Quit) */
    int cmd;
} e200_menu;

/* What the app says about a command now. */
#define E200_MENU_CHECKED  0x01u
#define E200_MENU_DISABLED 0x02u
typedef unsigned (*e200_menu_flags_fn)(const void *ctx, int cmd);

typedef struct {
    const e200_menu *menus;
    int count;
    e200_menu_flags_fn flags; /* may be NULL: every item plain */
    const void *ctx;
} e200_menu_bar;

typedef struct {
    bool open; /* the bar is shown */
    bool down; /* and the menu under the chosen title */
    int menu;  /* the chosen title */
    int item;  /* the chosen item while down */
} e200_menu_state;

/* Show the bar with the first title chosen and nothing dropped down. */
void e200_menu_open(e200_menu_state *s);

/* Alt and a letter with the bar closed: open the menu with that letter,
 * dropped down. Returns false, changing nothing, if no title has it. */
bool e200_menu_open_letter(const e200_menu_bar *bar, e200_menu_state *s, uint32_t ch);

/* Take a key while the bar is open. Every key is used. Returns the command
 * of the item chosen (the bar is then closed), or 0. Left and Right move
 * between titles, Down or Enter drops a menu, Up and Down move in it, a
 * letter chooses the title or item that has it, Enter the item shown;
 * Esc or F9 closes the menu and then the bar, and Menu closes both. A
 * touch (E200_KEY_POINTER) on a title drops its menu, on an item chooses
 * it, anywhere else closes the bar. */
int e200_menu_key(const e200_menu_bar *bar, e200_menu_state *s, const e200_key_event *ev);

/* The menus drawn since e200_menu_frame (the host calls it as it starts a
 * frame): how many places a touch can choose. Zero when no bar was shown. */
void e200_menu_frame(void);
int e200_menu_touch_targets(void);

/* Draw the bar on `row` across the grid and the open menu below it, over
 * whatever is there, keeping above row `bottom` (the key bar). A menu
 * taller than the rows between loses its separators first, then scrolls
 * to keep the chosen item in sight. */
void e200_menu_draw(const e200_menu_bar *bar, const e200_menu_state *s, const e200_grid *g,
                    int row, int bottom);

/* Labels with '&' before their letter, shared with dialog.h: the letter
 * in lower case (0 for none), the width in cells without the '&', and
 * drawing with the letter underlined (returns the cells used). */
uint32_t e200_label_letter(const char *label);
int e200_label_cells(const e200_font *font, const char *label);
int e200_label_put(const e200_grid *g, int col, int row, const char *label, int max,
                   unsigned attrs);

/* A box over the screen, as the menus, dialogs and the apps' message boxes
 * draw it: paper inside a frame, `w` x `h` cells from (col, row) and
 * `extra_px` pixels more at the foot; with `shadow`, a 50% grey shadow
 * half a cell wide (at least 2 pixels) right of it and under it; with a
 * title, its first row inverse with the title centred. */
void e200_box_draw(const e200_grid *g, int col, int row, int w, int h, int extra_px,
                   const char *title, bool shadow);

#ifdef __cplusplus
}
#endif

#endif
