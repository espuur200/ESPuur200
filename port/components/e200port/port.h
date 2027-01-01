/* The boundary between the port code all boards share (this component,
 * e200port) and each board's own files (its project's main component:
 * board.c, hal_display.c, storage.c). Not part of the core.
 *
 * Each board defines every function marked "board" below. A board that has
 * no such thing returns ESP_ERR_NOT_SUPPORTED (or the value given), and the
 * shared code carries on without it. */
#ifndef PORT_H
#define PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "driver/sdmmc_host.h"
#include "esp_err.h"

#include "e200/hal.h"
#include "e200/hidkbd.h"

/* main.c: log free and minimum internal heap, the largest free internal
 * block, PSRAM use and the calling task's stack margin, tagged with
 * `when`. */
void port_report_memory(const char *when);

/* Board: power and I/O start-up. Called first; it powers the LCD and the
 * SD slot and leaves the backlight off. */
esp_err_t port_board_init(void);
/* Board: the I2C bus the keyboard controller is on (i2c_keyboard.c), made
 * on the first call, with `where` naming it for the log. The keyboard is
 * added to it as a device of its own, at its own speed. */
/* ble_keyboard.c: board hook run before NimBLE starts (weak: does nothing);
 * the Tab5 brings up the C6's controller and binds the HCI link. */
esp_err_t port_ble_controller_up(void);
esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *bus, const char **where);
/* Board: switch the SD slot's supply. Off acts as pulling the card out;
 * the storage checks use it, and skip those checks when it is not
 * supported. */
esp_err_t port_sd_power(bool on);

/* Board: the real-time clock, which its backup supply keeps while the chip
 * is off, in seconds since 1970 UTC. Reading gives ESP_ERR_INVALID_STATE
 * when the clock says it lost the time (its supply failed). */
esp_err_t port_rtc_read(int64_t *unix_s);
esp_err_t port_rtc_write(int64_t unix_s);
/* hal_system.c: set the system clock from the RTC at start-up, when the
 * RTC has the time; logs the outcome. Call after port_board_init. */
void port_clock_start(void);
/* hal_net.c's SNTP calls this when it has set the system clock: the time
 * goes to the RTC too. */
void port_clock_synced(int64_t unix_s);

/* Board: the microphone, as mono 16-bit samples at `rate` (hal_audio.c
 * makes it the core's). Read returns the samples got in timeout_ms, 0 for
 * none, -1 when the input failed. A board without one returns
 * ESP_ERR_NOT_SUPPORTED from start. */
esp_err_t port_mic_start(int rate);
int port_mic_read(int16_t *buf, size_t n, int timeout_ms);
void port_mic_stop(void);

/* Board, optional: the speaker. hal_audio.c sends it mono 16-bit samples
 * over I2S in Philips format, the same in both slots, on the pins that
 * port_speaker gives (mclk may be -1); a board without one returns NULL, as
 * the weak default does. port_speaker_on sets up the codec or amplifier,
 * called once the clocks run, and port_speaker_off silences it while they
 * still do. port_speaker_tick is called a few times a second while
 * something plays, for a board that switches to headphones plugged in.
 * port_speaker_volume sets the loudness in the codec, db at most 0, before
 * port_speaker_on and while it plays; false (the weak default) where the
 * samples are to carry it. In the codec it also holds down whatever noise
 * comes from a fault before it. A codec or amplifier that keeps its state
 * over a reset of the chip must be silenced first thing in
 * port_board_init: a crash while something plays leaves it on. */
typedef struct {
    int mclk, bclk, ws, dout;
} port_speaker_pins;
const port_speaker_pins *port_speaker(void);
esp_err_t port_speaker_on(int rate);
void port_speaker_off(void);
void port_speaker_tick(void);
bool port_speaker_volume(int db);
/* hal_audio.c: the speaker off at once if it plays, before the chip sleeps
 * or the power goes (esp_restart does it by itself). */
void port_speaker_quiet(void);
/* hal_audio.c: a steady 1 kHz tone for `ms` at the volume set, for the
 * bench (0x1D P t). */
void port_speaker_test(int ms);

/* Board: the battery's charge in percent, and whether it is charging; -1
 * when no battery is connected or the board cannot tell. */
int port_battery(bool *charging);
/* i2c_keyboard.c: the same from a keyboard controller that has the battery's
 * gauge (register 0x71), as last read; -1 when it has none or has not
 * answered. For a board's port_battery. */
int port_keyboard_battery(bool *usb_power);
/* Board: true once after each short press of the power key; false on a
 * board without one. */
