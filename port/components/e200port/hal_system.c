/* Clock and storage paths. The notes and the dictionary are on the SD
 * card, the settings and the files kept apart from them in the flash
 * partition (storage.c mounts both). The network is in hal_net.c and hal_tls.c. */
#include <stdio.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "port.h"

static const char *TAG = "clock";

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

void port_clock_start(void)
{
    int64_t t;
    esp_err_t err = port_rtc_read(&t);
    if (err == ESP_ERR_NOT_SUPPORTED) return;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "rtc: no time (%s); waiting for the network", esp_err_to_name(err));
        return;
    }
    if (t < 1704067200) { /* before 2024: not a time it was ever set to */
        ESP_LOGW(TAG, "rtc: %lld is no time; waiting for the network", (long long)t);
        return;
    }
    struct timeval tv = {.tv_sec = (time_t)t, .tv_usec = 0};
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "rtc: clock set to %lld", (long long)t);
}

void port_clock_synced(int64_t unix_s)
{
    esp_err_t err = port_rtc_write(unix_s);
    if (err == ESP_OK) ESP_LOGI(TAG, "rtc: set from the network to %lld", (long long)unix_s);
    else if (err != ESP_ERR_NOT_SUPPORTED) ESP_LOGW(TAG, "rtc: not set (%s)", esp_err_to_name(err));
}

bool e200_hal_set_time(int64_t unix_s)
{
    struct timeval tv = {.tv_sec = (time_t)unix_s, .tv_usec = 0};
    if (settimeofday(&tv, NULL) != 0) return false;
    esp_err_t err = port_rtc_write(unix_s);
    if (err == ESP_OK)
        ESP_LOGI(TAG, "rtc: set by hand to %lld", (long long)unix_s);
    else if (err != ESP_ERR_NOT_SUPPORTED)
        ESP_LOGW(TAG, "rtc: not set (%s)", esp_err_to_name(err));
    return true;
}

const e200_firmware *e200_hal_firmware(void)
{
    static e200_firmware fw;
    const esp_app_desc_t *d = esp_app_get_description();
    fw.version = d->version;
    fw.built = d->date;
    return &fw;
}

void e200_hal_random(void *buf, size_t n)
{
    /* The hardware generator; with the radio on it is a true one, and
     * before that the bootloader's entropy still seeds it. */
    esp_fill_random(buf, n);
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

/* A board whose display scans out of PSRAM (the Tab5) shows a blue flash
 * while the flash is written, as that freezes the cache the scan-out reads
 * through. Such a board keeps the state files that change as the user works
 * on the card, in PORT_DICT_DIR, and falls back to the flash with no card. */
__attribute__((weak)) bool port_state_on_card(void)
{
    return false;
}

static const char *state_file(const char *name, char *buf, size_t cap)
{
    if (port_state_on_card() && port_storage_sd_ready()) {
        mkdir(PORT_DICT_DIR, 0777);
        snprintf(buf, cap, "%s/%s", PORT_DICT_DIR, name);
        return buf;
    }
    snprintf(buf, cap, "%s/%s", PORT_FLASH_ROOT, name);
    return flash_file(buf);
}

bool e200_hal_can_restart(void)
{
    return true;
}

void e200_hal_restart(void)
{
    ESP_LOGI("e200", "restart asked for (Setup)");
    esp_restart();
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
    static char path[40];
    return state_file("learn.tsv", path, sizeof path);
}

/* In flash rather than on the card, so that unsaved text is kept while no
 * card is in. Wear levelling spreads the writes, one after each pause in
 * typing. */
const char *e200_hal_session_file(void)
{
    static char path[40];
    return state_file("session.txt", path, sizeof path);
}

const char *e200_hal_front_file(void)
{
    static char path[40];
    return state_file("front.txt", path, sizeof path);
}

const char *e200_hal_calc_file(void)
{
    static char path[40];
    return state_file("calc.txt", path, sizeof path);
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
