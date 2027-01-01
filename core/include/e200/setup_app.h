/* The Setup app: the settings file (settings.h) as a list of the
 * settings a user may want to change on the device itself, without the
 * USB console: the Wi-Fi networks, the keyboard, text completion, the Hub,
 * the tailnet and the time zone. Other names in the file, comments and
 * blank lines are kept as they are.
 *
 * Keys and passwords are never shown, not even by their length: the list
 * says only whether one is set. One can be replaced by typing a new one
 * (shown as stars) or cleared, but what is stored is never read back onto
 * the screen. The app does not keep them either: it reads the file to
 * learn what is set, then wipes what it read, and holds only a new value
 * typed until it is saved or dropped.
 *
 * Keys: Up and Down choose (PgUp, PgDn, Home, End); Enter edits the one
 * chosen: a choice goes to its next value (Space too; Left and Right go
 * either way), anything else opens a box to type in. F10 saves the changes
 * and, where the target can, offers to restart so that they are used;
 * F8 drops them; F1 is help; Esc or F9 goes back, keeping the changes
 * for later. Closing it (F6 in the launcher, or the program closing) asks
 * about changes not saved.
 *
 * The Bluetooth keyboard's row is not in the file either: it shows the
 * keyboard paired, and its box forgets it or pairs a new one at once.
 *
 * Last comes the firmware's version and the day it was built, which are
 * only shown.
 *
 * The settings are read by the target at its start, so what is saved is
 * used after a restart. Like the other apps it needs no hardware layer:
 * the file and the restart come from the owner. */
#ifndef E200_SETUP_APP_H
#define E200_SETUP_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/dialog.h"
#include "e200/hal.h"
#include "e200/help.h"
#include "e200/host.h"
#include "e200/menu.h"
#include "e200/profile.h"
#include "e200/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The longest message shown in the status row. */
#define E200_SETUP_APP_MSG_MAX 48

/* The values the app knows, one for each name it shows (setup_app.c
 * has the list); allocated while the app shows settings. */
typedef struct e200_setup_slot e200_setup_slot;

typedef struct {
    e200_display_profile profile;
    int font_px;
    const char *file; /* the settings file, or NULL: nothing to change */
    /* Restart the target so that saved settings are used. NULL when the
     * target cannot; saving then says they are used at the next start. */
    void (*restart)(void *ctx);
    void *restart_ctx;
    /* An e-paper panel's style (e200_hal_ink_style), set at once when
     * saved; NULL, or a target without the choice, leaves E-paper out. */
    int (*ink)(int style);
    /* The panel's rotation (e200_hal_display_rotation), set at once when
     * saved; NULL, or a target that cannot turn, leaves Rotation out. */
    int (*rotation)(int degrees);
    /* Brightness and volume (e200_hal_brightness, e200_hal_volume), stepped
     * at once; NULL, or a target without one, leaves its rows out. */
    int (*brightness)(int delta);
    int (*volume)(int delta);
    char level_text[2][12]; /* their rows as last drawn */
    /* The firmware running (e200_hal_firmware); NULL leaves Firmware out. */
    const e200_firmware *firmware;
    char built_text[24];       /* its Built row as last drawn */
    /* The clock: the time now, and how to set it; NULL for none. */
    int64_t (*now)(void);
    bool (*set_time)(int64_t unix_s);
    char clock_text[40];       /* the clock's row as last drawn */
    bool clock_known;
    int64_t shown_minute;
    /* The Bluetooth keyboard (e200_hal_ble_kbd_*); NULL state: none. */
    bool (*ble_state)(e200_ble_kbd_state *st);
    void (*ble_forget)(void);
    void (*ble_pair)(void);
    e200_ble_kbd_state ble; /* as last read */
    bool ble_on;            /* the target has one running: the row is listed */
    char ble_text[48];      /* its row as last drawn */
    e200_ble_kbd_state ble_boxed; /* what its open box shows */

    e200_setup_slot *slots; /* NULL until read */
    bool loaded;               /* the file was read (it may not exist) */
    int sel;                   /* the row chosen, an item of the list */
    int top;                   /* the first row shown, counted in rows listed */
    int rows_shown;            /* rows of the list at the last draw */
    char msg[E200_SETUP_APP_MSG_MAX];

    /* A box over the list: which, and the item it edits. */
    e200_dialog dlg;
    int dlg_kind;
    int dlg_item;
    e200_dlg_spec dlg_spec;
    e200_dlg_control dlg_controls[E200_DLG_MAX_CONTROLS];
    char dlg_line[2][64];
    char dlg_title[32];

    /* The time zone's list (Enter on Time zone): the row chosen in it. */
    bool picking;
    int pick_sel, pick_top;

    e200_menu_state menu;
    bool helping;
    e200_help help;
} e200_setup_app;

/* Start with the settings in `file` (NULL for none: the app says so). The
 * file is read when the app first shows. */
void e200_setup_app_init(e200_setup_app *a, const e200_display_profile *profile,
                            const char *file);

/* How to restart the target once settings are saved (NULL: it cannot). */
void e200_setup_app_set_restart(e200_setup_app *a, void (*restart)(void *ctx), void *ctx);

/* The clock Setup shows and sets (e200_hal_unix_time, e200_hal_set_time):
 * it is set at once, not saved in the file. NULL `set`: it is only shown. */
void e200_setup_app_set_clock(e200_setup_app *a, int64_t (*now)(void), bool (*set)(int64_t unix_s));

/* The target's e-paper style (e200_hal_ink_style): Setup lists E-paper
 * only when it returns 0 or more for -1, and sets a style saved at once. */
void e200_setup_app_set_ink(e200_setup_app *a, int (*ink)(int style));

/* The target's rotation (e200_hal_display_rotation): Setup lists Rotation
 * only when it returns 0 or more for -1, and turns the panel to a rotation
 * saved at once. */
void e200_setup_app_set_rotation(e200_setup_app *a, int (*rotation)(int degrees));

/* The target's brightness and volume (e200_hal_brightness,
 * e200_hal_volume): Setup lists each only when it returns 0 or more for 0,
 * and steps it at once, as their keys do. With no volume the voice's rows
 * are left out too. */
void e200_setup_app_set_levels(e200_setup_app *a, int (*brightness)(int delta),
                               int (*volume)(int delta));

/* The firmware running (e200_hal_firmware), shown at the end of the list;
 * NULL, for none, leaves its part out. */
void e200_setup_app_set_firmware(e200_setup_app *a, const e200_firmware *firmware);

/* The Bluetooth keyboard (e200_hal_ble_kbd_state, _forget, _pair): Setup
 * lists its row while `state` returns true. */
void e200_setup_app_set_ble(e200_setup_app *a, bool (*state)(e200_ble_kbd_state *st),
                            void (*forget)(void), void (*pair)(void));

/* Choose the row of a name in the file ("E200_TZ") or of a label shown
 * ("Network 2", "Date, time"). False if there is none. */
bool e200_setup_app_choose(e200_setup_app *a, const char *name);

/* True while there are changes not saved. */
bool e200_setup_app_changed(const e200_setup_app *a);

/* Drop the changes and what was read, wiping any key typed. */
void e200_setup_app_close(e200_setup_app *a);

/* The app on the host: self is an e200_setup_app. It is listed in the
 * launcher (S) but takes no app key, so that Fn+5 stays the conversation. */
extern const e200_host_app e200_setup_host_app;

#ifdef __cplusplus
}
#endif

#endif