bool port_power_key_pressed(void);
/* Board: every supply the board can switch off (backlight, LCD, SD slot
 * and the rest), before deep sleep; port_board_init puts them back. */
esp_err_t port_rails_off(void);
/* Board, optional: what else wakes the board from deep standby, called just
 * before port_rails_off. It adds RTC GPIOs to *low_mask, which wake the
 * board when any goes low, beside the keyboard's line and the wake button,
 * and may arm EXT0 itself. The weak default adds nothing. */
void port_wake_sources(uint64_t *low_mask);
/* Board: everything off, until the power key starts the board again from
 * scratch. Where that is not supported, power.c goes to deep standby
 * instead. */
esp_err_t port_pmic_off(void);

/* Board (hal_display.c): the panel asleep (backlight off, display off,
 * sleep in) or awake again; what it showed is kept. */
esp_err_t port_display_sleep(bool sleep);

/* Bench: a board's power survey (`0x1D P q` starts it, `0x1D P Q` prints what
 * it kept). The default says there is none. */
void port_power_survey(bool start);

/* power.c: frequency scaling and automatic light sleep, and the idle
 * states (docs/dev/hardware/Dev-Port-Layer.md, "Power states"). Call port_power_init
 * after port_board_init. */
esp_err_t port_power_init(void);
/* Around the key wait's blocking: false before it blocks lets the CPU drop
 * to its lowest speed and the chip sleep, true after holds full speed
 * until the next wait. Main task only. */
void port_power_busy(bool busy);
/* A key went to the app: leave short idle (the screen back on). */
void port_power_key(void);
/* The screen-off key (E200_KEY_SCREEN_OFF): short idle now, the idle
 * timers counting from now (Wi-Fi off after five minutes). Main task only. */
void port_power_screen_off(void);
/* The standby key (E200_KEY_STANDBY): deep standby at the run loop's next
 * check, as after E200_STANDBY without a key; on a board with no deep
 * standby, the screen off as port_power_screen_off. Main task only. */
void port_power_standby(void);
/* In short idle (the screen off): any task may ask. */
bool port_power_idle(void);
/* Called on each key wait: the idle timers and the power key. Returns the
 * longest the wait may block, at most `wait_ms`. */
int port_power_poll(int wait_ms);
/* A bench command (0x1D 'P' and this byte): 'i' short idle now, 's' deep
 * standby now, 'b' as the power key, 'w' the wake cause and when the editor
 * was ready, 'l' the power-management locks. */
void port_power_command(int c);
/* hal_ssh.c: an SSH session has started (true) or ended (false). While any
 * is open, short idle keeps Wi-Fi on, so the session is not dropped. Any
 * task. */
void port_power_net_hold(bool hold);
/* hal_ssh.c: files are moving over a session (true), or have stopped
 * (false). Meanwhile the CPU stays at full speed (so no light sleep) and
 * deep standby waits. Counted; any task. */
void port_power_transfer(bool on);

/* hal_net.c: drop Wi-Fi (true), or join again (false). */
void port_net_pause(bool pause);

/* Board (hal_display.c): bring up the panel, clear it and switch the
 * backlight on. Until it succeeds, flushes are dropped. */
esp_err_t port_display_init(void);
/* Board (hal_display.c), optional: a bench command for the display
 * (0x1D 'E' c arg on the console, hal_keys.c); -1 for a byte that did not
 * come. Boards without one have a weak empty default. */
void port_display_command(int c, int arg);
/* Board (hal_display.c): write what the panel shows to the console, for
 * tools/device_screenshot.py (the format is in the CoreS3-SE's
 * hal_display.c). Call it from the task that flushes. */
void port_display_dump(void);

/* storage_sd.c: mount the SD card at PORT_SD_ROOT. Safe to call again
 * after a failure (no card) and when already mounted. */
#define PORT_SD_ROOT    "/sdcard"
esp_err_t port_storage_sd_mount(void);
bool port_storage_sd_ready(void);
/* Board (storage.c): the card's SPI slot for storage_sd.c, its bus already
 * up: the SPI host (spi_host_device_t), the CS GPIO or -1 when the board
 * selects the card some other way, and the clock's top in kHz. An error
 * (such as ESP_ERR_INVALID_STATE before the bus is up) means no card. */
esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz);
/* Board (storage.c), optional: a board whose card is on the SDMMC host
 * (the Tab5) fills in the host and slot (and its power control, if the
 * card's supply is one of the chip's LDOs) and returns ESP_OK;
 * storage_sd.c then mounts through SDMMC instead of asking port_sd_slot.
 * The weak default returns ESP_ERR_NOT_SUPPORTED. */
