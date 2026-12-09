/* Dialog boxes after the HP 200LX's: a framed box with a title bar and a
 * shadow, holding text fields, check boxes, lines of text and buttons. A
 * box sits in the middle of the screen, or at its foot across the whole
 * width when the text above must stay in sight (Memo's Find and Replace).
 *
 * The app describes a dialog with static tables and keeps an e200_dialog
 * for its state: the text of the fields, the check boxes, which control
 * has the focus. Keys go to e200_dialog_key, which gives back the command
 * of a button pressed, or E200_DLG_CANCEL.
 *
 * Keys: Tab and Shift+Tab, Up and Down move the focus; Alt and a control's
 * letter (or the letter alone when the focus is not in a field) goes to
 * it, ticks a check box or presses a button; Space ticks the check box or
 * presses the button in focus; a button's function key presses it; Enter
 * presses the button in focus or else the dialog's default, F10 the
 * default; Esc and F9 cancel. In a field, characters are typed, and Left,
 * Right, Home, End, Backspace and Delete edit; a field's text starts
 * selected whole, so that typing replaces it. */
#ifndef E200_DIALOG_H
#define E200_DIALOG_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/grid.h"
#include "e200/hal.h"
#include "e200/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_DLG_MAX_CONTROLS 12
/* Text fields keep their text in the dialog, so a field must be among
 * the first E200_DLG_MAX_FIELDS controls; a dialog ends before one that
 * is not. The controls after them can be anything else (Character Size's
 * run of choices), which costs the dialog no more room. */
#define E200_DLG_MAX_FIELDS 8
#define E200_DLG_TEXT_MAX 128
/* What e200_dialog_key gives for Esc, F9 and a Cancel button. */
#define E200_DLG_CANCEL (-1)

typedef enum {
    E200_DLG_FIELD,  /* a line of text to edit, after its label */
    E200_DLG_CHECK,  /* a check box with its label */
    E200_DLG_RADIO,  /* one of a run of choices next to each other: `checked` */
    E200_DLG_TEXT,   /* a line of text, centred (a message) */
    E200_DLG_BUTTON  /* pressed by Enter, Space, its letter or its key */
} e200_dlg_kind;

typedef struct {
    e200_dlg_kind kind;
    const char *label; /* with '&' before its letter */
    e200_key fkey;     /* a button's function key, or E200_KEY_NONE */
    int cmd;           /* what a button gives: > 0, or E200_DLG_CANCEL */
} e200_dlg_control;

typedef struct {
    const char *title;
    const e200_dlg_control *controls;
    int count;
    int default_cmd; /* Enter outside a button, and F10 */
    bool bottom;     /* at the foot of the screen, across its width */
} e200_dlg_spec;

typedef struct {
    const e200_dlg_spec *spec;
    int focus;
    char text[E200_DLG_MAX_FIELDS][E200_DLG_TEXT_MAX];
    size_t len[E200_DLG_MAX_FIELDS];
    size_t cur[E200_DLG_MAX_FIELDS];   /* the cursor in a field, in bytes */
    bool whole[E200_DLG_MAX_FIELDS];   /* the field's text is selected */
    bool checked[E200_DLG_MAX_CONTROLS];
    bool disabled[E200_DLG_MAX_CONTROLS];
    bool secret[E200_DLG_MAX_FIELDS]; /* a field shown as stars (a password) */
} e200_dialog;

/* Wipe the text of every field, for one that held a secret. */
void e200_dialog_wipe(e200_dialog *d);

/* Start a dialog: no text, nothing ticked, the focus on the first field
 * (or the first button). The caller then sets what it shows. */
void e200_dialog_open(e200_dialog *d, const e200_dlg_spec *spec);

/* The text of control i, set with the cursor at its end, selected whole. */
void e200_dialog_set_text(e200_dialog *d, int i, const char *utf8);
const char *e200_dialog_text(const e200_dialog *d, int i);

/* True while the focus is in a field: the keys there are typing, which an
 * input method may take first. */
bool e200_dialog_typing(const e200_dialog *d);

/* Put text at the cursor of the field in focus (an input method's), in
 * place of a selection. Text that does not fit is cut. */
void e200_dialog_insert(e200_dialog *d, const char *utf8, size_t n);

/* Take a key. Returns the command of the button pressed (also through
 * Enter or F10), E200_DLG_CANCEL, or 0 when the dialog goes on. */
int e200_dialog_key(e200_dialog *d, const e200_key_event *ev);

/* Touch (E200_KEY_POINTER, pixel coordinates in `ch`; see hal.h): e200_dialog_key
 * takes the control nearest the touch, in its columns and within a row of
 * it, as if its letter had been pressed (a field takes the focus). A touch
 * elsewhere does nothing. Where the controls are comes from the last draw;
 * the host calls e200_dialog_frame as it starts a frame and asks
 * e200_dialog_touch_targets whether a dialog was shown. */
void e200_dialog_frame(void);
int e200_dialog_touch_targets(void);

/* Draw the dialog over the content region of the layout. `pre` (may be
 * NULL) is an input method's text being composed, shown underlined at the
 * field's cursor. *free_row is set to a content row the box does not
 * cover, for the input method's candidates. */
void e200_dialog_draw(const e200_dialog *d, const e200_grid *g, const e200_layout *l,
                      const char *pre, int *free_row);

/* Pixels of a button's frame on its right and under it, its shadow. */
#define E200_BUTTON_EDGE 2

/* A push button after HP Calc's, for the dialogs and the apps' own boxes:
 * the label with a cell either side (the letter after '&' underlined), a
 * frame with E200_BUTTON_EDGE pixels on the right and below the row as its
 * shadow, and cut corners; `attrs` INVERSE while it has the focus, DIM when
 * it cannot be chosen. It is drawn `dy` pixels below (col, row), and its
 * frame reaches E200_BUTTON_EDGE pixels below that row. */
void e200_button_draw(const e200_grid *g, int col, int row, int dy, const char *label,
                      unsigned attrs);

#ifdef __cplusplus
}
#endif

#endif
