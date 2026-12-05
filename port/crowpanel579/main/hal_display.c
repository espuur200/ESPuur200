/* Display: the CrowPanel's 5.79" 792x272 e-paper panel (Good Display
 * GDEY0579T93 class), two SSD1683 controllers in cascade on one SPI bus
 * (docs/project_brief.md, "Step 13 on the CrowPanel e-paper board").
 *
 * Wiring: SCK G12, MOSI G11 (SPI2's own pins), CS G45 for both
 * controllers, D/C G46, RES G47, BUSY G48 (high while busy); write-only.
 * The panel's supply is G7 (board.c). Commands with bit 7 set go to the
 * second controller ("slave": 0x24 and 0xA4, 0x11 and 0x91, ...); the
 * update commands 0x22 and 0x20 run both.
 *
 * Each controller has 400 x 272 pixels of RAM and drives one half of the
 * panel: the slave the left half, x 0-395, in order; the master the right
 * half, x 396-791, mirrored (its RAM pixel q is x = 791 - q). The last four
 * RAM pixels of each are not on the glass. Read from Elecrow's demo
 * (EPD.cpp's Paint_SetPixel, rotation 180, and EPD_Init.cpp); with RAM
 * written in X-then-Y order, a slave row is the framebuffer's bytes 0-49
 * as they are, and a master row is bytes 98 down to 49, each with its bits
 * reversed. A RAM bit is 1 for white, the framebuffer's 1 is ink.
 *
 * A refresh takes far longer than anything else the editor waits for
 * (about 0.4 s partial, 2.2 s full: GxEPD2's figures for this panel), so a
 * flush never waits for one. It copies the changed rows into `wanted` and
 * wakes the display task, which refreshes the panel from it, one refresh
 * at a time: rows that change during a refresh go out in the next. The
 * new image goes to the controllers' "new" RAM (0x24/0xA4), the panel is
 * driven from the difference against their "old" RAM (0x26/0xA6, display
 * mode 2), and afterwards the same rows are written to the old RAM.
 *
 * The screen dump (port_display_dump) gives `wanted`, what the editor
 * drew. */
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "e200/hal.h"
#include "board.h"
#include "port.h"

static const char *TAG = "display";

#define EPD_W       792
#define EPD_H       272
#define EPD_STRIDE  (EPD_W / 8)   /* 99 bytes a row */
#define RAM_BYTES   50            /* a controller's row: 400 pixels */

#define PIN_SCK     12
#define PIN_MOSI    11
#define PIN_CS      45
#define PIN_DC      46
#define PIN_RST     47
#define PIN_BUSY    48
#define SPI_HZ      20000000      /* the SSD1683's fastest write clock */
#define SPI_HOST_ID SPI2_HOST

/* Rows sent in one transaction, from a buffer in DMA-capable RAM. */
#define BAND_ROWS   64
#define BAND_BYTES  (BAND_ROWS * RAM_BYTES)

#define SLAVE       0x80u         /* or'ed into a command for the slave */
static const uint8_t sides[2] = {0, SLAVE};
/* 0x21's second byte: the master sends its clock to the slave (the
 * datasheet's "cascade selection"). Without it only the master's quarter
 * of the panel, the top right, is driven: the slave drives the left half's
 * sources and the lower half's gates. */
#define CASCADE     0x10u

/* Display Update Control 2 (0x22) sequences:
 *   0xF7  full: clock and analog on, temperature and LUT loaded, display
 *         mode 1, analog and clock off afterwards
 *   0xDC  partial (Elecrow's demo): clock and analog on, LUT loaded,
 *         display mode 2; the analog supply stays on afterwards
 *   0x83  analog and clock off */
#define UPD_FULL    0xF7
#define UPD_PART    0xDC
#define UPD_OFF     0x83

/* Full refreshes clear what partial ones leave behind; one every so many. */
#define FULL_EVERY  100
/* After this long with nothing to show, the analog supply goes off. */
#define ANALOG_OFF_MS 3000
#define BUSY_TIMEOUT_MS 5000

static spi_device_handle_t spi;
static uint8_t *band; /* BAND_BYTES of DMA-capable internal RAM */

