/* Keyboard, for now from the serial console: the bytes typed into
 * `idf.py monitor` (or any terminal program on the USB Serial/JTAG port)
 * become key presses through the core's e200_keyseq, until a real keyboard
 * works in step 13h.
 *
 * The console's driver is installed so that input can be read with a
 * timeout, and the console's output is moved onto the same driver. With no
 * host listening, output is dropped after a short wait instead of blocking.
 *
 * idf.py monitor keeps Ctrl+] (exit) and Ctrl+T (its menu; Ctrl+T twice
 * sends one) for itself, and sends Enter as CR LF, which is one Enter.
 *
 * The byte 0x1D (Ctrl+], which the monitor never sends) is not a key but
 * starts a command for the dev machine's tools, taken in the order it came:
 *
 *   0x1D 'S' ...   write the settings file (settings_upload.c,
 *                  tools/device_settings.py), with
 *                  CONFIG_ESP200_SETTINGS_UPLOAD
 *   0x1D 'D' ...   write the dictionary to the card and restart
 *                  (dict_upload.c, tools/device_dict.py), with
 *                  CONFIG_ESP200_DICT_UPLOAD
 *   0x1D           anything else, or nothing within 100 ms: send the
 *                  screen (hal_display.c, tools/device_screenshot.py),
 *                  with CONFIG_ESP200_SCREEN_DUMP; the byte after it, if
 *                  any, is read as usual
 *
 * The screen it shows has every key sent before it drawn. */
#include <stdbool.h> /* usb_serial_jtag.h uses bool without it */

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "e200/keyseq.h"
#include "port.h"

static const char *TAG = "keys";

#define REPORT_EVERY_MS 30000
/* The rest of an escape sequence comes in the same USB packet, or within a
 * few milliseconds; after this long, an Esc is the Esc key. */
#define SEQUENCE_GAP_MS 30
/* Bytes that arrive while the ring is full are dropped by the driver. The
 * dictionary upload keeps at most 2 KB in flight. */
#define RX_RING 4096
#define TX_RING 2048
#define COMMAND_BYTE 0x1Du
#define COMMAND_WAIT_MS 100
#define HAVE_COMMANDS \
    (CONFIG_ESP200_SCREEN_DUMP || CONFIG_ESP200_SETTINGS_UPLOAD || CONFIG_ESP200_DICT_UPLOAD)

static bool ready;
static e200_keyseq seq;
static uint8_t rx[64];
static size_t rx_pos, rx_len;
static int64_t rx_time; /* when rx was read */

/* A key is ready to go to the app. */
static bool key_out(const e200_key_event *ev)
{
#if CONFIG_ESP200_LATENCY_TRACE
    port_trace_key(e200_key_name(ev->key), rx_time);
#else
    (void)ev;
#endif
    return true;
}

esp_err_t port_keys_init(void)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = RX_RING;
    cfg.tx_buffer_size = TX_RING;
    ESP_RETURN_ON_ERROR(usb_serial_jtag_driver_install(&cfg), TAG, "USB Serial/JTAG driver");
    usb_serial_jtag_vfs_use_driver();
    e200_keyseq_init(&seq);
    ready = true;
    ESP_LOGI(TAG, "reading keys from the serial console");
    return ESP_OK;
}

static TickType_t ticks(int ms)
{
    TickType_t t = pdMS_TO_TICKS(ms);
    return t > 0 ? t : 1;
}

static void maybe_report(void)
{
    static uint64_t next_report = REPORT_EVERY_MS;
    uint64_t now = e200_hal_millis();
    if (now >= next_report) {
        port_report_memory("idle");
        next_report = now + REPORT_EVERY_MS;
    }
}

#if HAVE_COMMANDS
/* The next byte from the console, or -1 if none came in time. It is taken
 * from rx, so that rx_pos - 1 is where it was. */
static int next_byte(int timeout_ms)
{
    if (rx_pos >= rx_len) {
        int n = usb_serial_jtag_read_bytes(rx, sizeof rx, ticks(timeout_ms));
        if (n <= 0) return -1;
        rx_pos = 0;
        rx_len = (size_t)n;
        rx_time = esp_timer_get_time();
    }
    return rx[rx_pos++];
}

static void command(void)
{
    int b = next_byte(COMMAND_WAIT_MS);
#if CONFIG_ESP200_SETTINGS_UPLOAD
    if (b == 'S') {
        port_settings_receive(next_byte);
        return;
    }
#endif
#if CONFIG_ESP200_DICT_UPLOAD
    if (b == 'D') {
        port_dict_receive(next_byte);
        return;
    }
#endif
    if (b >= 0) rx_pos--; /* not a command: a key, read as usual */
#if CONFIG_ESP200_SCREEN_DUMP
    port_display_dump();
#endif
}
#endif

bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms)
{
    /* Waiting forever would keep the memory report from ever running. */
    if (timeout_ms < 0 || timeout_ms > 1000) timeout_ms = 1000;
    if (!ready) {
        vTaskDelay(ticks(timeout_ms));
        maybe_report();
        return false;
    }

    const uint64_t deadline = e200_hal_millis() + (uint64_t)timeout_ms;
    for (;;) {
        while (rx_pos < rx_len) {
            uint8_t b = rx[rx_pos++];
#if HAVE_COMMANDS
            if (b == COMMAND_BYTE) {
                command();
                continue;
            }
#endif
            if (e200_keyseq_feed(&seq, b, ev)) return key_out(ev);
        }

        /* Part of a sequence waits only for its own end, even past the
         * caller's deadline: the gap is short, and a key is due either way. */
        int wait;
        if (e200_keyseq_pending(&seq)) {
            wait = SEQUENCE_GAP_MS;
        } else {
            uint64_t now = e200_hal_millis();
            if (now >= deadline) break;
            wait = (int)(deadline - now);
        }
        int n = usb_serial_jtag_read_bytes(rx, sizeof rx, ticks(wait));
        if (n > 0) {
            rx_pos = 0;
            rx_len = (size_t)n;
            rx_time = esp_timer_get_time();
        } else if (e200_keyseq_pending(&seq)) {
            if (e200_keyseq_flush(&seq, ev)) return key_out(ev);
        }
    }
    maybe_report();
    return false;
}
