/* Shared by the CoreS3-SE port's files. Not part of the core. */
#ifndef PORT_H
#define PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "e200/hidkbd.h"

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

/* The conversion dictionary, on the card in a folder the vault does not
 * list (names starting with a dot are hidden). */
#define PORT_DICT_DIR   PORT_SD_ROOT "/.esp200"
#define PORT_DICT_FILE  PORT_DICT_DIR "/dict.bin"

/* storage_test.c: bench checks of storage (CONFIG_ESP200_STORAGE_TEST). */
void port_storage_test(void);

/* hal_net.c: join the Wi-Fi network named in the settings file, and keep
 * trying in the background. Call it after the flash partition is mounted.
 * Returns ESP_ERR_NOT_FOUND when the settings name no network. */
esp_err_t port_net_start(void);

/* settings_upload.c: read a new settings file from the console, after its
 * command bytes, with `next_byte` (-1 when nothing comes in time). */
void port_settings_receive(int (*next_byte)(int timeout_ms));

/* dict_upload.c: read a new dictionary from the console, after its command
 * bytes, save it as PORT_DICT_FILE and restart the board. */
void port_dict_receive(int (*next_byte)(int timeout_ms));

/* Latency trace (CONFIG_ESP200_LATENCY_TRACE): hal_keys.c reports each key
 * with the time its bytes were read (esp_timer microseconds), and the next
 * flush logs the time from then to its end. */
void port_trace_key(const char *name, int64_t arrived_us);

/* hal_keys.c: install the USB Serial/JTAG driver, move the console's
 * output onto it and read keys from its input. Until it succeeds, no key
 * arrives. */
esp_err_t port_keys_init(void);
/* A keyboard's input report (boot format, at least 8 bytes), the keyboard
 * gone (every key up), and its layout. Any task may call them; the report
 * is decoded on the editor's task. */
void port_keys_post_report(const uint8_t *report, size_t len);
void port_keys_post_release(void);
void port_keys_set_layout(e200_hid_layout layout);

/* keyboard.c: read the keyboard's source and layout from the settings file
 * (E200_KEYBOARD_SOURCE, E200_KEYBOARD) and start that one source. Call it
 * once, after the flash partition is mounted. */
void port_keyboard_start(void);

/* ble_keyboard.c: start Bluetooth LE and look for a keyboard in the
 * background (CONFIG_ESP200_BLE_KEYBOARD). Only keyboard.c calls it. */
esp_err_t port_ble_keyboard_start(void);

/* i2c_keyboard.c: look for a keyboard controller on Port A's I2C bus in
 * the background and read it (CONFIG_ESP200_I2C_KEYBOARD). Only
 * keyboard.c calls it. */
esp_err_t port_i2c_keyboard_start(void);

#endif
