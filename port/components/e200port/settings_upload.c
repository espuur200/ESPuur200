/* Writing the settings file from the dev machine, over the serial console
 * (CONFIG_ESP200_SETTINGS_UPLOAD; tools/device_settings.py sends it).
 *
 * After the console's command byte 0x1D and 'S' (see hal_keys.c) comes
 *
 *     <length> <FNV-1a of the contents, 8 hex digits>[ <name>]\n
 *
 * to which the board answers "[e200-settings ready]", and only then does
 * the tool send
 *
 *     <length bytes of the file>
 *
 * and the board answers with one line, "[e200-settings ok]" or
 * "[e200-settings error: <why>]". The wait for "ready" keeps the contents
 * (an API key, a password, a private key) from ever being taken as keys:
 * when the board misses the command byte (still starting, or the byte lost
 * on the bench's bridge), the tool sees no "ready" and sends nothing more,
 * so at worst the header's digits are typed (seen 2026-11-30: before this,
 * a settings file went into an open note as keys). Without a name the contents replace the
 * settings file; with one, the terminal's file of that name (one of
 * FILES below: the host aliases, the SSH private key and its public key).
 * Each is written in the flash partition through safefile.c. The contents
 * are never echoed or logged, and there is no way to read a file back. New
 * settings take effect when the board starts again; the terminal reads
 * its files each time it connects. */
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

/* The files other than the settings that may be written, in the flash
 * partition. The tool names /flash/ssh_key in E200_SSH_KEY and the
 * aliases' IdentityFile; hal_ssh.c finds the public key beside it. */
static const char *const FILES[] = {"ssh_config", "ssh_key", "ssh_key.pub"};

static const char *named_file(const char *name, char *path, size_t cap)
{
    for (size_t i = 0; i < sizeof FILES / sizeof FILES[0]; i++)
        if (strcmp(name, FILES[i]) == 0) {
            snprintf(path, cap, "%s/%s", PORT_FLASH_ROOT, name);
            return path;
        }
    return NULL;
}

static void answer(const char *what)
{
    /* Straight to the console, as one line, like the screen dump. */
    printf("[e200-settings %s]\n", what);
    fflush(stdout);
}

void port_settings_receive(int (*next_byte)(int timeout_ms))
{
    char head[48];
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
    char name[16] = "", extra;
    int got = sscanf(head, "%lu %lx %15s%c", &len, &want, name, &extra);
    if ((got != 2 && got != 3) || len > MAX_LEN) {
        answer("error: bad header");
        return;
    }
    /* A bad name is answered after the contents are read, so that they are
     * not taken as keys. */
    char named_path[48];
    const char *path = name[0] ? named_file(name, named_path, sizeof named_path)
                               : e200_hal_settings_file();

    char *data = malloc(len + 1);
    if (!data) {
        answer("error: no memory");
        return;
    }
    answer("ready");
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

    const char *err = NULL;
    if (h != (uint32_t)want)
        err = "error: the checksum does not match";
    else if (!port_storage_flash_ready())
        err = "error: the flash partition is not mounted";
    else if (!path)
        err = "error: no such file";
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
    if (name[0])
        ESP_LOGI(TAG, "%s saved (%lu bytes)", name, len);
    else
        ESP_LOGI(TAG, "new settings saved (%lu bytes); they apply after a restart", len);
    answer("ok");
}
