/* The launcher, after the HP 200LX's Application Manager (its Icons View):
 * the apps on the app host as icons with their names, the date and time in
 * the status bar, and the network, the battery and free memory below the
 * icons, with the owner's card above them where there is room.
 *
 * Keys: the arrows move between the icons; Enter or F5 opens the one
 * chosen, and a letter opens the app whose name starts with it; F6 closes
 * the one chosen (it may ask first, as on quitting it); Esc or F9 goes back
 * to the app used last. The Apps key ("&...") reaches it from any app and
 * the app keys open the apps without it; the host handles both (host.h).
 *
 * It needs no hardware layer: what it shows of the device comes from a
 * function the owner gives it, so that the tests can give fixed values. */
#ifndef E200_LAUNCHER_H
#define E200_LAUNCHER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/hal.h"
#include "e200/help.h"
#include "e200/host.h"
#include "e200/menu.h"
#include "e200/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What the launcher shows of the device. */
typedef struct {
    int64_t time;        /* seconds since 1970 (UTC), or 0 when not known */
    int battery;         /* percent, or -1 when there is none */
    bool charging;
    e200_net_status net; /* shown when has_net */
    bool has_net;        /* false: the target has no network to show */
    bool has_memory;     /* false: no memory figures */
    size_t free_bytes, total_bytes;
} e200_launcher_status;

typedef void (*e200_launcher_status_fn)(e200_launcher_status *out);

typedef struct {
    e200_host *host;
    e200_display_profile profile;
    int font_px;
    int sel;     /* the app chosen, as its place among those listed */
    int per_row; /* icons in a row, as last drawn */
    e200_launcher_status_fn status; /* NULL: nothing shown of the device */
    int64_t slot; /* the period of the last redraw for the clock (launcher.c) */
    e200_menu_state menu; /* the Application Manager's menu bar (Alt alone, Menu) */
    bool helping;         /* the help pages show (F1) */
    e200_help help;
    const char *owner; /* the owner's line, or NULL (e200_launcher_set_owner) */
} e200_launcher;

/* Fill `out` from the hardware layer (in app_run.c, which uses it). */
void e200_launcher_device_status(e200_launcher_status *out);

void e200_launcher_init(e200_launcher *l, e200_host *host, const e200_display_profile *profile,
                        e200_launcher_status_fn status);

/* The owner's card on a line above the device's, as the 200LX's Topcard
 * showed it when no app was open: `text` (kept, not copied) or NULL. It
 * is left out when the icons need its row. */
void e200_launcher_set_owner(e200_launcher *l, const char *text);

/* The launcher on the host: self is an e200_launcher. Add it before the
 * apps, or after; it is never listed. */
extern const e200_host_app e200_launcher_host_app;

#ifdef __cplusplus
}
#endif

#endif
