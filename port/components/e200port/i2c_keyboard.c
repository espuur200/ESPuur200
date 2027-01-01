/* A keyboard with its own controller on I2C (keyboard plan, step 2), on
 * the bus the board gives (port_keyboard_bus): on the CoreS3-SE, Port A
 * (SDA G2, SCL G1), a bus of its own apart from the internal one in
 * board.c; on a board with one I2C bus, that bus.
 *
 * The keyboard is an I2C target at 0x6D with the register frame of
 * M5Stack's Tab5 Keyboard (docs/dev/hardware/Dev-Keyboard-Sources.md, "Keyboard plan"), and one
 * mode added for keyboards that send whole HID boot reports, as this
 * project's own keyboard will:
 *
 *   0x00 R/W  interrupt enable; bit 3 is the report mode's
 *   0x01 R/W  interrupt status, the same bits; writing 0 clears it (and
 *             bit 3 comes back at once while reports are still queued)
 *   0x02 R/W  reports queued, 0-32; writing 0 empties the queue
 *   0x10 R/W  mode; 3 is the report mode (the Tab5's are 0-2), and
 *             setting it empties the queue
 *   0x70 R    the oldest report, 8 bytes in boot format (modifiers, 0,
 *             six key codes), taken off the queue by the read; all 0xFF
 *             when the queue is empty
 *   0x71 R    from version 17 on, the battery behind the keyboard's gauge:
 *             percent, flags (bit 0 the gauge answered, bit 1 USB power),
 *             millivolts, low byte first; all 0 from a keyboard without one
 *   0xFE R    firmware version
 *
 * M5Stack's Tab5 Keyboard itself has no mode 3 (it ignores the write), so
 * it is put in its normal mode (0) instead, where register 0x20 gives one
 * key's press or release at a time, as a row and a column (0xFF when the
 * queue is empty) and interrupt bit 0 goes with it; the core's
 * e200_tab5kbd turns those into the same boot reports, with Aa as Shift and
 * Sym as a layer (core/include/e200/tab5kbd.h). Its usages are US ones.
 *
 * The interrupt line (open drain, low while an enabled status bit is set)
 * is wired to CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO (on the CoreS3-SE G8 on
 * Port B, as Port A has no wire for it). The line low wakes a task, which
 * reads the queue until it is empty and then clears the status; if a
 * report came in between, the line stays low and the task goes round
 * again. The interrupt
 * is on the level rather than the edge, because only a level wakes the
 * chip from light sleep (power.c), and an edge during light sleep could be
 * missed; the interrupt masks itself and the task unmasks it when it waits
 * again. Without one the task still reads the count every IDLE_MS, to
 * notice a keyboard that has gone. With no line (the option at -1) it
 * reads the count every POLL_MS instead. In deep standby, power.c makes the
 * same line the wake-up (EXT1).
 *
 * The reports go to hal_keys.c as they are, to be decoded on the editor's
 * task like a BLE keyboard's. While no keyboard answers, the task looks
 * for one every PROBE_MS (a probe that finds nothing logs nothing). A
 * keyboard that stops answering is taken as gone: every key goes up. */
#include <stdatomic.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "e200/tab5kbd.h"
#include "port.h"

static const char *TAG = "i2c-kbd";

/* The keyboard's own speed, whatever else is on the bus: on the CoreS3-SE
 * loose wires and the chip's own weak pull-ups only. */
#define BUS_HZ       100000
#define KBD_ADDR     0x6D
#define TIMEOUT_MS   50
/* How long the keyboard may stretch the clock while it gets a byte ready. */
#define STRETCH_US   10000
#define POLL_MS      5
#define IDLE_MS      1000
#define PROBE_MS     1000
/* Failed reads in a row before the keyboard is taken as gone; after a
 * failure the next read comes POLL_MS later. */
#define MAX_FAILS    3
#define INT_GPIO     CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO
/* Reports read in one poll at most, so that a keyboard that never says
 * its queue is empty cannot hold the task. */
#define MAX_READS    32

#define REG_INT_ENABLE 0x00
#define REG_INT_STATUS 0x01
#define REG_COUNT      0x02
#define REG_BRIGHTNESS 0x03
#define REG_MODE       0x10
#define REG_LED_MODE   0x11
#define REG_LED_COLOURS 0x60
#define REG_KEY_EVENT  0x20
#define REG_REPORT     0x70
#define REG_BATTERY    0x71
#define REG_VERSION    0xFE
#define BATTERY_VERSION 17 /* the first with REG_BATTERY */
#define BATTERY_VALID  0x01
#define BATTERY_USB    0x02
#define BATTERY_EVERY_US (30 * 1000000LL)
#define MODE_KEYS      0
#define MODE_REPORTS   3
#define INT_KEYS       0x01
#define INT_REPORTS    0x08
#define LED_CUSTOM     1 /* the colours from 0x60-0x66, not the firmware's status lights */

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev;
#if INT_GPIO >= 0
static SemaphoreHandle_t edge;
#endif
/* The keyboard found is a Tab5 Keyboard in its normal mode, and its keys
 * so far. */
