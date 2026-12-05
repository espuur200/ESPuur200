/* CrowPanel ESP32-S3 5.79" E-Paper (Elecrow DIS08792E) start-up, from its
 * schematic (docs/project_brief.md, "Step 13 on the CrowPanel e-paper
 * board"):
 *
 *   G7   the e-paper panel's ground, through a 2N7002 (high: powered)
 *   G42  the SD card's ground, the same way (high: powered)
 *   G41  the red power LED (high: lit)
 *   G1 EXIT, G2 MENU, G4 down, G5 press, G6 up: the buttons, each with a
 *        4.7 kOhm pull-up, low while pressed
 *
 * The console is UART0 through the board's CH340. There is no PMIC: a
 * TP4054 charges the cell from USB and reports only to its LED, no pin
 * reads the battery, and there is no power key, no RTC and no microphone.
 *
 * The I2C keyboard goes on the GPIO header: SDA G17, SCL G18, its
 * interrupt line G14 (CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO). */
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "port.h"

static const char *TAG = "board";

#define PANEL_PWR 7
#define SD_PWR    42
#define LED       41
#define KBD_SDA   17
#define KBD_SCL   18

static i2c_master_bus_handle_t kbd_bus;

static esp_err_t output(int pin, int level)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(pin, (uint32_t)level), TAG, "G%d", pin);
    const gpio_config_t cfg = {.pin_bit_mask = 1ull << pin, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "G%d", pin);
    /* Light sleep would otherwise let the pin go. */
    gpio_sleep_sel_dis(pin);
    return ESP_OK;
}

esp_err_t port_board_init(void)
{
    /* Deep standby holds the pins (port_rails_off). */
    gpio_hold_dis(PANEL_PWR);
    gpio_hold_dis(SD_PWR);
    gpio_hold_dis(LED);
    ESP_RETURN_ON_ERROR(output(LED, 0), TAG, "LED");
    /* The panel stays off until hal_display.c brings it up. */
    ESP_RETURN_ON_ERROR(output(PANEL_PWR, 0), TAG, "panel supply");
    /* The card off for a moment, then on: whatever it was doing when the
     * chip was reset (a write left half way) is forgotten. Its switch's
     * gate floats while the chip resets, so it may or may not have kept
     * its supply. */
    ESP_RETURN_ON_ERROR(output(SD_PWR, 0), TAG, "SD supply");
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_RETURN_ON_ERROR(gpio_set_level(SD_PWR, 1), TAG, "SD supply");
    ESP_LOGI(TAG, "CrowPanel 5.79\": LED off, SD card powered");
    return ESP_OK;
}

esp_err_t board_panel_power(bool on)
{
    return gpio_set_level(PANEL_PWR, on ? 1u : 0u);
}

esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    *where = "the GPIO header (SDA G17, SCL G18)";
    if (!kbd_bus) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port = -1,
            .sda_io_num = KBD_SDA,
            .scl_io_num = KBD_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &kbd_bus), TAG, "keyboard bus");
    }
    *out = kbd_bus;
    return ESP_OK;
}

/* Off acts as pulling the card out (the storage checks). */
esp_err_t port_sd_power(bool on)
{
    return gpio_set_level(SD_PWR, on ? 1u : 0u);
}

/* No RTC on the board: the time comes from SNTP, and the S3's own timer
 * keeps it across deep standby. */
esp_err_t port_rtc_read(int64_t *unix_s)
{
    (void)unix_s;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t port_rtc_write(int64_t unix_s)
{
    (void)unix_s;
    return ESP_ERR_NOT_SUPPORTED;
}

/* No microphone on this board. */
esp_err_t port_mic_start(int rate)
{
    (void)rate;
    return ESP_ERR_NOT_SUPPORTED;
}

int port_mic_read(int16_t *buf, size_t n, int timeout_ms)
{
    (void)buf;
    (void)n;
    (void)timeout_ms;
    return -1;
}

void port_mic_stop(void)
{
}

/* The TP4054 reports only to its LED, and no pin reads the battery. */
int port_battery(bool *charging)
{
    *charging = false;
    return -1;
}

/* No power key (E4 may make one of a long press on MENU). */
bool port_power_key_pressed(void)
{
    return false;
}

/* Before deep standby: the panel (its image stays on the glass), the card
 * and the LED off, held so through the sleep, once the panel's controllers
 * are asleep and its lines low (board_display_off). */
esp_err_t port_rails_off(void)
{
    board_display_off(4000);
    gpio_set_level(PANEL_PWR, 0);
    gpio_set_level(SD_PWR, 0);
    gpio_set_level(LED, 0);
    gpio_hold_en(PANEL_PWR);
    gpio_hold_en(SD_PWR);
    gpio_hold_en(LED);
    return ESP_OK;
}

esp_err_t port_pmic_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
