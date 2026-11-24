/* The CoreS3-SE's own calls between board.c, hal_display.c and storage.c.
 * What the shared port code calls is in port.h. */
#ifndef BOARD_H
#define BOARD_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* board.c: pulse the LCD's reset line (AW9523B P1_1) and wait for the
 * panel. */
esp_err_t port_lcd_reset(void);
/* board.c: backlight level 1..255 (M5GFX's scale), or 0 for off. */
esp_err_t port_backlight(uint8_t level);

/* storage.c: the SPI bus the LCD and the SD card share (SPI2). Call it
 * before port_display_init; `max_transfer` is the largest LCD transfer. */
esp_err_t port_spi_init(size_t max_transfer);

#endif
