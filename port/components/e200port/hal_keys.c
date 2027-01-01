/* Keys, from two places at once: a keyboard's HID reports (ble_keyboard.c
 * or i2c_keyboard.c, whichever keyboard.c started, posts them; the core's e200_hidkbd decodes them here, on
 * the editor's task, and repeats held keys), and the bytes typed into
 * `idf.py monitor` or any terminal program on the USB Serial/JTAG port
 * (decoded by the core's e200_keyseq), which the dev machine's tools use.
 *
 * A board's own buttons and switches (the Palmtop's memo button) send key
 * events as they are (port_keys_post_key), since the HID decoder holds the
 * state of one keyboard.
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
 *   0x1D 'D' ...   restart, write the dictionary to the card before the
 *                  radios start, and restart again
 *                  (dict_upload.c, tools/device_dict.py), with
 *                  CONFIG_ESP200_DICT_UPLOAD
 *   0x1D 'P' c     power (power.c, tools/device_power.py): 'i' short
 *                  idle now, 's' deep standby, 'b' as the power key, 'w'
 *                  report the start, 'l' list the power locks
 *   0x1D 'E' c a   the display's own bench command c with argument a
 *                  (port_display_command; the e-paper board's
 *                  hal_display.c), ignored on other boards
 *   0x1D           anything else, or nothing within 100 ms: send the
 *                  screen (hal_display.c, tools/device_screenshot.py),
 *                  with CONFIG_ESP200_SCREEN_DUMP; the byte after it, if
 *                  any, is read as usual
 *
 * The screen it shows has every key sent before it drawn.
 *
 * Power (power.c): the CPU runs at full speed from each key until the
 * next wait blocks, and may drop to its lowest speed and sleep while it
 * does. Each key, from any source, ends short idle.
 *
 * Echo at open: after the board comes back on the USB bus (deep standby,
 * the power key), the host's new tty starts with echo on, and the program
 * that opens it first sends back what arrives before it sets raw mode: the
 * first bytes of the log waiting in the board's FIFO, which would be typed
 * into the note (seen: "I (2836) power: U..."). While a program has the port
 * open the host asks for data all the time, each time with an IN token, and
 * with none it never asks. A tick hook looks for the tokens; console input
 * is dropped until it has seen one and for OPEN_GUARD_MS after the first.
 * (The echo can come back within the tick of the first token, before the
 * hook has seen it.) The tools wait that long after opening the port before
 * sending anything.
 *
 * The bench UART: a build with the console on a UART (sdkconfig.bench_uart:
 * UART0 on the M5-Bus, G43 TX and G44 RX, for current measurements with no USB
 * data connection) reads that UART as well, as a second console, through
 * the XIAO's bridge (tools/i2c_keyboard.py bridge). The log goes out on
 * both, USB Serial/JTAG being ESP-IDF's secondary console. Its edges wake
 * the chip from light sleep, the bytes that do it being lost, so the bridge
 * sends a few 0xF8 before a frame after a quiet spell; bytes from
 * WAKE_BYTE_MIN up (never in UTF-8) are dropped here. Each byte holds light
 * sleep off for UART_AWAKE_MS, so that the rest of a command arrives. The
 * dictionary upload, whose bytes can be anything, needs USB. */
#include <stdbool.h> /* usb_serial_jtag.h uses bool without it */
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#if CONFIG_ESP_CONSOLE_UART
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "driver/uart_wakeup.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#endif
#include "esp_check.h"
#include "esp_freertos_hooks.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
/* The register header does not build with -Wconversion. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "hal/usb_serial_jtag_ll.h"
#pragma GCC diagnostic pop
#include "sdkconfig.h"

#include "e200/hal.h"
#include "e200/hidkbd.h"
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
#define QUEUE_LEN 16
#define COMMAND_BYTE 0x1Du
#define COMMAND_WAIT_MS 100
#define DICT_WAIT_MS 10000 /* after the restart made for a dictionary */
/* No IN token for this many ticks (1 ms) means no program has the port
 * open. A full FIFO is no sign of it: while the board sends a lot, as in a
 * screen dump, the FIFO is full at nearly every tick. */
