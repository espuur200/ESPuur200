/* First-contact probe for the Tab5: scan the main I2C bus (G31 SDA, G32 SCL)
 * and read, without writing, the two PI4IOE5V6408 expanders. */
#include <stdio.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tab5-probe";

static const struct { uint8_t addr; const char *name; } known[] = {
    {0x10, "ES8388"}, {0x14, "GT911 touch"}, {0x32, "RX8130CE RTC"}, {0x40, "ES7210"},
    {0x41, "INA226"}, {0x43, "PI4IOE5V6408 #1"}, {0x44, "PI4IOE5V6408 #2"},
    {0x55, "ST7123/ST7121 touch"}, {0x68, "BMI270"},
};

static const char *name_of(uint8_t a)
{
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (known[i].addr == a) return known[i].name;
    return "?";
}

static void dump_expander(i2c_master_bus_handle_t bus, uint8_t addr)
{
    i2c_master_dev_handle_t dev;
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 100000};
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) return;
    /* ID, direction (1 = output), output, high-Z, pull-up enable, pull select, input */
    static const struct { uint8_t reg; const char *n; } regs[] = {
        {0x01, "id"}, {0x03, "dir"}, {0x05, "out"}, {0x07, "hiz"}, {0x0B, "inpol"},
        {0x0D, "pullen"}, {0x0F, "in"}, {0x11, "irqmask"}, {0x13, "irqstat"}};
    printf("expander 0x%02x:", addr);
    for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        uint8_t v;
        esp_err_t e = i2c_master_transmit_receive(dev, &regs[i].reg, 1, &v, 1, 100);
        if (e == ESP_OK) printf(" %s=%02x", regs[i].n, v);
        else printf(" %s=err", regs[i].n);
    }
    printf("\n");
    i2c_master_bus_rm_device(dev);
}

void app_main(void)
{
    i2c_master_bus_handle_t bus;
    i2c_master_bus_config_t bc = {
        .clk_source = I2C_CLK_SRC_DEFAULT, .i2c_port = I2C_NUM_0,
        .scl_io_num = 32, .sda_io_num = 31, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &bus));
    for (int round = 0;; round++) {
        printf("[tab5-probe] scan %d\n", round);
        for (uint8_t a = 0x08; a < 0x78; a++)
            if (i2c_master_probe(bus, a, 50) == ESP_OK) printf("  0x%02x %s\n", a, name_of(a));
        dump_expander(bus, 0x43);
        dump_expander(bus, 0x44);
        ESP_LOGI(TAG, "done");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
