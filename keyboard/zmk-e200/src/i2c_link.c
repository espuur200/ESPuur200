/*
 * The link to the ESPuur200's main chip: an I2C target on the nRF's TWIS with
 * the register frame that port/components/e200port/i2c_keyboard.c reads (the
 * table in docs/dev/hardware/Dev-Keyboard-Sources.md, "Keyboard plan"):
 *
 *   0x00 R/W  interrupt enable (bit 3: reports)
 *   0x01 R/W  interrupt status; writing it sets it, and bit 3 comes back at
 *             once while reports are still queued
 *   0x02 R/W  reports queued, 0-32; writing 0 empties the queue
 *   0x10 R/W  mode: 3 reports, 0 idle (as at power-up); a change empties
 *             the queue, other values are ignored
 *   0x70 R    the oldest report, 8 bytes, taken off the queue by the read;
 *             all 0xFF when there is none
 *   0x71 R    the battery, 4 bytes: percent, flags (bit 0 the rest is
 *             known, bit 1 USB power), millivolts, low byte first; all 0
 *             from a keyboard with no gauge (from version 17 on)
 *   0xFE R    firmware version
 *
 * The interrupt line is low while the status has a bit that is enabled.
 *
 * A read is a write of the register number and a read after a repeated
 * start. Zephyr's TWIS driver hands the written bytes over at the end of
 * the write (buf_write_received) and asks for the bytes to send when the
 * read begins (buf_read_requested), both in its interrupt, with the clock
 * held low meanwhile; so the register is known before the read is served.
 *
 * It is also ZMK's external output (keyboard/patches/0001): while it is on,
 * each keyboard report ZMK makes is queued here instead of going to USB or
 * BLE. ZMK's 6-key report body is the 8-byte boot report. Consumer (media)
 * reports are dropped for now.
 *
 * In the Wireless mode (src/mode.c) the target is never registered, so the
 * main chip finds no keyboard on I2C, and the line is left alone.
 *
 * At each start in the I2C mode the line is pulled low for 20 ms, which
 * wakes the main chip from deep standby: the keyboard turned on (by its ON
 * key from soft off, by its switch or a reset) turns the ESPuur200 on too.
 * A main chip that is awake reads nothing and carries on.
 *
 * Steps K1 (the registers), K2 (the output) and K3 (the modes) of the
 * keyboard plan.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/endpoints.h>
#include <zmk/hid.h>

#include <e200/battery.h>
#include <e200/i2c_link.h>
#include <e200/mode.h>

LOG_MODULE_REGISTER(e200_link, CONFIG_ZMK_LOG_LEVEL);

#define LINK DT_INST(0, e200_i2c_link)

#define REG_INT_ENABLE 0x00
#define REG_INT_STATUS 0x01
#define REG_COUNT 0x02
#define REG_MODE 0x10
#define REG_REPORT 0x70
#define REG_BATTERY 0x71
#define REG_VERSION 0xFE

#define MODE_IDLE 0
#define MODE_REPORTS 3
#define INT_REPORTS 0x08

#define QUEUE_LEN 32
#define REPORT_LEN 8
#define LOG_LEN 16
/* The main chip reads the count at least every second while it runs
 * (i2c_keyboard.c, IDLE_MS); a longer silence means it is asleep. */
#define LISTENING_MS 2500

static const struct device *const bus = DEVICE_DT_GET(DT_PHANDLE(LINK, i2c));
static const struct gpio_dt_spec line = GPIO_DT_SPEC_GET(LINK, int_gpios);

static struct k_spinlock lock;
static uint8_t queue[QUEUE_LEN][REPORT_LEN];
static uint8_t head, count;
static uint8_t reg;
static uint8_t int_enable = INT_REPORTS;
static uint8_t int_status;
static uint8_t mode = MODE_IDLE;
static uint8_t tx[REPORT_LEN];
static bool waking;
static bool gone; /* not answering for a while ("gone SECS") */
static bool line_low;
static bool output_on; /* set by link_init() from the mode */
static bool read_once;
static uint32_t last_read_ms;
static uint8_t last[REPORT_LEN];

static uint32_t n_probes, n_reads, n_writes, n_replaced, n_queued, n_unread;

/* When each queued report went in (cycles), and how long reports waited
 * until the main chip asked for them at 0x70: the keyboard's side of key
 * to display, apart from the bench's USB and UART ("i2c wait"). */
static uint32_t stamp[QUEUE_LEN];
#define WAITS 128
static uint16_t waits[WAITS]; /* microseconds, up to 65535 */
static uint32_t n_waits;