/* What the editor drew (`wanted`) and what is on the glass (`shown`), one
 * bit a pixel as in the framebuffer, a set bit ink. In PSRAM: nothing
 * scans them. `lock` covers wanted and the flags beside it. */
EXT_RAM_BSS_ATTR static uint8_t wanted[EPD_H][EPD_STRIDE];
EXT_RAM_BSS_ATTR static uint8_t shown[EPD_H][EPD_STRIDE];
static SemaphoreHandle_t lock;
static TaskHandle_t task;
static bool drawn_any;      /* a flush has drawn into wanted */
static bool full_asked;     /* the next refresh is a full one */
static bool new_screen;     /* asked for; the next flush passes it on (editor's task) */
static bool sleep_asked;    /* the panel to sleep when idle */
static volatile bool asleep;
static uint8_t rev8[256];

/* For the latency trace (CONFIG_ESP200_LATENCY_TRACE): the keys that went
 * to the app since the last flush (the editor's task: `typed`), then the
 * keys drawn and waiting for the glass (under the lock: `drawn`), as a
 * count and the first and last arrival times. */
typedef struct {
    int n;
    int64_t first, last;
} key_times;
static key_times typed, drawn;

static void key_times_add(key_times *k, const key_times *more)
{
    if (more->n == 0) return;
    if (k->n == 0) k->first = more->first;
    k->last = more->last;
    k->n += more->n;
}

/* ---- the bus ---- */

static esp_err_t send(bool data, const uint8_t *p, size_t n)
{
    if (n == 0) return ESP_OK;
    gpio_set_level(PIN_DC, data ? 1u : 0u);
    spi_transaction_t t = {.length = n * 8};
    if (n <= 4) {
        t.flags = SPI_TRANS_USE_TXDATA;
        memcpy(t.tx_data, p, n);
    } else {
        t.tx_buffer = p;
    }
    return spi_device_polling_transmit(spi, &t);
}

static esp_err_t cmd(uint8_t c, const uint8_t *data, size_t n)
{
    ESP_RETURN_ON_ERROR(send(false, &c, 1), TAG, "command 0x%02x", c);
    return send(true, data, n);
}

