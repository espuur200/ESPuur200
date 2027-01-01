/* Storage: the SD card's slot. The card is alone on SPI3, its supply switched
 * by G42 (low for on; board.c says why its lines go low with it). e200port's
 * storage_sd.c mounts it and keeps it working across removal, and
 * storage_flash.c mounts the flash partition.
 *
 * The card's supply is off for a moment at every start (board.c), so a
 * restart in the middle of a write cannot leave it waiting for the rest. */
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "soc/gpio_sig_map.h"

#include "palmtop.h"
#include "port.h"

static const char *TAG = "storage";

#define SPI_HOST_ID  SPI3_HOST
#define SD_KHZ       SDMMC_FREQ_DEFAULT /* 20 MHz */

static const int driven[] = {PIN_SD_CS, PIN_SD_SCK, PIN_SD_MOSI};
#define DRIVEN (sizeof driven / sizeof driven[0])
static bool bus_up;

static esp_err_t bus_init(void)
{
    if (bus_up) return ESP_OK;
    /* Deselect the card before any clock reaches it. */
    ESP_RETURN_ON_ERROR(board_output(PIN_SD_CS, 1), TAG, "SD CS");
    const spi_bus_config_t bus = {
        .sclk_io_num = PIN_SD_SCK,
        .mosi_io_num = PIN_SD_MOSI,
        .miso_io_num = PIN_SD_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");
    /* Light sleep (power.c) would otherwise let the pins float while the
     * bus is idle. */
    gpio_sleep_sel_dis(PIN_SD_SCK);
    gpio_sleep_sel_dis(PIN_SD_MOSI);
    gpio_sleep_sel_dis(PIN_SD_MISO);
    bus_up = true;
    return ESP_OK;
}

esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz)
{
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "SD bus");
    *host_id = SPI_HOST_ID;
    *gpio_cs = PIN_SD_CS;
    *max_khz = SD_KHZ;
    return ESP_OK;
}

/* The failed mount leaves the CS line to the SPI driver's device, now
 * removed; keep the card deselected. */
void port_sd_mount_failed(void)
{
    gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_SD_CS, 1);
}

/* The lines low, taken from the SPI driver and held, whatever it does
 * meanwhile. */
static void lines_low(void)
{
    for (size_t i = 0; i < DRIVEN; i++) {
        gpio_set_level(driven[i], 0);
        gpio_output_enable(driven[i]); /* as a plain output */
        gpio_hold_en(driven[i]);
    }
}

/* Off acts as pulling the card out (the storage checks). */
esp_err_t port_sd_power(bool on)
{
    if (!on) {
        lines_low();
        return gpio_set_level(PIN_SD_OFF, 1);
    }
    esp_err_t err = gpio_set_level(PIN_SD_OFF, 0);
    vTaskDelay(pdMS_TO_TICKS(3)); /* the supply takes about half a millisecond */
    storage_release();
    if (bus_up) {
        gpio_set_level(PIN_SD_CS, 1);
        esp_rom_gpio_connect_out_signal(PIN_SD_SCK, SPI3_CLK_OUT_IDX, false, false);
        esp_rom_gpio_connect_out_signal(PIN_SD_MOSI, SPI3_D_OUT_IDX, false, false);
    }
    return err;
}

void storage_standby(void)
{
    port_sd_power(false);
    gpio_hold_en(PIN_SD_OFF);
}

void storage_release(void)
{
    for (size_t i = 0; i < DRIVEN; i++) gpio_hold_dis(driven[i]);
}
