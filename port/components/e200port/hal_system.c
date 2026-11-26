/* Clock and storage paths. The notes and the dictionary are on the SD
 * card, the settings and the files kept apart from them in the flash
 * partition (storage.c mounts both). The network is in hal_net.c and hal_tls.c. */
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_vfs_fat.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "port.h"

uint64_t e200_hal_millis(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}

int64_t e200_hal_unix_time(void)
{
    /* The clock starts at 1970 until something sets it (the RTC or SNTP,
     * later); anything before 2024 means it is not known. */
    time_t now = time(NULL);
    return now >= 1704067200 ? (int64_t)now : 0;
}

int e200_hal_battery(bool *charging)
{
    return port_battery(charging);
}

bool e200_hal_memory(size_t *free_bytes, size_t *total_bytes)
{
    *free_bytes = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    *total_bytes = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    return true;
}

const char *e200_hal_storage_root(void)
{
    return PORT_SD_ROOT;
}

bool e200_hal_storage_free(const char *path, uint64_t *out)
{
    (void)path; /* only the card holds the user's files */
    uint64_t total, free_bytes;
    if (esp_vfs_fat_info(PORT_SD_ROOT, &total, &free_bytes) != ESP_OK) return false;
    *out = free_bytes;
    return true;
}

/* In the flash partition, or none while it is not mounted. */
static const char *flash_file(const char *path)
{
    return port_storage_flash_ready() ? path : NULL;
}

const char *e200_hal_settings_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/settings.env");
}

/* On the card. Without one when the editor starts there is no dictionary
 * until it starts again (F8); a card taken out and put back while it runs
 * is picked up by dict.c. */
const char *e200_hal_dict_file(void)
{
    return port_storage_sd_ready() ? PORT_DICT_FILE : NULL;
}

/* In PSRAM: 1.5 MB of blocks and 1.6 MB of rows, about 3.2 MB of the 8.
 * With the default 8 blocks and 48 rows, a conversion on the card took
 * 0.8-1.3 s, nearly all of it reading (step 13g). */
void e200_hal_dict_cache(unsigned *blocks, unsigned *rows)
{
    *blocks = 384;
    *rows = 640;
}

const char *e200_hal_learn_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/learn.tsv");
}

/* In flash rather than on the card, so that unsaved text is kept while no
 * card is in. Wear levelling spreads the writes, one after each pause in
 * typing. */
const char *e200_hal_session_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/session.txt");
}

const char *e200_hal_front_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/front.txt");
}

const char *e200_hal_calc_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/calc.txt");
}

const char *e200_hal_ssh_config_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/ssh_config");
}

const char *e200_hal_known_hosts_file(void)
{
    return flash_file(PORT_FLASH_ROOT "/known_hosts");
}

#if !CONFIG_ESP200_SSH
/* Without hal_ssh.c the terminal has no SSH. */
const e200_ssh_ops *e200_hal_ssh(void)
{
    return NULL;
}
#endif
