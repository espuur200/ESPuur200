/* Keys, from two places at once: a keyboard's HID reports (ble_keyboard.c
 * and i2c_keyboard.c post them; the core's e200_hidkbd decodes them here, on
 * the editor's task, and repeats held keys), and the bytes typed into
 * `idf.py monitor` or any terminal program on the USB Serial/JTAG port
 * (decoded by the core's e200_keyseq), which the dev machine's tools use.
 *
 * A reader task moves the console's bytes into the same queue as the
 * reports, so that the editor's task waits on one thing. It blocks while
 * the queue is full, and the driver's ring then fills as before.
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
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "e200/hidkbd.h"
#include "e200/keyseq.h"
#include "e200/safefile.h"
#include "e200/settings.h"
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
#define QUEUE_LEN 16
#define COMMAND_BYTE 0x1Du
#define COMMAND_WAIT_MS 100
#define HAVE_COMMANDS \
    (CONFIG_ESP200_SCREEN_DUMP || CONFIG_ESP200_SETTINGS_UPLOAD || CONFIG_ESP200_DICT_UPLOAD)

enum { IN_CONSOLE, IN_REPORT, IN_RELEASE, IN_LAYOUT };

/* One thing for the editor's task: console bytes, a keyboard report, the
 * keyboard gone, or a new layout. */
typedef struct {
    uint8_t kind;
    uint8_t len;
    uint8_t data[126];
    int64_t time_us; /* when it arrived (esp_timer) */
} input;

static bool ready;
static QueueHandle_t queue;
static e200_keyseq seq;
static e200_hidkbd kbd;
static input rx; /* the console bytes being read */
static size_t rx_pos;
static int64_t key_time; /* when the key being made arrived */

/* A key is ready to go to the app. */
static bool key_out(const e200_key_event *ev)
{
#if CONFIG_ESP200_LATENCY_TRACE
    port_trace_key(e200_key_name(ev->key), key_time);
#else
    (void)ev;
#endif
    return true;
}

static void post(const input *in)
{
    if (queue) xQueueSend(queue, in, portMAX_DELAY);
}

void port_keys_post_report(const uint8_t *report, size_t len)
{
    input in = {.kind = IN_REPORT, .time_us = esp_timer_get_time()};
    in.len = (uint8_t)(len < 8 ? len : 8);
    memcpy(in.data, report, in.len);
    post(&in);
}

void port_keys_post_release(void)
{
    const input in = {.kind = IN_RELEASE};
    post(&in);
}

void port_keys_set_layout(e200_hid_layout layout)
{
    const input in = {.kind = IN_LAYOUT, .data = {(uint8_t)layout}};
    post(&in);
}

void port_keys_load_layout(void)
{
    static e200_settings s;
    const char *path = e200_hal_settings_file();
    if (path) e200_safe_recover(path);
    e200_settings_read(&s, path);
    e200_hid_layout layout = E200_HID_LAYOUT_US;
    e200_hid_layout_parse(s.keyboard, &layout);
    port_keys_set_layout(layout);
    ESP_LOGI(TAG, "keyboard layout %s", s.keyboard);
    memset(&s, 0, sizeof s); /* it holds the API key */
}

static void reader_task(void *arg)
{
    (void)arg;
    input in = {.kind = IN_CONSOLE};
    for (;;) {
        int n = usb_serial_jtag_read_bytes(in.data, sizeof in.data, portMAX_DELAY);
        if (n <= 0) continue;
        in.len = (uint8_t)n;
        in.time_us = esp_timer_get_time();
        xQueueSend(queue, &in, portMAX_DELAY);
    }
}

esp_err_t port_keys_init(void)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = RX_RING;
    cfg.tx_buffer_size = TX_RING;
    ESP_RETURN_ON_ERROR(usb_serial_jtag_driver_install(&cfg), TAG, "USB Serial/JTAG driver");
    usb_serial_jtag_vfs_use_driver();
    e200_keyseq_init(&seq);
    e200_hidkbd_init(&kbd, E200_HID_LAYOUT_US);
    queue = xQueueCreate(QUEUE_LEN, sizeof(input));
    if (!queue) return ESP_ERR_NO_MEM;
    /* Above the editor's task, so that bytes leave the driver's ring as
     * they come. */
    if (xTaskCreate(reader_task, "console in", 2560, NULL, 2, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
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

/* Take one thing from the queue that is not console bytes. */
static void take(const input *in)
{
    switch (in->kind) {
    case IN_REPORT:
        key_time = in->time_us;
        e200_hidkbd_report(&kbd, in->data, in->len, e200_hal_millis());
        break;
    case IN_RELEASE:
        e200_hidkbd_release(&kbd);
        break;
    case IN_LAYOUT:
        kbd.layout = (e200_hid_layout)in->data[0];
        break;
    default:
        break;
    }
}

#if HAVE_COMMANDS
/* The next byte from the console, or -1 if none came in time. It is taken
 * from rx, so that rx_pos - 1 is where it was. A keyboard's keys while a
 * command runs are dropped. */
static int next_byte(int timeout_ms)
{
    while (rx_pos >= rx.len) {
        input in;
        if (xQueueReceive(queue, &in, ticks(timeout_ms)) != pdTRUE) return -1;
        if (in.kind == IN_CONSOLE) {
            rx = in;
            rx_pos = 0;
        } else {
            take(&in);
            e200_hidkbd_release(&kbd);
        }
    }
    return rx.data[rx_pos++];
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
        while (rx_pos < rx.len) {
            uint8_t b = rx.data[rx_pos++];
#if HAVE_COMMANDS
            if (b == COMMAND_BYTE) {
                command();
                continue;
            }
#endif
            if (e200_keyseq_feed(&seq, b, ev)) {
                key_time = rx.time_us;
                return key_out(ev);
            }
        }
        uint64_t now = e200_hal_millis();
        bool from_report = kbd.queue_len > 0;
        if (e200_hidkbd_next(&kbd, ev, now)) {
            /* A repeat is due now, not when its key went down. */
            if (!from_report) key_time = esp_timer_get_time();
            return key_out(ev);
        }

        /* Part of a sequence waits only for its own end, even past the
         * caller's deadline: the gap is short, and a key is due either way. */
        int wait;
        bool pending = e200_keyseq_pending(&seq);
        if (pending) {
            wait = SEQUENCE_GAP_MS;
        } else {
            if (now >= deadline) break;
            wait = (int)(deadline - now);
        }
        int repeat = e200_hidkbd_wait_ms(&kbd, now);
        if (repeat >= 0 && repeat < wait) wait = repeat;

        input in;
        if (xQueueReceive(queue, &in, ticks(wait)) == pdTRUE) {
            if (in.kind == IN_CONSOLE) {
                rx = in;
                rx_pos = 0;
            } else {
                take(&in);
            }
        } else if (pending && e200_hal_millis() >= now + SEQUENCE_GAP_MS) {
            if (e200_keyseq_flush(&seq, ev)) {
                key_time = rx.time_us;
                return key_out(ev);
            }
        }
    }
    maybe_report();
    return false;
}