#define CLOSED_TICKS 20
/* Console input this long after the port was opened is the open's echo.
 * Long, because what counts is when the reader task gets the bytes, and
 * at start-up the radios' tasks can keep it waiting. */
#define OPEN_GUARD_MS 250
#if CONFIG_ESP_CONSOLE_UART
#define BENCH_UART      CONFIG_ESP_CONSOLE_UART_NUM
#define WAKE_BYTE_MIN   0xF8
#define UART_AWAKE_MS   2000
/* Edges on RX that wake the chip: the fewest the hardware takes. */
#define UART_WAKE_EDGES 3
#endif

/* A board's own keys waiting for the app. */
#define OWN_KEYS 8

enum { IN_CONSOLE, IN_REPORT, IN_RELEASE, IN_LAYOUT, IN_KEY };

/* One thing for the editor's task: console bytes, a keyboard report, the
 * keyboard gone, a new layout, or a key event of the board's own. */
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
static e200_key_event own[OWN_KEYS];
static size_t own_len;
static int64_t key_time; /* when the key being made arrived */

/* A key is ready to go to the app. The screen-off and standby keys are
 * taken here: the first turns the screen off (or leaves it off), the
 * second asks for deep standby, and neither is a key for the app, so the
 * wait ends with none; the run loop's next wait puts the panel to sleep
 * or the board into standby. */
