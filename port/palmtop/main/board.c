/* The ESPuur200 Palmtop's Display Board, rev A: start-up, supplies, the I2C
 * bus and what hangs on it (docs/dev/hardware/Port-Palmtop.md). The pins are in
 * palmtop.h.
 *
 * The panel's and the card's 3.3 V each go through a P-MOSFET whose gate
 * is pulled up: off while the chip resets, on while the pin is low. That
 * is the opposite of the CrowPanel, which switches the grounds; here a line
 * left high would feed the part whose supply is off, so the lines go low
 * (or are let go) before the supply does, and the supply comes on before
 * any line goes high.
 *
 * The board is powered from the Keyboard Board, which has the battery, its
 * charger and gauge, and the off switch; there is no power key here. */
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "board.h"
#include "palmtop.h"
#include "port.h"
#include "rx8130.h"

static const char *TAG = "board";

#define LIGHT_ADDR 0x38 /* the front light's LM3630A */
#define LIGHT_CTRL 0x00
#define LIGHT_SLEEP 0x80 /* asleep, both strings off (SNVS974B, table 4) */

static i2c_master_bus_handle_t bus;

esp_err_t board_output(int pin, int level)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(pin, (uint32_t)level), TAG, "G%d", pin);
    const gpio_config_t cfg = {.pin_bit_mask = 1ull << pin, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "G%d", pin);
    /* Light sleep would otherwise let the pin go. */
    gpio_sleep_sel_dis(pin);
    return ESP_OK;
}

/* One bus for the keyboard, the clock, the codec and the front light, with
 * 4.7 kOhm pull-ups on the board. */
static esp_err_t bus_init(void)
{
    if (bus) return ESP_OK;
    const i2c_master_bus_config_t cfg = {
        .i2c_port = -1,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &bus), TAG, "I2C bus");
    gpio_sleep_sel_dis(PIN_SDA);
    gpio_sleep_sel_dis(PIN_SCL);
    return ESP_OK;
}

/* The front light's driver keeps its state over a reset of this chip, so it
 * is put to sleep at each start and before deep standby. Nothing lights it
 * yet: no light guide is fitted. */
static void light_off(void)
{
    i2c_master_dev_handle_t dev;
    const i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                     .device_address = LIGHT_ADDR, .scl_speed_hz = 100000};
    if (!bus || i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) return;
    const uint8_t w[2] = {LIGHT_CTRL, LIGHT_SLEEP};
    esp_err_t err = i2c_master_transmit(dev, w, sizeof w, 100);
    if (err != ESP_OK) ESP_LOGW(TAG, "front light: %s", esp_err_to_name(err));
    i2c_master_bus_rm_device(dev);
}

esp_err_t port_board_init(void)
{
    /* Deep standby holds the pins (port_rails_off). The card stays off for a
     * moment, so that whatever it was doing when the chip was reset (a
     * write left half way) is forgotten. */
    storage_release();
    gpio_hold_dis(PIN_PANEL_OFF);
    gpio_hold_dis(PIN_SD_OFF);
    ESP_RETURN_ON_ERROR(board_output(PIN_SD_OFF, 1), TAG, "SD supply");
    /* The panel's supply comes on here and not when hal_display.c asks for
     * it, as that is after its lines have gone high. */
    ESP_RETURN_ON_ERROR(board_output(PIN_PANEL_OFF, 0), TAG, "panel supply");

    ESP_RETURN_ON_ERROR(audio_start(), TAG, "audio pins");

    /* What is on the bus is not needed to edit a note: carry on without. */
    esp_err_t err = bus_init();
    if (err == ESP_OK) {
        /* First, as it may still be playing what a crash left in it. */
        err = codec_start(bus);
        if (err != ESP_OK) ESP_LOGE(TAG, "codec: %s", esp_err_to_name(err));
        err = rx8130_attach(bus);
        if (err == ESP_OK) err = rx8130_setup();
        if (err != ESP_OK) ESP_LOGE(TAG, "clock: %s", esp_err_to_name(err));
        light_off();
    }
    err = controls_start();
    if (err != ESP_OK) ESP_LOGE(TAG, "memo button and switch: %s", esp_err_to_name(err));

    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_SD_OFF, 0), TAG, "SD supply");
    ESP_LOGI(TAG, "Palmtop Display Board: panel and SD card powered");
    return ESP_OK;
}

esp_err_t board_panel_power(bool on)
{
    return gpio_set_level(PIN_PANEL_OFF, on ? 0u : 1u);
}

esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    *where = "the Keyboard Board's link (SDA G17, SCL G18)";
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "bus");
    *out = bus;
    return ESP_OK;
}

esp_err_t port_rtc_read(int64_t *unix_s)
{
    return rx8130_read(unix_s);
}

esp_err_t port_rtc_write(int64_t unix_s)
{
    return rx8130_write(unix_s);
}

/* The gauge is on the Keyboard Board and comes over the link. It tells
 * whether USB power is there, not whether the charger is still charging. */
int port_battery(bool *charging)
{
#if CONFIG_ESP200_I2C_KEYBOARD
    return port_keyboard_battery(charging);
#else
    *charging = false;
    return -1;
#endif
}

bool port_power_key_pressed(void)
{
    return false;
}

/* Before deep standby: the panel (its image stays on the glass) once its
 * controllers are asleep and its lines held low (board_display_off), the
 * card, the codec and the front light. */
esp_err_t port_rails_off(void)
{
    board_display_off(8000);
    gpio_set_level(PIN_PANEL_OFF, 1);
    gpio_hold_en(PIN_PANEL_OFF);
    storage_standby();
    light_off();
    audio_standby();
    codec_off();
    return ESP_OK;
}

esp_err_t port_pmic_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