static bool tab5;
static e200_tab5kbd tab5_state;
static uint8_t version;
/* The battery as last read, for port_keyboard_battery on another task:
 * percent, flags << 8, or -1. */
static atomic_int battery = -1;
static int64_t battery_due_us;

#if INT_GPIO >= 0
static void line_isr(void *arg)
{
    (void)arg;
    BaseType_t woken = pdFALSE;
    gpio_intr_disable(INT_GPIO); /* until line_wait: the level would go on firing */
    xSemaphoreGiveFromISR(edge, &woken);
    portYIELD_FROM_ISR(woken);
}
#endif

/* Wait for the line to go low, at most IDLE_MS. The interrupt is on the
 * level, so a fall before it is unmasked fires as soon as it is. */
static void line_wait(void)
{
#if INT_GPIO >= 0
    gpio_intr_enable(INT_GPIO);
    xSemaphoreTake(edge, pdMS_TO_TICKS(IDLE_MS));
#endif
}

static bool line_low(void)
{
#if INT_GPIO >= 0
    return gpio_get_level(INT_GPIO) == 0;
#else
    return false;
#endif
}

static esp_err_t reg_write(uint8_t reg, uint8_t value)
{
    const uint8_t b[2] = {reg, value};
    return i2c_master_transmit(dev, b, sizeof b, TIMEOUT_MS);
}

static esp_err_t reg_read(uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, TIMEOUT_MS);
}

/* The Tab5 Keyboard's two RGB LEDs off: by default its firmware lights them
 * as status lights (blue, sometimes green), even while the board sleeps.
 * It forgets this at each power-up, so it is sent each time the keyboard
 * is found. Not needed for typing, so a failure is only logged. */
static void leds_off(void)
{
    const uint8_t colours[8] = {REG_LED_COLOURS, 0, 0, 0, 0, 0, 0, 0}; /* B G R, a pad, B G R */
    esp_err_t err = reg_write(REG_LED_MODE, LED_CUSTOM);
    if (err == ESP_OK) err = i2c_master_transmit(dev, colours, sizeof colours, TIMEOUT_MS);
    if (err == ESP_OK) err = reg_write(REG_BRIGHTNESS, 0);
    if (err != ESP_OK) ESP_LOGW(TAG, "LEDs not turned off: %s", esp_err_to_name(err));
}

/* Something answers at the address: put it in the report mode, or a Tab5
 * Keyboard in its normal mode. */
static bool start_keyboard(void)
{
    uint8_t mode = 0;
    if (reg_read(REG_VERSION, &version, 1) != ESP_OK) return false;
    if (reg_write(REG_MODE, MODE_REPORTS) != ESP_OK) return false;
    if (reg_read(REG_MODE, &mode, 1) != ESP_OK) return false;
    tab5 = false;
    if (mode != MODE_REPORTS) {
        if (reg_write(REG_MODE, MODE_KEYS) != ESP_OK) return false;
        if (reg_read(REG_MODE, &mode, 1) != ESP_OK) return false;
        if (mode != MODE_KEYS) {
            static bool told;
            if (!told)
                ESP_LOGW(TAG, "the device at 0x%02x takes neither mode 3 nor 0 (mode %u)",
                         KBD_ADDR, mode);
            told = true;
            return false;
        }
        tab5 = true;
        e200_tab5kbd_init(&tab5_state);
        leds_off();
    }
    /* Keys pressed before now are dropped (setting the mode emptied the
     * queue only if it changed). */
    if (reg_write(REG_COUNT, 0) != ESP_OK) return false;
    if (reg_write(REG_INT_ENABLE, tab5 ? INT_KEYS : INT_REPORTS) != ESP_OK) return false;
    battery_due_us = 0;
    ESP_LOGI(TAG, "%s at 0x%02x, firmware %u, %s", tab5 ? "Tab5 Keyboard (matrix mode)" : "keyboard",
             KBD_ADDR, version, INT_GPIO >= 0 ? "interrupt line" : "polled");
    return true;
}

/* One queued item: a report, or a Tab5 key event made into reports. False
 * when the keyboard did not answer, and *empty when the queue was empty. */
static bool read_one(bool *empty)
{
    *empty = false;
    if (tab5) {
        uint8_t e;
        if (reg_read(REG_KEY_EVENT, &e, 1) != ESP_OK) return false;
        if (e == 0xFF) {
            *empty = true;
            return true;
        }
        uint8_t out[2][8];
        int n = e200_tab5kbd_event(&tab5_state, e, out);
        for (int i = 0; i < n; i++) port_keys_post_report(out[i], sizeof out[i]);
        return true;
    }
    uint8_t r[8];
    if (reg_read(REG_REPORT, r, sizeof r) != ESP_OK) return false;
    if (r[1] == 0xFF) {
        *empty = true; /* no boot report has 0xFF there */
        return true;
    }
    port_keys_post_report(r, sizeof r);
    return true;
}