static bool key_out(const e200_key_event *ev)
{
    if (ev->key == E200_KEY_SCREEN_OFF) {
        port_power_screen_off();
        return false;
    }
    if (ev->key == E200_KEY_STANDBY) {
        port_power_standby();
        return false;
    }
    port_power_key();
#if CONFIG_ESP200_LATENCY_TRACE
    port_trace_key(e200_key_name(ev->key), key_time);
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

void port_keys_post_text(const char *bytes)
{
    input in = {.kind = IN_CONSOLE, .time_us = esp_timer_get_time()};
    size_t n = strlen(bytes);
    in.len = (uint8_t)(n < sizeof in.data ? n : sizeof in.data);
    memcpy(in.data, bytes, in.len);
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

void port_keys_post_key(e200_key key)
{
    const e200_key_event ev = {.key = key};
    input in = {.kind = IN_KEY, .len = sizeof ev, .time_us = esp_timer_get_time()};
    memcpy(in.data, &ev, sizeof ev);
    post(&in);
}

static volatile bool port_open; /* a program on the host has it open */
static volatile TickType_t opened_at;

/* Each tick while the chip is awake: is a program reading the port? The
 * token's interrupt stays off, and the driver leaves its raw bit alone. */
static void IRAM_ATTR watch_reader(void)
{
    static uint32_t quiet_ticks;
    if (usb_serial_jtag_ll_get_intraw_mask() & USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1) {
        usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1);
        if (!port_open) opened_at = xTaskGetTickCountFromISR();
        port_open = true;
        quiet_ticks = 0;
    } else if (port_open && ++quiet_ticks >= CLOSED_TICKS) {
        port_open = false;
    }
}

static void reader_task(void *arg)
{
    (void)arg;
    input in = {.kind = IN_CONSOLE};
    for (;;) {
        int n = usb_serial_jtag_read_bytes(in.data, sizeof in.data, portMAX_DELAY);
        if (n <= 0) continue;
        if (!port_open || xTaskGetTickCount() - opened_at < pdMS_TO_TICKS(OPEN_GUARD_MS)) {
            ESP_LOGW(TAG, "dropped %d bytes that came as the port was opened (its echo)", n);
            continue;
        }
        in.len = (uint8_t)n;
        in.time_us = esp_timer_get_time();
        xQueueSend(queue, &in, portMAX_DELAY);
    }
}

#if CONFIG_ESP_CONSOLE_UART
static esp_pm_lock_handle_t uart_lock;

static void uart_reader_task(void *arg)
{
    (void)arg;
    input in = {.kind = IN_CONSOLE};
    bool held = false;
    TickType_t last = 0;
    for (;;) {
        uint8_t buf[sizeof in.data];
        int n = uart_read_bytes(BENCH_UART, buf, 1,
                                held ? pdMS_TO_TICKS(UART_AWAKE_MS / 4) : portMAX_DELAY);
        TickType_t now = xTaskGetTickCount();
        if (n <= 0) {
            if (held && now - last >= pdMS_TO_TICKS(UART_AWAKE_MS)) {
                esp_pm_lock_release(uart_lock);
                held = false;
            }
            continue;
        }
        if (!held && uart_lock) {
            esp_pm_lock_acquire(uart_lock);
            held = true;
        }
        last = now;
        size_t more = 0;
        uart_get_buffered_data_len(BENCH_UART, &more);
        if (more > sizeof buf - 1) more = sizeof buf - 1;
        if (more > 0) {
            int got = uart_read_bytes(BENCH_UART, buf + 1, more, 0);
            if (got > 0) n += got;
        }
        in.len = 0;
        for (int i = 0; i < n; i++)
            if (buf[i] < WAKE_BYTE_MIN) in.data[in.len++] = buf[i];
        if (in.len == 0) continue;
        in.time_us = esp_timer_get_time();
        xQueueSend(queue, &in, portMAX_DELAY);
    }
}

/* The console's UART, read as a second console. Its output keeps going
 * through the driver, which (with no ring) holds the APB lock only while it
 * writes; light sleep waits for the FIFO to empty. */
static esp_err_t bench_uart_init(void)
{
    ESP_RETURN_ON_ERROR(uart_driver_install(BENCH_UART, RX_RING, 0, 0, NULL, 0), TAG,
                        "UART driver");
    uart_vfs_dev_use_driver(BENCH_UART);
#if CONFIG_ESP_CONSOLE_UART_RX_GPIO >= 0
    /* The XIAO lets go of the line between frames. */
    gpio_pullup_en(CONFIG_ESP_CONSOLE_UART_RX_GPIO);
    gpio_sleep_sel_dis(CONFIG_ESP_CONSOLE_UART_RX_GPIO);
#endif
#if CONFIG_ESP_CONSOLE_UART_TX_GPIO >= 0
    gpio_hold_dis(CONFIG_ESP_CONSOLE_UART_TX_GPIO); /* held high in deep standby (power.c) */
    gpio_sleep_sel_dis(CONFIG_ESP_CONSOLE_UART_TX_GPIO);
#endif
    const uart_wakeup_cfg_t wake = {
        .wakeup_mode = UART_WK_MODE_ACTIVE_THRESH,
        .rx_edge_threshold = UART_WAKE_EDGES,
    };
    ESP_RETURN_ON_ERROR(uart_wakeup_setup(BENCH_UART, &wake), TAG, "UART wake-up");
    ESP_RETURN_ON_ERROR(esp_sleep_enable_uart_wakeup(BENCH_UART), TAG, "UART wake-up");
#if CONFIG_PM_ENABLE
    ESP_RETURN_ON_ERROR(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "bench uart", &uart_lock),
                        TAG, "lock");
#endif
    if (xTaskCreate(uart_reader_task, "uart in", 2560, NULL, 2, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "reading keys from UART%d as well", BENCH_UART);
    return ESP_OK;
}
#endif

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
    ESP_RETURN_ON_ERROR(esp_register_freertos_tick_hook(watch_reader), TAG, "tick hook");
#if CONFIG_ESP_CONSOLE_UART
    ESP_RETURN_ON_ERROR(bench_uart_init(), TAG, "bench UART");
#endif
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
    case IN_KEY:
        /* Kept even while a command runs, unlike a keyboard's: the memo
         * button's press and release belong together. */
        if (own_len == OWN_KEYS) {
            ESP_LOGW(TAG, "a key of the board's own was lost");
            break;
        }
        key_time = in->time_us;
        memcpy(&own[own_len++], in->data, sizeof own[0]);
        break;
    default:
        break;
    }
}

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

