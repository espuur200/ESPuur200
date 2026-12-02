/* Storage checks on the real FAT/VFS stack (CONFIG_ESP200_STORAGE_TEST).
 * They save through the core's own path (e200_buf_save, e200_safefile)
 * and log their results; tools/storage_test.py reads the log.
 *
 * Everything happens in an "e200test" folder on each volume; nothing else
 * on the card is touched. The full-storage check fills the flash partition
 * only, never the owner's SD card.
 *
 * With CONFIG_ESP200_STORAGE_TEST_LOOP the board then saves one note over
 * and over, a new version each time, and never starts the editor. Reset it
 * or cut its power at any moment: on the next start it checks that the
 * note is one complete version, the last one it reported saved or the one
 * after it. */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/buf.h"
#include "e200/safefile.h"
#include "port.h"

static const char *TAG = "storage-test";

static int failures;

#define EXPECT(cond)                                                                       \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            ESP_LOGE(TAG, "FAIL line %d: %s", __LINE__, #cond);                            \
            failures++;                                                                    \
        }                                                                                  \
    } while (0)

static bool save_text(const char *path, const char *text, size_t n)
{
    e200_buf b;
    e200_buf_init(&b);
    bool ok = e200_buf_insert(&b, 0, text, n) && e200_buf_save(&b, path, false) == E200_BUF_OK;
    e200_buf_free(&b);
    return ok;
}

static void name(char *out, size_t cap, const char *dir, const char *file, const char *suffix)
{
    snprintf(out, cap, "%s/%s%s", dir, file, suffix);
}

#if !CONFIG_ESP200_STORAGE_TEST_LOOP

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "cannot create %s (errno %d)", path, errno);
        failures++;
        return;
    }
    fputs(text, f);
    fclose(f);
}

/* Load `path` through the core (which recovers first) and compare. */
static bool holds(const char *path, const char *expect)
{
    e200_buf b;
    e200_buf_init(&b);
    bool ok = e200_buf_load(&b, path, NULL) == E200_BUF_OK;
    size_t n = strlen(expect);
    if (ok && e200_buf_len(&b) == n) {
        char *got = malloc(n + 1);
        ok = got && e200_buf_copy(&b, 0, n, got) == n && memcmp(got, expect, n) == 0;
        free(got);
    } else {
        ok = false;
    }
    e200_buf_free(&b);
    return ok;
}

/* ---- Overwrites and recovery --------------------------------------------- */

static void check_volume(const char *dir)
{
    char path[160], nw[160], od[160];
    name(path, sizeof path, dir, "上書き.md", "");
    name(nw, sizeof nw, dir, "上書き.md", E200_SAFE_NEW);
    name(od, sizeof od, dir, "上書き.md", E200_SAFE_OLD);
    remove(path);
    remove(nw);
    remove(od);

    /* Repeated overwrites, alternating short and long. */
    int64_t t0 = esp_timer_get_time();
    char text[64];
    for (int i = 0; i < 50; i++) {
        int len = snprintf(text, sizeof text, "version %d%s", i, i % 2 ? " and more text" : "");
        EXPECT(save_text(path, text, (size_t)len));
    }
    int64_t per_save = (esp_timer_get_time() - t0) / 50;
    EXPECT(holds(path, "version 49 and more text"));
    EXPECT(!exists(nw));
    EXPECT(!exists(od));

    /* Each state an interrupted save can leave, as FAT really stores it. */
    put(path, "old");
    put(nw, "half");
    EXPECT(holds(path, "old"));
    EXPECT(!exists(nw));

    remove(path);
    put(od, "old");
    put(nw, "new");
    EXPECT(holds(path, "new"));
    EXPECT(!exists(nw) && !exists(od));

    remove(path);
    put(od, "old");
    EXPECT(holds(path, "old"));
    EXPECT(!exists(od));

    put(od, "old");
    EXPECT(holds(path, "old"));
    EXPECT(!exists(od));

    remove(path);
    put(nw, "first");
    EXPECT(holds(path, "first"));
    EXPECT(!exists(nw));

    remove(path);
    ESP_LOGI(TAG, "%s: overwrites and recovery checked; %lld us per small save", dir,
             (long long)per_save);
}

/* ---- Full storage ---------------------------------------------------------- */