esp_err_t port_sd_sdmmc(sdmmc_host_t *host, sdmmc_slot_config_t *slot);
/* Board (storage.c): after a mount failed, put the card's CS back as the
 * board keeps it. */
void port_sd_mount_failed(void);
/* storage_flash.c: mount the flash partition "settings" at
 * PORT_FLASH_ROOT, formatting it if it holds no file system yet. */
#define PORT_FLASH_ROOT "/flash"
esp_err_t port_storage_flash_mount(void);

/* The smoothed fonts from the flash partition "fonts", if it holds a fonts
 * file (fonts.c). Before the editor starts. */
void port_fonts_start(void);
bool port_storage_flash_ready(void);

/* The conversion dictionary, on the card in a folder the vault does not
 * list (names starting with a dot are hidden). */
#define PORT_DICT_DIR   PORT_SD_ROOT "/.esp200"
#define PORT_DICT_FILE  PORT_DICT_DIR "/dict.bin"

/* A board that must not write its flash while the display is lit (the Tab5)
 * returns true: the session, front-app, calc and learned-conversions files
 * then go on the card (hal_system.c). */
bool port_state_on_card(void);

/* storage_test.c: bench checks of storage (CONFIG_ESP200_STORAGE_TEST). */
void port_storage_test(void);

/* opus_bench.c: Opus encoding timed (CONFIG_ESP200_OPUS_BENCH). */
void port_opus_bench(void);

/* calc_bench.c: the calculator's functions timed (CONFIG_ESP200_CALC_BENCH). */
void port_calc_bench(void);

/* hal_net.c: join the Wi-Fi network named in the settings file, and keep
 * trying in the background. Call it after the flash partition is mounted.
 * Returns ESP_ERR_NOT_FOUND when the settings name no network. */
esp_err_t port_net_start(void);

/* tailnet.c: with E200_TAILNET=on in the settings, join the tailnet in the
 * background once Wi-Fi is up (CONFIG_ESP200_TAILNET). Call it after
 * port_net_start. Returns ESP_ERR_NOT_FOUND when the settings leave it off. */
esp_err_t port_tailnet_start(void);

/* tailnet.c: the tailnet's state for the status row (E200_TAILNET_NONE
 * until port_tailnet_start has started it). */
e200_tailnet_state port_tailnet_state(void);

/* settings_upload.c: read a new settings file from the console, after its
 * command bytes, with `next_byte` (-1 when nothing comes in time). */
void port_settings_receive(int (*next_byte)(int timeout_ms));

/* dict_upload.c: read a new dictionary from the console, after its command
 * bytes, save it as PORT_DICT_FILE and restart the board. Asked while the
 * editor runs (at_start false), it only restarts the board, to be asked
 * again before the radios take their memory. */
void port_dict_receive(int (*next_byte)(int timeout_ms), bool at_start);

/* dict_upload.c: whether this start is that restart. Call it once. */
bool port_dict_at_start(void);

/* hal_keys.c: when this start was made for a dictionary, wait for it and
 * take it; returns at once on any other start. Call it with the card
 * mounted, before the network and the keyboards. */
void port_keys_take_dict(void);

/* Board (hal_display.c), for the latency trace
 * (CONFIG_ESP200_LATENCY_TRACE): hal_keys.c reports each key with the time
 * its bytes were read (esp_timer microseconds), and the next flush logs the
 * time from then to its end. */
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
/* Bytes as a terminal would send them for a key ("\x1b[6~" for Page Down),
 * for a source with no keyboard of its own (the Tab5's touch panel). */
void port_keys_post_text(const char *bytes);
/* A key of the board's own (a button or a switch, not a keyboard). Any
 * task. */
void port_keys_post_key(e200_key key);
void port_keys_set_layout(e200_hid_layout layout);

/* keyboard.c: read the keyboard's source and layout from the settings file
 * (E200_KEYBOARD_SOURCE, E200_KEYBOARD) and start that one source. Call it
 * once, after the flash partition is mounted. */
void port_keyboard_start(void);

/* ble_keyboard.c: start Bluetooth LE and look for a keyboard in the
 * background (CONFIG_ESP200_BLE_KEYBOARD). Only keyboard.c calls it. */
esp_err_t port_ble_keyboard_start(void);
/* Bench (`0x1D P f`): forget every bonded keyboard, so that the next one in
 * pairing mode is taken. */
void port_ble_keyboard_forget(void);

/* i2c_keyboard.c: look for a keyboard controller on the board's keyboard
 * bus (port_keyboard_bus) in the background and read it (CONFIG_ESP200_I2C_KEYBOARD). Only
 * keyboard.c calls it. */
esp_err_t port_i2c_keyboard_start(void);

#endif
