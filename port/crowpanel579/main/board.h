/* The CrowPanel 5.79" E-Paper's own calls between board.c, hal_display.c
 * and storage.c. What the shared port code calls is in port.h. */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>

#include "esp_err.h"

/* board.c: the e-paper panel's supply (G7 switches its ground). Before
 * cutting it, hal_display.c puts the controllers into deep sleep and lets
 * go of their lines, so that the panel is not fed through them. */
esp_err_t board_panel_power(bool on);

#endif