static struct {
    char kind; /* 'P', 'R' or 'W' */
    uint8_t reg;
    uint8_t value;
    uint8_t mods;
    bool served; /* a report taken off the queue by an 0x70 read */
} trail[LOG_LEN];
static uint8_t trail_next, trail_len;

static void note(char kind, uint8_t r, uint8_t value) {
    trail[trail_next].kind = kind;
    trail[trail_next].reg = r;
    trail[trail_next].value = value;
    trail[trail_next].mods = 0;
    trail[trail_next].served = false;
    trail_next = (uint8_t)((trail_next + 1) % LOG_LEN);
    if (trail_len < LOG_LEN) {
        trail_len++;
    }
}

/* With the lock held. */
static void update_line(void) {
    if (count > 0 && mode == MODE_REPORTS) {
        int_status |= INT_REPORTS;
    }
    line_low = !gone && (int_status & int_enable) != 0;
    if (!waking) {
        gpio_pin_set_dt(&line, line_low);
    }
}

/* The command port's line about it; nothing without one. */
__weak void e200_link_mode_changed(uint8_t new_mode) { ARG_UNUSED(new_mode); }

static void write_received(struct i2c_target_config *cfg, uint8_t *ptr, uint32_t len) {
    ARG_UNUSED(cfg);
    bool mode_changed = false;
    k_spinlock_key_t key = k_spin_lock(&lock);
    if (len == 0) {
        n_probes++;
        note('P', 0, 0);
        k_spin_unlock(&lock, key);
        return;
    }
    reg = ptr[0];
    if (len >= 2) {
        uint8_t value = ptr[1];
        n_writes++;
        note('W', reg, value);
        switch (reg) {
        case REG_INT_ENABLE:
            int_enable = value;
            break;
        case REG_INT_STATUS:
            int_status = value;
            break;
        case REG_COUNT:
            if (value == 0) {
                count = 0;
            }
            break;
        case REG_MODE:
            if ((value == MODE_REPORTS || value == MODE_IDLE) && value != mode) {
                mode = value;
                count = 0;
                int_status &= (uint8_t)~INT_REPORTS;
                mode_changed = true;
            }
            break;
        default:
            break;
        }
        update_line();
    }
    k_spin_unlock(&lock, key);
    if (mode_changed) {
        e200_link_mode_changed(ptr[1]);
    }
}

static int read_requested(struct i2c_target_config *cfg, uint8_t **ptr, uint32_t *len) {
    ARG_UNUSED(cfg);
    k_spinlock_key_t key = k_spin_lock(&lock);
    n_reads++;
    read_once = true;
    last_read_ms = k_uptime_get_32();
    note('R', reg, 0);
    *len = 1;
    switch (reg) {
    case REG_INT_ENABLE:
        tx[0] = int_enable;
        break;
    case REG_INT_STATUS:
        tx[0] = int_status;
        break;
    case REG_COUNT:
        tx[0] = mode == MODE_REPORTS ? count : 0;
        break;
    case REG_MODE:
        tx[0] = mode;
        break;
    case REG_VERSION:
        tx[0] = CONFIG_E200_I2C_LINK_VERSION;
        break;
    case REG_REPORT:
        *len = REPORT_LEN;
        if (mode == MODE_REPORTS && count > 0) {
            memcpy(tx, queue[head], REPORT_LEN);
            memcpy(last, tx, REPORT_LEN);
            /* The log shows its modifiers and first key. */
            trail[(trail_next + LOG_LEN - 1) % LOG_LEN].value = tx[2];
            trail[(trail_next + LOG_LEN - 1) % LOG_LEN].mods = tx[0];
            trail[(trail_next + LOG_LEN - 1) % LOG_LEN].served = true;
            uint32_t us = k_cyc_to_us_floor32(k_cycle_get_32() - stamp[head]);
            waits[n_waits++ % WAITS] = (uint16_t)MIN(us, UINT16_MAX);
            head = (uint8_t)((head + 1) % QUEUE_LEN);
            count--;
        } else {
            memset(tx, 0xFF, REPORT_LEN);
        }
        break;
    case REG_BATTERY:
        *len = E200_BATTERY_LEN;
        memset(tx, 0, E200_BATTERY_LEN);
#if IS_ENABLED(CONFIG_E200_BATTERY)
        e200_battery_reg(tx);
#endif
        break;
    default:
        tx[0] = 0xFF;
        break;
    }
    *ptr = tx;
    k_spin_unlock(&lock, key);
    return 0;
}

static const struct i2c_target_callbacks callbacks = {
    .buf_write_received = write_received,
    .buf_read_requested = read_requested,
};

