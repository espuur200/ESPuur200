/* CoreS3-SE power and I/O start-up on the internal I2C bus (SDA G12,
 * SCL G11): the AXP2101 PMIC (0x34) switches on the LDOs that feed the LCD
 * and the SD slot, and the AW9523B expander (0x58) drives the LCD reset
 * (P1_1) among other lines. The register values follow M5GFX's CoreS3
 * start-up for a board powered from USB (BUS_OUT and the 5 V boost are left
 * off; 13h switches them on for a USB keyboard). */
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "port.h"

static const char *TAG = "board";

#define I2C_SDA       12
#define I2C_SCL       11
#define I2C_HZ        400000
#define I2C_TIMEOUT   50 /* ms */
#define AXP2101_ADDR  0x34
#define AW9523B_ADDR  0x58
#define TOUCH_ADDR    0x38 /* FT6336U */
#define TOUCH_POWER   0xA5 /* power mode: 3 hibernate, left only by its reset */
#define TOUCH_HIBERNATE 0x03

/* AXP2101 registers. */
#define AXP_CHIP_ID      0x03 /* reads 0x4A */
#define AXP_DCDC_PROTECT 0x23 /* low bits: shut down on DCDC under-voltage */
#define AXP_LDO_ON       0x90 /* bit 7 DLDO1 (backlight), bits 0-5 ALDO1-4, BLDO1-2 */
#define AXP_ALDO4_ON     0x08 /* in AXP_LDO_ON: the SD slot's supply */
#define AXP_ALDO3_V      0x94
#define AXP_ALDO4_V      0x95
#define AXP_DLDO1_V      0x99 /* 0.5 V + 0.1 V per step */
#define AXP_COMMON       0x10 /* bit 0: power off now */
#define AXP_IRQ_STATUS1  0x49 /* bit 3 power key short press, bit 2 long; write 1 to clear */
#define AXP_KEY_SHORT    0x08
#define AXP_KEY_BITS     0x0C
#define AXP_STATUS1      0x00 /* bit 3: a battery is connected */
#define AXP_STATUS2      0x01 /* bits 6-5: 01 charging, 10 discharging, 00 standby */
#define AXP_GAUGE_CTRL   0x18 /* bit 3: the fuel gauge on */
#define AXP_BAT_PERCENT  0xA4 /* the fuel gauge's charge, 0-100 */

/* AW9523B registers. */
#define AW_OUT_P0   0x02
#define AW_OUT_P1   0x03
#define AW_DIR_P0   0x04 /* a set bit is an input */
#define AW_DIR_P1   0x05
#define AW_ID       0x10 /* reads 0x23 */
#define AW_GCR      0x11 /* bit 4: port 0 push-pull */
#define AW_MODE_P0  0x12 /* a set bit is GPIO mode rather than LED drive */
#define AW_MODE_P1  0x13
#define AW_LCD_RST  0x02 /* P1_1 */

/* Port A, the keyboard's bus (port_keyboard_bus). */
#define PORTA_SDA     2
#define PORTA_SCL     1

static i2c_master_bus_handle_t bus, porta;
static i2c_master_dev_handle_t axp, aw;

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t b[2] = {reg, value};
    return i2c_master_transmit(dev, b, sizeof b, I2C_TIMEOUT);
}

static esp_err_t reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(dev, &reg, 1, value, 1, I2C_TIMEOUT);
}

/* Set the bits in `on` and clear those in `off`. */
static esp_err_t reg_update(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t on, uint8_t off)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(reg_read(dev, reg, &v), TAG, "read 0x%02x", reg);
    return reg_write(dev, reg, (uint8_t)((v | on) & ~off));
}

static esp_err_t add_device(uint16_t addr, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_HZ,
    };
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

esp_err_t port_board_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &bus), TAG, "I2C bus");
    /* Kept as they are through light sleep (power.c), not floated. */
    gpio_sleep_sel_dis(I2C_SDA);
    gpio_sleep_sel_dis(I2C_SCL);
    ESP_RETURN_ON_ERROR(add_device(AXP2101_ADDR, &axp), TAG, "AXP2101");
    ESP_RETURN_ON_ERROR(add_device(AW9523B_ADDR, &aw), TAG, "AW9523B");

    uint8_t axp_id = 0, aw_id = 0;
    ESP_RETURN_ON_ERROR(reg_read(axp, AXP_CHIP_ID, &axp_id), TAG, "AXP2101 does not answer");
    ESP_RETURN_ON_ERROR(reg_read(aw, AW_ID, &aw_id), TAG, "AW9523B does not answer");
    ESP_LOGI(TAG, "AXP2101 id 0x%02x, AW9523B id 0x%02x", axp_id, aw_id);

    /* A dip on a DCDC rail must not latch the PMIC off. */
    ESP_RETURN_ON_ERROR(reg_update(axp, AXP_DCDC_PROTECT, 0, 0x1F), TAG, "AXP protect");

    /* Expander: outputs high where M5GFX sets them (P0_0, P0_2, P1_0 and
     * the LCD reset P1_1, which releases the panel), P0_3/P0_4 and
     * P1_2/P1_3 inputs, port 0 push-pull, every pin in GPIO mode. */
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P0, 0x05, 0), TAG, "AW P0");
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, 0x03, 0), TAG, "AW P1");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_DIR_P0, 0x18), TAG, "AW dir P0");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_DIR_P1, 0x0C), TAG, "AW dir P1");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_GCR, 0x10), TAG, "AW GCR");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_MODE_P0, 0xFF), TAG, "AW mode P0");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_MODE_P1, 0xFF), TAG, "AW mode P1");

    /* ALDO1-4 and BLDO1-2 on, ALDO3 and ALDO4 at 3.3 V; DLDO1, the
     * backlight, stays off until the panel shows something. */
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_LDO_ON, 0x3F), TAG, "AXP LDOs");
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_ALDO3_V, 28), TAG, "AXP ALDO3");
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_ALDO4_V, 28), TAG, "AXP ALDO4");
    /* The fuel gauge, for the battery's charge (on by default; made sure). */
    ESP_RETURN_ON_ERROR(reg_update(axp, AXP_GAUGE_CTRL, 0x08, 0), TAG, "AXP gauge");
    return ESP_OK;
}

