/* The smoothed fonts (ADR-0007): a fonts file in the flash partition
 * "fonts", written by tools/device_fonts.py, mapped into the address space
 * at start and handed to the core. A board without the partition, or with
 * nothing in it that the core reads, has the bitmap fonts only. */
#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "e200/font.h"
#include "port.h"

static const char *TAG = "e200-fonts";

static e200_fonts fonts;
static esp_partition_mmap_handle_t map;

void port_fonts_start(void)
{
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "fonts");
    if (!part) {
        ESP_LOGI(TAG, "no fonts partition: bitmap fonts only");
        return;
    }
    /* The header says how long the file is: only that much is mapped. */
    uint8_t head[32];
    if (esp_partition_read(part, 0, head, sizeof head) != ESP_OK) return;
    uint32_t size = (uint32_t)head[8] | (uint32_t)head[9] << 8 | (uint32_t)head[10] << 16 |
                    (uint32_t)head[11] << 24;
    if (memcmp(head, "E2SF", 4) != 0 || size < sizeof head || size > part->size) {
        ESP_LOGI(TAG, "partition of %u KB holds no fonts file: bitmap fonts only",
                 (unsigned)(part->size / 1024));
        return;
    }
    const void *blob = NULL;
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = esp_partition_mmap(part, 0, size, ESP_PARTITION_MMAP_DATA, &blob, &map);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot map %u bytes (%s): bitmap fonts only", (unsigned)size,
                 esp_err_to_name(err));
        return;
    }
    int64_t t1 = esp_timer_get_time();
    unsigned flags = 0;
#if CONFIG_ESP200_FONTS_CHECK_CRC
    flags |= E200_FONTS_CHECK_CRC;
#endif
    if (e200_fonts_load(&fonts, blob, size, flags, 0) != 0) {
        ESP_LOGE(TAG, "the fonts file (%u bytes) is refused%s: bitmap fonts only", (unsigned)size,
                 flags ? " (damaged, or not one this build reads)" : "");
        esp_partition_munmap(map);
        return;
    }
    int64_t t2 = esp_timer_get_time();
    e200_font_use(&fonts);
    char sizes[64] = "";
    int px[E200_FONT_SIZES_MAX];
    int n = e200_font_sizes(px, E200_FONT_SIZES_MAX);
    /* The bitmap sizes come first in the list (16 to 8), then these. */
    for (int i = 0, at = 0; i < n && at < (int)sizeof sizes - 4; i++)
        if (px[i] > E200_FONT_BITMAP_MAX)
            at += snprintf(sizes + at, sizeof sizes - (size_t)at, "%s%d", at ? "," : "", px[i]);
    ESP_LOGI(TAG, "[e200-fonts] %u bytes, %d faces, sizes above 16: %s%s; map %lld us, load %lld us%s",
             (unsigned)size, fonts.count, sizes[0] ? sizes : "none",
             e200_font_smooth(16) ? " (and 16)" : "", (long long)(t1 - t0), (long long)(t2 - t1),
             flags ? " with CRC" : "");
}
