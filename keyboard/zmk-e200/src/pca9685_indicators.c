/*
 * Indicator LEDs on a PCA9685 (an e200,pca9685-indicators node), each wired
 * from the supply to its pin, so lit while the pin sinks. The Fn LED follows
 * the Fn layer, the Shift LED the Shift modifiers, and the ON LED is lit for a
 * second at start, to show that the keyboard came on.
 *
 * The outputs are open-drain and inverted (MODE2 INVRT, OUTDRV clear): a
 * channel fully on sinks and lights its LED, fully off leaves the pin
 * floating. The chip draws milliamps awake, so it sleeps while every LED is
 * dark; asleep it holds every output in the off state, which here is floating
 * (with the outputs pushed and not inverted, as after reset, off is low and
 * lights every LED). A channel that drives a transistor's gate with a
 * pull-down, as the backlight on the LXMechKey5x5 does, stays off.
 */
#define DT_DRV_COMPAT e200_pca9685_indicators

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dt-bindings/zmk/modifiers.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>

LOG_MODULE_REGISTER(e200_indicators, CONFIG_ZMK_LOG_LEVEL);

#define NODE DT_DRV_INST(0)

#define REG_MODE1 0x00
#define REG_MODE2 0x01
#define REG_LED0 0x06 /* 4 registers per channel: ON_L, ON_H, OFF_L, OFF_H */
#define MODE1_AI BIT(5)
#define MODE1_SLEEP BIT(4)
#define MODE1_ALLCALL BIT(0)
#define MODE2_INVRT BIT(4)
#define FULL BIT(4) /* in ON_H and OFF_H */

#define START_MS 1000

static const struct i2c_dt_spec bus = I2C_DT_SPEC_GET(NODE);
static const int fn_layer = DT_PROP(NODE, fn_layer);
static const int fn_channel = DT_PROP(NODE, fn_channel);
static const int shift_channel = DT_PROP(NODE, shift_channel);
static const int on_channel = DT_PROP(NODE, on_channel);

static bool awake;
static bool fn_lit, shift_lit, on_lit; /* as shown */
static bool start_over;
static bool ready;

static int reg(uint8_t r, uint8_t v) { return i2c_reg_write_byte_dt(&bus, r, v); }

static int set_led(int ch, bool lit) {
    uint8_t buf[5] = {REG_LED0 + 4 * ch, 0, lit ? FULL : 0, 0, lit ? 0 : FULL};
    return i2c_write_dt(&bus, buf, sizeof(buf));
}

static int wake(bool on) {
    if (on == awake) {
        return 0;
    }
    int err = reg(REG_MODE1, MODE1_AI | MODE1_ALLCALL | (on ? 0 : MODE1_SLEEP));
    if (!err) {
        awake = on;
        if (on) {
            k_busy_wait(500); /* the oscillator's start */
        }
    }
    return err;
}

static int show(int ch, bool lit, bool *shown) {
    if (ch < 0 || lit == *shown) {
        return 0;
    }
    int err = set_led(ch, lit);
    if (!err) {
        *shown = lit;
    }
    return err;
}

static void update(struct k_work *work) {
    ARG_UNUSED(work);
    if (!ready) {
        return;
    }
    bool fn = zmk_keymap_layer_active(fn_layer);
    bool shift = zmk_hid_get_explicit_mods() & (MOD_LSFT | MOD_RSFT);
    bool on = !start_over;
    bool any = (fn && fn_channel >= 0) || (shift && shift_channel >= 0) || (on && on_channel >= 0);
    int err = any ? wake(true) : 0;
    err = err ?: show(fn_channel, fn, &fn_lit);
    err = err ?: show(shift_channel, shift, &shift_lit);
    err = err ?: show(on_channel, on, &on_lit);
    err = err ?: (any ? 0 : wake(false));
    if (err) {
        LOG_ERR("update: %d", err);
    }
}

static K_WORK_DEFINE(update_work, update);

static void start_done(struct k_work *work) {
    start_over = true;
    update(work);
}

static K_WORK_DELAYABLE_DEFINE(start_work, start_done);

static int listener(const zmk_event_t *eh) {
    k_work_submit(&update_work);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(e200_indicators, listener);
ZMK_SUBSCRIPTION(e200_indicators, zmk_layer_state_changed);
ZMK_SUBSCRIPTION(e200_indicators, zmk_keycode_state_changed);

static int indicators_init(void) {
    if (!i2c_is_ready_dt(&bus)) {
        LOG_ERR("I2C bus not ready");
        return 0;
    }
    /* Awake, every channel off (floating) before the outputs change mode,
     * then the ON LED until start_done. */
    int err = reg(REG_MODE1, MODE1_AI | MODE1_ALLCALL);
    k_busy_wait(500);
    awake = true;
    for (int ch = 0; !err && ch < 16; ch++) {
        err = set_led(ch, false);
    }
    err = err ?: reg(REG_MODE2, MODE2_INVRT);
    if (err) {
        LOG_ERR("no answer at 0x%02x: %d", bus.addr, err);
        return 0; /* the keyboard works without its LEDs */
    }
    ready = true;
    update(NULL);
    k_work_schedule(&start_work, K_MSEC(START_MS));
    return 0;
}

SYS_INIT(indicators_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
