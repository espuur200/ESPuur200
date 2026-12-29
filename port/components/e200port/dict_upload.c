/* Writing the conversion dictionary to the SD card from the dev machine,
 * over the serial console (CONFIG_ESP200_DICT_UPLOAD; tools/device_dict.py
 * sends it).
 *
 * After the console's command byte 0x1D and 'D' (see hal_keys.c) comes
 *
 *     <length> <FNV-1a of the contents, 8 hex digits>\n
 *
 * The board answers "[e200-dict restarting]" or "[e200-dict error: <why>]".
 * It saves the session and starts again, and before Wi-Fi, the tailnet and
 * Bluetooth start it says "[e200-dict waiting]" and takes the same command
 * once more, now answered with "[e200-dict ready]" (port_dict_at_start).
 * With all three connected the CoreS3-SE has no 16 KB of internal memory in
 * one piece for the buffer, and with little left the console lost bytes in
 * the middle of the file (seen 2026-12-29). When no command comes in time,
 * or the upload fails, the start goes on as usual.
 *
 * Then the contents follow in pieces of PIECE bytes (the last may be
 * shorter), and the board answers "[e200-dict got <n>]" after each one,
 * n counting the pieces. The USB Serial/JTAG driver drops bytes that
 * arrive while its receive ring is full, so the sender keeps at most two
 * pieces unanswered (2 KB, within hal_keys.c's 4 KB ring).
 *
 * The file is written through safefile.c as PORT_DICT_FILE, read back and
 * checked against the checksum, and the board answers "[e200-dict ok]"
 * and restarts. Restarting matters: the editor holds the previous
 * dictionary open, and once it has been replaced its clusters are free on
 * the card, so it must not be read again. A failure before the
 * replacement leaves the previous dictionary as it was; a failed check
 * after it removes the new file (no dictionary until another upload).
 *
 * The card is the owner's and holds other files: the upload refuses to
 * leave less than FREE_MARGIN free on it, and writes nothing outside
 * PORT_DICT_DIR. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/app.h"
#include "e200/safefile.h"
#include "port.h"

static const char *TAG = "dict";

#define PIECE 1024
#define WRITE_BUF (16 * 1024) /* written to the card this many bytes at a time */
#define MAX_LEN (256ul * 1024 * 1024)
#define FREE_MARGIN (32ull * 1024 * 1024)
#define BYTE_TIMEOUT_MS 3000

/* Set just before the restart that makes room for an upload. It is kept
 * over a software restart; after any other its value means nothing, so the
 * reset reason is checked too. */
#define AT_START_MAGIC 0x44494354u
static RTC_NOINIT_ATTR uint32_t at_start_flag;

bool port_dict_at_start(void)
{
    bool at_start = at_start_flag == AT_START_MAGIC && esp_reset_reason() == ESP_RST_SW;
    at_start_flag = 0;
    return at_start;
}

static void answer(const char *what)
{
    printf("[e200-dict %s]\n", what);
    fflush(stdout);
}

