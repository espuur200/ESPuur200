#include "board.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tab5-board";

/* PI4IOE5V6408 registers */
#define REG_DIR     0x03   /* 1 = output */
#define REG_OUT     0x05
#define REG_HIZ     0x07   /* 1 = output off (high impedance) */
#define REG_PULLEN  0x0B
#define REG_PULLSEL 0x0D   /* 1 = pull-up */

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t xdev[2];
static const uint8_t xaddr[2] = {0x43, 0x44};

esp_err_t tab5_i2c(i2c_master_bus_handle_t *out)
{
    if (!bus) {
        i2c_master_bus_config_t bc = {
            .clk_source = I2C_CLK_SRC_DEFAULT, .i2c_port = I2C_NUM_0,
            .scl_io_num = 32, .sda_io_num = 31, .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        esp_err_t e = i2c_new_master_bus(&bc, &bus);
        if (e != ESP_OK) return e;
    }
    *out = bus;
    return ESP_OK;
}

static esp_err_t xdevice(int x)
{
    if (xdev[x]) return ESP_OK;
    i2c_master_bus_handle_t b;
    esp_err_t e = tab5_i2c(&b);
    if (e != ESP_OK) return e;
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                               .device_address = xaddr[x], .scl_speed_hz = 100000};
    return i2c_master_bus_add_device(b, &cfg, &xdev[x]);
}

static esp_err_t rmw(int x, uint8_t reg, uint8_t mask, bool set)
{
    esp_err_t e = xdevice(x);
    if (e != ESP_OK) return e;
    uint8_t v;
    e = i2c_master_transmit_receive(xdev[x], &reg, 1, &v, 1, 100);
    if (e != ESP_OK) return e;
    v = set ? (uint8_t)(v | mask) : (uint8_t)(v & ~mask);
    uint8_t w[2] = {reg, v};
    return i2c_master_transmit(xdev[x], w, 2, 100);
}

esp_err_t tab5_x_set(int x, int bit, bool level)
{
    uint8_t m = (uint8_t)(1u << bit);
    esp_err_t e = rmw(x, REG_OUT, m, level);       /* the level first, then drive it */
    if (e == ESP_OK) e = rmw(x, REG_HIZ, m, false);
    if (e == ESP_OK) e = rmw(x, REG_DIR, m, true);
    return e;
}

esp_err_t tab5_x_release(int x, int bit)
{
    uint8_t m = (uint8_t)(1u << bit);
    esp_err_t e = rmw(x, REG_DIR, m, false);
    if (e == ESP_OK) e = rmw(x, REG_PULLSEL, m, true);
    if (e == ESP_OK) e = rmw(x, REG_PULLEN, m, true);
    return e;
}

esp_err_t tab5_board_init(void)
{
    /* The panel and its touch controller (one chip, ST7123) stay powered
     * through a chip reset, so cycle them: both low, then the BSP's order
     * (LCD_EN released as an input with its pull-up, M5Stack's note says it is
     * never to be driven high; touch on) and a wait before the panel is used. */
    esp_err_t e = tab5_x_set(0, TAB5_X1_LCD_EN, false);
    if (e == ESP_OK) e = tab5_x_set(0, TAB5_X1_TOUCH_EN, false);
    vTaskDelay(pdMS_TO_TICKS(200));
    if (e == ESP_OK) e = tab5_x_release(0, TAB5_X1_LCD_EN);
    if (e == ESP_OK) e = tab5_x_set(0, TAB5_X1_TOUCH_EN, true);
    vTaskDelay(pdMS_TO_TICKS(500));
    if (e != ESP_OK) ESP_LOGE(TAG, "expander: %s", esp_err_to_name(e));
    {   /* which panel: the touch controller's firmware byte (Espressif's BSP: 3 is ST7123, 1 is ST7121) */
        i2c_master_dev_handle_t t;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x55, .scl_speed_hz = 100000};
        if (i2c_master_bus_add_device(bus, &cfg, &t) == ESP_OK) {
            uint8_t reg[2] = {0x00, 0x00}, v[4] = {0xEE, 0xEE, 0xEE, 0xEE};
            esp_err_t r = i2c_master_transmit_receive(t, reg, 2, v, 4, 100);
            ESP_LOGI(TAG, "touch 0x55 reg 0: %s %02x %02x %02x %02x", esp_err_to_name(r), v[0], v[1], v[2], v[3]);
            i2c_master_bus_rm_device(t);
        }
    }
    for (int x = 0; x < 2; x++) {
        uint8_t v[5], r[5] = {REG_DIR, REG_OUT, REG_HIZ, 0x0F, REG_PULLEN};
        for (int i = 0; i < 5; i++) {
            v[i] = 0xEE;
            if (xdevice(x) == ESP_OK) i2c_master_transmit_receive(xdev[x], &r[i], 1, &v[i], 1, 100);
        }
        ESP_LOGI(TAG, "expander %d: dir %02x out %02x hiz %02x in %02x pullen %02x", x + 1, v[0], v[1], v[2], v[3], v[4]);
    }
    return e;
}
