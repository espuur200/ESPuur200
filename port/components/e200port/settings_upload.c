/* Writing the settings file from the dev machine, over the serial console
 * (CONFIG_ESP200_SETTINGS_UPLOAD; tools/device_settings.py sends it).
 *
 * After the console's command byte 0x1D and 'S' (see hal_keys.c) comes
 *
 *     <length> <FNV-1a of the contents, 8 hex digits>\n
 *     <length bytes of the file>
 *
 * and the board answers with one line, "[e200-settings ok]" or
 * "[e200-settings error: <why>]". The contents replace the settings file in
 * the flash partition through safefile.c. They are never echoed or logged,
 * and there is no way to read the file back. The new settings take effect
 * when the board starts again. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"

#include "e200/hal.h"
#include "e200/safefile.h"
#include "port.h"

static const char *TAG = "settings";

#define MAX_LEN 4096
#define BYTE_TIMEOUT_MS 2000

static void answer(const char *what)
{
    /* Straight to the console, as one line, like the screen dump. */
    printf("[e200-settings %s]\n", what);
    fflush(stdout);
}

void port_settings_receive(int (*next_byte)(int timeout_ms))
{
    char head[32];
    size_t n = 0;
    for (;;) {
        int b = next_byte(BYTE_TIMEOUT_MS);
        if (b < 0) {
            answer("error: no header");
            return;
        }
        if (b == '\n') break;
        if (n + 1 >= sizeof head) {
            answer("error: bad header");
            return;
        }
        head[n++] = (char)b;
    }
    head[n] = '\0';
    unsigned long len = 0, want = 0;
    char extra;
    if (sscanf(head, "%lu %lx%c", &len, &want, &extra) != 2 || len > MAX_LEN) {
        answer("error: bad header");
        return;
    }

    char *data = malloc(len + 1);
    if (!data) {
        answer("error: no memory");
        return;
    }
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        int b = next_byte(BYTE_TIMEOUT_MS);
        if (b < 0) {
            memset(data, 0, i);
            free(data);
            answer("error: the contents stopped short");
            return;
        }
        data[i] = (char)b;
        h = (h ^ (uint8_t)b) * 16777619u;
    }

    const char *path = e200_hal_settings_file();
    const char *err = NULL;
    if (h != (uint32_t)want)
        err = "error: the checksum does not match";
    else if (!path)
        err = "error: the flash partition is not mounted";
    else {
        e200_safe_recover(path);
        FILE *f = e200_safe_begin(path);
        bool ok = f && fwrite(data, 1, len, f) == len;
        if (!f || !e200_safe_finish(f, path, ok && !ferror(f))) err = "error: saving failed";
    }
    memset(data, 0, len);
    free(data);
    if (err) {
        answer(err);
        return;
    }
    ESP_LOGI(TAG, "new settings saved (%lu bytes); they apply after a restart", len);
    answer("ok");
}