static void check_full(const char *dir)
{
    char path[160], nw[160], filler[160];
    name(path, sizeof path, dir, "full.md", "");
    name(nw, sizeof nw, dir, "full.md", E200_SAFE_NEW);
    name(filler, sizeof filler, dir, "filler.bin", "");
    remove(filler);
    EXPECT(save_text(path, "before the card filled up", 25));

    /* Fill the volume. */
    static char chunk[4096];
    memset(chunk, 'f', sizeof chunk);
    FILE *f = fopen(filler, "wb");
    size_t filled = 0;
    if (f) {
        while (fwrite(chunk, 1, sizeof chunk, f) == sizeof chunk) filled += sizeof chunk;
        fclose(f);
    }
    /* What is left is less than a chunk; a note of many chunks cannot fit. */
    size_t big_n = 64 * 1024;
    char *big = malloc(big_n);
    if (!big) {
        ESP_LOGE(TAG, "no memory for the full-storage check");
        failures++;
        remove(filler);
        return;
    }
    memset(big, 'x', big_n);
    EXPECT(!save_text(path, big, big_n));
    EXPECT(holds(path, "before the card filled up"));
    EXPECT(!exists(nw));
    remove(filler);
    EXPECT(save_text(path, big, big_n));
    free(big);
    remove(path);
    ESP_LOGI(TAG, "%s: full storage checked (%u KB of filler)", dir, (unsigned)(filled / 1024));
}

/* ---- Card removal ---------------------------------------------------------- */

static void cut_card(void *arg)
{
    (void)arg;
    port_sd_power(false);
}

/* Power back on, and wait as long as a person takes to put a card back:
 * after a failed attempt storage.c does not look for the card for 2 s. */
static void card_back(void)
{
    port_sd_power(true);
    vTaskDelay(pdMS_TO_TICKS(2100));
}

/* Switching the slot's supply off stands in for pulling the card out, and
 * on again for putting it back. */
static void check_removal(const char *dir)
{
    /* A board whose slot has no switched supply cannot take the card out. */
    if (port_sd_power(true) == ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "%s: card removal not checked (no switch on the slot's supply)", dir);
        return;
    }
    char path[160];
    name(path, sizeof path, dir, "removal.md", "");
    EXPECT(save_text(path, "before removal", 14));

    /* Out: saving fails. Back: the volume is mounted again by itself, the
     * note is as it was, and saving works. */
    port_sd_power(false);
    vTaskDelay(pdMS_TO_TICKS(50));
    EXPECT(!save_text(path, "while out", 9));
    EXPECT(!port_storage_sd_ready());
    card_back();
    EXPECT(holds(path, "before removal"));
    EXPECT(port_storage_sd_ready());
    EXPECT(save_text(path, "after removal", 13));
    EXPECT(holds(path, "after removal"));

    /* Out in the middle of a save, at a different moment each time: the
     * note is the previous or the new version afterwards, never neither. */
    size_t big_n = 48 * 1024;
    char *big = malloc(big_n);
    if (!big) {
        failures++;
        return;
    }
    memset(big, 'n', big_n);
    big[big_n - 1] = '\n';
    esp_timer_handle_t timer;
    const esp_timer_create_args_t args = {.callback = cut_card, .name = "cut card"};
    if (esp_timer_create(&args, &timer) != ESP_OK) {
        free(big);
        failures++;
        return;
    }
    int old_seen = 0, new_seen = 0;
    for (int i = 0; i < 20; i++) {
        put(path, "previous");
        int64_t t0 = esp_timer_get_time();
        EXPECT(save_text(path, big, big_n));
        int64_t save_us = esp_timer_get_time() - t0;
        put(path, "previous");
        esp_timer_start_once(timer, (uint64_t)(esp_random() % (uint32_t)(save_us + 1)));
        save_text(path, big, big_n);
        esp_timer_stop(timer);
        card_back();
        e200_buf b;
        e200_buf_init(&b);
        e200_buf_status st = e200_buf_load(&b, path, NULL);
        size_t n = e200_buf_len(&b);
        e200_buf_free(&b);
        bool was_old = holds(path, "previous");
        bool was_new = st == E200_BUF_OK && n == big_n;
        if (!was_old && !was_new)
            ESP_LOGE(TAG, "after a cut at try %d: load %d, %u bytes", i, (int)st, (unsigned)n);
        EXPECT(was_old || was_new);
        old_seen += was_old;
        new_seen += was_new;
    }
    esp_timer_delete(timer);
    free(big);
    remove(path);
    ESP_LOGI(TAG, "%s: card removal checked; mid-save cuts left %d previous, %d new", dir,
             old_seen, new_seen);
}

#endif

/* ---- The save loop ----------------------------------------------------- */

#if CONFIG_ESP200_STORAGE_TEST_LOOP
/* Version v: a header, a body whose bytes and length follow from v, and a
 * checksum line, so that a short or mixed file is told from a whole one. */
