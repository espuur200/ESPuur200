/* The RX8130CE keeps the time in BCD, registers 0x10-0x16: second, minute,
 * hour, weekday bit, day, month, year since 2000. Its flag register 0x1D
 * has VLF (bit 1) set when its supply failed and the time was lost
 * (datasheet ETM50E, 13.2 and 14.7). */
#include <stddef.h>
#include <time.h>

#include "esp_check.h"
#include "esp_log.h"

#include "rx8130.h"

static const char *TAG = "rx8130";

#define ADDR       0x32
#define TIMEOUT_MS 100

#define REG_TIME      0x10
#define REG_EXTENSION 0x1C /* FSEL 0: FOUT at 32.768 kHz; TE 0: no timer */
#define REG_FLAGS     0x1D
#define REG_CONTROL0  0x1E /* STOP, and the interrupts' enables */
#define REG_CONTROL1  0x1F
#define REG_OFFSET    0x30
#define FLAG_VLF      0x02
#define CONTROL1_CHGEN 0x20
#define CONTROL1_INIEN 0x10

static i2c_master_dev_handle_t dev;

esp_err_t rx8130_attach(i2c_master_bus_handle_t bus)
{
    if (dev) return ESP_OK;
    const i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                     .device_address = ADDR, .scl_speed_hz = 100000};
    return i2c_master_bus_add_device(bus, &cfg, &dev);
}

static esp_err_t reg_read(uint8_t reg, uint8_t *out, size_t n)
{
    if (!dev) return ESP_ERR_NOT_FOUND;
    return i2c_master_transmit_receive(dev, &reg, 1, out, n, TIMEOUT_MS);
}

static esp_err_t reg_write(uint8_t reg, uint8_t v)
{
    if (!dev) return ESP_ERR_NOT_FOUND;
    const uint8_t w[2] = {reg, v};
    return i2c_master_transmit(dev, w, sizeof w, TIMEOUT_MS);
}

esp_err_t rx8130_setup(void)
{
    uint8_t flags, c1;
    ESP_RETURN_ON_ERROR(reg_read(REG_FLAGS, &flags, 1), TAG, "flags");
    if (flags & FLAG_VLF) {
        static const uint8_t initial[][2] = {
            {REG_OFFSET, 0x00}, {REG_EXTENSION, 0x00}, {REG_CONTROL0, 0x00}};
        for (size_t i = 0; i < sizeof initial / sizeof initial[0]; i++)
            ESP_RETURN_ON_ERROR(reg_write(initial[i][0], initial[i][1]), TAG, "register 0x%02x",
                                initial[i][0]);
    }
    ESP_RETURN_ON_ERROR(reg_read(REG_CONTROL1, &c1, 1), TAG, "control 1");
    const uint8_t want = (uint8_t)((c1 | CONTROL1_INIEN) & ~CONTROL1_CHGEN);
    if (c1 != want) {
        ESP_RETURN_ON_ERROR(reg_write(REG_CONTROL1, want), TAG, "control 1");
        ESP_LOGI(TAG, "switch-over to the cell on, charging off");
    }
    return ESP_OK;
}

static int from_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t to_bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

esp_err_t rx8130_read(int64_t *unix_s)
{
    uint8_t flags, t[7];
    esp_err_t e = reg_read(REG_FLAGS, &flags, 1);
    if (e != ESP_OK) return e;
    if (flags & FLAG_VLF) return ESP_ERR_INVALID_STATE;
    e = reg_read(REG_TIME, t, sizeof t);
    if (e != ESP_OK) return e;
    struct tm tm = {
        .tm_sec = from_bcd(t[0] & 0x7F), .tm_min = from_bcd(t[1] & 0x7F),
        .tm_hour = from_bcd(t[2] & 0x3F), .tm_mday = from_bcd(t[4] & 0x3F),
        .tm_mon = from_bcd(t[5] & 0x1F) - 1, .tm_year = 100 + from_bcd(t[6]),
    };
    if (tm.tm_mon < 0 || tm.tm_mon > 11 || tm.tm_mday < 1 || tm.tm_mday > 31)
        return ESP_ERR_INVALID_STATE;
    *unix_s = (int64_t)timegm(&tm);
    return ESP_OK;
}

esp_err_t rx8130_write(int64_t unix_s)
{
    if (!dev) return ESP_ERR_NOT_FOUND;
    time_t tt = (time_t)unix_s;
    struct tm tm;
    gmtime_r(&tt, &tm);
    if (tm.tm_year < 100 || tm.tm_year > 199) return ESP_ERR_INVALID_ARG;
    const uint8_t w[8] = {REG_TIME, to_bcd(tm.tm_sec), to_bcd(tm.tm_min), to_bcd(tm.tm_hour),
                          (uint8_t)(1u << tm.tm_wday), to_bcd(tm.tm_mday),
                          to_bcd(tm.tm_mon + 1), to_bcd(tm.tm_year - 100)};
    esp_err_t e = i2c_master_transmit(dev, w, sizeof w, TIMEOUT_MS);
    if (e != ESP_OK) return e;
    return reg_write(REG_FLAGS, 0x00); /* the time is good again */
}
