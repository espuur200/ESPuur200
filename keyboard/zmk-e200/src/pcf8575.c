/*
 * PCF8575 as a GPIO controller for a polled key matrix (an e200,pcf8575
 * node). Zephyr's own pcf857x driver writes 0 to a pin configured as an
 * input, which on this chip drives it low, and refuses the pull-up flag, so
 * a matrix row on it never reads a key.
 *
 * The chip has one 16-bit latch and no direction register: a 1 in the latch
 * is a weak pull-up (an input, or an output released high), a 0 a strong
 * sink. Each change of the latch is one I2C write of two bytes; a read of the
 * pins is one I2C read of two bytes. ZMK's matrix reads a port once per
 * column (kscan_gpio_pin_get), so a scan of a column costs three transfers.
 */
#define DT_DRV_COMPAT e200_pcf8575

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(e200_pcf8575, CONFIG_GPIO_LOG_LEVEL);

struct pcf8575_config {
    struct gpio_driver_config common; /* first */
    struct i2c_dt_spec i2c;
};

struct pcf8575_data {
    struct gpio_driver_data common; /* first */
    struct k_mutex lock;
    uint16_t latch;
};

static int write_latch(const struct device *dev, uint16_t latch) {
    const struct pcf8575_config *cfg = dev->config;
    struct pcf8575_data *data = dev->data;
    uint8_t buf[2];

    if (latch == data->latch) {
        return 0;
    }
    sys_put_le16(latch, buf);
    int err = i2c_write_dt(&cfg->i2c, buf, sizeof(buf));
    if (err) {
        LOG_ERR("write: %d", err);
        return -EIO;
    }
    data->latch = latch;
    return 0;
}

static int update(const struct device *dev, uint16_t mask, uint16_t value, uint16_t toggle) {
    struct pcf8575_data *data = dev->data;

    if (k_is_in_isr()) {
        return -EWOULDBLOCK;
    }
    k_mutex_lock(&data->lock, K_FOREVER);
    int err = write_latch(dev, ((data->latch & ~mask) | (value & mask)) ^ toggle);
    k_mutex_unlock(&data->lock);
    return err;
}

static int pcf8575_pin_configure(const struct device *dev, gpio_pin_t pin, gpio_flags_t flags) {
    uint16_t bit = BIT(pin);

    /* The chip's pull-up is always there; it has no pull-down and no
     * open-source mode. Open drain is what an output is anyway. */
    if ((flags & GPIO_PULL_DOWN) ||
        ((flags & GPIO_SINGLE_ENDED) && !(flags & GPIO_LINE_OPEN_DRAIN))) {
        return -ENOTSUP;
    }
    if (!(flags & GPIO_OUTPUT) || (flags & GPIO_OUTPUT_INIT_HIGH)) {
        /* An input, disconnected, or an output starting high: released. */
        return update(dev, bit, bit, 0);
    }
    if (flags & GPIO_OUTPUT_INIT_LOW) {
        return update(dev, bit, 0, 0);
    }
    return 0; /* an output that keeps its level */
}

static int pcf8575_port_get_raw(const struct device *dev, gpio_port_value_t *value) {
    const struct pcf8575_config *cfg = dev->config;
    struct pcf8575_data *data = dev->data;
    uint8_t buf[2];

    if (k_is_in_isr()) {
        return -EWOULDBLOCK;
    }
    k_mutex_lock(&data->lock, K_FOREVER);
    int err = i2c_read_dt(&cfg->i2c, buf, sizeof(buf));
    k_mutex_unlock(&data->lock);
    if (err) {
        LOG_ERR("read: %d", err);
        return -EIO;
    }
    *value = sys_get_le16(buf);
    return 0;
}

static int pcf8575_port_set_masked_raw(const struct device *dev, gpio_port_pins_t mask,
                                       gpio_port_value_t value) {
    return update(dev, (uint16_t)mask, (uint16_t)value, 0);
}

static int pcf8575_port_set_bits_raw(const struct device *dev, gpio_port_pins_t pins) {
    return update(dev, (uint16_t)pins, (uint16_t)pins, 0);
}

static int pcf8575_port_clear_bits_raw(const struct device *dev, gpio_port_pins_t pins) {
    return update(dev, (uint16_t)pins, 0, 0);
}

static int pcf8575_port_toggle_bits(const struct device *dev, gpio_port_pins_t pins) {
    return update(dev, 0, 0, (uint16_t)pins);
}

static DEVICE_API(gpio, pcf8575_api) = {
    .pin_configure = pcf8575_pin_configure,
    .port_get_raw = pcf8575_port_get_raw,
    .port_set_masked_raw = pcf8575_port_set_masked_raw,
    .port_set_bits_raw = pcf8575_port_set_bits_raw,
    .port_clear_bits_raw = pcf8575_port_clear_bits_raw,
    .port_toggle_bits = pcf8575_port_toggle_bits,
};

static int pcf8575_init(const struct device *dev) {
    const struct pcf8575_config *cfg = dev->config;
    struct pcf8575_data *data = dev->data;
    uint8_t buf[2] = {0xff, 0xff};

    k_mutex_init(&data->lock);
    if (!i2c_is_ready_dt(&cfg->i2c)) {
        LOG_ERR("I2C bus not ready");
        return -ENODEV;
    }
    /* All pins released, as after the chip's power-on reset; written once
     * so that a missing chip shows in the log at start. */
    data->latch = 0xffff;
    int err = i2c_write_dt(&cfg->i2c, buf, sizeof(buf));
    if (err) {
        LOG_ERR("no answer at 0x%02x: %d", cfg->i2c.addr, err);
        return -EIO;
    }
    return 0;
}

#define PCF8575_INIT(n)                                                                            \
    static const struct pcf8575_config pcf8575_config_##n = {                                      \
        .common = {.port_pin_mask = GPIO_PORT_PIN_MASK_FROM_DT_INST(n)},                           \
        .i2c = I2C_DT_SPEC_INST_GET(n),                                                            \
    };                                                                                             \
    static struct pcf8575_data pcf8575_data_##n;                                                   \
    DEVICE_DT_INST_DEFINE(n, pcf8575_init, NULL, &pcf8575_data_##n, &pcf8575_config_##n,           \
                          POST_KERNEL, CONFIG_E200_PCF8575_INIT_PRIORITY, &pcf8575_api);

DT_INST_FOREACH_STATUS_OKAY(PCF8575_INIT)