int port_battery(bool *charging)
{
    uint8_t st1, st2, pct;
    *charging = false;
    if (!axp || reg_read(axp, AXP_STATUS1, &st1) != ESP_OK || !(st1 & 0x08)) return -1;
    if (reg_read(axp, AXP_BAT_PERCENT, &pct) != ESP_OK || pct > 100) return -1;
    if (reg_read(axp, AXP_STATUS2, &st2) == ESP_OK) *charging = ((st2 >> 5) & 0x03) == 0x01;
    return pct;
}

esp_err_t port_lcd_reset(void)
{
    if (!aw) return ESP_ERR_INVALID_STATE;
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, 0, AW_LCD_RST), TAG, "LCD reset low");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, AW_LCD_RST, 0), TAG, "LCD reset high");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

esp_err_t port_sd_power(bool on)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    return on ? reg_update(axp, AXP_LDO_ON, AXP_ALDO4_ON, 0)
              : reg_update(axp, AXP_LDO_ON, 0, AXP_ALDO4_ON);
}

/* The AXP2101 latches presses of the power key in its interrupt status,
 * with or without its IRQ pin enabled, and the pin reaches no GPIO on this
 * board: the status is read here instead. */
bool port_power_key_pressed(void)
{
    uint8_t v;
    if (!axp || reg_read(axp, AXP_IRQ_STATUS1, &v) != ESP_OK) return false;
    if (!(v & AXP_KEY_BITS)) return false;
    reg_write(axp, AXP_IRQ_STATUS1, v & AXP_KEY_BITS);
    return (v & AXP_KEY_SHORT) != 0;
}

esp_err_t port_rails_off(void)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    /* The touch controller is on the chip's own 3.3 V, which stays, and
     * scans for touches until told to hibernate: 0.8 mA at the 5 V input
     * in deep standby (4.9 mA to 4.1). Nothing reads it; its reset line
     * (the expander's P0_0) or a power cut would wake it. */
    i2c_master_dev_handle_t touch;
    if (i2c_master_probe(bus, TOUCH_ADDR, I2C_TIMEOUT) == ESP_OK &&
        add_device(TOUCH_ADDR, &touch) == ESP_OK) {
        esp_err_t err = reg_write(touch, TOUCH_POWER, TOUCH_HIBERNATE);
        if (err != ESP_OK) ESP_LOGW(TAG, "touch hibernate: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(touch);
    }

    /* Every LDO: the backlight, the SD slot and the rest that
     * port_board_init switches on. The chip's own 3.3 V (DCDC1) stays. */
    return reg_write(axp, AXP_LDO_ON, 0);
}

esp_err_t port_pmic_off(void)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    return reg_update(axp, AXP_COMMON, 0x01, 0);
}

esp_err_t port_backlight(uint8_t level)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    if (level == 0) return reg_update(axp, AXP_LDO_ON, 0, 0x80);
    /* M5GFX's scale: 1..255 maps to steps 20..28, about 2.5 V to 3.3 V;
     * below about 2.5 V the LEDs go dark. */
    uint8_t step = (uint8_t)((level + 641) >> 5);
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_DLDO1_V, step), TAG, "AXP DLDO1");
    return reg_update(axp, AXP_LDO_ON, 0x80, 0);
}

/* The keyboard is on Port A, a bus of its own: the internal bus's devices
 * are the board's, and loose wires there could upset the PMIC. */
esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    *where = "Port A";
    if (!porta) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port = -1,
            .sda_io_num = PORTA_SDA,
            .scl_io_num = PORTA_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &porta), TAG, "Port A bus");
        /* Its pull-ups are the chip's own: keep them through light sleep
         * (power.c), which would otherwise float the pins. */
        gpio_sleep_sel_dis(PORTA_SDA);
        gpio_sleep_sel_dis(PORTA_SCL);
    }
    *out = porta;
    return ESP_OK;
}