static uint32_t fnv(uint32_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool read_header(int (*next_byte)(int), unsigned long *len, unsigned long *want)
{
    char head[32];
    size_t n = 0;
    for (;;) {
        int b = next_byte(BYTE_TIMEOUT_MS);
        if (b < 0) return false;
        if (b == '\n') break;
        if (n + 1 >= sizeof head) return false;
        head[n++] = (char)b;
    }
    head[n] = '\0';
    char extra;
    return sscanf(head, "%lu %lx%c", len, want, &extra) == 2 && *len > 0 && *len <= MAX_LEN;
}

/* Read the file back and compare its checksum. */
static bool check_file(unsigned long len, uint32_t want, uint8_t *buf)
{
    FILE *f = fopen(PORT_DICT_FILE, "rb");
    if (!f) return false;
    uint32_t h = 2166136261u;
    unsigned long total = 0;
    size_t n;
    while ((n = fread(buf, 1, WRITE_BUF, f)) > 0) {
        h = fnv(h, buf, n);
        total += n;
    }
    bool ok = !ferror(f) && total == len && h == want;
    fclose(f);
    return ok;
}

void port_dict_receive(int (*next_byte)(int timeout_ms), bool at_start)
{
    unsigned long len = 0, want = 0;
    if (!read_header(next_byte, &len, &want)) {
        answer("error: bad header");
        return;
    }
    if (!port_storage_sd_ready()) {
        answer("error: no SD card");
        return;
    }
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(PORT_SD_ROOT, &total, &free_bytes) != ESP_OK) {
        answer("error: the card's free space is not known");
        return;
    }
    /* The previous dictionary is freed only after the new one is written. */
    if (free_bytes < (uint64_t)len + FREE_MARGIN) {
        answer("error: not enough free space on the card");
        return;
    }
    if (!at_start) {
        /* Nothing typed is lost: the next start brings the session back. */
        if (!e200_app_save_session()) {
            answer("error: the open note could not be kept for a restart; save it first");
            return;
        }
        answer("restarting");
        at_start_flag = AT_START_MAGIC;
        vTaskDelay(pdMS_TO_TICKS(200)); /* let the answer out */
        esp_restart();
    }
    if (mkdir(PORT_DICT_DIR, 0775) != 0 && errno != EEXIST) {
        answer("error: cannot make the folder");
        return;
    }
    uint8_t *buf = heap_caps_malloc(WRITE_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buf) {
        answer("error: no memory");
        return;
    }
    e200_safe_recover(PORT_DICT_FILE);
    FILE *f = e200_safe_begin(PORT_DICT_FILE);
    if (!f) {
        free(buf);
        answer("error: cannot create the file");
        return;
    }
    ESP_LOGI(TAG, "receiving %lu bytes", len);
    answer("ready");

    int64_t t0 = esp_timer_get_time();
    uint32_t h = 2166136261u;
    unsigned long got = 0, pieces = 0;
    size_t used = 0;
    bool ok = true;
    const char *why = NULL;
    while (got < len) {
        size_t piece = len - got < PIECE ? (size_t)(len - got) : PIECE;
        for (size_t i = 0; i < piece; i++) {
            int b = next_byte(BYTE_TIMEOUT_MS);
            if (b < 0) {
                why = "error: the contents stopped short";
                break;
            }
            buf[used++] = (uint8_t)b;
        }
        if (why) break;
        got += piece;
        char ack[24];
        snprintf(ack, sizeof ack, "got %lu", ++pieces);
        answer(ack);
        if (used + PIECE > WRITE_BUF || got == len) {
            h = fnv(h, buf, used);
            if (fwrite(buf, 1, used, f) != used) {
                why = "error: writing to the card failed";
                break;
            }
            used = 0;
        }
    }
    int64_t t1 = esp_timer_get_time();
    if (!why && h != (uint32_t)want) why = "error: the checksum does not match";
    ok = !why && !ferror(f);
    if (!e200_safe_finish(f, PORT_DICT_FILE, ok)) {
        if (!why) why = "error: saving failed";
        ESP_LOGW(TAG, "not saved: %s", why + 7);
        free(buf);
        answer(why);
        return;
    }
    bool same = check_file(len, (uint32_t)want, buf);
    int64_t t2 = esp_timer_get_time();
    free(buf);
    if (!same) {
        remove(PORT_DICT_FILE);
        answer("error: the file read back differs; it was removed");
        return;
    }
    ESP_LOGI(TAG, "saved %lu bytes as %s: received and written in %lld ms, read back in %lld ms",
             len, PORT_DICT_FILE, (long long)((t1 - t0) / 1000), (long long)((t2 - t1) / 1000));
    answer("ok");
    vTaskDelay(pdMS_TO_TICKS(200)); /* let the answer out */
    esp_restart();
}
