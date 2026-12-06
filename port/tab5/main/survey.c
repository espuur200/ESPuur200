/* A power survey for the Tab5 (docs/dev/hardware/Port-Tab5.md, "Power"): the
 * battery gauge (INA226, 0x41) reads the current the board takes from the
 * battery, so the USB cable must be out. `0x1D P q` starts it (20 s to
 * unplug); it measures four states one after the other, about 8 minutes, and
 * `0x1D P Q` prints what it kept in RTC memory once the cable is back.
 *
 *   0 screen on, Wi-Fi on     1 screen off, Wi-Fi on     2 screen off, Wi-Fi off
 *   3 deep sleep, woken by a timer every WAKE_S seconds to read the gauge
 *
 * In state 3 the gauge averages over several seconds on its own, so what is
 * read just after a wake is mostly the sleep before it. */
#include <stdio.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sdkconfig.h"

#include "board.h"
#include "port.h"

#define PHASE_S 60
#define STEP_S 3
#define WAKES 8
#define WAKE_S 30

enum { ST_IDLE = 0, ST_AWAKE = 1, ST_DEEP = 2, ST_DONE = 3 };
#define MAGIC 0x53555256u

typedef struct {
    uint32_t magic;
    int state, wakes;
    long sum[3];
    int n[3], lo[3], hi[3], mv[3];
    int deep[WAKES], deep_mv[WAKES];
} survey_data;
static RTC_DATA_ATTR survey_data sv;
static int countdown_s = 20;
static void survey_task(void *arg);

static i2c_master_dev_handle_t gauge(void)
{
    static i2c_master_dev_handle_t dev;
    if (!dev) {
        i2c_master_bus_handle_t b;
        if (tab5_i2c(&b) != ESP_OK) return NULL;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x41,
                                   .scl_speed_hz = 100000};
        if (i2c_master_bus_add_device(b, &cfg, &dev) != ESP_OK) dev = NULL;
    }
    return dev;
}

static esp_err_t config(uint16_t v)
{
    i2c_master_dev_handle_t d = gauge();
    if (!d) return ESP_FAIL;
    uint8_t w[3] = {0x00, (uint8_t)(v >> 8), (uint8_t)v};
    return i2c_master_transmit(d, w, 3, 100);
}

static bool read(int *shunt, int *mv)
{
    i2c_master_dev_handle_t d = gauge();
    if (!d) return false;
    uint8_t r1 = 0x01, r2 = 0x02, a[2], b[2];
    if (i2c_master_transmit_receive(d, &r1, 1, a, 2, 100) != ESP_OK) return false;
    if (i2c_master_transmit_receive(d, &r2, 1, b, 2, 100) != ESP_OK) return false;
    *shunt = (int16_t)((a[0] << 8) | a[1]);
    *mv = ((b[0] << 8) | b[1]) * 125 / 100;
    return true;
}

/* 16 averages of 1.1 ms, and 512 of 8.2 ms on the shunt (about 4.3 s a result). */
#define CONFIG_AWAKE 0x4527
#define CONFIG_LONG 0x4C3F

static void go_deep(void)
{
    config(CONFIG_LONG);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_timer_wakeup((uint64_t)WAKE_S * 1000000u);
    fflush(stdout);
    esp_deep_sleep_start();
}

/* Very early in start-up (port_board_init): a wake from the survey's sleep. */
void tab5_survey_early(void)
{
#if CONFIG_ESP200_POWER_SURVEY_AUTO
    if (sv.magic != MAGIC) {   /* a power-up: start by itself */
        countdown_s = 30;
        xTaskCreate(survey_task, "survey", 4096, NULL, 4, NULL);
        return;
    }
#endif
    if (sv.magic != MAGIC || sv.state != ST_DEEP) return;
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
        sv.state = ST_IDLE; /* something else restarted the board */
        return;
    }
    int shunt, mv;
    if (read(&shunt, &mv)) {
        sv.deep[sv.wakes] = shunt;
        sv.deep_mv[sv.wakes] = mv;
    } else {
        sv.deep[sv.wakes] = 0x7FFF;
    }
    if (++sv.wakes < WAKES) go_deep();
    config(CONFIG_AWAKE);
    sv.state = ST_DONE;
}

static void survey_task(void *arg)
{
    (void)arg;
    for (int s = countdown_s; s > 0; s -= 5) {
        printf("[e200-survey starts in %d s: unplug USB]\n", s);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    memset(&sv, 0, sizeof sv);
    sv.magic = MAGIC;
    sv.state = ST_AWAKE;
    config(CONFIG_AWAKE);
    for (int p = 0; p < 3; p++) {
        if (p == 1) port_display_sleep(true);
        if (p == 2) port_net_pause(true);
        vTaskDelay(pdMS_TO_TICKS(3000)); /* let it settle */
        sv.lo[p] = 0x7FFF;
        sv.hi[p] = -0x7FFF;
        for (int i = 0; i < PHASE_S / STEP_S; i++) {
            int shunt, mv;
            if (read(&shunt, &mv)) {
                sv.sum[p] += shunt;
                sv.n[p]++;
                sv.mv[p] = mv;
                if (shunt < sv.lo[p]) sv.lo[p] = shunt;
                if (shunt > sv.hi[p]) sv.hi[p] = shunt;
            }
            vTaskDelay(pdMS_TO_TICKS(STEP_S * 1000));
        }
    }
    sv.state = ST_DEEP;
    sv.wakes = 0;
    go_deep();
}

void port_power_survey(bool start)
{
    if (start) {
        xTaskCreate(survey_task, "survey", 4096, NULL, 4, NULL);
        return;
    }
    if (sv.magic != MAGIC) {
        printf("[e200-survey nothing kept]\n");
        return;
    }
    static const char *const names[3] = {"screen on, Wi-Fi on", "screen off, Wi-Fi on",
                                         "screen off, Wi-Fi off"};
    printf("[e200-survey state %d; shunt steps are 2.5 uV]\n", sv.state);
    for (int p = 0; p < 3; p++)
        if (sv.n[p])
            printf("[e200-survey %s: mean %ld steps (%d..%d) over %d reads, %d mV]\n", names[p],
                   sv.sum[p] / sv.n[p], sv.lo[p], sv.hi[p], sv.n[p], sv.mv[p]);
    for (int i = 0; i < sv.wakes && i < WAKES; i++)
        printf("[e200-survey deep sleep wake %d: %d steps, %d mV]\n", i, sv.deep[i], sv.deep_mv[i]);
}
