/* The flash partition "settings" at /flash (settings, learned
 * conversions, the terminal's files): FAT through esp_vfs_fat with long
 * UTF-8 names and wear levelling, the same on every board with the shared
 * partition table. */
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"

#include "port.h"

static const char *TAG = "storage";

static bool flash_up;
static wl_handle_t flash_wl = WL_INVALID_HANDLE;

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
