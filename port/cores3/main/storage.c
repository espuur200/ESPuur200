/* Storage: the SD card at /sdcard (the notes) and the flash partition
 * "settings" at /flash (settings, learned conversions, the terminal's
 * files), both FAT through esp_vfs_fat with long UTF-8 names.
 *
 * The card is on SPI2 with the LCD (SCK G36, MOSI G37, MISO G35, CS G4).
 * G35 is also the LCD's D/C line. esp_lcd enables the D/C output only for
 * the length of each LCD transaction (its pre- and post-transaction
 * callbacks) and leaves the pin an input otherwise, so the card can drive
 * MISO whenever it is selected; the SPI driver never runs two devices'
 * transactions at once. The card's CS is held high from the moment the bus
 * comes up, so the card never takes LCD traffic for commands.
 *
 * The slot has no card-detect line. ESP-IDF's disk driver for SD cards
 * never initialises a card again, so after the card is pulled out and put
 * back the volume would stay dead. This file registers its own disk
 * driver for the card's FatFs drive: it asks the card for its status
 * (CMD13) whenever FatFs asks, reports "not initialised" when the card does
 * not answer or a read or write has failed, and initialises the card again
 * when FatFs then asks for that. A failed transfer counts even when the
 * card still answers CMD13: after its supply is cut and restored, a card
 * was seen to answer the status command while failing every read until it
 * was initialised again.
 * FatFs mounts the volume afresh after a "not initialised" status, so a
 * card put back is read from scratch; files open across the change report
 * errors instead of writing to the wrong card.
 *
 * If no card is there at start-up, port_storage_sd_mount can be called
 * again later (main.c does, each time the editor starts). */
#include <string.h>

#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "wear_levelling.h"

#include "port.h"

static const char *TAG = "storage";

#define SPI_HOST_ID  SPI2_HOST
#define SPI_SCK      36
#define SPI_MOSI     37
#define SPI_MISO     35 /* also the LCD's D/C */
#define SD_CS        4
#define SD_KHZ       SDMMC_FREQ_DEFAULT /* 20 MHz */
#define INIT_TIMEOUT_MS 100 /* per command while looking for a card again */
#define REINIT_PAUSE_US 2000000 /* after a failed attempt, before the next */

static bool bus_up;
static sdmmc_card_t *card;
static sdmmc_host_t card_host; /* as mounted, for initialising the card again */
static BYTE card_drive = 0xFF;
static bool card_lost;
static int64_t last_failed_init; /* esp_timer time, 0 after a success */
static bool flash_up;
static wl_handle_t flash_wl = WL_INVALID_HANDLE;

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

/* ---- The card's disk driver ---------------------------------------------- */

static DSTATUS card_status(BYTE pdrv)
{
    (void)pdrv;
    if (!card || card_lost) return STA_NOINIT;
    if (sdmmc_get_status(card) != ESP_OK) {
        ESP_LOGW(TAG, "the card does not answer");
        card_lost = true;
        return STA_NOINIT;
    }
    return 0;
}

/* Initialise the card again. A failed attempt costs about 3 s (ESP-IDF's
 * wait for the card to finish starting, which no setting shortens), and
 * FatFs asks on every call, so after a failure nothing is tried for a
 * while: calls then fail at once. */
static bool reinit_card(void)
{
    int64_t now = esp_timer_get_time();
    if (last_failed_init && now - last_failed_init < REINIT_PAUSE_US) return false;
    sdmmc_host_t host = card_host;
    host.command_timeout_ms = INIT_TIMEOUT_MS;
    esp_err_t err = sdmmc_card_init(&host, card);
    card->host.command_timeout_ms = card_host.command_timeout_ms;
    int64_t ms = (esp_timer_get_time() - now) / 1000;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no card (%s, %lld ms)", esp_err_to_name(err), (long long)ms);
        last_failed_init = esp_timer_get_time();
        return false;
    }
    last_failed_init = 0;
    card_lost = false;
    ESP_LOGI(TAG, "card initialised again: %s, %lld ms", card->cid.name, (long long)ms);
    return true;
}

static DSTATUS card_init(BYTE pdrv)
{
    if (!card) return STA_NOINIT;
    if (!card_lost) return card_status(pdrv);
    return reinit_card() ? 0 : STA_NOINIT;
}

/* A transfer that fails is tried again once, after the card has been
 * initialised again: after a cut in its supply a card was seen to fail
 * its first writes, and to answer the status command while failing every
 * transfer, until it was initialised again. The data is the same, so a
 * repeated write does no harm. If the second try fails too, FatFs gets the
 * error and the next status check reports the card as not initialised. */