#define CMD(c, ...) cmd((c), (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static esp_err_t wait_idle(int timeout_ms)
{
    int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (gpio_get_level(PIN_BUSY)) {
        if (esp_timer_get_time() > end) {
            ESP_LOGE(TAG, "BUSY stayed high for %d ms", timeout_ms);
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return ESP_OK;
}

/* ---- the controllers ---- */

static void reset_pulse(void)
{
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

/* Both controllers' RAM windows: all 50 bytes of a row, rows y0 to y1,
 * the address counters at the start. Data in X-then-Y order. */
static esp_err_t window(int y0, int y1)
{
    for (int i = 0; i < 2; i++) {
        const uint8_t s = sides[i];
        ESP_RETURN_ON_ERROR(CMD(0x11 | s, 0x03), TAG, "entry mode");
        ESP_RETURN_ON_ERROR(CMD(0x44 | s, 0x00, RAM_BYTES - 1), TAG, "X window");
        ESP_RETURN_ON_ERROR(CMD(0x45 | s, (uint8_t)y0, (uint8_t)(y0 >> 8), (uint8_t)y1,
                                (uint8_t)(y1 >> 8)),
                            TAG, "Y window");
        ESP_RETURN_ON_ERROR(CMD(0x4E | s, 0x00), TAG, "X counter");
        ESP_RETURN_ON_ERROR(CMD(0x4F | s, (uint8_t)y0, (uint8_t)(y0 >> 8)), TAG, "Y counter");
    }
    return ESP_OK;
}

/* A controller's row of RAM from a row of the image. */
static void ram_row(const uint8_t *row, bool slave, uint8_t *out)
{
    if (slave) {
        for (int b = 0; b < RAM_BYTES; b++) out[b] = (uint8_t)~row[b];
    } else {
        for (int b = 0; b < RAM_BYTES; b++) out[b] = (uint8_t)~rev8[row[EPD_STRIDE - 1 - b]];
    }
}

/* Rows y0 to y1 of `img` into one RAM of both controllers: `ram` is 0x24
 * (new) or 0x26 (old). */
static esp_err_t write_rows(uint8_t ram, const uint8_t (*img)[EPD_STRIDE], int y0, int y1)
{
    ESP_RETURN_ON_ERROR(window(y0, y1), TAG, "window");
    for (int i = 0; i < 2; i++) {
        const uint8_t s = sides[i];
        uint8_t c = ram | s;
        ESP_RETURN_ON_ERROR(send(false, &c, 1), TAG, "RAM 0x%02x", c);
        for (int y = y0; y <= y1;) {
            int n = 0;
            for (; n < BAND_ROWS && y <= y1; n++, y++) ram_row(img[y], s != 0, band + n * RAM_BYTES);
            ESP_RETURN_ON_ERROR(send(true, band, (size_t)n * RAM_BYTES), TAG, "RAM data");
        }
    }
    return ESP_OK;
}

static bool analog_on;
static bool lut_ready; /* the waveform chosen for partial refreshes is loaded (E6) */

/* Start-up or after deep sleep: reset, the controllers' own start, the
 * temperature read. Their RAM is lost; the caller writes it again. */
static esp_err_t controllers_init(void)
{
    reset_pulse();
    ESP_RETURN_ON_ERROR(wait_idle(100), TAG, "after reset");
    ESP_RETURN_ON_ERROR(CMD(0x12), TAG, "software reset");
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_RETURN_ON_ERROR(wait_idle(100), TAG, "after software reset");
    ESP_RETURN_ON_ERROR(CMD(0x18, 0x80), TAG, "internal temperature sensor");
    analog_on = false;
    lut_ready = false;
    return ESP_OK;
}

static esp_err_t update(uint8_t seq, int timeout_ms)
{
    ESP_RETURN_ON_ERROR(CMD(0x22, seq), TAG, "update sequence");
    ESP_RETURN_ON_ERROR(CMD(0x20), TAG, "activate");
    return wait_idle(timeout_ms);
}

/* ---- the display task ---- */

static int partials; /* since the last full refresh */

/* E6: the waveform a partial refresh uses, chosen over the console
 * (port_display_command):
 *   0  the controller's own partial waveform from its OTP (0xDC)
 *   1  the OTP waveform for the temperature `temp` written to the
 *      controller (Good Display's fast refresh: a hot panel's waveform is
 *      shorter), then 0xCC, which does not load the LUT again
 *   2  a waveform of our own (custom_lut): only pixels that change are
 *      driven, `frames` frames at frame rate byte `fr`, `polarity` choosing
 *      which of VSH1 and VSL makes black; then 0xCC
 * A full refresh loads the OTP waveform, so the next partial one writes
 * the chosen one again (lut_ready). */
/* The default, chosen by eye on 2026-12-05 (E6): waveform 2, 8 frames at
 * 100 Hz (fr 0x44), polarity 0: a refresh in 106 ms, a key on the glass
 * about 115 ms after it came, against 330 ms with the OTP's waveform. 5
 * frames (74 ms) drew slightly thinner strokes, 3 frames (56 ms) too
 * faint; polarity 1 drives each pixel the wrong way. */
static volatile int variant = 2;
static volatile uint8_t temp = 0x64, frames = 8, fr = 0x44, polarity = 0;

/* The black/white waveform setting (SSD1683 datasheet, figure 6-7): five
 * LUTs of 42 bytes (six groups: RP, phases A-D as VS<<6 | TP, SR AB, SR
 * CD), VCOM's first, then one for each (old, new) pair of a pixel, then
 * the frame rate and the all-gates-on bits. Only group 0's phase A is used. */
#define LUT_BYTES 227
#define LUT_C   0
#define LUT_WW  42
#define LUT_BW  84
#define LUT_WB  126
#define LUT_BB  168
#define VS_VSS  0u
#define VS_VSH1 1u
#define VS_VSL  2u

static void custom_lut(uint8_t *lut)
{
    memset(lut, 0, LUT_BYTES);
    const struct {
        int at;
        uint8_t vs;
    } luts[] = {
        {LUT_C, VS_VSS}, /* VCOM at DCVCOM */
        {LUT_WW, VS_VSS},
        {LUT_BB, VS_VSS},
        {LUT_BW, polarity ? VS_VSL : VS_VSH1},
        {LUT_WB, polarity ? VS_VSH1 : VS_VSL},
    };
    for (size_t i = 0; i < sizeof luts / sizeof luts[0]; i++) {
        uint8_t *g = lut + luts[i].at;
        g[0] = 1;                                           /* RP: once */
        g[1] = (uint8_t)(luts[i].vs << 6 | (frames & 0x3F)); /* phase A */
        g[5] = 1;                                           /* SR AB: once */
    }
    lut[224] = fr;
}

/* Make the chosen waveform the controllers' own before a partial refresh. */
static esp_err_t prepare_lut(void)
{
    if (variant == 0 || lut_ready) return ESP_OK;
    if (variant == 1) {
        ESP_RETURN_ON_ERROR(CMD(0x1A, temp, 0x00), TAG, "temperature");
        /* 0x99: load display mode 2's LUT (0x91 would load mode 1's). */
        ESP_RETURN_ON_ERROR(update(0x99, 1000), TAG, "load LUT");
    } else {
        /* The voltages and the rest from the OTP for the real temperature,
         * then our LUT over it, in both controllers. */
        ESP_RETURN_ON_ERROR(update(0xB1, 1000), TAG, "load OTP");
        static uint8_t lut[LUT_BYTES];
        custom_lut(lut);
        for (int i = 0; i < 2; i++)
            ESP_RETURN_ON_ERROR(cmd(0x32 | sides[i], lut, sizeof lut), TAG, "LUT");
    }
    lut_ready = true;
    ESP_LOGI(TAG, "waveform %d ready (temp 0x%02x, %d frames, fr 0x%02x, polarity %d)", variant,
             temp, frames, fr, polarity);
    return ESP_OK;
}

/* One refresh of rows y0 to y1 of `img` (all of it for a full one). */
static esp_err_t refresh(const uint8_t (*img)[EPD_STRIDE], int y0, int y1, bool full,
                         int64_t *us)
{
    int64_t t0 = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(write_rows(0x24, img, y0, y1), TAG, "new image");
    if (full) {
        /* Mode 1 drives every pixel to its colour; the old RAM is not
         * used (0x21: bypass it as 0). */
        ESP_RETURN_ON_ERROR(CMD(0x21, 0x40, CASCADE), TAG, "update control");
        ESP_RETURN_ON_ERROR(update(UPD_FULL, BUSY_TIMEOUT_MS), TAG, "full refresh");
        analog_on = false;
        lut_ready = false;
        partials = 0;
    } else {
        ESP_RETURN_ON_ERROR(CMD(0x21, 0x00, CASCADE), TAG, "update control");
        ESP_RETURN_ON_ERROR(CMD(0x3C, 0x80), TAG, "border");
        ESP_RETURN_ON_ERROR(prepare_lut(), TAG, "waveform");
        /* With the clock and the analog supply still on from the last
         * refresh, 0x0C only drives the panel; 0xCC turns them on first. */
        uint8_t seq = variant == 0 ? UPD_PART : analog_on ? 0x0C : 0xCC;
        ESP_RETURN_ON_ERROR(update(seq, BUSY_TIMEOUT_MS), TAG, "partial refresh");
        analog_on = true;
        partials++;
    }
    *us = esp_timer_get_time() - t0;
    return write_rows(0x26, img, y0, y1);
}

/* A copy of `wanted` taken under the lock, refreshed from without it. */
EXT_RAM_BSS_ATTR static uint8_t next[EPD_H][EPD_STRIDE];

static void display_task(void *arg)
{
    (void)arg;
    bool need_init = true;
    for (;;) {
        /* Take what is wanted. */
        xSemaphoreTake(lock, portMAX_DELAY);
        memcpy(next, wanted, sizeof next);
        bool full = full_asked;
        full_asked = false;
        bool to_sleep = sleep_asked;
        key_times keys = drawn;
        drawn.n = 0;
        xSemaphoreGive(lock);

        int y0 = EPD_H, y1 = -1;
        for (int y = 0; y < EPD_H; y++) {
            if (!full && memcmp(next[y], shown[y], EPD_STRIDE) == 0) continue;
            if (y < y0) y0 = y;
            y1 = y;
        }

        if (y1 >= 0) {
            if (need_init || asleep) {
                if (controllers_init() != ESP_OK) goto failed;
                /* The RAM is lost: the old image is what the glass shows. */
                if (write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1) != ESP_OK)
                    goto failed;
                if (need_init) full = true;
                need_init = false;
                asleep = false;
            }
            if (!full && partials >= FULL_EVERY) full = true;
            if (full) y0 = 0, y1 = EPD_H - 1;
            int64_t us = 0;
            if (refresh((const uint8_t(*)[EPD_STRIDE])next, y0, y1, full, &us) != ESP_OK)
                goto failed;
            memcpy(shown[y0], next[y0], (size_t)(y1 - y0 + 1) * EPD_STRIDE);
            ESP_LOGI(TAG, "%s refresh rows %d-%d: %lld ms", full ? "full" : "partial", y0, y1,
                     (long long)(us / 1000));
            if (keys.n) {
                int64_t now = esp_timer_get_time();
                printf("[e200-ink] %d keys: %lld to %lld us key to ink; %s refresh %lld us, "
                       "rows %d-%d\n",
                       keys.n, (long long)(now - keys.last), (long long)(now - keys.first),
                       full ? "full" : "partial", (long long)us, y0, y1);
            }
            continue; /* more may have come meanwhile */
        }

        /* Nothing to show: the analog supply off after a while, the
         * controllers to deep sleep when asked. */
        if (to_sleep && !asleep && !need_init) {
            if (analog_on) update(UPD_OFF, 1000);
            analog_on = false;
            CMD(0x10, 0x01); /* deep sleep mode 1; RES wakes it */
            asleep = true;
            ESP_LOGI(TAG, "panel asleep");
        }
        uint32_t got = ulTaskNotifyTake(pdTRUE, analog_on ? pdMS_TO_TICKS(ANALOG_OFF_MS)
                                                          : portMAX_DELAY);
        if (!got && analog_on) {
            update(UPD_OFF, 1000);
            analog_on = false;
        }
        continue;

    failed:
        /* Start again from the controllers' reset at the next change. */
        ESP_LOGE(TAG, "refresh failed; the panel is reset at the next one");
        need_init = true;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
}

/* ---- the HAL ---- */

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("792x272");
}

esp_err_t port_display_init(void)
{
    for (int b = 0; b < 256; b++) {
        uint8_t r = 0;
        for (int i = 0; i < 8; i++)
            if (b & (1 << i)) r |= (uint8_t)(0x80 >> i);
        rev8[b] = r;
    }
    lock = xSemaphoreCreateMutex();
    band = heap_caps_malloc(BAND_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!lock || !band) return ESP_ERR_NO_MEM;

    const gpio_config_t out = {
        .pin_bit_mask = (1ull << PIN_DC) | (1ull << PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "D/C, RES");
    gpio_set_level(PIN_RST, 1);
    const gpio_config_t in = {.pin_bit_mask = 1ull << PIN_BUSY, .mode = GPIO_MODE_INPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "BUSY");

    const spi_bus_config_t bus = {
        .sclk_io_num = PIN_SCK,
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BAND_BYTES,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");
    const spi_device_interface_config_t dev = {
        .clock_speed_hz = SPI_HZ,
        .mode = 0,
        .spics_io_num = PIN_CS,
        .queue_size = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(SPI_HOST_ID, &dev, &spi), TAG, "SPI device");
    const int pins[] = {PIN_SCK, PIN_MOSI, PIN_CS, PIN_DC, PIN_RST};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) gpio_sleep_sel_dis(pins[i]);

    ESP_RETURN_ON_ERROR(board_panel_power(true), TAG, "panel supply");
    vTaskDelay(pdMS_TO_TICKS(10));
    if (xTaskCreate(display_task, "epd", 4096, NULL, 3, &task) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "e-paper 792x272, two SSD1683 at %d MHz; refreshed by its own task",
             SPI_HZ / 1000000);
    return ESP_OK;
}

/* Short idle: the controllers to deep sleep once nothing is left to show.
 * The image stays on the glass. The panel's own supply stays on for now
 * (E8). */
esp_err_t port_display_sleep(bool sleep)
{
    if (!task) return ESP_OK;
    xSemaphoreTake(lock, portMAX_DELAY);
    sleep_asked = sleep;
    xSemaphoreGive(lock);
    xTaskNotifyGive(task);
    return ESP_OK;
}

/* Another app in front: its first refresh is a full one, which clears
 * what the last app left on the glass. */
void e200_hal_display_new_screen(void)
{
    new_screen = true;
}

/* E6's bench command (0x1D 'E' c arg): 'v' the waveform (arg '0'-'2'),
 * 't' the temperature for waveform 1, 'n' the frames, 'r' the frame rate
 * byte and 'p' the polarity for waveform 2 (arg the raw byte), 'f' a full
 * refresh now. */
void port_display_command(int c, int arg)
{
    if (!task) return;
    switch (c) {
    case 'v': variant = arg >= '0' && arg <= '2' ? arg - '0' : 0; break;
    case 't': temp = (uint8_t)arg; break;
    case 'n': frames = (uint8_t)(arg & 0x3F); break;
    case 'r': fr = (uint8_t)arg; break;
    case 'p': polarity = arg ? 1 : 0; break;
    case 'f':
        xSemaphoreTake(lock, portMAX_DELAY);
        full_asked = true;
        xSemaphoreGive(lock);
        break;
    default: return;
    }
    lut_ready = false;
    ESP_LOGI(TAG, "bench: waveform %d, temp 0x%02x, %d frames, fr 0x%02x, polarity %d", variant,
             temp, frames, fr, polarity);
    xTaskNotifyGive(task);
}

/* No front light. */
int e200_hal_brightness(int delta)
{
    (void)delta;
    return -1;
}

void port_trace_key(const char *name, int64_t arrived_us)
{
    (void)name;
    const key_times one = {1, arrived_us, arrived_us};
    key_times_add(&typed, &one);
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    int y0 = dirty.y < 0 ? 0 : dirty.y;
    int y1 = dirty.y + dirty.h;
    int width = fb->width < EPD_W ? fb->width : EPD_W;
    int height = fb->height < EPD_H ? fb->height : EPD_H;
    if (y1 > height) y1 = height;
    if (!task || dirty.w <= 0 || y1 <= y0) return;

    const size_t nbytes = (size_t)(width + 7) / 8;
    int64_t t0 = esp_timer_get_time();
    int rows = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int y = y0; y < y1; y++) {
        const uint8_t *now = fb->bits + (size_t)y * fb->stride;
        if (memcmp(now, wanted[y], nbytes) == 0) continue;
        memcpy(wanted[y], now, nbytes);
        rows++;
    }
    drawn_any = true;
    if (new_screen && rows) full_asked = true;
    /* Keys whose effect is not drawn yet wait for a flush that is. */
    if (rows) {
        key_times_add(&drawn, &typed);
        typed.n = 0;
    }
    xSemaphoreGive(lock);
    if (rows) {
        new_screen = false;
        xTaskNotifyGive(task);
    }
    ESP_LOGD(TAG, "flush rows %d-%d: %d changed, %lld us", y0, y1 - 1, rows,
             (long long)(esp_timer_get_time() - t0));
}

/* The screen dump, in the CoreS3-SE's format (port/cores3/main/hal_display.c),
 * which tools/device_screenshot.py reads: what the editor drew. */
void port_display_dump(void)
{
    if (!drawn_any) {
        printf("\n[e200-screen none: nothing shown yet]\n");
        fflush(stdout);
        return;
    }
    static const char hex[] = "0123456789abcdef";
    char line[2 * EPD_STRIDE + 2];
    uint32_t sum = 2166136261u;
    printf("\n[e200-screen %d %d]\n", EPD_W, EPD_H);
    for (int y = 0; y < EPD_H; y++) {
        for (size_t i = 0; i < EPD_STRIDE; i++) {
            uint8_t b = wanted[y][i];
            line[2 * i] = hex[b >> 4];
            line[2 * i + 1] = hex[b & 15u];
            sum = (sum ^ b) * 16777619u;
        }
        line[2 * EPD_STRIDE] = '\n';
        fwrite(line, 1, 2 * EPD_STRIDE + 1, stdout);
    }
    printf("[e200-screen end fnv1a=%08lx]\n", (unsigned long)sum);
    fflush(stdout);
}
