/*
 * The I2C/Wireless pole of the slide switch (an "e200,mode-switch" node).
 *
 * The pin is read once, at this file's SYS_INIT, before ZMK's BLE and the
 * I2C link start. In I2C mode ZMK never advertises (zmk_ble_hold_off(),
 * keyboard/patches/0002), so no host connects and the radio does not
 * transmit; Bluetooth itself is enabled, as Zephyr's settings need it. A
 * move of the switch while running restarts the chip, so the mode never
 * changes within a run.
 *
 * With display-power-gpios on the node (the own device's keyboard board),
 * the display board's supply is turned on in I2C mode and off in Wireless,
 * where the keys go to another computer. The board's pull-up keeps it on
 * until this runs, so in Wireless the display board is on for the moment
 * the chip takes to start, and loses its supply as it would at Off.
 *
 * For the bench, "mode i2c|wireless" on the command port restarts in that
 * mode whatever the switch says. The choice is kept in the nRF's GPREGRET2
 * register, which a restart keeps and a power-up clears; GPREGRET (the
 * first) is the UF2 bootloader's. A move of the switch clears it too.
 *
 * Step K3 of the keyboard plan.
 */
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

#include <hal/nrf_power.h>

#include <zmk/ble.h>

#include <e200/mode.h>

LOG_MODULE_REGISTER(e200_mode, CONFIG_ZMK_LOG_LEVEL);

#define SWITCH DT_INST(0, e200_mode_switch)

/* GPREGRET2: FORCE_TAG in the high nibble, the mode in the low one. */
#define GPREGRET_FORCE 1
#define FORCE_TAG 0xE0
#define DEBOUNCE_MS 30

static const struct gpio_dt_spec pin = GPIO_DT_SPEC_GET(SWITCH, gpios);
#if DT_NODE_HAS_PROP(SWITCH, display_power_gpios)
#define DISPLAY_POWER 1
static const struct gpio_dt_spec display_pin = GPIO_DT_SPEC_GET(SWITCH, display_power_gpios);
#else
#define DISPLAY_POWER 0
#endif
static struct gpio_callback pin_cb;
static struct k_work_delayable check_work;

static bool decided;
static enum e200_mode mode = E200_MODE_I2C;
static enum e200_mode by_switch = E200_MODE_I2C;
static bool forced;

static enum e200_mode read_switch(void) {
    return gpio_pin_get_dt(&pin) == 0 ? E200_MODE_WIRELESS : E200_MODE_I2C;
}

/* At start-up (mode_init) before ZMK's threads, so no lock; the other
 * callers find it done. */
static void decide(void) {
    if (decided) {
        return;
    }
    decided = true;
    if (!gpio_is_ready_dt(&pin) || gpio_pin_configure_dt(&pin, GPIO_INPUT) < 0) {
        LOG_ERR("mode switch pin not ready; I2C");
        return;
    }
    k_busy_wait(100); /* a pull, where the node has one, settles */
    by_switch = read_switch();
    mode = by_switch;
    uint32_t reg = nrf_power_gpregret_get(NRF_POWER, GPREGRET_FORCE);
    if ((reg & 0xF0) == FORCE_TAG &&
        ((reg & 0x0F) == E200_MODE_I2C || (reg & 0x0F) == E200_MODE_WIRELESS)) {
        mode = (enum e200_mode)(reg & 0x0F);
        forced = true;
    }
    LOG_INF("mode %s (switch %s%s)", e200_mode_name(mode), e200_mode_name(by_switch),
            forced ? ", forced" : "");
}

enum e200_mode e200_mode(void) {
    decide();
    return mode;
}

bool e200_mode_forced(void) {
    decide();
    return forced;
}

enum e200_mode e200_mode_switch(void) {
    decide();
    return by_switch;
}

const char *e200_mode_name(enum e200_mode m) {
    return m == E200_MODE_WIRELESS ? "wireless" : "i2c";
}

void e200_mode_force(enum e200_mode m) {
    nrf_power_gpregret_set(NRF_POWER, GPREGRET_FORCE, m ? (uint32_t)(FORCE_TAG | m) : 0);
    sys_reboot(SYS_REBOOT_COLD);
}

bool zmk_ble_hold_off(void) { return e200_mode() != E200_MODE_WIRELESS; }

bool e200_display_powered(void) {
    return !DISPLAY_POWER || e200_mode() != E200_MODE_WIRELESS;
}

/* The display board's supply follows the mode of this run. */
static void display_power(void) {
#if DISPLAY_POWER
    if (!gpio_is_ready_dt(&display_pin)) {
        LOG_ERR("display power pin not ready");
        return;
    }
    bool on = e200_display_powered();
    int err = gpio_pin_configure_dt(&display_pin, on ? GPIO_OUTPUT_ACTIVE : GPIO_OUTPUT_INACTIVE);
    if (err < 0) {
        LOG_ERR("display power: %d", err);
        return;
    }
    LOG_INF("display board %s", on ? "on" : "off");
#endif
}

static void check(struct k_work *work) {
    ARG_UNUSED(work);
    if (read_switch() != by_switch) {
        LOG_INF("mode switch moved: restarting");
        e200_mode_force(0);
    }
}

static void pin_changed(const struct device *dev, struct gpio_callback *cb, uint32_t pins) {
    ARG_UNUSED(dev);
    ARG_UNUSED(cb);
    ARG_UNUSED(pins);
    k_work_reschedule(&check_work, K_MSEC(DEBOUNCE_MS));
}

static int mode_init(void) {
    decide();
    display_power();
    k_work_init_delayable(&check_work, check);
    if (!gpio_is_ready_dt(&pin)) {
        return 0;
    }
    gpio_init_callback(&pin_cb, pin_changed, BIT(pin.pin));
    int err = gpio_add_callback_dt(&pin, &pin_cb);
    if (err == 0) {
        err = gpio_pin_interrupt_configure_dt(&pin, GPIO_INT_EDGE_BOTH);
    }
    if (err < 0) {
        LOG_ERR("mode switch interrupt: %d", err);
    }
    return 0;
}

/* Before ZMK's BLE (CONFIG_ZMK_BLE_INIT_PRIORITY) and the I2C link. */
SYS_INIT(mode_init, APPLICATION, 0);
