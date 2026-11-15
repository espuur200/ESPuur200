/* Shared by the CoreS3-SE port's files. Not part of the core. */
#ifndef PORT_H
#define PORT_H

#include <stdint.h>

#include "esp_err.h"

/* Log free and minimum internal heap, the largest free internal block,
 * PSRAM use and the calling task's stack margin, tagged with `when`. */
void port_report_memory(const char *when);

/* board.c: the internal I2C bus, the AXP2101 PMIC and the AW9523B
 * expander. Call port_board_init first; it powers the LCD and the SD slot
 * and leaves the backlight off. */
esp_err_t port_board_init(void);
/* Pulse the LCD's reset line (AW9523B P1_1) and wait for the panel. */
esp_err_t port_lcd_reset(void);
/* Backlight level 1..255 (M5GFX's scale), or 0 for off. */
esp_err_t port_backlight(uint8_t level);

/* hal_display.c: bring up the ILI9342C, clear it and switch the backlight
 * on. Until it succeeds, flushes are dropped. */
esp_err_t port_display_init(void);
/* Write what the panel shows to the console, for tools/device_screenshot.py
 * (format in hal_display.c). Call it from the task that flushes. */
void port_display_dump(void);

/* hal_keys.c: install the USB Serial/JTAG driver, move the console's
 * output onto it and read keys from its input. Until it succeeds, no key
 * arrives. */
esp_err_t port_keys_init(void);

#endif
