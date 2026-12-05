/* The Tab5's display: 1280x720 on MIPI-DSI, a 720x1280 portrait panel turned
 * to landscape. The editor draws 640x360 one-bit pixels, each shown as a 2x2
 * block. */
#pragma once

#include <stdint.h>

#include "esp_err.h"

#define TAB5_LOGICAL_W 640
#define TAB5_LOGICAL_H 360

esp_err_t tab5_display_init(void);
/* Write one logical pixel into the frame (no cache write-back). */
void tab5_display_put(int x, int y, int on);
/* Write the cache back so the panel's DMA sees the frame. */
void tab5_display_commit(void);
uint32_t tab5_display_vsyncs(void);
