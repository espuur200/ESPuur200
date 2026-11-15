/* Shared by the CoreS3-SE port's files. Not part of the core. */
#ifndef PORT_H
#define PORT_H

#include <stdbool.h>
#include <stddef.h>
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
/* Switch the SD slot's supply (the AXP2101's ALDO4). Off acts as pulling
 * the card out; the storage checks use it. */
esp_err_t port_sd_power(bool on);
/* Backlight level 1..255 (M5GFX's scale), or 0 for off. */
esp_err_t port_backlight(uint8_t level);

/* hal_display.c: bring up the ILI9342C, clear it and switch the backlight
 * on. Until it succeeds, flushes are dropped. */
esp_err_t port_display_init(void);
/* Write what the panel shows to the console, for tools/device_screenshot.py
 * (format in hal_display.c). Call it from the task that flushes. */
void port_display_dump(void);

/* storage.c: the SPI bus the LCD and the SD card share (SPI2). Call it
 * before port_display_init; `max_transfer` is the largest LCD transfer. */
esp_err_t port_spi_init(size_t max_transfer);
/* Mount the SD card at PORT_SD_ROOT. Safe to call again after a failure
 * (no card) and when already mounted. */
#define PORT_SD_ROOT    "/sdcard"
esp_err_t port_storage_sd_mount(void);
bool port_storage_sd_ready(void);
/* Mount the flash partition "settings" at PORT_FLASH_ROOT, formatting it
 * if it holds no file system yet. */
#define PORT_FLASH_ROOT "/flash"
esp_err_t port_storage_flash_mount(void);
bool port_storage_flash_ready(void);

/* storage_test.c: bench checks of storage (CONFIG_ESP200_STORAGE_TEST). */
void port_storage_test(void);

/* hal_net.c: join the Wi-Fi network named in the settings file, and keep
 * trying in the background. Call it after the flash partition is mounted.
 * Returns ESP_ERR_NOT_FOUND when the settings name no network. */
esp_err_t port_net_start(void);

/* settings_upload.c: read a new settings file from the console, after its
 * command bytes, with `next_byte` (-1 when nothing comes in time). */
void port_settings_receive(int (*next_byte)(int timeout_ms));

/* hal_keys.c: install the USB Serial/JTAG driver, move the console's
 * output onto it and read keys from its input. Until it succeeds, no key
 * arrives. */
esp_err_t port_keys_init(void);

#endif
