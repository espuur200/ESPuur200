/*
 * The battery's state for the ESPuur200's main chip, which has no gauge of
 * its own: the link's register 0x71 (src/i2c_link.c).
 *
 * ZMK reads the gauge only while keys are being pressed, and only the
 * percentage. In I2C mode this reads both the percentage and the voltage
 * every READ_S seconds, and when USB power comes or goes, into a copy that
 * the link's interrupt sends. The charger's own status is not wired to the
 * nRF52840, so the main chip is told whether USB power is there, which
 * charges the battery unless it is full.
 */
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/event_manager.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/usb.h>
#include <zmk/workqueue.h>

#include <e200/battery.h>
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
#include <e200/mode.h>
#endif

LOG_MODULE_REGISTER(e200_battery, CONFIG_ZMK_LOG_LEVEL);

#define READ_S 30

static const struct device *const gauge = DEVICE_DT_GET(DT_CHOSEN(zmk_battery));
static struct k_spinlock lock;
static uint8_t state[E200_BATTERY_LEN];

void e200_battery_reg(uint8_t out[E200_BATTERY_LEN]) {
    k_spinlock_key_t key = k_spin_lock(&lock);
    memcpy(out, state, E200_BATTERY_LEN);
    k_spin_unlock(&lock, key);
}

static int channel(enum sensor_channel chan, struct sensor_value *v) {
    int err = sensor_sample_fetch_chan(gauge, chan);
    return err ? err : sensor_channel_get(gauge, chan, v);
}

static void read_gauge(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(read_work, read_gauge);

static void read_gauge(struct k_work *work) {
    ARG_UNUSED(work);
    uint8_t now[E200_BATTERY_LEN] = {0};
    struct sensor_value soc, volts;
    if (device_is_ready(gauge) && channel(SENSOR_CHAN_GAUGE_STATE_OF_CHARGE, &soc) == 0 &&
        channel(SENSOR_CHAN_GAUGE_VOLTAGE, &volts) == 0) {
        uint16_t mv = (uint16_t)(volts.val1 * 1000 + volts.val2 / 1000);
        now[0] = (uint8_t)CLAMP(soc.val1, 0, 100); /* the gauge can say a little over 100 */
        now[1] = E200_BATTERY_VALID;
        now[2] = (uint8_t)(mv & 0xFF);
        now[3] = (uint8_t)(mv >> 8);
    }
    if (zmk_usb_is_powered()) {
        now[1] |= E200_BATTERY_USB;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    memcpy(state, now, sizeof(state));
    k_spin_unlock(&lock, key);
    k_work_reschedule_for_queue(zmk_workqueue_lowprio_work_q(), &read_work, K_SECONDS(READ_S));
}

static bool wanted(void) {
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
    return e200_mode() == E200_MODE_I2C;
#else
    return true;
#endif
}

static int listener(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    if (wanted()) {
        k_work_reschedule_for_queue(zmk_workqueue_lowprio_work_q(), &read_work, K_NO_WAIT);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(e200_battery, listener);
ZMK_SUBSCRIPTION(e200_battery, zmk_usb_conn_state_changed);

static int battery_init(void) {
    if (wanted()) {
        k_work_reschedule_for_queue(zmk_workqueue_lowprio_work_q(), &read_work, K_NO_WAIT);
    }
    return 0;
}

SYS_INIT(battery_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
