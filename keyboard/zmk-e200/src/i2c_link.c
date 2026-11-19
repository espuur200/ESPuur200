/*
 * The link to the ESP200's main chip: an I2C target on the nRF's TWIS with
 * the register frame that port/cores3/main/i2c_keyboard.c reads (the
 * table in docs/architecture.md, "Keyboard plan"):
 *
 *   0x00 R/W  interrupt enable (bit 3: reports)
 *   0x01 R/W  interrupt status; writing it sets it, and bit 3 comes back at
 *             once while reports are still queued
 *   0x02 R/W  reports queued, 0-32; writing 0 empties the queue
 *   0x10 R/W  mode: 3 reports, 0 idle (as at power-up); a change empties
 *             the queue, other values are ignored
 *   0x70 R    the oldest report, 8 bytes, taken off the queue by the read;
 *             all 0xFF when there is none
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
 * Step K1 of the keyboard plan; K2 feeds ZMK's reports into the queue.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <e200/i2c_link.h>

LOG_MODULE_REGISTER(e200_link, CONFIG_ZMK_LOG_LEVEL);

#define LINK DT_INST(0, e200_i2c_link)

#define REG_INT_ENABLE 0x00
#define REG_INT_STATUS 0x01
#define REG_COUNT 0x02
#define REG_MODE 0x10
#define REG_REPORT 0x70
#define REG_VERSION 0xFE

#define MODE_IDLE 0
#define MODE_REPORTS 3
#define INT_REPORTS 0x08

#define QUEUE_LEN 32
#define REPORT_LEN 8
#define LOG_LEN 16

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
static bool line_low;

static uint32_t n_probes, n_reads, n_writes, n_replaced;

static struct {
    char kind; /* 'P', 'R' or 'W' */
    uint8_t reg;
    uint8_t value;
} trail[LOG_LEN];
static uint8_t trail_next, trail_len;

static void note(char kind, uint8_t r, uint8_t value) {
    trail[trail_next].kind = kind;
    trail[trail_next].reg = r;
    trail[trail_next].value = value;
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
    line_low = (int_status & int_enable) != 0;
    if (!waking) {
        gpio_pin_set_dt(&line, line_low);
    }
}

static void write_received(struct i2c_target_config *cfg, uint8_t *ptr, uint32_t len) {
    ARG_UNUSED(cfg);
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
            }
            break;
        default:
            break;
        }
        update_line();
    }
    k_spin_unlock(&lock, key);
}

static int read_requested(struct i2c_target_config *cfg, uint8_t **ptr, uint32_t *len) {
    ARG_UNUSED(cfg);
    k_spinlock_key_t key = k_spin_lock(&lock);
    n_reads++;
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
            head = (uint8_t)((head + 1) % QUEUE_LEN);
            count--;
        } else {
            memset(tx, 0xFF, REPORT_LEN);
        }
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
    if (mode != MODE_REPORTS) {
        ret = -EAGAIN;
    } else if (count == QUEUE_LEN) {
        /* Keep the latest state rather than drop it: a release is never lost. */
        memcpy(queue[(head + count - 1) % QUEUE_LEN], report, REPORT_LEN);
        n_replaced++;
        ret = 1;
    } else {
        memcpy(queue[(head + count) % QUEUE_LEN], report, REPORT_LEN);
        count++;
    }
    update_line();
    k_spin_unlock(&lock, key);
    return ret;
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

void e200_link_status(char *buf, size_t len) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    snprintf(buf, len,
             "mode=%u queued=%u status=0x%02x enable=0x%02x line=%s probes=%u reads=%u "
             "writes=%u replaced=%u",
             mode, count, int_status, int_enable, (waking || line_low) ? "low" : "high",
             n_probes, n_reads, n_writes, n_replaced);
    k_spin_unlock(&lock, key);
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

static int link_init(void) {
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
    }
    return err;
}

SYS_INIT(link_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