static struct i2c_target_config target = {
    .address = DT_PROP(LINK, address),
    .callbacks = &callbacks,
};

int e200_link_queue(const uint8_t report[REPORT_LEN]) {
    int ret = 0;
    k_spinlock_key_t key = k_spin_lock(&lock);
    if (mode != MODE_REPORTS || gone) {
        n_unread++;
        ret = -EAGAIN;
    } else if (count == QUEUE_LEN) {
        /* Keep the latest state rather than drop it: a release is never lost. */
        memcpy(queue[(head + count - 1) % QUEUE_LEN], report, REPORT_LEN);
        n_replaced++;
        ret = 1;
    } else {
        memcpy(queue[(head + count) % QUEUE_LEN], report, REPORT_LEN);
        stamp[(head + count) % QUEUE_LEN] = k_cycle_get_32();
        count++;
    }
    if (ret >= 0) {
        n_queued++;
    }
    update_line();
    k_spin_unlock(&lock, key);
    return ret;
}

BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_HID_REPORT_TYPE_HKRO) &&
                 sizeof(struct zmk_hid_keyboard_report_body) == REPORT_LEN,
             "the I2C link sends ZMK's keyboard report body as the 8-byte boot report");

bool zmk_endpoint_external_active(void) {
    if (output_on) {
        return true;
    }
#if IS_ENABLED(CONFIG_E200_BENCH_NO_USB_HID)
    /* The bench: reports for USB are taken here and dropped, so that keys
     * never reach the computer the XIAO is plugged into. */
    return zmk_endpoint_get_selected().transport == ZMK_TRANSPORT_USB;
#else
    return false;
#endif
}

int zmk_endpoint_external_send_keyboard(const struct zmk_hid_keyboard_report_body *body) {
    /* Not found by the main chip yet (-EAGAIN): the report goes nowhere, as
     * a USB report does with no host. */
    if (output_on) {
        (void)e200_link_queue((const uint8_t *)body);
    }
    return 0;
}

int zmk_endpoint_external_send_consumer(const struct zmk_hid_consumer_report_body *body) {
    ARG_UNUSED(body);
    return 0;
}

bool e200_link_output(void) { return output_on; }

static bool wired(void) {
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
    return e200_mode() == E200_MODE_I2C;
#else
    return true;
#endif
}

int e200_link_set_output(bool on) {
    if (on && !wired()) {
        return -EPERM;
    }
    if (on == output_on) {
        return 0;
    }
    /* Every key let go on the output being left and on the one taken. */
    zmk_endpoint_clear_reports();
    output_on = on;
    zmk_endpoint_clear_reports();
    return 0;
}

uint8_t e200_link_mode(void) { return mode; }

static void come_back(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(back_work, come_back);
static void (*back_cb)(void);

int e200_link_gone(uint32_t ms, void (*back)(void)) {
    if (!wired()) {
        return -EPERM;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    bool was_gone = gone;
    gone = true;
    count = 0;
    int_status &= (uint8_t)~INT_REPORTS;
    update_line();
    k_spin_unlock(&lock, key);
    if (!was_gone) {
        (void)i2c_target_unregister(bus, &target);
    }
    back_cb = back;
    k_work_reschedule(&back_work, K_MSEC(ms));
    return 0;
}

/* Back as a keyboard plugged in again: in mode 0, with nothing queued. */
static void come_back(struct k_work *work) {
    ARG_UNUSED(work);
    k_spinlock_key_t key = k_spin_lock(&lock);
    bool mode_changed = mode != MODE_IDLE;
    mode = MODE_IDLE;
    count = 0;
    int_status = 0;
    gone = false;
    update_line();
    k_spin_unlock(&lock, key);
    int err = i2c_target_register(bus, &target);
    if (err < 0) {
        LOG_ERR("I2C target again: %d", err);
    }
    if (mode_changed) {
        e200_link_mode_changed(MODE_IDLE);
    }
    if (back_cb != NULL) {
        back_cb();
    }
}

void e200_link_wake(void) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    waking = true;
    gpio_pin_set_dt(&line, 1);
    k_spin_unlock(&lock, key);
    k_sleep(K_MSEC(20));
    key = k_spin_lock(&lock);
    waking = false;
    update_line();
    k_spin_unlock(&lock, key);
}

bool e200_link_listening(void) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    bool on = output_on && !gone && mode == MODE_REPORTS && read_once &&
              k_uptime_get_32() - last_read_ms < LISTENING_MS;
    k_spin_unlock(&lock, key);
    return on;
}

