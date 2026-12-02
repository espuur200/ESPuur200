/* Storage: the SD card's slot. The card is on SPI2 with the LCD (SCK G36,
 * MOSI G37, MISO G35, CS G4); e200port's storage_sd.c mounts it and keeps
 * it working across removal, and storage_flash.c mounts the flash
 * partition.
 *
 * G35 is also the LCD's D/C line. esp_lcd enables the D/C output only for
 * the length of each LCD transaction (its pre- and post-transaction
 * callbacks) and leaves the pin an input otherwise, so the card can drive
 * MISO whenever it is selected; the SPI driver never runs two devices'
 * transactions at once. The card's CS is held high from the moment the bus
 * comes up, so the card never takes LCD traffic for commands. */
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "sdmmc_cmd.h"

#include "board.h"
#include "port.h"

static const char *TAG = "storage";

#define SPI_HOST_ID  SPI2_HOST
#define SPI_SCK      36
#define SPI_MOSI     37
#define SPI_MISO     35 /* also the LCD's D/C */
#define SD_CS        4
#define SD_KHZ       SDMMC_FREQ_DEFAULT /* 20 MHz */

static bool bus_up;

esp_err_t port_spi_init(size_t max_transfer)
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
        .max_transfer_sz = (int)max_transfer,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");
    /* The card's data out needs a pull-up while it starts. */
    gpio_pullup_en(SPI_MISO);
    /* Automatic light sleep (power.c) would otherwise let every pin float,
     * the card's CS among them, while the bus is idle. */
    const int pins[] = {SPI_SCK, SPI_MOSI, SPI_MISO, SD_CS};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) gpio_sleep_sel_dis(pins[i]);
    bus_up = true;
    return ESP_OK;
}

esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz)
{
    if (!bus_up) return ESP_ERR_INVALID_STATE;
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
