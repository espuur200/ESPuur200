/* Waveshare ESP32-S3-Touch-LCD-5 start-up: the board's one I2C bus (SDA G8,
 * SCL G9, 4.7 kOhm pull-ups) and the CH422G expander on it.
 *
 * The bus also carries the PCF85063 RTC (0x51), the GT911 touch controller
 * (0x5D or 0x14; not used) and the I2C keyboard (0x6D), which is wired to
 * the touch panel's socket H1 in its place (docs/project_brief.md, "Step 13
 * on the Waveshare board"; G4 is its interrupt line).
 *
 * The CH422G is not addressed by register: each function is an I2C address
 * of its own, and a one-byte write to it sets that function.
 *
 *   0x24  mode: bit 0 makes EXIO0-7 outputs
 *   0x38  EXIO0-7: bit 1 touch reset, bit 2 backlight enable, bit 3 LCD
 *         reset, bit 4 the SD card's chip select (low selects it). Bits 0
 *         and 5 are the isolated inputs DI0 and DI1, whose optocouplers
 *         pull them low: they are kept low here, as Waveshare's demo does
 *
 * It occupies 0x20-0x27 and 0x30-0x3F, so nothing else may use those.
 * The values follow Waveshare's ESP-IDF demo (waveshare_rgb_lcd_port.c,
 * sd_card.c). The board has no PMIC: no battery gauge, no power key, and
 * the supplies cannot be switched; the only off is the battery switch.
 *
 * W0 (built, not yet run): checked on the board in W1. */
#include <stdio.h>

#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "port.h"

static const char *TAG = "board";

#define I2C_SDA      8
#define I2C_SCL      9
#define I2C_HZ       400000
#define I2C_TIMEOUT  50 /* ms */
#define CH422G_MODE  0x24
#define CH422G_IO    0x38

#define MODE_IO_OUT  0x01
#define EXIO_TP_RST  0x02
#define EXIO_DISP    0x04
#define EXIO_LCD_RST 0x08
#define EXIO_SD_CS   0x10

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t ch_mode, ch_io;
/* What the CH422G's IO pins are set to. At start the touch controller is
 * held in reset (touch is not used, and that keeps it off the bus), the
 * backlight is off, the LCD out of reset and the SD card selected: it is
 * alone on its SPI bus, and its CS is too slow to toggle through I2C. */
static uint8_t exio = EXIO_LCD_RST;

static esp_err_t add_device(uint16_t addr, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_HZ,
    };
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

static esp_err_t exio_write(uint8_t value)
{
    if (!ch_io) return ESP_ERR_INVALID_STATE;
    ESP_RETURN_ON_ERROR(i2c_master_transmit(ch_io, &value, 1, I2C_TIMEOUT), TAG, "CH422G IO");
    exio = value;
    return ESP_OK;
}

static esp_err_t exio_set(uint8_t bits, bool on)
{
    return exio_write(on ? (uint8_t)(exio | bits) : (uint8_t)(exio & ~bits));
}

/* One log line with every address that answers, as the board was found:
 * the CH422G's 24 addresses, the RTC, the touch controller while its cable
 * is in and the keyboard while it is on H1. Takes about 10 ms. */
static void scan(void)
{
    char line[160];
    size_t n = 0;
    int found = 0;
    for (uint16_t a = 0x08; a < 0x78; a++) {
        if (i2c_master_probe(bus, a, I2C_TIMEOUT) != ESP_OK) continue;
        found++;
        if (n + 6 < sizeof line) n += (size_t)snprintf(line + n, sizeof line - n, " %02x", a);
    }
    line[n] = '\0';
    ESP_LOGI(TAG, "I2C: %d answering:%s", found, found ? line : " none");
}

esp_err_t port_board_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &bus), TAG, "I2C bus");
    scan();
    ESP_RETURN_ON_ERROR(add_device(CH422G_MODE, &ch_mode), TAG, "CH422G mode");
    ESP_RETURN_ON_ERROR(add_device(CH422G_IO, &ch_io), TAG, "CH422G IO");
    const uint8_t mode = MODE_IO_OUT;
    ESP_RETURN_ON_ERROR(i2c_master_transmit(ch_mode, &mode, 1, I2C_TIMEOUT), TAG,
                        "CH422G not answering");
    ESP_RETURN_ON_ERROR(exio_write(exio), TAG, "CH422G outputs");
    ESP_LOGI(TAG, "CH422G set up");
    return ESP_OK;
}

esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    *where = "the board's I2C bus";
    if (!bus) return ESP_ERR_INVALID_STATE;
    *out = bus;
    return ESP_OK;
}

esp_err_t port_backlight_on(bool on)
{
    return exio_set(EXIO_DISP, on);
}

esp_err_t port_lcd_reset(void)
{
    ESP_RETURN_ON_ERROR(exio_set(EXIO_LCD_RST, false), TAG, "LCD reset low");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(exio_set(EXIO_LCD_RST, true), TAG, "LCD reset high");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

esp_err_t port_sd_select(bool selected)
{
    return exio_set(EXIO_SD_CS, !selected);
}

/* The slot's supply is the board's 3.3 V: it cannot be cut. */
esp_err_t port_sd_power(bool on)
{
    (void)on;
    return ESP_ERR_NOT_SUPPORTED;
}

/* The CS8501 charger reports only to its LEDs, and no free pin reads the
 * battery's voltage. */
/* The PCF85063 on the bus keeps its time in other registers than the
 * CoreS3-SE's BM8563; not driven until the board is on the bench. */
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

int port_battery(bool *charging)
{
    *charging = false;
    return -1;
}

/* RESET and BOOT are the only buttons, and BOOT is G0, a panel data line. */
bool port_power_key_pressed(void)
{
    return false;
}

/* Only the backlight can be switched off; the panel's logic, the SD card
 * and the keyboard stay on the 3.3 V supply, which keeps the keyboard's
 * line able to wake the board. */
esp_err_t port_rails_off(void)
{
    return port_backlight_on(false);
}

esp_err_t port_pmic_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
