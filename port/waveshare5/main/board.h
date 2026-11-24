/* The ESP32-S3-Touch-LCD-5's own calls between board.c, hal_display.c and
 * storage.c. What the shared port code calls is in port.h. */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>

#include "esp_err.h"

/* board.c: the backlight on or off (the AP3032's enable, the CH422G's
 * EXIO2); it has no levels. */
esp_err_t port_backlight_on(bool on);
/* board.c: pulse the LCD's reset line (EXIO3) and wait for the panel. */
esp_err_t port_lcd_reset(void);
/* board.c: the SD card's chip select (EXIO4); true selects it. */
esp_err_t port_sd_select(bool selected);

#endif