/* Read what is queued, then clear the status (which lets the line go,
 * unless a report came in meanwhile). False when the keyboard did not
 * answer. */
static bool drain(void)
{
    for (;;) {
        uint8_t count = 0;
        if (reg_read(REG_COUNT, &count, 1) != ESP_OK) return false;
        if (count == 0) break;
        for (int i = 0; i < count && i < MAX_READS; i++) {
            bool empty;
            if (!read_one(&empty)) return false;
            if (empty) break;
        }
        if (INT_GPIO < 0) break; /* polled: the next poll reads the rest */
    }
    if (INT_GPIO >= 0 && reg_write(REG_INT_STATUS, 0) != ESP_OK) return false;
    return true;
}

/* The battery, now and then. A failure is the next drain's to notice. */
static void read_battery(void)
{
    if (tab5 || version < BATTERY_VERSION || esp_timer_get_time() < battery_due_us) return;
    uint8_t b[4];
    if (reg_read(REG_BATTERY, b, sizeof b) != ESP_OK) return;
    battery_due_us = esp_timer_get_time() + BATTERY_EVERY_US;
    bool valid = (b[1] & BATTERY_VALID) && b[0] <= 100;
    int was = atomic_exchange(&battery, valid ? b[0] | (b[1] << 8) : -1);
    if (valid && was < 0)
        ESP_LOGI(TAG, "battery: %u %%, %u mV%s", b[0], (unsigned)(b[2] | (b[3] << 8)),
                 b[1] & BATTERY_USB ? ", USB power" : "");
}

int port_keyboard_battery(bool *usb_power)
{
    int b = atomic_load(&battery);
    *usb_power = b >= 0 && ((b >> 8) & BATTERY_USB);
    return b < 0 ? -1 : b & 0xFF;
}

static void keyboard_task(void *arg)
{
    (void)arg;
    for (;;) {
        while (i2c_master_probe(bus, KBD_ADDR, TIMEOUT_MS) != ESP_OK || !start_keyboard())
            vTaskDelay(pdMS_TO_TICKS(PROBE_MS));
        int fails = 0;
        while (fails < MAX_FAILS) {
            fails = drain() ? 0 : fails + 1;
            if (!fails) read_battery();
            if (fails) {
                vTaskDelay(pdMS_TO_TICKS(POLL_MS));
            } else if (INT_GPIO < 0) {
                vTaskDelay(pdMS_TO_TICKS(POLL_MS));
            } else if (!line_low()) {
                line_wait();
            } else {
                /* Still low after the clear: a report came in meanwhile,
                 * or the keyboard holds the line; not a busy loop. */
                vTaskDelay(1);
            }
        }
        ESP_LOGI(TAG, "keyboard gone");
        atomic_store(&battery, -1);
        e200_tab5kbd_release_all(&tab5_state);
        port_keys_post_release();
    }
}

static esp_err_t line_start(void)
{
#if INT_GPIO < 0
    return ESP_OK;
#else
    edge = xSemaphoreCreateBinary();
    if (!edge) return ESP_ERR_NO_MEM;
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << INT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_LOW_LEVEL,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "interrupt pin");
    gpio_intr_disable(INT_GPIO); /* line_wait unmasks it */
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err; /* already there is fine */
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(INT_GPIO, line_isr, NULL), TAG, "handler");
    /* The same level wakes the chip from light sleep. */
    ESP_RETURN_ON_ERROR(gpio_wakeup_enable(INT_GPIO, GPIO_INTR_LOW_LEVEL), TAG, "wake-up");
    return esp_sleep_enable_gpio_wakeup();
#endif
}

esp_err_t port_i2c_keyboard_start(void)
{
    const char *where = "";
    ESP_RETURN_ON_ERROR(port_keyboard_bus(&bus, &where), TAG, "keyboard bus");
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = KBD_ADDR,
        .scl_speed_hz = BUS_HZ,
        .scl_wait_us = STRETCH_US,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dev_cfg, &dev), TAG, "keyboard");
    ESP_RETURN_ON_ERROR(line_start(), TAG, "interrupt line");
    /* Its stack in PSRAM, as the BLE keyboard's: internal RAM is the scarce
     * kind, and the task never runs while the flash is being written. */
    if (xTaskCreateWithCaps(keyboard_task, "i2c kbd", 3072, NULL, 2, NULL, MALLOC_CAP_SPIRAM) !=
        pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "looking for a keyboard on %s", where);
    return ESP_OK;
}
