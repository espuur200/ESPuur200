/* Storage: the SD card at /sdcard. A placeholder until W3
 * (docs/project_brief.md, "Step 13 on the Waveshare board"): no card is
 * mounted, so notes cannot be saved yet. The flash partition works
 * (e200port's storage_flash.c), so the settings do.
 *
 * In W3 the card is on SPI2 alone (MOSI G11, SCK G12, MISO G13) with its
 * chip select held low through the CH422G (board.c, port_sd_select), and
 * the CoreS3-SE's disk driver, which initialises a card put back, is
 * shared. */
#include "esp_log.h"

#include "port.h"

static const char *TAG = "storage";

esp_err_t port_storage_sd_mount(void)
{
    static bool said;
    if (!said) ESP_LOGW(TAG, "no SD card driver yet");
    said = true;
    return ESP_ERR_NOT_SUPPORTED;
}

bool port_storage_sd_ready(void)
{
    return false;
}
