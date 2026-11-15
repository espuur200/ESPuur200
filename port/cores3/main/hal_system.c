/* Clock, storage and network. Storage is a stub until step 13e mounts the
 * SD card at /sdcard and the flash "settings" partition; network until 13f
 * brings up Wi-Fi and TLS on mbedTLS. */
#include <time.h>

#include "esp_timer.h"

#include "e200/hal.h"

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

const char *e200_hal_storage_root(void)
{
    return "/sdcard";
}

const char *e200_hal_settings_file(void)
{
    return NULL;
}

const char *e200_hal_dict_file(void)
{
    return NULL;
}

const char *e200_hal_learn_file(void)
{
    return NULL;
}

const char *e200_hal_ssh_config_file(void)
{
    return NULL;
}

const char *e200_hal_known_hosts_file(void)
{
    return NULL;
}

e200_net_state e200_hal_net_state(void)
{
    return E200_NET_DOWN;
}

const e200_tls_ops *e200_hal_tls(void)
{
    return NULL;
}

const e200_ssh_ops *e200_hal_ssh(void)
{
    return NULL;
}
