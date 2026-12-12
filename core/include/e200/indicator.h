/* The icons at the right end of the status row: the power state when the
 * device sleeps, the Bluetooth rune while a Bluetooth keyboard is
 * connected, Wi-Fi as a fan of three arcs, and the tailnet as a padlock
 * when it is in use.
 *
 * The power state (e200_indicator_power) is for a panel that keeps its
 * picture while the device sleeps (e-paper): a crescent moon in short
 * idle, when any key brings the device back at once, and the moon with a
 * "z" in deep standby, when a key or the wake button starts it afresh.
 * Awake, there is no such icon.
 *
 * Wi-Fi: up shows one to three solid arcs for the signal and the rest
 * dotted; joining fills the arcs in turn; off on purpose (short idle) is
 * all dotted; lost is all dotted with a slash. With no network in the
 * settings there is no Wi-Fi icon. The tailnet: up is a solid padlock,
 * joining a hollow one, failed a hollow one with a slash.
 *
 * The run loop gives the state (e200_indicator_update) and every status
 * row draws it (e200_status_draw), so the apps need not know about it.
 * The state is one for the whole program; the tests set it themselves. */
#ifndef E200_INDICATOR_H
#define E200_INDICATOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/grid.h"
#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Take the network's state at `now_ms`. Returns true when the icons look
 * different from before, so that the screen is drawn again. NULL clears
 * the icons. */
bool e200_indicator_update(const e200_net_status *net, uint64_t now_ms);

typedef enum {
    E200_POWER_AWAKE,   /* no icon */
    E200_POWER_IDLE,    /* short idle: the screen "off" */
    E200_POWER_STANDBY  /* deep standby (or the device off) */
} e200_power_icon;

/* Show the power state. Returns true when the icons look different from
 * before. e200_indicator_update(NULL) clears it too. */
bool e200_indicator_power(e200_power_icon state);

/* Show the Bluetooth rune (true: a Bluetooth keyboard is connected) or
 * not. Returns true when the icons look different from before.
 * e200_indicator_update(NULL) clears it too. */
bool e200_indicator_keyboard(bool connected);

/* Cells the icons take in a row, 0 when there are none. */
int e200_indicator_cells(void);

/* Draw the icons with their left edge at (col, row), in ink on paper or,
 * with E200_ATTR_INVERSE, paper on ink. */
void e200_indicator_draw(const e200_grid *g, int col, int row, unsigned attrs);

/* Signal bars, 1 to 3, for an RSSI in dBm. `prev` is the last result (0
 * for none): a change needs the signal to pass the threshold by a few dB,
 * so that the icon does not flicker at a boundary. */
int e200_indicator_bars(int rssi, int prev);

/* Short text for the network, for the launcher: "Wi-Fi -62 dBm  Tailnet
 * up". Empty when there is no network to show. */
void e200_indicator_text(const e200_net_status *net, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
