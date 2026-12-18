/*
 * The ON key (e200,behavior-standby): the ESPuur200 to deep standby, then
 * the keyboard off.
 *
 * A press sends the ESPuur200's standby key, keyboard usage 0xA5, which the
 * HID tables leave reserved, so that other computers ignore it (the
 * ESPuur200 takes it in core/src/hidkbd.c), and its release lets it go.
 * Then, once the key is out, ZMK's soft off turns the keyboard off until a
 * wake-up source (the ON key itself, in soft_off_wakers) is pressed, which
 * starts the chip again.
 *
 * Out means: on the I2C link, read by the main chip (the queue empty),
 * within MAX_WAIT_MS; over BLE or USB, after OUT_MS, for ZMK hands the
 * reports to the radio or USB in work queues of their own, a connection
 * event or two later. On the link the key is sent only while the main
 * chip is reading the keyboard (e200_link_listening): one in deep standby
 * would be woken by the queued report's line, so it is left asleep; the
 * link's line is let go before the chip goes off, as the nRF keeps its
 * pins as they are in System OFF. Over BLE and USB ZMK sends to whichever
 * host is connected, and drops it when none is.
 *
 * ZMK's own soft off behaviour also goes off on the release, since the key
 * still held would wake the chip at once.
 *
 * The press that wakes the keyboard is still held as it starts, and the
 * kscan reports it at its first scan: a press in the first WAKE_PRESS_MS
 * after the start is taken as that one, and it and its release are let
 * be, or the keyboard would go off again as the key comes up (seen when
 * the press was a long one).
 */
#define DT_DRV_COMPAT e200_behavior_standby

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <dt-bindings/zmk/hid_usage_pages.h>

#include <zmk/behavior.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/pm.h>

#if IS_ENABLED(CONFIG_E200_I2C_LINK)
#include <e200/i2c_link.h>
#endif

LOG_MODULE_REGISTER(e200_standby, CONFIG_ZMK_LOG_LEVEL);

#define STANDBY_USAGE ZMK_HID_USAGE(HID_USAGE_KEY, 0xA5)
#define OUT_MS 500
#define MAX_WAIT_MS 1000
#define POLL_MS 20
#define WAKE_PRESS_MS 1000

static bool pressed;
static bool sent;
static bool on_link;
static int64_t released_at;

static void go_off(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(off_work, go_off);

static bool out(int64_t waited) {
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    if (on_link) {
        return e200_link_queued() == 0;
    }
#endif
    return waited >= OUT_MS;
}

static void go_off(struct k_work *work) {
    ARG_UNUSED(work);
    int64_t waited = k_uptime_get() - released_at;
    if (sent && !out(waited) && waited < MAX_WAIT_MS) {
        k_work_reschedule(&off_work, K_MSEC(POLL_MS));
        return;
    }
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    if (on_link) {
        e200_link_off();
    }
#endif
    LOG_INF("off (standby key %s, %d ms after the release)", sent ? "sent" : "not sent",
            (int)waited);
    zmk_pm_soft_off();
}

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    if (k_uptime_get() < WAKE_PRESS_MS) {
        LOG_INF("the press that woke the keyboard, let be");
        return ZMK_BEHAVIOR_OPAQUE;
    }
    pressed = true;
    on_link = false;
    sent = true;
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    if (e200_link_output()) {
        on_link = true;
        sent = e200_link_listening();
    }
#endif
    if (sent) {
        raise_zmk_keycode_state_changed_from_encoded(STANDBY_USAGE, true, event.timestamp);
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    if (!pressed) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    pressed = false;
    if (sent) {
        raise_zmk_keycode_state_changed_from_encoded(STANDBY_USAGE, false, event.timestamp);
    }
    released_at = k_uptime_get();
    k_work_reschedule(&off_work, K_NO_WAIT);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api standby_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_CENTRAL,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define STANDBY_INST(n)                                                                            \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &standby_api);

DT_INST_FOREACH_STATUS_OKAY(STANDBY_INST)