uint8_t e200_link_queued(void) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    uint8_t n = mode == MODE_REPORTS ? count : 0;
    k_spin_unlock(&lock, key);
    return n;
}

void e200_link_off(void) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    gone = true;
    count = 0;
    int_status = 0;
    update_line();
    k_spin_unlock(&lock, key);
}

void e200_link_status(char *buf, size_t len) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    snprintf(buf, len,
             "output=%s answering=%u mode=%u queued=%u status=0x%02x enable=0x%02x line=%s probes=%u "
             "reads=%u writes=%u reports=%u unread=%u replaced=%u "
             "last=%02x%02x%02x%02x%02x%02x%02x%02x",
             output_on ? "on" : "off", (unsigned)(!gone && wired()), mode, count, int_status, int_enable,
             (waking || line_low) ? "low" : "high", n_probes, n_reads, n_writes, n_queued,
             n_unread, n_replaced, last[0], last[1], last[2], last[3], last[4], last[5],
             last[6], last[7]);
    k_spin_unlock(&lock, key);
}

static int cmp_u16(const void *a, const void *b) {
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}

void e200_link_waits(char *buf, size_t len) {
    uint16_t v[WAITS];
    k_spinlock_key_t key = k_spin_lock(&lock);
    uint32_t n = MIN(n_waits, (uint32_t)WAITS);
    memcpy(v, waits, n * sizeof(v[0]));
    n_waits = 0;
    k_spin_unlock(&lock, key);
    if (n == 0) {
        snprintf(buf, len, "n=0");
        return;
    }
    qsort(v, n, sizeof(v[0]), cmp_u16);
    snprintf(buf, len, "n=%u min=%u median=%u p90=%u max=%u us", n, v[0], v[n / 2],
             v[(n * 9) / 10], v[n - 1]);
}

void e200_link_log(char *buf, size_t len) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    size_t at = 0;
    buf[0] = '\0';
    for (uint8_t i = 0; i < trail_len && at < len; i++) {
        uint8_t k = (uint8_t)((trail_next + LOG_LEN - trail_len + i) % LOG_LEN);
        int n;
        if (trail[k].kind == 'W') {
            n = snprintf(buf + at, len - at, "%sW%02x=%02x", i ? " " : "", trail[k].reg,
                         trail[k].value);
        } else if (trail[k].kind == 'R' && trail[k].served) {
            n = snprintf(buf + at, len - at, "%sR%02x:%02x.%02x", i ? " " : "", trail[k].reg,
                         trail[k].mods, trail[k].value);
        } else if (trail[k].kind == 'R') {
            n = snprintf(buf + at, len - at, "%sR%02x", i ? " " : "", trail[k].reg);
        } else {
            n = snprintf(buf + at, len - at, "%sP", i ? " " : "");
        }
        if (n < 0) {
            break;
        }
        at += (size_t)n;
    }
    k_spin_unlock(&lock, key);
}

#if IS_ENABLED(CONFIG_E200_BENCH_NO_USB_HID)
/* ZMK picks USB while the cable is in, whose reports the bench build drops,
 * so in the Wireless mode BLE is made the preferred output. ZMK keeps that
 * in its settings, loaded in main() after the SYS_INITs, so this waits. */
static void prefer_ble(struct k_work *work) {
    ARG_UNUSED(work);
    (void)zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
}

static K_WORK_DELAYABLE_DEFINE(prefer_ble_work, prefer_ble);
#endif

static void wake_at_start(struct k_work *work) {
    ARG_UNUSED(work);
    e200_link_wake();
    LOG_INF("line pulsed: the main chip woken if it was in deep standby");
}

static K_WORK_DEFINE(wake_work, wake_at_start);

static int link_init(void) {
    output_on = wired();
    if (!output_on) {
        LOG_INF("Wireless mode: no I2C target");
#if IS_ENABLED(CONFIG_E200_BENCH_NO_USB_HID)
        k_work_schedule(&prefer_ble_work, K_SECONDS(2));
#endif
        return 0;
    }
    if (!device_is_ready(bus) || !gpio_is_ready_dt(&line)) {
        LOG_ERR("I2C target or interrupt line not ready");
        return -ENODEV;
    }
    int err = gpio_pin_configure_dt(&line, GPIO_OUTPUT_INACTIVE);
    if (err == 0) {
        err = i2c_target_register(bus, &target);
    }
    if (err < 0) {
        LOG_ERR("I2C target: %d", err);
        return err;
    }
    k_work_submit(&wake_work);
    return 0;
}

SYS_INIT(link_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
