/*
 * Indicator LEDs on PWM outputs (an e200,pwm-indicators node): the Keyboard
 * Board's Caps, Shift, Fn and status LEDs. The Fn LED follows the Fn layer,
 * the Shift LED the Shift modifiers (a sticky Shift waiting for its key
 * included), and the Caps LED what the computer on the current output says
 * of its Caps Lock. On the I2C link nothing says it, so the Caps LED stays
 * dark there. The status LED is lit for a second at start.
 *
 * Each has a brightness of its own in the node. While every LED is dark, or
 * full, the nRF's PWM driver stops the peripheral and holds the pins by
 * GPIO, so dark LEDs cost nothing.
 */
#define DT_DRV_COMPAT e200_pwm_indicators

#include <zephyr/device.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dt-bindings/zmk/modifiers.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#if IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
#include <zmk/events/hid_indicators_changed.h>
#include <zmk/hid_indicators.h>
#endif

LOG_MODULE_REGISTER(e200_indicators, CONFIG_ZMK_LOG_LEVEL);

#define NODE DT_DRV_INST(0)
#define START_MS 1000
#define HID_LED_CAPS BIT(1) /* of the keyboard's LED report */

enum led { CAPS, SHIFT, FN, STATUS, LEDS };

BUILD_ASSERT(DT_PROP_LEN(NODE, pwms) == LEDS && DT_PROP_LEN(NODE, levels) == LEDS,
             "one output and one level for each of the four LEDs");

static const struct pwm_dt_spec pwm[LEDS] = {
    [CAPS] = PWM_DT_SPEC_GET_BY_NAME(NODE, caps),
    [SHIFT] = PWM_DT_SPEC_GET_BY_NAME(NODE, shift),
    [FN] = PWM_DT_SPEC_GET_BY_NAME(NODE, fn),
    [STATUS] = PWM_DT_SPEC_GET_BY_NAME(NODE, status),
};
static const uint8_t level[LEDS] = DT_PROP(NODE, levels);

static bool lit[LEDS]; /* as shown */
static bool start_over;
static bool ready;

static void show(enum led i, bool on) {
    if (on == lit[i]) {
        return;
    }
    int err = pwm_set_pulse_dt(&pwm[i], on ? pwm[i].period / 100 * level[i] : 0);
    if (err < 0) {
        LOG_ERR("LED %d: %d", i, err);
        return;
    }
    lit[i] = on;
}

static void update(struct k_work *work) {
    ARG_UNUSED(work);
    if (!ready) {
        return;
    }
#if IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
    show(CAPS, (zmk_hid_indicators_get_current_profile() & HID_LED_CAPS) != 0);
#endif
    show(SHIFT, (zmk_hid_get_explicit_mods() & (MOD_LSFT | MOD_RSFT)) != 0);
    show(FN, zmk_keymap_layer_active(DT_PROP(NODE, fn_layer)));
    show(STATUS, !start_over);
}

static K_WORK_DEFINE(update_work, update);

static void start_done(struct k_work *work) {
    start_over = true;
    update(work);
}

static K_WORK_DELAYABLE_DEFINE(start_work, start_done);

static int listener(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    k_work_submit(&update_work);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(e200_pwm_indicators, listener);
ZMK_SUBSCRIPTION(e200_pwm_indicators, zmk_layer_state_changed);
ZMK_SUBSCRIPTION(e200_pwm_indicators, zmk_keycode_state_changed);
#if IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
ZMK_SUBSCRIPTION(e200_pwm_indicators, zmk_hid_indicators_changed);
#endif

static int indicators_init(void) {
    for (int i = 0; i < LEDS; i++) {
        if (!pwm_is_ready_dt(&pwm[i])) {
            LOG_ERR("PWM not ready");
            return 0; /* the keyboard works without its LEDs */
        }
    }
    ready = true;
    update(NULL);
    k_work_schedule(&start_work, K_MSEC(START_MS));
    return 0;
}

SYS_INIT(indicators_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