static DRESULT transfer(bool write, BYTE *buff, uint32_t sector, UINT count)
{
    if (!card || card_lost) return RES_NOTRDY;
    for (int attempt = 0; attempt < 2; attempt++) {
        esp_err_t err = write ? sdmmc_write_sectors(card, buff, sector, count)
                              : sdmmc_read_sectors(card, buff, sector, count);
        if (err == ESP_OK) return RES_OK;
        ESP_LOGW(TAG, "%s of %u sectors at %lu failed (%s)", write ? "write" : "read",
                 (unsigned)count, (unsigned long)sector, esp_err_to_name(err));
        card_lost = true;
        if (attempt == 0 && !reinit_card()) break;
    }
    card_lost = true;
    return RES_ERROR;
}

static DRESULT card_read(BYTE pdrv, BYTE *buff, uint32_t sector, UINT count)
{
    (void)pdrv;
    return transfer(false, buff, sector, count);
}

static DRESULT card_write(BYTE pdrv, const BYTE *buff, uint32_t sector, UINT count)
{
    (void)pdrv;
    return transfer(true, (BYTE *)buff, sector, count);
}

static DRESULT card_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)pdrv;
    if (!card || card_lost) return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:
        /* Writes are not cached here: a sector write returns once the card
         * has taken the data and reported it programmed. */
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(DWORD *)buff = (DWORD)card->csd.capacity;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = (WORD)card->csd.sector_size;
        return RES_OK;
    default:
        return RES_ERROR;
    }
}

static const ff_diskio_impl_t card_disk = {
    .init = card_init,
    .status = card_status,
    .read = card_read,
    .write = card_write,
    .ioctl = card_ioctl,
};

/* ---- Mounting ------------------------------------------------------------- */

esp_err_t port_storage_sd_mount(void)
{
    if (card) return ESP_OK;
    if (!bus_up) return ESP_ERR_INVALID_STATE;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI_HOST_ID;
    host.max_freq_khz = SD_KHZ;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI_HOST_ID;
    slot.gpio_cs = SD_CS;
    const esp_vfs_fat_mount_config_t cfg = {
        /* Never format the owner's card. */
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };
    int64_t t0 = esp_timer_get_time();
    sdmmc_card_t *c = NULL;
    esp_err_t err = esp_vfs_fat_sdspi_mount(PORT_SD_ROOT, &host, &slot, &cfg, &c);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no SD card at %s (%s)", PORT_SD_ROOT, esp_err_to_name(err));
        /* The failed mount leaves the CS line to the SPI driver's device,
         * now removed; keep the card deselected. */
        gpio_set_direction(SD_CS, GPIO_MODE_OUTPUT);
        gpio_set_level(SD_CS, 1);
        return err;
    }
    card = c;
    card_host = c->host;
    card_lost = false;
    last_failed_init = 0;
    card_drive = ff_diskio_get_pdrv_card(c);
    if (card_drive != 0xFF) ff_diskio_register(card_drive, &card_disk);
    ESP_LOGI(TAG, "SD card %s, %llu MB, %u kHz, mounted at %s in %lld ms", c->cid.name,
             (unsigned long long)c->csd.capacity * (unsigned long long)c->csd.sector_size /
                 (1024 * 1024),
             (unsigned)c->real_freq_khz, PORT_SD_ROOT,
             (long long)((esp_timer_get_time() - t0) / 1000));
    return ESP_OK;
}

bool port_storage_sd_ready(void)
{
    return card && !card_lost;
}

esp_err_t port_storage_flash_mount(void)
{
    if (flash_up) return ESP_OK;
    const esp_vfs_fat_mount_config_t cfg = {
        /* An empty partition (first start) is formatted. */
        .format_if_mount_failed = true,
        .max_files = 4,
        .allocation_unit_size = CONFIG_WL_SECTOR_SIZE,
    };
    int64_t t0 = esp_timer_get_time();
    esp_err_t err =
        esp_vfs_fat_spiflash_mount_rw_wl(PORT_FLASH_ROOT, "settings", &cfg, &flash_wl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "flash partition \"settings\" not mounted (%s)", esp_err_to_name(err));
        return err;
    }
    flash_up = true;
    uint64_t total = 0, free_bytes = 0;
    esp_vfs_fat_info(PORT_FLASH_ROOT, &total, &free_bytes);
    ESP_LOGI(TAG, "flash FAT at %s: %llu of %llu KB free, %lld ms", PORT_FLASH_ROOT,
             (unsigned long long)(free_bytes / 1024), (unsigned long long)(total / 1024),
             (long long)((esp_timer_get_time() - t0) / 1000));
    return ESP_OK;
}

bool port_storage_flash_ready(void)
{
    return flash_up;
}
