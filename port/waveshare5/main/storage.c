/* Storage: the SD card's slot. The card is alone on SPI2 (MOSI G11, SCK
 * G12, MISO G13, 10 kOhm pull-ups on the board); its chip select is the
 * CH422G's EXIO4, held low (selected) from board.c's start-up on, as
 * Waveshare's demo does, since toggling it through I2C for each transfer
 * would be far too slow and nothing else is on the bus. e200port's
 * storage_sd.c mounts the card and keeps it working across removal, and
 * storage_flash.c mounts the flash partition.
 *
 * The slot's supply is the board's 3.3 V and cannot be cut
 * (port_sd_power in board.c). */
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdmmc_cmd.h"

#include "board.h"
#include "port.h"

static const char *TAG = "storage";

#define SPI_HOST_ID  SPI2_HOST
#define SPI_MOSI     11
#define SPI_SCK      12
#define SPI_MISO     13
#define SD_KHZ       SDMMC_FREQ_DEFAULT /* 20 MHz */

static bool bus_up;

static esp_err_t bus_init(void)
{
    if (bus_up) return ESP_OK;
    ESP_RETURN_ON_ERROR(port_sd_select(true), TAG, "SD CS");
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
     * bus is idle. */
    const int pins[] = {SPI_SCK, SPI_MOSI, SPI_MISO};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) gpio_sleep_sel_dis(pins[i]);
    bus_up = true;
    return ESP_OK;
}

/* The card keeps its state across a restart of the chip: its supply stays
 * on and its CS low, so a restart in the middle of a transfer leaves it
 * there, and the commands that start the next mount would reach it as
 * data. Before each mount it is therefore brought back to waiting for a
 * command:
 *
 *   - 128 clocks with CS high, as an SPI host with a CS pin sends before
 *     CMD0;
 *   - with CS low, 600 bytes of 0xFF: a block the card was still receiving
 *     is completed, and refused, as its CRC (on since the last mount's
 *     CMD59) does not match;
 *   - the stop token 0xFD, which ends a multiple-block write the card was
 *     waiting in, and then clocks until the card has sent eight 0xFF bytes
 *     in a row, so that it has finished programming and any answer it gave
 *     has passed. A card that was waiting for a command takes the token as
 *     the start of an unknown command and refuses it.
 *
 * Seen 2026-12-03 without this (only the first step): resets during saves
 * left a directory sector of the card reading as 0xFF. */
static esp_err_t settle(void)
{
    const spi_device_interface_config_t dev = {
        .clock_speed_hz = 400000,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 1,
    };
    spi_device_handle_t h;
    ESP_RETURN_ON_ERROR(spi_bus_add_device(SPI_HOST_ID, &dev, &h), TAG, "SPI device");
    static uint8_t ones[600];
    memset(ones, 0xFF, sizeof ones);
    esp_err_t err = port_sd_select(false);
    if (err == ESP_OK) {
        spi_transaction_t t = {.length = 16 * 8, .tx_buffer = ones};
        err = spi_device_polling_transmit(h, &t);
    }
    if (err == ESP_OK) err = port_sd_select(true);
    if (err == ESP_OK) {
        spi_transaction_t t = {.length = sizeof ones * 8, .tx_buffer = ones};
        err = spi_device_polling_transmit(h, &t);
    }
    if (err == ESP_OK) {
        spi_transaction_t t = {.length = 8, .flags = SPI_TRANS_USE_TXDATA, .tx_data = {0xFD}};
        err = spi_device_polling_transmit(h, &t);
    }
    int run = 0, bytes = 0;
    int64_t t0 = esp_timer_get_time();
    while (err == ESP_OK && run < 8 && esp_timer_get_time() - t0 < 500000) {
        spi_transaction_t t = {.length = 8,
                               .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
                               .tx_data = {0xFF}};
        err = spi_device_polling_transmit(h, &t);
        run = t.rx_data[0] == 0xFF ? run + 1 : 0;
        bytes++;
    }
    spi_bus_remove_device(h);
    if (err == ESP_OK && run < 8) ESP_LOGW(TAG, "the card stayed busy (%d bytes)", bytes);
    /* An idle card answers the token within a few bytes; more means it
     * was finishing a write. */
    else if (bytes > 24) ESP_LOGI(TAG, "the card was busy for %d bytes before the mount", bytes - 8);
    return err;
}

esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz)
{
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "SD bus");
    ESP_RETURN_ON_ERROR(settle(), TAG, "SD settle");
    *host_id = SPI_HOST_ID;
    *gpio_cs = -1; /* held low through the CH422G */
    *max_khz = SD_KHZ;
    return ESP_OK;
}

/* The card stays selected: it is alone on its bus. */
void port_sd_mount_failed(void)
{
}