void port_keys_take_dict(void)
{
#if CONFIG_ESP200_DICT_UPLOAD
    if (!port_dict_at_start() || !ready) return;
    printf("[e200-dict waiting]\n");
    fflush(stdout);
    /* Anything before the command is not for the editor, which is not
     * there yet. */
    const uint64_t end = e200_hal_millis() + DICT_WAIT_MS;
    while (e200_hal_millis() < end)
        if (next_byte(COMMAND_WAIT_MS) == COMMAND_BYTE && next_byte(COMMAND_WAIT_MS) == 'D') {
            port_dict_receive(next_byte, true);
            break;
        }
    ESP_LOGW(TAG, "no dictionary taken; starting as usual");
#endif
}

/* A board whose display has no bench commands. */
__attribute__((weak)) void port_display_command(int c, int arg)
{
    (void)c;
    (void)arg;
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
        port_dict_receive(next_byte, false);
        return;
    }
#endif
    if (b == 'P') {
        port_power_command(next_byte(COMMAND_WAIT_MS));
        return;
    }
    if (b == 'E') {
        int c = next_byte(COMMAND_WAIT_MS);
        port_display_command(c, next_byte(COMMAND_WAIT_MS));
        return;
    }
    if (b >= 0) rx_pos--; /* not a command: a key, read as usual */
#if CONFIG_ESP200_SCREEN_DUMP
    port_display_dump();
#endif
}

bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms)
{
    /* Waiting forever would keep the memory report from ever running. */
    if (timeout_ms < 0 || timeout_ms > 1000) timeout_ms = 1000;
    timeout_ms = port_power_poll(timeout_ms);
    if (!ready) {
        port_power_busy(false);
        vTaskDelay(ticks(timeout_ms));
        port_power_busy(true);
        maybe_report();
        return false;
    }

    const uint64_t deadline = e200_hal_millis() + (uint64_t)timeout_ms;
    for (;;) {
        if (own_len > 0) {
            *ev = own[0];
            own_len--;
            memmove(own, own + 1, own_len * sizeof own[0]);
            return key_out(ev);
        }
        while (rx_pos < rx.len) {
            uint8_t b = rx.data[rx_pos++];
            if (b == COMMAND_BYTE) {
                command();
                continue;
            }
            if (e200_keyseq_feed(&seq, b, ev)) {
                key_time = rx.time_us;
                return key_out(ev);
            }
        }
        uint64_t now = e200_hal_millis();
        /* Before a repeat, what has already come in: after a slow key (a
         * save, another app) the key's release can be waiting there, and
         * the repeat would be a key never pressed. */
        if (kbd.queue_len == 0 && e200_hidkbd_wait_ms(&kbd, now) == 0) {
            input in;
            if (xQueueReceive(queue, &in, 0) == pdTRUE) {
                if (in.kind == IN_CONSOLE) {
                    rx = in;
                    rx_pos = 0;
                } else {
                    take(&in);
                }
                continue;
            }
        }
        bool from_report = kbd.queue_len > 0;
        if (e200_hidkbd_next(&kbd, ev, now)) {
            /* A repeat is due now, not when its key went down. */
            if (!from_report) key_time = esp_timer_get_time();
            return key_out(ev);
        }

        /* Part of a sequence waits only for its own end, even past the
         * caller's deadline: the gap is short, and a key is due either way. */
        /* Past the deadline the queue is still looked at once, without
         * waiting, so that a wait of 0 takes a key already there. */
        int wait;
        bool pending = e200_keyseq_pending(&seq);
        bool late = !pending && now >= deadline;
        if (pending) {
            wait = SEQUENCE_GAP_MS;
        } else {
            wait = late ? 0 : (int)(deadline - now);
        }
        int repeat = e200_hidkbd_wait_ms(&kbd, now);
        if (repeat >= 0 && repeat < wait) wait = repeat;

        /* A look that does not wait leaves the CPU's speed alone: letting
         * it go and taking it back costs more than the look. */
        input in;
        if (wait > 0) port_power_busy(false);
        BaseType_t got = xQueueReceive(queue, &in, wait > 0 ? ticks(wait) : 0);
        if (wait > 0) port_power_busy(true);
        if (got == pdTRUE) {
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
        } else if (late) {
            break;
        }
    }
    maybe_report();
    return false;
}