static char *make_version(uint32_t v, size_t *len)
{
    size_t body = 8 * 1024 + (v * 7919u) % (56 * 1024);
    char *p = malloc(body + 64);
    if (!p) return NULL;
    int n = sprintf(p, "v=%lu len=%u\n", (unsigned long)v, (unsigned)body);
    uint32_t sum = 2166136261u, x = v * 2654435761u + 1;
    for (size_t i = 0; i < body; i++) {
        x = x * 1103515245u + 12345u;
        char c = (i % 64 == 63) ? '\n' : (char)('a' + (x >> 16) % 26);
        p[n + (int)i] = c;
        sum = (sum ^ (uint8_t)c) * 16777619u;
    }
    n += (int)body;
    n += sprintf(p + n, "fnv=%08lx\n", (unsigned long)sum);
    *len = (size_t)n;
    return p;
}

#endif

#if CONFIG_ESP200_STORAGE_TEST_LOOP
/* Returns the version `path` holds, -1 if it is missing, -2 if broken. */
static long check_version(const char *path)
{
    e200_buf b;
    e200_buf_init(&b);
    e200_buf_status st = e200_buf_load(&b, path, NULL);
    if (st == E200_BUF_NOT_FOUND) return -1;
    long result = -2;
    size_t n = e200_buf_len(&b);
    char *got = st == E200_BUF_OK ? malloc(n + 1) : NULL;
    if (got) {
        e200_buf_copy(&b, 0, n, got);
        got[n] = '\0';
        unsigned long v = 0;
        if (sscanf(got, "v=%lu", &v) == 1) {
            size_t want_len;
            char *want = make_version((uint32_t)v, &want_len);
            if (want && want_len == n && memcmp(want, got, n) == 0) result = (long)v;
            free(want);
        }
        free(got);
    }
    e200_buf_free(&b);
    return result;
}

/* The folder may hold only the note and the safe save's two side files.
 * Anything else (a sector of the directory overwritten, for one) is put in
 * `stray`. */
static bool folder_clean(const char *dir, char *stray, size_t cap)
{
    DIR *d = opendir(dir);
    if (!d) {
        snprintf(stray, cap, "(folder unreadable)");
        return false;
    }
    bool clean = true;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, "power.md") == 0 || strcmp(e->d_name, "power.md" E200_SAFE_NEW) == 0 ||
            strcmp(e->d_name, "power.md" E200_SAFE_OLD) == 0)
            continue;
        snprintf(stray, cap, "%.48s", e->d_name);
        clean = false;
        break;
    }
    closedir(d);
    return clean;
}

static void save_loop(const char *dir)
{
    char path[160], stray[64];
    name(path, sizeof path, dir, "power.md", "");
    long v = check_version(path);
    if (!folder_clean(dir, stray, sizeof stray)) {
        ESP_LOGE(TAG, "loop found BROKEN folder: entry '%s'", stray);
        v = v < 0 ? 0 : v;
    } else if (v == -2) {
        ESP_LOGE(TAG, "loop found BROKEN note");
        v = 0;
    } else {
        ESP_LOGI(TAG, "loop found version %ld", v);
    }
    uint32_t next = v < 0 ? 1 : (uint32_t)v + 1;
    for (;;) {
        size_t len;
        char *text = make_version(next, &len);
        if (!text) {
            ESP_LOGE(TAG, "no memory");
            return;
        }
        int64_t t0 = esp_timer_get_time();
        bool ok = save_text(path, text, len);
        free(text);
        if (ok)
            ESP_LOGI(TAG, "loop saved %lu (%u bytes, %lld ms)", (unsigned long)next,
                     (unsigned)len, (long long)((esp_timer_get_time() - t0) / 1000));
        else
            ESP_LOGE(TAG, "loop save %lu failed", (unsigned long)next);
        next++;
    }
}
#endif

void port_storage_test(void)
{
    static const char *const dirs[] = {PORT_SD_ROOT "/e200test", PORT_FLASH_ROOT "/e200test"};
    const bool ready[] = {port_storage_sd_ready(), port_storage_flash_ready()};
    for (int i = 0; i < 2; i++) {
        if (!ready[i]) {
            ESP_LOGW(TAG, "%s: volume not mounted, skipped", dirs[i]);
            continue;
        }
        mkdir(dirs[i], 0777);
#if CONFIG_ESP200_STORAGE_TEST_LOOP
        if (i == 0) save_loop(dirs[i]);
#else
        check_volume(dirs[i]);
        if (i == 0) check_removal(dirs[i]);
        if (i == 1) check_full(dirs[i]);
#endif
    }
    ESP_LOGI(TAG, "done: %d failures", failures);
}
