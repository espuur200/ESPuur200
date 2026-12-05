/* Storage: the SD card's slot. The card is alone on SPI3 (MOSI G40, SCK G39,
 * MISO G13, CS G10; 10 kOhm pull-ups on the board), its ground switched by
 * G42 (board.c, port_sd_power). e200port's storage_sd.c mounts it and keeps
 * it working across removal, and storage_flash.c mounts the flash
 * partition.
 *
 * The card's supply is cut for a moment at every start (board.c), so a
 * restart in the middle of a write cannot leave it waiting for the rest
 * of it, as the Waveshare board's card did (its storage.c, "settle"). */
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "sdmmc_cmd.h"

#include "board.h"
#include "port.h"

static const char *TAG = "storage";

#define SPI_HOST_ID  SPI3_HOST
#define SPI_MOSI     40
#define SPI_SCK      39
#define SPI_MISO     13
#define SD_CS        10
#define SD_KHZ       SDMMC_FREQ_DEFAULT /* 20 MHz */

static bool bus_up;

static esp_err_t bus_init(void)
{
    if (bus_up) return ESP_OK;
    /* Deselect the card before any clock reaches it. */
    ESP_RETURN_ON_ERROR(gpio_set_level(SD_CS, 1), TAG, "SD CS");
    ESP_RETURN_ON_ERROR(gpio_set_direction(SD_CS, GPIO_MODE_OUTPUT), TAG, "SD CS");
    const spi_bus_config_t bus = {
        .sclk_io_num = SPI_SCK,
        .mosi_io_num = SPI_MOSI,
        .miso_io_num = SPI_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");
    /* Light sleep (power.c) would otherwise let the pins float while the
     * bus is idle, the card's CS among them. */
    const int pins[] = {SPI_SCK, SPI_MOSI, SPI_MISO, SD_CS};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) gpio_sleep_sel_dis(pins[i]);
    bus_up = true;
    return ESP_OK;
}

esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz)
{
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "SD bus");
    *host_id = SPI_HOST_ID;
    *gpio_cs = SD_CS;
    *max_khz = SD_KHZ;
    return ESP_OK;
}

/* The failed mount leaves the CS line to the SPI driver's device, now
 * removed; keep the card deselected. */
void port_sd_mount_failed(void)
{
    gpio_set_direction(SD_CS, GPIO_MODE_OUTPUT);
    gpio_set_level(SD_CS, 1);
}
