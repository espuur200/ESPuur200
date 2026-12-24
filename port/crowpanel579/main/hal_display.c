/* Display: the CrowPanel's 5.79" 792x272 e-paper panel (Good Display
 * GDEY0579T93 class), two SSD1683 controllers in cascade on one SPI bus
 * (docs/dev/hardware/Port-CrowPanel-579.md).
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
 * A change takes far longer to reach the glass than anything else the
 * editor waits for, so a flush never waits for one. It copies the changed
 * rows of the 2-bit framebuffer (ADR-0006) into `wanted` and wakes the
 * display task, which keeps every pixel moving towards its shade there:
 * the scan engine (step E10), one short scan after another, new targets
 * taken between scans. A full refresh with the controllers' own waveform
 * puts up a new screen and comes after many changes (FULL_AT_IDLE,
 * FULL_EVERY). The bench can still switch the engine off for typing's own
 * refresh (E6), which shows the greys as patterns (e200_fb_mono_row): the
 * new image goes to the controllers' "new" RAM (0x24/0xA4), the panel is
 * driven from the difference against their "old" RAM (0x26/0xA6, display
 * mode 2), and afterwards the same rows are written to the old RAM.
 *
 * Turned 180 degrees (e200_hal_display_rotation), the flush puts the
 * framebuffer's row y into `wanted` row EPD_H - 1 - y, its bytes and bits
 * in reverse order; everything after it (the engine, the bench screens)
 * works on the panel's own rows as before.
 *
 * The screen dump (port_display_dump) gives `wanted`, what the editor
 * drew, 2 bits a pixel, turned back when the panel is turned. */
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

/* Full refreshes, with the OTP's charge-balanced waveform, are the
 * counterweight to the own waveform and the cleaning pass, which push each
 * pixel one way only. One flashes the panel for 2.3 s, so it is done in
 * short idle (the screen "off", which on e-paper changes nothing to see)
 * after FULL_AT_IDLE partial refreshes or more, and while typing only past
 * FULL_EVERY. (100 while typing interrupted the Japanese input bench.) */
#define FULL_AT_IDLE 20
#define FULL_EVERY  1000
/* After this long with nothing to show, the analog supply goes off. */
#define ANALOG_OFF_MS 3000
#define BUSY_TIMEOUT_MS 5000

static spi_device_handle_t spi;
static uint8_t *band; /* BAND_BYTES of DMA-capable internal RAM */

/* What the editor drew (`wanted`), the framebuffer's two planes (hi set
 * for D and K, lo for L and K), and the image the controllers last took for
 * a refresh (`shown`), one bit a pixel, a set bit ink. In PSRAM: nothing
 * scans them. `lock` covers wanted and the flags beside it. */
EXT_RAM_BSS_ATTR static uint8_t wanted_hi[EPD_H][EPD_STRIDE], wanted_lo[EPD_H][EPD_STRIDE];
EXT_RAM_BSS_ATTR static uint8_t shown[EPD_H][EPD_STRIDE];
static SemaphoreHandle_t lock;
static TaskHandle_t task;
static bool drawn_any;      /* a flush has drawn into wanted */
static bool wanted_new;     /* wanted changed since take_wanted */
static bool wanted_rows[EPD_H]; /* and its rows that did */
static bool full_asked;     /* the next refresh is a full one */
static volatile bool full_running; /* a full refresh is on the panel now */
static bool new_screen;     /* asked for; the next flush passes it on (editor's task) */
static bool sleep_asked;    /* the panel to sleep when idle */
static volatile bool asleep;
static uint8_t rev8[256];
static int rotation; /* 0 or 180 (e200_hal_display_rotation); editor's task */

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

/* The runs of rows of `img` that differ from `shown` (all of them with
 * `all`) into one RAM of both controllers: the status row and the line
 * being typed are far apart, and the rows between them need not go out.
 * Runs closer than RUN_GAP rows go as one, as each costs a few commands.
 * Returns the rows written, or -1. */
#define RUN_GAP 4
static const uint8_t (*shown_rows)[EPD_STRIDE]; /* set to `shown` below */

static int write_changed(uint8_t ram, const uint8_t (*img)[EPD_STRIDE], bool all)
{
    int written = 0;
    for (int y = 0; y < EPD_H;) {
        if (!all && memcmp(img[y], shown_rows[y], EPD_STRIDE) == 0) {
            y++;
            continue;
        }
        int a = y, b = y, quiet = 0;
        for (y++; y < EPD_H && quiet < RUN_GAP; y++) {
            if (all || memcmp(img[y], shown_rows[y], EPD_STRIDE) != 0) {
                b = y;
                quiet = 0;
            } else {
                quiet++;
            }
        }
        y = b + 1;
        if (write_rows(ram, img, a, b) != ESP_OK) return -1;
        written += b - a + 1;
    }
    return written;
}

static bool analog_on;
static bool lut_ready; /* the waveform chosen for partial refreshes is loaded (E6) */
static bool otp_loaded; /* the OTP's voltages are loaded, for an own LUT */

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
    otp_loaded = false;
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

/* The cleaning pass (E6): when typing has paused for clean_ms after a
 * partial refresh with the own waveform, one more refresh drives every
 * pixel towards the colour it already has for clean_frames frames (0: no
 * cleaning), which nothing changes colour in and so does not flash. It is
 * meant to whiten what erasing left grey and darken thin strokes. */
/* 16 frames chosen 2026-12-05: on three passes of type, erase and retype,
 * 8 frames left a faint grey where the cursor and erased text had been,
 * 20 frames none. */
static volatile uint8_t clean_frames = 16;
static volatile int clean_ms = 1000;
static volatile bool clean_now;

/* The black/white waveform setting (SSD1683 datasheet, figure 6-7): five
 * LUTs of 42 bytes (six groups: RP, phases A-D as VS<<6 | TP, SR AB, SR
 * CD), VCOM's first, then one for each (old, new) pair of a pixel, then
 * the frame rate and the all-gates-on bits. Only group 0 is used: phase A
 * drives, phase B (grey mode only) holds the pixel at 0 V. */
#define LUT_BYTES 227
#define LUT_C   0
#define LUT_WW  42
#define LUT_BW  84
#define LUT_WB  126
#define LUT_BB  168
#define VS_VSS  0u
#define VS_VSH1 1u
#define VS_VSL  2u

/* The own waveform for typing, or for the cleaning pass (`clean`), which
 * drives the pixels that keep their colour instead of those that change. */
static void custom_lut(uint8_t *lut, bool clean, uint8_t n_frames, uint8_t rate, uint8_t tail)
{
    memset(lut, 0, LUT_BYTES);
    /* VSH1 drives a pixel towards black and VSL towards white (seen by
     * the owner 2026-12-05: a cleaning pass written the other way round
     * turned the whole screen to grey with light text). Polarity 1 swaps
     * them, for trying. */
    const uint8_t to_black = polarity ? VS_VSL : VS_VSH1;
    const uint8_t to_white = polarity ? VS_VSH1 : VS_VSL;
    const struct {
        int at;
        uint8_t vs;
    } luts[] = {
        {LUT_C, VS_VSS}, /* VCOM at DCVCOM */
        {LUT_WW, clean ? to_white : VS_VSS},
        {LUT_BB, clean ? to_black : VS_VSS},
        /* The datasheet's names for these two do not say which way the
         * pixel goes; the first is the one used for white to black. */
        {LUT_BW, to_black},
        {LUT_WB, to_white},
    };
    const uint8_t n = (uint8_t)(n_frames & 0x3F);
    for (size_t i = 0; i < sizeof luts / sizeof luts[0]; i++) {
        uint8_t *g = lut + luts[i].at;
        g[0] = 1;                                /* RP: once */
        g[1] = (uint8_t)(luts[i].vs << 6 | n);   /* phase A */
        g[2] = (uint8_t)(VS_VSS << 6 | (tail & 0x3F)); /* phase B: 0 V, `tail` frames */
        g[5] = 1;                                /* SR AB: once */
    }
    lut[224] = rate;
}

/* The OTP's voltages and the rest for the real temperature, loaded before
 * an own LUT is written over its waveform. 0xB1 leaves the clock off, so
 * the next refresh turns it and the analog supply on again (0xCC). */
static esp_err_t load_otp(void)
{
    if (otp_loaded) return ESP_OK;
    ESP_RETURN_ON_ERROR(update(0xB1, 1000), TAG, "load OTP");
    otp_loaded = true;
    analog_on = false;
    return ESP_OK;
}

static esp_err_t write_lut(bool clean, uint8_t n_frames, uint8_t rate, uint8_t tail)
{
    static uint8_t lut[LUT_BYTES];
    custom_lut(lut, clean, n_frames, rate, tail);
    for (int i = 0; i < 2; i++)
        ESP_RETURN_ON_ERROR(cmd(0x32 | sides[i], lut, sizeof lut), TAG, "LUT");
    return ESP_OK;
}

/* Make the chosen waveform the controllers' own before a partial refresh. */
static esp_err_t prepare_lut(void)
{
    if (variant == 0 || lut_ready) return ESP_OK;
    if (variant == 1) {
        ESP_RETURN_ON_ERROR(CMD(0x1A, temp, 0x00), TAG, "temperature");
        /* 0x99: load display mode 2's LUT (0x91 would load mode 1's). */
        ESP_RETURN_ON_ERROR(update(0x99, 1000), TAG, "load LUT");
        otp_loaded = false; /* the hot waveform is not the real one */
        analog_on = false;
    } else {
        ESP_RETURN_ON_ERROR(load_otp(), TAG, "OTP");
        ESP_RETURN_ON_ERROR(write_lut(false, frames, fr, 0), TAG, "own LUT");
    }
    lut_ready = true;
    ESP_LOGI(TAG, "waveform %d ready (temp 0x%02x, %d frames, fr 0x%02x, polarity %d)", variant,
             temp, frames, fr, polarity);
    return ESP_OK;
}

/* One refresh of the rows of `img` that differ from what is shown (all of
 * it for a full one). */
static esp_err_t refresh(const uint8_t (*img)[EPD_STRIDE], bool full, int64_t *us, int *rows)
{
    int64_t t0 = esp_timer_get_time();
    /* With the analog supply still on from a partial refresh or a grey
     * push (less than ANALOG_OFF_MS ago), a full refresh drew what the RAM
     * held before the image written for it: seen 2026-12-08 in grey mode,
     * every time the full refresh came within 3 s of a push and never
     * after, the last push's mask coming out black. Turning the supply off
     * before writing the image makes it draw the image. */
    if (full && analog_on) {
        ESP_RETURN_ON_ERROR(update(UPD_OFF, 1000), TAG, "analog off");
        analog_on = false;
    }
    *rows = write_changed(0x24, img, full);
    if (*rows < 0) return ESP_FAIL;
    if (full) {
        /* Mode 1 drives every pixel to its colour; the old RAM is not
         * used (0x21: bypass it as 0). */
        ESP_RETURN_ON_ERROR(CMD(0x21, 0x40, CASCADE), TAG, "update control");
        full_running = true;
        const esp_err_t err = update(UPD_FULL, BUSY_TIMEOUT_MS);
        full_running = false;
        ESP_RETURN_ON_ERROR(err, TAG, "full refresh");
        analog_on = false;
        lut_ready = false;
        otp_loaded = false;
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
    return write_changed(0x26, img, full) < 0 ? ESP_FAIL : ESP_OK;
}

/* The cleaning pass: the RAMs already agree (old = new = what is shown),
 * so in display mode 2 every pixel takes the WW or BB LUT. */
static esp_err_t clean(int64_t *us)
{
    int64_t t0 = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(load_otp(), TAG, "OTP");
    ESP_RETURN_ON_ERROR(write_lut(true, clean_frames, fr, 0), TAG, "cleaning LUT");
    lut_ready = false; /* the typing LUT is written again before the next */
    ESP_RETURN_ON_ERROR(CMD(0x21, 0x00, CASCADE), TAG, "update control");
    ESP_RETURN_ON_ERROR(update(analog_on ? 0x0C : 0xCC, BUSY_TIMEOUT_MS), TAG, "cleaning");
    analog_on = true;
    *us = esp_timer_get_time() - t0;
    return ESP_OK;
}

/* A copy of `wanted` taken under the lock (take_wanted), used without it:
 * its planes, kept up to date row by row, and `mono`, the same in black and
 * white, the greys as the patterns e200_fb_mono_row gives (typing's
 * refresh). `next` is one bit a pixel too: the image a refresh is to show. */
EXT_RAM_BSS_ATTR static uint8_t next_hi[EPD_H][EPD_STRIDE], next_lo[EPD_H][EPD_STRIDE];
EXT_RAM_BSS_ATTR static uint8_t mono[EPD_H][EPD_STRIDE];
EXT_RAM_BSS_ATTR static uint8_t next[EPD_H][EPD_STRIDE];
static bool took[EPD_H]; /* the rows the last take_wanted copied */

/* The rows of the editor's screen that changed into next_hi and next_lo
 * (marked in `took`), and in black and white into mono; the keys drawn
 * into *keys when asked for. Copying only those keeps each scan's work
 * small: the planes are in PSRAM. */
static void take_wanted(key_times *keys)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int y = 0; y < EPD_H; y++) {
        took[y] = wanted_rows[y];
        if (!took[y]) continue;
        memcpy(next_hi[y], wanted_hi[y], EPD_STRIDE);
        memcpy(next_lo[y], wanted_lo[y], EPD_STRIDE);
        wanted_rows[y] = false;
    }
    wanted_new = false;
    if (keys) {
        *keys = drawn;
        drawn.n = 0;
    }
    xSemaphoreGive(lock);
    const e200_fb view = {.width = EPD_W, .height = EPD_H, .stride = EPD_STRIDE,
                          .format = E200_FB_FORMAT_GREY2, .hi = &next_hi[0][0],
                          .lo = &next_lo[0][0]};
    for (int y = 0; y < EPD_H; y++)
        if (took[y]) e200_fb_mono_row(&view, y, mono[y]);
}

/* A pixel's shade in the screen taken, E200_SHADE_W to E200_SHADE_K. */
static unsigned next_shade(int x, int y)
{
    const unsigned bit = 7u - (unsigned)(x & 7);
    return ((next_hi[y][x >> 3] >> bit) & 1u) << 1 | ((next_lo[y][x >> 3] >> bit) & 1u);
}

/* Bench screens (E9a), for measuring the panel with a camera
 * (tools/ink_camera.py): while one is asked for, it is on the glass in
 * place of what the editor draws, put up by a full refresh; asking for none
 * ('0') brings the editor's screen back the same way. A set bit is ink.
 *   'w'  all white
 *   'k'  all black
 *   'm'  markers: 16 x 16 black squares centred at x = 24 + 124 i (i 0-6),
 *        y = 24, 136, 248, and one more at (60, 24) that tells left from
 *        right; tools/ink_camera.py has the same list
 *   'r'  the markers, and between their rows blocks 80 dots square at
 *        x = 40, 130, 220, 310 and 410, 500, 590, 680: from y 40 lines 1,
 *        2 and 4 dots wide with gaps as wide and a checkerboard of single
 *        dots, the lines vertical; from y 152 the same, the lines
 *        horizontal */
static volatile int bench_want;  /* the screen asked for, 0 for the editor's */
static int bench_shown;          /* the one on the glass (display task) */

static void ink(uint8_t (*img)[EPD_STRIDE], int x, int y)
{
    if (x >= 0 && x < EPD_W && y >= 0 && y < EPD_H) img[y][x >> 3] |= (uint8_t)(0x80u >> (x & 7));
}

static void ink_rect(uint8_t (*img)[EPD_STRIDE], int x0, int y0, int w, int h)
{
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) ink(img, x, y);
}

static void bench_draw(uint8_t (*img)[EPD_STRIDE], int screen)
{
    memset(img, screen == 'k' ? 0xFF : 0x00, (size_t)EPD_H * EPD_STRIDE);
    if (screen == 'h') { /* the left half black: light scattered across the edge */
        for (int y = 0; y < EPD_H; y++) memset(img[y], 0xFF, EPD_W / 2 / 8);
        for (int y = 0; y < EPD_H; y++)
            for (int x = EPD_W / 2 / 8 * 8; x < EPD_W / 2; x++) ink(img, x, y);
        return;
    }
    if (screen != 'm' && screen != 'r') return;
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 7; i++) ink_rect(img, 24 + 124 * i - 8, 24 + 112 * j - 8, 16, 16);
    ink_rect(img, 60 - 8, 24 - 8, 16, 16);
    if (screen != 'r') return;
    static const int widths[] = {1, 2, 4};
    static const int xs[] = {40, 130, 220, 310, 410, 500, 590, 680};
    for (int row = 0; row < 2; row++) {
        const int y0 = row ? 152 : 40;
        for (int b = 0; b < 8; b++) {
            const int kind = b % 4; /* 0-2 lines of widths[kind], 3 checkerboard */
            for (int u = 0; u < 80; u++)
                for (int v = 0; v < 80; v++) {
                    const int across = row ? v : u; /* the line's width runs across it */
                    const bool on = kind < 3 ? (across / widths[kind]) % 2 == 0 : (u + v) % 2 == 0;
                    if (on) ink(img, xs[b] + u, y0 + v);
                }
        }
    }
}

/* ---- grey (E9b) ----
 *
 * Four shades, K (black), D, L and W (white), after InkBoy's grayscale mode
 * (step E9): no waveform of its own per shade, but pushes of E6's own
 * waveform towards black (VSH1) or white (VSL), whose length sets where a
 * pixel ends. A pixel going from one shade to another gets
 * gframes[prev * 16 + from * 4 + to] frames, `prev` the shade it had before
 * `from` (W for W after a full refresh): where a pixel came from changes
 * how far a push takes it, by up to 10 L* for a grey, given as
 * scans of 32, 16, 8, 4, 2 and 1 frames in that order, each pixel taking
 * part in the scans whose bits its count has: 63 frames at most, in six
 * scans, at grey mode's own frame rate (gfr), each push followed by gtail
 * frames of 0 V.
 * The two RAMs are masks for each scan rather than images: a pixel to push
 * towards black has old white and new black (the LUT for white to black),
 * one to push towards white old black and new white, the rest old and new
 * white (the WW LUT, which drives nothing). Both RAMs are written whole for
 * every scan (grey_show says why). What the glass shows lives only in
 * gstate: each pixel's shade and the one it had before (both W after a
 * full refresh); gpend holds its frames while a screen goes up.
 *
 * Bench only, over the console (port_display_command 'G', 'i', 'd'):
 * grey mode is entered by a full refresh to white and left by a full
 * refresh of the editor's screen, the OTP's balanced waveform, which is the
 * counterweight to the one-way pushes. While it is on, the editor's
 * flushes, the cleaning pass and short idle are ignored; deep standby ends
 * it. */
#define G_K 0
#define G_D 1
#define G_L 2
#define G_W 3
#define G_SHADE(s)  ((s) & 3u)
#define G_PREV(s)   (((s) >> 2) & 3u)
#define G_STATE(shade, prev) ((uint8_t)((shade) | (prev) << 2))
#define G_SCANS     6 /* of 32, 16, 8, 4, 2 and 1 frames */
#define G_MAX       63

/* A pixel's shade and the shade before it, and while a screen goes up the
 * frames it is pushed (0-63): towards white when its shade is lighter
 * than the one before. */
EXT_RAM_BSS_ATTR static uint8_t gstate[EPD_H][EPD_W];
EXT_RAM_BSS_ATTR static uint8_t gpend[EPD_H][EPD_W];
/* A scan's masks, one bit a pixel as in the framebuffer: a set bit is a
 * pixel pushed towards black (new RAM) or towards white (old RAM). */
EXT_RAM_BSS_ATTR static uint8_t gpush_k[EPD_H][EPD_STRIDE], gpush_w[EPD_H][EPD_STRIDE];

/* Frames from a shade to a shade, by the shade before (prev * 16 + from * 4
 * + to), at grey mode's frame rate 0x77 with four frames of 0 V after each
 * push. Fitted with the camera on 2026-12-08 (tools/ink_camera.py tune,
 * then fit on random walks, Port-CrowPanel-579.md); the room's temperature
 * was not recorded. */
static uint8_t gframes[64] = {
     0,  8, 16, 63, /* K after a full refresh (the scan engine), as K reached from W */
    29,  0,  8, 56, /* D reached from K */
    37,  8,  0, 41, /* L reached from K */
    62, 17,  9,  0, /* W reached from K */
     0,  8, 16, 63, /* K reached from D */
     0,  0,  0,  0, /* (unused) */
    46, 12,  0, 37, /* L reached from D */
    63, 19, 11,  0, /* W reached from D */
     0,  8, 16, 63, /* K reached from L */
    36,  0,  7, 45, /* D reached from L */
     0,  0,  0,  0, /* (unused) */
    63, 19, 11,  0, /* W reached from L */
     0,  8, 16, 63, /* K reached from W */
    41,  0,  7, 39, /* D reached from W */
    57, 15,  0, 19, /* L reached from W */
    63, 19,  8,  0, /* W after a full refresh */
};
static volatile int gframes_index;
/* The frame rate byte of grey mode's pushes (E9e), its own: typing keeps
 * `fr`. And the frames a sweep's first cell takes (cell i: base + i). */
static volatile uint8_t gfr = 0x77; /* a frame about 9 ms (0x44: 15 ms) */
static volatile uint8_t gsweep_base;
/* Frames of 0 V after each push (E9e). A pixel keeps the voltage of its
 * last frame when an update ends, and goes on moving until it leaks away,
 * unless a later scan drives it to 0 V; without these frames a shade
 * depended on whether other scans came after its push (dark grey L* 45
 * over the whole panel, 53 in the transition grid; 53 and 56 with them,
 * the rest the camera's flare at the cells' white edges). */
static volatile uint8_t gtail = 4;
/* The random screen's seed (E9d): 'x' gives each cell of the grid a shade
 * of its own, so that screens one after another take every cell along a
 * random path of shades. tools/ink_camera.py has the same hash. */
static volatile uint8_t gseed;

static int grey_random_shade(int seed, int cell)
{
    uint32_t h = (uint32_t)seed * 0x9E3779B1u + (uint32_t)cell * 0x85EBCA6Bu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return (int)(h & 3u);
}
static volatile int grey_cmd; /* a grey screen asked for, done by the display task */
static bool grey_on;
static volatile bool off_asked; /* deep standby: grey mode ends */
static volatile bool off_done;  /* the glass has the last screen, the controllers asleep */
static bool need_init = true;

/* The cells of the transition grid: rows are the shade a cell comes from
 * (phase 'a'), columns the shade it goes to (phase 'b'), K D L W from the
 * top and from the left; one grid on each controller's half. The same
 * numbers are in tools/ink_camera.py. */
#define CELL_X(half, c) ((half) * 396 + 8 + (c) * 96)
#define CELL_Y(r)       (8 + (r) * 66)
#define CELL_W          88
#define CELL_H          58

/* For the text screens: the editor's screen, taken when one is asked for;
 * anything not white is its text. */
static bool inked(int x, int y)
{
    return next_shade(x, y) != E200_SHADE_W;
}

/* The grid's cell at a dot: half * 16 + row * 4 + column, or -1. */
static int grey_cell_at(int x, int y)
{
    const int half = x >= 396;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (x >= CELL_X(half, c) && x < CELL_X(half, c) + CELL_W && y >= CELL_Y(r) &&
                y < CELL_Y(r) + CELL_H)
                return half * 16 + r * 4 + c;
    return -1;
}

static int grey_shade_at(int screen, int x, int y)
{
    switch (screen) {
    case 'k': return G_K; /* the whole panel one shade */
    case 'd': return G_D;
    case 'l': return G_L;
    case 't': return inked(x, y) ? G_D : G_W; /* the editor's text in a shade */
    case 'u': return inked(x, y) ? G_L : G_W;
    case 'v': return inked(x, y) ? G_K : G_W;
    default: break;
    }
    if (screen == 's') return (x % 396) / 99; /* stripes K D L W on each half */
    /* A block of D ('q') or L ('j') from the left edge, 4 * gseed dots wide:
     * how a shade depends on how much of the panel moves with it. */
    if (screen == 'q' || screen == 'j') return x < 4 * gseed ? (screen == 'q' ? G_D : G_L) : G_W;
    if (screen == 'a' || screen == 'b') {
        const int cell = grey_cell_at(x, y);
        if (cell >= 0) return screen == 'a' ? cell % 16 / 4 : cell % 4;
    }
    if (screen == 'x') {
        const int cell = grey_cell_at(x, y);
        if (cell >= 0) return grey_random_shade(gseed, cell);
    }
    return G_W;
}

static esp_err_t wake_controllers(void)
{
    if (!need_init && !asleep) return ESP_OK;
    ESP_RETURN_ON_ERROR(controllers_init(), TAG, "init");
    ESP_RETURN_ON_ERROR(write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1), TAG,
                        "old RAM");
    need_init = false;
    asleep = false;
    return ESP_OK;
}

/* Grey mode on: a full refresh to white, every pixel W. */
static esp_err_t grey_enter(void)
{
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    memset(next, 0, sizeof next);
    int64_t us = 0;
    int rows = 0;
    ESP_RETURN_ON_ERROR(refresh((const uint8_t(*)[EPD_STRIDE])next, true, &us, &rows), TAG,
                        "full refresh");
    memset(shown, 0, sizeof shown);
    memset(gstate, G_STATE(G_W, G_W), sizeof gstate);
    grey_on = true;
    lut_ready = false;
    ESP_LOGI(TAG, "grey mode on: %lld ms", (long long)(us / 1000));
    return ESP_OK;
}

/* Every pixel to the shade screen `screen` gives it, by scans of 32, 16, 8, 4,
 * 2 and 1 frames. */
static esp_err_t grey_show(int screen)
{
    if (!grey_on) ESP_RETURN_ON_ERROR(grey_enter(), TAG, "grey on");
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    if (screen == 't' || screen == 'u' || screen == 'v') take_wanted(NULL);
    int moving = 0;
    memset(gpend, 0, sizeof gpend);
    if (screen == 'n' || screen == 'N') {
        /* A sweep for calibration (E9c): the grid's cells pushed towards
         * black ('n') or white ('N'), as many frames as the cell's number
         * (left half 0-15, right half 16-31, each row by row) plus
         * gsweep_base; their shade is not one of the four after, so 'W'
         * comes next. */
        const int base = gsweep_base;
        for (int y = 0; y < EPD_H; y++)
            for (int x = 0; x < EPD_W; x++) {
                const int cell = grey_cell_at(x, y);
                if (cell < 0 || base + cell == 0) continue;
                /* The direction is what the masks read: lighter than before. */
                gstate[y][x] = screen == 'N' ? G_STATE(G_W, G_K) : G_STATE(G_K, G_W);
                gpend[y][x] = (uint8_t)(base + cell > G_MAX ? G_MAX : base + cell);
                moving++;
            }
    }
    for (int y = 0; y < EPD_H && screen != 'n' && screen != 'N'; y++)
        for (int x = 0; x < EPD_W; x++) {
            const uint8_t st = gstate[y][x];
            const unsigned from = G_SHADE(st), to = (unsigned)grey_shade_at(screen, x, y);
            if (from == to) continue;
            const unsigned n = gframes[G_PREV(st) * 16 + from * 4 + to] & G_MAX;
            gstate[y][x] = G_STATE(to, from);
            gpend[y][x] = (uint8_t)n;
            moving += n != 0;
        }
    ESP_RETURN_ON_ERROR(load_otp(), TAG, "OTP");
    lut_ready = false; /* the typing LUT is written again after grey mode */
    ESP_RETURN_ON_ERROR(CMD(0x21, 0x00, CASCADE), TAG, "update control");
    ESP_RETURN_ON_ERROR(CMD(0x3C, 0x80), TAG, "border");
    const int64_t t0 = esp_timer_get_time();
    int64_t t_mask = 0, t_write = 0, t_drive = 0;
    int scans = 0;
    for (int k = G_SCANS - 1; k >= 0; k--) {
        int64_t t = esp_timer_get_time();
        int pushed = 0;
        memset(gpush_k, 0, sizeof gpush_k);
        memset(gpush_w, 0, sizeof gpush_w);
        for (int y = 0; y < EPD_H; y++)
            for (int x = 0; x < EPD_W; x++) {
                if (!(gpend[y][x] >> k & 1u)) continue;
                const uint8_t st = gstate[y][x];
                const uint8_t bit = (uint8_t)(0x80u >> (x & 7));
                if (G_SHADE(st) > G_PREV(st)) gpush_w[y][x >> 3] |= bit;
                else gpush_k[y][x >> 3] |= bit;
                pushed++;
            }
        t_mask += esp_timer_get_time() - t;
        if (!pushed) continue;
        /* Both RAMs whole every scan: a pixel pushed towards black is
         * (old 0, new 1) and takes LUT_BW, one towards white (1, 0) LUT_WB,
         * one held (0, 0) LUT_WW. Writing only the rows where a mask had
         * changed since the scan before left pushes undone (seen 2026-12-07:
         * the RAMs after an update in display mode 2 are not simply what
         * was written, nor the new RAM copied into the old). */
        t = esp_timer_get_time();
        ESP_RETURN_ON_ERROR(write_lut(false, (uint8_t)(1u << k), gfr, gtail), TAG, "push LUT");
        ESP_RETURN_ON_ERROR(write_rows(0x24, (const uint8_t(*)[EPD_STRIDE])gpush_k, 0, EPD_H - 1),
                            TAG, "new RAM");
        ESP_RETURN_ON_ERROR(write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])gpush_w, 0, EPD_H - 1),
                            TAG, "old RAM");
        t_write += esp_timer_get_time() - t;
        t = esp_timer_get_time();
        ESP_RETURN_ON_ERROR(update(analog_on ? 0x0C : 0xCC, BUSY_TIMEOUT_MS), TAG, "push");
        analog_on = true;
        t_drive += esp_timer_get_time() - t;
        scans++;
    }
    ESP_LOGI(TAG, "grey %c on the glass: %d pixels moved, %d scans, %lld ms (masks %lld, "
                  "writes %lld, drives %lld)", screen, moving, scans,
             (long long)((esp_timer_get_time() - t0) / 1000), (long long)(t_mask / 1000),
             (long long)(t_write / 1000), (long long)(t_drive / 1000));
    return ESP_OK;
}

static esp_err_t engine_enter(bool white);
/* The scan engine shows the editor's screen (the product); the bench may
 * switch it off ('E' 'S' '0') for typing's own refresh, and grey mode
 * stops it until grey mode ends. */
static volatile bool engine_wanted = true;

/* Grey mode off: the editor's screen by a full refresh, the engine's when
 * the engine is wanted. */
static esp_err_t grey_leave(void)
{
    if (engine_wanted) {
        grey_on = false;
        ESP_RETURN_ON_ERROR(engine_enter(false), TAG, "engine");
        ESP_LOGI(TAG, "grey 0 on the glass");
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    take_wanted(NULL);
    memcpy(next, mono, sizeof next);
    if (bench_want) bench_draw(next, bench_want);
    /* The RAMs hold masks: the old RAM must be what a full refresh leaves. */
    int64_t us = 0;
    int rows = 0;
    ESP_RETURN_ON_ERROR(refresh((const uint8_t(*)[EPD_STRIDE])next, true, &us, &rows), TAG,
                        "full refresh");
    memcpy(shown, next, sizeof shown);
    bench_shown = bench_want;
    grey_on = false;
    ESP_LOGI(TAG, "grey 0 on the glass: %lld ms", (long long)(us / 1000));
    return ESP_OK;
}

/* ---- the scan engine (E10a, in the product since E10e) ----
 *
 * After InkBoy's: instead of refreshing an image, the display task keeps
 * every pixel moving towards a target shade, one scan at a time, and takes
 * new targets between scans. The targets are the editor's screen, its four
 * shades, or on the bench a grey screen ('G' while the engine is on).
 * A pixel's move is the grey table's (gframes, by the shade before, the
 * shade and the target), started when the pixel is still and its target
 * differs from its shade; a target that changes during a move waits until
 * the move is done. Each scan drives the pixels that still have at least
 * s frames to go by s frames, s the largest power of two not above the
 * largest count left and not above emax: as in grey_show, a batch of moves
 * goes as scans of 32, 16, 8, 4, 2 and 1 frames (emax 32), but new moves
 * can join at any scan, and with a smaller emax the first scan of a key's
 * text comes sooner. Only rows with pixels still moving, and those that
 * did in the scan before, are written: both RAMs, masks as in grey mode,
 * every such row each scan, as the controllers do not keep the RAMs as
 * written across an update (grey_show).
 *
 * A full refresh (a new screen, after many changes, at the start) puts up
 * the black of the screen and white everywhere else; the greys then move
 * from white like any change. The engine is on from the start. Over the
 * console: 'E' 'S' '0' off (a full refresh, typing's own refresh again)
 * and '1' on again; 'E' 'M' the largest scan in frames (1-63), which Setup
 * sets too (e200_hal_ink_style: 8 crisp, 4 soft). Grey mode's frame rate,
 * frames of 0 V and frame table are the engine's too. A bench screen ('E'
 * 'T') is put up by a full refresh and holds the glass until '0'. */
static bool engine_on;
static volatile int engine_cmd;      /* '1', '0' or 'W', done by the display task */
static volatile int engine_screen;   /* a grey screen's letter, 0 for the editor's */
static volatile bool engine_retarget; /* engine_screen changed */
/* 8 frames chosen 2026-12-08 (E10a): a key on the glass in 105-108 ms
 * (median) against 117-120 ms for typing's refresh; 4 frames 69-72 ms, the
 * text appearing softly and turning black a moment later (Setup's soft). */
#define EMAX_CRISP 8
#define EMAX_SOFT  4
static volatile uint8_t emax = EMAX_CRISP;
/* Frames of 0 V once the engine has nothing left to move ('E' 'Z'): with
 * scans back to back, a pixel a scan leaves alone is at 0 V during the
 * next one, so the frames of 0 V after each scan (gtail) can be left out
 * (E10a), and only the last scan needs them. */
static volatile uint8_t efinal = 4;
/* Frames added to a move to black ('E' 'K') and to white ('E' 'W'), beyond
 * the grey table's 63 at most (E10a, 2026-12-08): with the table alone
 * typed text came out at about 80% of a full refresh's darkness; 32 more
 * each way gave 97%, no more ghost after erasing than before typing, and
 * the greys as before (64 each way: 105%, but dark grey reached from the
 * deeper black and white split into 48 and 62). */
static volatile uint8_t eblack = 32;
static volatile uint8_t ewhite = 32;
EXT_RAM_BSS_ATTR static uint8_t gtarget[EPD_H][EPD_W];
/* Frames a pixel has had of its move so far, for turning it back. */
EXT_RAM_BSS_ATTR static uint8_t gdone[EPD_H][EPD_W];
/* A move between black and white whose target flips back before it is
 * done turns at once, with the frames it had plus erev ('E' 'V'): waiting
 * for the end of the move left a black block in every cell the Terminal's
 * cursor passed while typing (seen by the owner, 2026-12-08). */
static volatile uint8_t erev = 8;
/* Greys held while the screen keeps changing ('E' 'H', in tens of ms; 0
 * never): for this long after a change taken from the editor no pixel
 * starts a move to a grey, and no grey scan runs, so that a key waits
 * neither for a grey scan nor for planning the whole screen's grey edges
 * after a new screen (E11d: 210-250 ms a key against 120 while they
 * settled). Black and white move at once; the greys follow once typing
 * pauses (E11e). */
static volatile uint8_t ehold = 60;
static int64_t changed_at; /* the last change taken from the editor */
/* The most frames a pixel of the row has left, of those going to K or W
 * and of those going to D or L. */
static uint8_t row_max_bw[EPD_H], row_max_g[EPD_H];
static bool row_open[EPD_H];       /* a pixel of the row is moving or not at its target */
static bool row_masked[EPD_H];     /* the last scan wrote masks into the row */
static bool row_new[EPD_H];        /* its targets changed since it was planned */
static bool row_held[EPD_H];       /* a pixel of the row waits to start a grey move */
static bool row_restart[EPD_H];    /* a pixel of it is to start another move when this one ends */
static bool zero_due;              /* a scan's pixels still want their frames of 0 V */
static uint8_t lut_frames = 0xFF;  /* the scan size of the LUT loaded, 0xFF none */
static uint8_t lut_tail;           /* and its frames of 0 V */
static bool engine_announce;       /* log the grey screen when it has settled */

/* What the engine is doing since it last had nothing to do: for the log. */
static struct {
    int64_t start, first_end;
    int scans, frames;
    int64_t t_plan, t_write, t_drive;
    key_times keys;
} eb;

/* The grey table's shade (G_K first) of the framebuffer's (E200_SHADE_W
 * first). */
#define G_OF(shade) (3u - (shade))

/* New targets from the editor's screen: the rows that changed since they
 * were last taken, or all of them. Returns whether any row changed. */
static bool engine_targets_from_editor(bool all)
{
    if (!all && !wanted_new) return false; /* read without the lock: a flush also wakes the task */
    key_times keys;
    take_wanted(&keys);
    key_times_add(&eb.keys, &keys);
    bool any = false;
    for (int y = 0; y < EPD_H; y++) {
        if (!all && !took[y]) continue;
        for (int x = 0; x < EPD_W; x++) gtarget[y][x] = (uint8_t)G_OF(next_shade(x, y));
        row_open[y] = true;
        row_new[y] = true;
        any = true;
    }
    return any;
}

static void engine_targets_from_screen(int screen)
{
    if (screen == 't' || screen == 'u' || screen == 'v') take_wanted(NULL);
    for (int y = 0; y < EPD_H; y++) {
        for (int x = 0; x < EPD_W; x++) gtarget[y][x] = (uint8_t)grey_shade_at(screen, x, y);
        row_open[y] = true;
        row_new[y] = true;
    }
}

/* Start the moves of still pixels whose target differs from their shade;
 * with `hold`, none to a grey. Only rows that can start one are looked at:
 * those with new targets, those with a pixel to move again once its move
 * ends, and those with greys held once the hold is over. A row whose
 * pixels are only moving is left to engine_scan, which counts their frames
 * down: looking at the whole screen before each scan took 75 ms a scan
 * after a new screen, and a key waited for it (E11e). */
static void engine_plan(bool hold)
{
    for (int y = 0; y < EPD_H; y++) {
        if (!row_open[y]) continue;
        if (!row_new[y] && !row_restart[y] && !(row_held[y] && !hold)) continue;
        row_new[y] = false;
        unsigned most_bw = 0, most_g = 0;
        bool open = false, held = false, restart = false;
        for (int x = 0; x < EPD_W; x++) {
            unsigned left = gpend[y][x];
            const unsigned to = gtarget[y][x];
            const unsigned going_to = G_SHADE(gstate[y][x]);
            if (left && going_to != to && (to == G_K || to == G_W) &&
                (going_to == G_K || going_to == G_W)) {
                /* Turned back half-way: as far back as it went, and a little more. */
                const unsigned n = gdone[y][x] + erev;
                left = n > 255 ? 255 : n;
                gstate[y][x] = G_STATE(to, going_to);
                gpend[y][x] = (uint8_t)left;
                gdone[y][x] = 0;
            } else if (!left && going_to != to && hold && (to == G_D || to == G_L)) {
                held = true; /* until typing pauses */
            } else if (!left && going_to != to) {
                const uint8_t st = gstate[y][x];
                const unsigned from = G_SHADE(st);
                left = gframes[G_PREV(st) * 16 + from * 4 + to] & G_MAX;
                if (to == G_K) left = left + eblack > 255 ? 255 : left + eblack;
                if (to == G_W) left = left + ewhite > 255 ? 255 : left + ewhite;
                gstate[y][x] = G_STATE(to, from);
                gpend[y][x] = (uint8_t)left;
                gdone[y][x] = 0;
            }
            const unsigned going = G_SHADE(gstate[y][x]);
            if (going == G_D || going == G_L) {
                if (left > most_g) most_g = left;
            } else if (left > most_bw) {
                most_bw = left;
            }
            if (left || going != to) open = true;
            if (left && going != to) restart = true;
        }
        row_max_bw[y] = (uint8_t)most_bw;
        row_max_g[y] = (uint8_t)most_g;
        row_open[y] = open;
        row_held[y] = held;
        row_restart[y] = restart;
    }
}

/* Both RAMs of rows y0-y1 from the masks. */
static esp_err_t engine_write(int y0, int y1)
{
    ESP_RETURN_ON_ERROR(write_rows(0x24, (const uint8_t(*)[EPD_STRIDE])gpush_k, y0, y1), TAG,
                        "new RAM");
    return write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])gpush_w, y0, y1);
}

/* One scan, if any pixel is moving (with `hold`, only to black or white);
 * *did says whether there was one. */
static esp_err_t engine_scan(bool *did, bool hold)
{
    *did = false;
    int64_t t = esp_timer_get_time();
    /* Moves to black or white first, in scans of at most emax frames and
     * no frames of 0 V: where a push ends anyway, so typing goes fast. Moves
     * to a grey only when none of those is left, as grey mode's batches
     * (32, 16, ... frames, gtail frames of 0 V after each): split into
     * smaller scans, the same frames moved a pixel less (walks 2026-12-08:
     * in scans of 8 dark grey 61 rather than 55, of 4 black 44). */
    unsigned most_bw = 0, most_g = 0;
    for (int y = 0; y < EPD_H; y++) {
        if (row_max_bw[y] > most_bw) most_bw = row_max_bw[y];
        if (row_max_g[y] > most_g) most_g = row_max_g[y];
    }
    if (!most_bw && (!most_g || hold)) return ESP_OK;
    const bool grey = most_bw == 0;
    const unsigned most = grey ? most_g : most_bw, cap = grey ? G_MAX : emax;
    unsigned s = 1;
    while (s * 2 <= most && s * 2 <= cap) s *= 2;

    bool row_now[EPD_H];
    for (int y = 0; y < EPD_H; y++) {
        row_now[y] = false;
        const unsigned row_most = grey ? row_max_g[y] : row_max_bw[y];
        if (row_most < s && !row_masked[y]) continue;
        memset(gpush_k[y], 0, EPD_STRIDE);
        memset(gpush_w[y], 0, EPD_STRIDE);
        if (row_most < s) continue; /* written as held: it was pushed in the last scan */
        unsigned left_bw = 0, left_g = 0;
        for (int x = 0; x < EPD_W; x++) {
            unsigned left = gpend[y][x];
            const uint8_t st = gstate[y][x];
            const bool to_grey = G_SHADE(st) == G_D || G_SHADE(st) == G_L;
            if (left >= s && to_grey == grey) {
                const uint8_t bit = (uint8_t)(0x80u >> (x & 7));
                if (G_SHADE(st) > G_PREV(st)) gpush_w[y][x >> 3] |= bit;
                else gpush_k[y][x >> 3] |= bit;
                left -= s;
                gpend[y][x] = (uint8_t)left;
                const unsigned done = gdone[y][x] + s;
                gdone[y][x] = (uint8_t)(done > 255 ? 255 : done);
            }
            if (to_grey) {
                if (left > left_g) left_g = left;
            } else if (left > left_bw) {
                left_bw = left;
            }
        }
        row_max_bw[y] = (uint8_t)left_bw;
        row_max_g[y] = (uint8_t)left_g;
        row_now[y] = true;
    }
    eb.t_plan += esp_timer_get_time() - t;

    if (asleep || need_init) {
        /* The RAMs were lost: both hold what is shown (old = new, held). */
        ESP_RETURN_ON_ERROR(controllers_init(), TAG, "init");
        ESP_RETURN_ON_ERROR(write_rows(0x24, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1),
                            TAG, "new RAM");
        ESP_RETURN_ON_ERROR(write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1),
                            TAG, "old RAM");
        asleep = false;
        need_init = false;
        for (int y = 0; y < EPD_H; y++) row_masked[y] = false;
    }
    t = esp_timer_get_time();
    if (!otp_loaded) lut_frames = 0xFF;
    ESP_RETURN_ON_ERROR(load_otp(), TAG, "OTP");
    /* Frames of 0 V after the push only in grey scans: without them the
     * greys spread twice as wide (walks 2026-12-08), black and white did
     * not. */
    const uint8_t tail = grey ? gtail : 0;
    if (lut_frames != s || lut_tail != tail) {
        ESP_RETURN_ON_ERROR(write_lut(false, (uint8_t)s, gfr, tail), TAG, "scan LUT");
        lut_frames = (uint8_t)s;
        lut_tail = tail;
    }
    lut_ready = false; /* typing's LUT is written again after the engine */
    ESP_RETURN_ON_ERROR(CMD(0x21, 0x00, CASCADE), TAG, "update control");
    ESP_RETURN_ON_ERROR(CMD(0x3C, 0x80), TAG, "border");
    /* Runs of rows to write: those pushed now and those pushed last time. */
    for (int y = 0; y < EPD_H;) {
        if (!row_now[y] && !row_masked[y]) {
            y++;
            continue;
        }
        int a = y, b = y, quiet = 0;
        for (y++; y < EPD_H && quiet < RUN_GAP; y++) {
            if (row_now[y] || row_masked[y]) {
                b = y;
                quiet = 0;
            } else {
                quiet++;
            }
        }
        y = b + 1;
        /* Rows between in the run hold: clear their masks. */
        for (int r = a; r <= b; r++)
            if (!row_now[r] && !row_masked[r]) {
                memset(gpush_k[r], 0, EPD_STRIDE);
                memset(gpush_w[r], 0, EPD_STRIDE);
            }
        ESP_RETURN_ON_ERROR(engine_write(a, b), TAG, "masks");
    }
    eb.t_write += esp_timer_get_time() - t;
    t = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(update(analog_on ? 0x0C : 0xCC, BUSY_TIMEOUT_MS), TAG, "scan");
    analog_on = true;
    eb.t_drive += esp_timer_get_time() - t;
    for (int y = 0; y < EPD_H; y++) row_masked[y] = row_now[y];
    eb.scans++;
    eb.frames += (int)s;
    zero_due = true;
    *did = true;
    return ESP_OK;
}

/* A full refresh of `img` (one bit a pixel, a set bit black) with the
 * engine's state to match: every pixel K or W, still, and its target that
 * shade; the caller sets other targets. */
static esp_err_t engine_full(const uint8_t (*img)[EPD_STRIDE], int64_t *us)
{
    int rows = 0;
    ESP_RETURN_ON_ERROR(refresh(img, true, us, &rows), TAG, "full refresh");
    memcpy(shown, img, sizeof shown);
    for (int y = 0; y < EPD_H; y++) {
        for (int x = 0; x < EPD_W; x++) {
            const unsigned s = img[y][x >> 3] & (0x80u >> (x & 7)) ? G_K : G_W;
            gstate[y][x] = G_STATE(s, s);
            gtarget[y][x] = (uint8_t)s;
            gpend[y][x] = 0;
            gdone[y][x] = 0;
        }
        row_max_bw[y] = 0;
        row_max_g[y] = 0;
        row_open[y] = false;
        row_masked[y] = false;
        row_new[y] = false;
        row_held[y] = false;
        row_restart[y] = false;
    }
    lut_frames = 0xFF;
    zero_due = false;
    return ESP_OK;
}

/* Engine on: the editor's screen by a full refresh, its black and white,
 * the greys then moving from white; or, with `white`, the whole panel
 * white (grey 'W'), the targets then white until a grey screen is asked
 * for. */
static esp_err_t engine_enter(bool white)
{
    if (grey_on) grey_on = false;
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    xSemaphoreTake(lock, portMAX_DELAY);
    drawn.n = 0;
    full_asked = false; /* this is the full refresh */
    xSemaphoreGive(lock);
    take_wanted(NULL);
    /* The image: black where the screen is black (both planes set). */
    for (int y = 0; y < EPD_H; y++)
        for (int i = 0; i < EPD_STRIDE; i++)
            next[y][i] = white ? 0 : (uint8_t)(next_hi[y][i] & next_lo[y][i]);
    int64_t us = 0;
    ESP_RETURN_ON_ERROR(engine_full((const uint8_t(*)[EPD_STRIDE])next, &us), TAG, "full");
    if (!white) {
        /* The greys' targets, taken from the same screen. */
        for (int y = 0; y < EPD_H; y++) {
            for (int x = 0; x < EPD_W; x++) gtarget[y][x] = (uint8_t)G_OF(next_shade(x, y));
            row_open[y] = true;
            row_new[y] = true;
        }
    }
    engine_screen = white ? 'w' : 0;
    engine_retarget = false;
    changed_at = esp_timer_get_time(); /* a new screen: its greys wait as after a key */
    bench_shown = 0;
    engine_on = true;
    memset(&eb, 0, sizeof eb);
    ESP_LOGI(TAG, "engine on: %lld ms; at most %d frames a scan, fr 0x%02x, %d frames of 0 V",
             (long long)(us / 1000), emax, gfr, gtail);
    if (white) ESP_LOGI(TAG, "grey W on the glass");
    return ESP_OK;
}

/* A bench screen (E9a) by a full refresh, held until '0'. */
static esp_err_t engine_bench(int screen)
{
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    bench_draw(next, screen);
    int64_t us = 0;
    ESP_RETURN_ON_ERROR(engine_full((const uint8_t(*)[EPD_STRIDE])next, &us), TAG, "full");
    bench_shown = screen;
    ESP_LOGI(TAG, "full refresh rows 0-%d (%d written): %lld ms", EPD_H - 1, EPD_H,
             (long long)(us / 1000));
    return ESP_OK;
}

static esp_err_t engine_leave(void)
{
    engine_on = false;
    ESP_RETURN_ON_ERROR(wake_controllers(), TAG, "wake");
    take_wanted(NULL);
    memcpy(next, mono, sizeof next);
    int64_t us = 0;
    int rows = 0;
    ESP_RETURN_ON_ERROR(refresh((const uint8_t(*)[EPD_STRIDE])next, true, &us, &rows), TAG,
                        "full refresh");
    memcpy(shown, next, sizeof shown);
    bench_shown = 0;
    ESP_LOGI(TAG, "engine off: %lld ms", (long long)(us / 1000));
    return ESP_OK;
}

/* The engine's turn of the display task: new targets, a scan, or idle. */
static esp_err_t engine_step(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool full = full_asked;
    full_asked = false;
    const bool to_sleep = sleep_asked;
    xSemaphoreGive(lock);
    /* A bench screen asked for, or the editor's again after one. */
    const int screen = bench_want;
    if (screen != bench_shown) {
        if (screen) {
            ESP_RETURN_ON_ERROR(engine_bench(screen), TAG, "bench screen");
        } else {
            ESP_RETURN_ON_ERROR(engine_enter(false), TAG, "full");
        }
        ESP_LOGI(TAG, "bench screen %c on the glass", screen ? screen : '0');
        return ESP_OK;
    }
    /* After a failed refresh the glass is not known; and many changes call
     * for the balanced waveform (FULL_EVERY, as for typing's refreshes). */
    if (need_init || (partials >= FULL_EVERY && !screen)) full = true;
    if (full) {
        /* A new screen: a full refresh, the greys then moving again. */
        ESP_RETURN_ON_ERROR(engine_enter(false), TAG, "full");
        return ESP_OK;
    }
    if (screen) {
        /* A bench screen holds the glass: nothing moves. */
    } else if (engine_retarget) {
        engine_retarget = false;
        if (engine_screen) engine_targets_from_screen(engine_screen);
        else engine_targets_from_editor(true);
        engine_announce = true;
    } else if (!engine_screen) {
        /* Each change taken counts as one of typing's refreshes did. */
        if (engine_targets_from_editor(false)) {
            partials++;
            changed_at = esp_timer_get_time();
        }
    }
    const int64_t t = esp_timer_get_time();
    /* Greys held only for the editor's screen, not the bench's. */
    const int64_t hold_us = (int64_t)ehold * 10000;
    const int64_t held_for = !engine_screen && hold_us ? changed_at + hold_us - t : 0;
    const bool hold = held_for > 0;
    engine_plan(hold);
    eb.t_plan += esp_timer_get_time() - t;
    bool did = false;
    if (eb.scans == 0) eb.start = t;
    ESP_RETURN_ON_ERROR(engine_scan(&did, hold), TAG, "scan");
    if (did) {
        const int64_t now = esp_timer_get_time();
        if (eb.scans == 1) eb.first_end = now;
        if (eb.keys.n) {
            printf("[e200-ink] %d keys: %lld to %lld us key to ink; scan %d of %d frames\n",
                   eb.keys.n, (long long)(now - eb.keys.last), (long long)(now - eb.keys.first),
                   eb.scans, lut_frames);
            eb.keys.n = 0;
        }
        return ESP_OK;
    }
    if (zero_due && efinal) {
        /* The last scan's pixels to 0 V: no frames of drive, efinal of 0 V. */
        ESP_RETURN_ON_ERROR(write_lut(false, 0, gfr, efinal), TAG, "0 V LUT");
        lut_frames = 0xFF;
        const int64_t t0 = esp_timer_get_time();
        ESP_RETURN_ON_ERROR(update(analog_on ? 0x0C : 0xCC, BUSY_TIMEOUT_MS), TAG, "0 V");
        analog_on = true;
        eb.t_drive += esp_timer_get_time() - t0;
    }
    zero_due = false;
    if (hold) {
        bool waiting = false;
        for (int y = 0; y < EPD_H && !waiting; y++) waiting = row_held[y] || row_max_g[y];
        if (waiting) {
            /* Greys wait: until the hold ends, or the next change. */
            const int64_t left = changed_at + hold_us - esp_timer_get_time();
            if (left > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(left / 1000 + 1));
            return ESP_OK;
        }
    }
    if (eb.scans) {
        const int64_t now = esp_timer_get_time();
        ESP_LOGI(TAG, "engine settled: %d scans, %d frames, %lld ms (first scan ended at %lld; "
                      "plan %lld, writes %lld, drives %lld)",
                 eb.scans, eb.frames, (long long)((now - eb.start) / 1000),
                 (long long)((eb.first_end - eb.start) / 1000), (long long)(eb.t_plan / 1000),
                 (long long)(eb.t_write / 1000), (long long)(eb.t_drive / 1000));
        memset(&eb, 0, sizeof eb);
    }
    if (engine_announce) {
        engine_announce = false;
        ESP_LOGI(TAG, "grey %c on the glass", engine_screen ? engine_screen : '0');
    }
    /* Nothing moving: the analog supply off after a while, the controllers
     * to sleep when asked; first, after many changes, a full refresh, whose
     * greys the engine then moves before the controllers sleep. */
    if (to_sleep && !asleep && partials >= FULL_AT_IDLE && !screen && !off_asked) {
        ESP_RETURN_ON_ERROR(engine_enter(false), TAG, "full");
        ESP_LOGI(TAG, "full refresh in short idle");
        return ESP_OK;
    }
    if (to_sleep && !asleep) {
        if (analog_on) update(UPD_OFF, 1000);
        analog_on = false;
        CMD(0x10, 0x01);
        asleep = true;
        ESP_LOGI(TAG, "panel asleep");
        if (off_asked) return ESP_OK; /* the display task says it is done */
    }
    if (!ulTaskNotifyTake(pdTRUE, analog_on ? pdMS_TO_TICKS(ANALOG_OFF_MS) : portMAX_DELAY) &&
        analog_on) {
        update(UPD_OFF, 1000);
        analog_on = false;
    }
    return ESP_OK;
}

static void display_task(void *arg)
{
    (void)arg;
    bool clean_due = false; /* partial refreshes since the last cleaning */
    for (;;) {
        /* The scan engine: switched on or off on the bench. */
        const int e = engine_cmd;
        if (e) {
            engine_cmd = 0;
            esp_err_t err = ESP_OK;
            if (e == '1' || e == 'W') err = engine_enter(e == 'W');
            else if (engine_on) err = engine_leave();
            if (err != ESP_OK) goto failed;
            continue;
        }
        /* On from the editor's first flush, and again after grey mode. */
        if (!engine_on && engine_wanted && !grey_on && !grey_cmd && drawn_any && !off_asked) {
            if (engine_enter(false) != ESP_OK) goto failed;
            continue;
        }
        if (engine_on && grey_cmd) {
            /* A screen only grey mode shows (a sweep): grey mode takes over,
             * by its own full refresh, until 'G' '0'. */
            engine_on = false;
            continue;
        }
        if (engine_on) {
            if (off_asked) {
                /* Deep standby: what the editor drew last (the status
                 * row's standby icon) goes on the glass first, without
                 * short idle's full refresh; then the controllers sleep
                 * and the glass keeps it. The board starts afresh, with a
                 * full refresh. */
                xSemaphoreTake(lock, portMAX_DELAY);
                const bool more = wanted_new;
                xSemaphoreGive(lock);
                if (asleep && !more) {
                    if (!off_done) ESP_LOGI(TAG, "deep standby: panel asleep");
                    off_done = true;
                    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                    continue;
                }
                if (engine_step() != ESP_OK) goto failed;
                continue;
            }
            if (engine_step() != ESP_OK) goto failed;
            continue;
        }
        /* Grey mode (E9b) first: a screen asked for, or nothing else. */
        const int g = grey_cmd;
        if (g) {
            grey_cmd = 0;
            esp_err_t err = ESP_OK;
            if (g == 'W') {
                err = grey_enter(); /* a fresh start: full refresh to white */
                if (err == ESP_OK) ESP_LOGI(TAG, "grey W on the glass");
            } else if (g != '0') err = grey_show(g);
            else if (grey_on) err = grey_leave();
            else ESP_LOGI(TAG, "grey 0 on the glass"); /* it was off already */
            if (err != ESP_OK) goto failed;
            clean_due = false;
            continue;
        }
        if (grey_on) {
            if (off_asked) {
                /* Deep standby: the glass keeps what it shows, and the first
                 * refresh after the wake is a full one. */
                if (analog_on) update(UPD_OFF, 1000);
                analog_on = false;
                CMD(0x10, 0x01);
                asleep = true;
                grey_on = false;
                xSemaphoreTake(lock, portMAX_DELAY);
                full_asked = true;
                xSemaphoreGive(lock);
                ESP_LOGI(TAG, "grey mode ended by deep standby; panel asleep");
                continue;
            }
            if (!ulTaskNotifyTake(pdTRUE, analog_on ? pdMS_TO_TICKS(ANALOG_OFF_MS) : portMAX_DELAY) &&
                analog_on) {
                update(UPD_OFF, 1000);
                analog_on = false;
            }
            continue;
        }
        /* Take what is wanted (typing's refresh, the engine off). */
        xSemaphoreTake(lock, portMAX_DELAY);
        bool full = full_asked;
        full_asked = false;
        bool to_sleep = sleep_asked;
        xSemaphoreGive(lock);
        key_times keys;
        take_wanted(&keys);
        memcpy(next, mono, sizeof next);
        /* A bench screen in place of the editor's, and a full refresh
         * whenever that changes. */
        const int screen = bench_want;
        if (screen) bench_draw(next, screen);
        if (screen != bench_shown) full = true;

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
            int rows = 0;
            if (refresh((const uint8_t(*)[EPD_STRIDE])next, full, &us, &rows) != ESP_OK)
                goto failed;
            memcpy(shown[y0], next[y0], (size_t)(y1 - y0 + 1) * EPD_STRIDE);
            const bool bench_changed = screen != bench_shown;
            bench_shown = screen;
            clean_due = !full && variant == 2;
            ESP_LOGI(TAG, "%s refresh rows %d-%d (%d written): %lld ms", full ? "full" : "partial",
                     y0, y1, rows, (long long)(us / 1000));
            /* What tools/ink_camera.py waits for before its picture. */
            if (bench_changed) ESP_LOGI(TAG, "bench screen %c on the glass", screen ? screen : '0');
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
            if (partials >= FULL_AT_IDLE) {
                int64_t us = 0;
                int rows = 0;
                if (refresh((const uint8_t(*)[EPD_STRIDE])shown, true, &us, &rows) != ESP_OK)
                    goto failed;
                ESP_LOGI(TAG, "full refresh in short idle: %lld ms", (long long)(us / 1000));
                clean_due = false;
            }
            if (analog_on) update(UPD_OFF, 1000);
            analog_on = false;
            CMD(0x10, 0x01); /* deep sleep mode 1; RES wakes it */
            asleep = true;
            ESP_LOGI(TAG, "panel asleep");
        }
        bool cleaning = (clean_due && clean_frames && !asleep) || (clean_now && !need_init);
        TickType_t wait = clean_now   ? 0
                          : cleaning  ? pdMS_TO_TICKS(clean_ms)
                          : analog_on ? pdMS_TO_TICKS(ANALOG_OFF_MS)
                                      : portMAX_DELAY;
        uint32_t got = ulTaskNotifyTake(pdTRUE, wait);
        if (got && !clean_now) continue; /* something new to show first */
        if (cleaning) {
            if (asleep) {
                if (controllers_init() != ESP_OK) goto failed;
                if (write_rows(0x26, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1) != ESP_OK)
                    goto failed;
                asleep = false;
            }
            /* The new RAM too must hold what is shown. */
            if (write_rows(0x24, (const uint8_t(*)[EPD_STRIDE])shown, 0, EPD_H - 1) != ESP_OK)
                goto failed;
            int64_t us = 0;
            if (clean(&us) != ESP_OK) goto failed;
            ESP_LOGI(TAG, "cleaning pass: %lld ms", (long long)(us / 1000));
            clean_due = false;
            clean_now = false;
        } else if (analog_on) {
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
    shown_rows = (const uint8_t(*)[EPD_STRIDE])shown;
    lock = xSemaphoreCreateMutex();
    band = heap_caps_malloc(BAND_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!lock || !band) return ESP_ERR_NO_MEM;

    /* Held low through deep standby (board_display_off). */
    const int held[] = {PIN_SCK, PIN_MOSI, PIN_CS, PIN_DC, PIN_RST};
    for (size_t i = 0; i < sizeof held / sizeof held[0]; i++) gpio_hold_dis(held[i]);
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

/* Ctrl+Alt+R (Fn+Space): the same full refresh for the screen as it is.
 * Not while one runs, or a key held down would ask for the next with its
 * repeats. */
void e200_hal_display_refresh(void)
{
    if (!task || full_running) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    full_asked = true;
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "full refresh asked for");
    xTaskNotifyGive(task);
}

/* E6's bench command (0x1D 'E' c arg): 'v' the waveform (arg '0'-'2'),
 * 't' the temperature for waveform 1, 'n' the frames, 'r' the frame rate
 * byte and 'p' the polarity for waveform 2 (arg the raw byte), 'c' the
 * cleaning pass's frames (0: none) and 'w' its pause in tenths of a
 * second, 'k' a cleaning pass now, 'f' a full refresh now; E9a's 'T' a
 * bench screen (arg 'w', 'k', 'm', 'r'; '0' the editor's again); E9b's
 * 'G' a grey screen (arg 'w' all white by doses, 'W' by a full refresh,
 * 'k', 'd', 'l' all one shade, 'a' and 'b' the transition grid's two
 * phases, 's' stripes, 't', 'u', 'v' the editor's text in D, L, K, 'n'
 * and 'N' a sweep of the grid's cells towards black or white, 'x' the
 * grid's cells in random shades, 'q' and 'j' a block of D or L from the
 * left edge; '0' grey mode off), 'h' among the bench screens (the left half black), 'i'
 * the frame table's entry (prev * 16 + from * 4 + to) and 'd' its frames
 * (0-63); E9e's 'R' grey mode's frame
 * rate byte and 'b' the frames a sweep's first cell takes; E9d's 'x' the
 * seed of grey screen 'x' (each grid cell a shade of its own) and the
 * width of 'q' and 'j' (a block of D or L 4 * seed dots wide); 'z' the
 * frames of 0 V after each grey push. */
void port_display_command(int c, int arg)
{
    if (!task) return;
    port_power_key(); /* a bench command is activity: no idle or standby under a measurement */
    switch (c) {
    case 'S': /* the scan engine on ('1') or off ('0': typing's refresh) */
        if (arg != '0' && arg != '1') return;
        engine_wanted = arg == '1';
        engine_cmd = arg;
        ESP_LOGI(TAG, "engine %c asked for", arg);
        xTaskNotifyGive(task);
        return;
    case 'M':
        emax = (uint8_t)(arg < 1 ? 1 : arg > G_MAX ? G_MAX : arg);
        ESP_LOGI(TAG, "engine: at most %d frames a scan", emax);
        return;
    case 'K':
        eblack = (uint8_t)arg;
        ESP_LOGI(TAG, "engine: %d frames more to black", eblack);
        return;
    case 'V':
        erev = (uint8_t)arg;
        ESP_LOGI(TAG, "engine: %d frames more when a move turns back", erev);
        return;
    case 'W':
        ewhite = (uint8_t)arg;
        ESP_LOGI(TAG, "engine: %d frames more to white", ewhite);
        return;
    case 'H':
        ehold = (uint8_t)arg;
        ESP_LOGI(TAG, "engine: greys held %d ms after a change", ehold * 10);
        return;
    case 'Z':
        efinal = (uint8_t)(arg & 0x3F);
        ESP_LOGI(TAG, "engine: %d frames of 0 V when it settles", efinal);
        return;
    case 'G':
        if (engine_on && arg != 'n' && arg != 'N') {
            /* Grey screens are the engine's targets; '0' the editor's again. */
            if (!arg || !strchr("0wWabskdltuvxqj", arg)) return;
            ESP_LOGI(TAG, "grey %c asked for", arg);
            if (arg == 'W') {
                engine_cmd = 'W';
            } else {
                engine_screen = arg == '0' ? 0 : arg;
                engine_retarget = true;
            }
            xTaskNotifyGive(task);
            return;
        }
        if (!arg || !strchr("0wWabskdltuvnNxqj", arg)) return;
        grey_cmd = arg;
        ESP_LOGI(TAG, "grey %c asked for", arg);
        xTaskNotifyGive(task);
        return;
    case 'i':
        gframes_index = arg & 63;
        return;
    case 'd':
        gframes[gframes_index] = (uint8_t)(arg & G_MAX);
        ESP_LOGI(TAG, "frames[%d] (%c%c>%c) %d", gframes_index, "KDLW"[gframes_index >> 4],
                 "KDLW"[gframes_index >> 2 & 3], "KDLW"[gframes_index & 3], gframes[gframes_index]);
        return;
    case 'R':
        gfr = (uint8_t)arg;
        ESP_LOGI(TAG, "grey frame rate 0x%02x", gfr);
        return;
    case 'x':
        gseed = (uint8_t)arg;
        return;
    case 'z': /* frames of 0 V after each grey push */
        gtail = (uint8_t)(arg & 0x3F);
        ESP_LOGI(TAG, "grey: %d frames of 0 V after each push", gtail);
        return;
    case 'b':
        gsweep_base = (uint8_t)(arg & G_MAX);
        ESP_LOGI(TAG, "grey sweep from %d frames", gsweep_base);
        return;
    case 'T':
        if (!arg || !strchr("0wkmrh", arg)) return;
        bench_want = arg == '0' ? 0 : arg;
        ESP_LOGI(TAG, "bench screen %c asked for", arg);
        /* Already up: nothing will be refreshed (bench_shown is the
         * display task's; a stale read only delays the answer to the next
         * refresh). */
        if (bench_want == bench_shown) ESP_LOGI(TAG, "bench screen %c on the glass", arg);
        xTaskNotifyGive(task);
        return;
    case 'v': variant = arg >= '0' && arg <= '2' ? arg - '0' : 0; break;
    case 't': temp = (uint8_t)arg; break;
    case 'n': frames = (uint8_t)(arg & 0x3F); break;
    case 'r': fr = (uint8_t)arg; break;
    case 'p': polarity = arg ? 1 : 0; break;
    case 'c': clean_frames = (uint8_t)(arg & 0x3F); break;
    case 'w': clean_ms = arg * 100; break;
    case 'k': clean_now = true; break;
    case 'f':
        xSemaphoreTake(lock, portMAX_DELAY);
        full_asked = true;
        xSemaphoreGive(lock);
        break;
    default: return;
    }
    lut_ready = false;
    ESP_LOGI(TAG, "bench: waveform %d, temp 0x%02x, %d frames, fr 0x%02x, polarity %d; "
                  "cleaning %d frames after %d ms", variant, temp, frames, fr, polarity,
             clean_frames, clean_ms);
    xTaskNotifyGive(task);
}

/* Before the panel's supply is cut (board.c, port_rails_off): wait until
 * the display task has put the last screen on the glass and the
 * controllers asleep (the engine's moves, a second or two; with the
 * engine off, a refresh or the full refresh of short idle, up to 2.3 s),
 * then take the lines to
 * the panel low and hold them so through deep sleep: its ground is
 * switched, so a line left high would feed it. */
esp_err_t board_display_off(int timeout_ms)
{
    if (!task) return ESP_OK;
    off_asked = true;
    port_display_sleep(true);
    int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!(engine_on ? off_done : asleep) && esp_timer_get_time() < end)
        vTaskDelay(pdMS_TO_TICKS(10));
    if (!asleep) ESP_LOGW(TAG, "the panel did not go to sleep in %d ms", timeout_ms);
    const int pins[] = {PIN_SCK, PIN_MOSI, PIN_CS, PIN_DC, PIN_RST};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) {
        gpio_set_direction(pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(pins[i], 0);
        gpio_hold_en(pins[i]);
    }
    return asleep ? ESP_OK : ESP_ERR_TIMEOUT;
}

/* No front light. */
int e200_hal_brightness(int delta)
{
    (void)delta;
    return -1;
}

/* Setup's choice (E10e): scans of at most 8 frames, each character black
 * at once, or 4, softer and sooner. The engine takes it at its next scan. */
int e200_hal_ink_style(int style)
{
    if (style == E200_INK_CRISP) emax = EMAX_CRISP;
    else if (style == E200_INK_SOFT) emax = EMAX_SOFT;
    if (style >= 0) ESP_LOGI(TAG, "engine: at most %d frames a scan", emax);
    return emax <= EMAX_SOFT ? E200_INK_SOFT : E200_INK_CRISP;
}

/* The next flush differs from `wanted` in every row that is not the same
 * both ways up, and comes as a new screen, so a full refresh puts it up. */
int e200_hal_display_rotation(int degrees)
{
    if ((degrees == 0 || degrees == 180) && degrees != rotation) {
        rotation = degrees;
        new_screen = true;
        ESP_LOGI(TAG, "rotation %d", rotation);
    }
    return rotation;
}

/* The first key waiting for a flush, for the [e200-lat] line the other
 * boards print too (key to the end of the flush, tools/ime_bench.py). */
static const char *lat_name;
static int64_t lat_arrived;

void port_trace_key(const char *name, int64_t arrived_us)
{
    const key_times one = {1, arrived_us, arrived_us};
    key_times_add(&typed, &one);
    if (!lat_name) {
        lat_name = name;
        lat_arrived = arrived_us;
    }
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    int y0 = dirty.y < 0 ? 0 : dirty.y;
    int y1 = dirty.y + dirty.h;
    int width = fb->width < EPD_W ? fb->width : EPD_W;
    int height = fb->height < EPD_H ? fb->height : EPD_H;
    if (y1 > height) y1 = height;
    if (!task || dirty.w <= 0 || y1 <= y0) {
        if (lat_name) {
            printf("[e200-lat] %s: %lld us to the end of the flush; flush 0 us, 0 rows\n",
                   lat_name, (long long)(esp_timer_get_time() - lat_arrived));
            lat_name = NULL;
        }
        return;
    }

    const size_t nbytes = (size_t)(width + 7) / 8;
    int64_t t0 = esp_timer_get_time();
    int rows = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int y = y0; y < y1; y++) {
        /* The two planes as they are; a colour framebuffer (not built for
         * this board) by its pixels' shades. */
        uint8_t hi[EPD_STRIDE], lo[EPD_STRIDE];
        if (fb->format == E200_FB_FORMAT_GREY2) {
            memcpy(hi, fb->hi + (size_t)y * fb->stride, nbytes);
            memcpy(lo, fb->lo + (size_t)y * fb->stride, nbytes);
        } else {
            memset(hi, 0, sizeof hi);
            memset(lo, 0, sizeof lo);
            for (int x = 0; x < width; x++) {
                const int sh = e200_fb_get_shade(fb, x, y);
                const uint8_t bit = (uint8_t)(0x80u >> (x & 7));
                if (sh & 2) hi[x >> 3] |= bit;
                if (sh & 1) lo[x >> 3] |= bit;
            }
        }
        if (width & 7) { /* bits past the panel's width stay clear */
            const uint8_t keep = (uint8_t)(0xFF00u >> (width & 7));
            hi[nbytes - 1] &= keep;
            lo[nbytes - 1] &= keep;
        }
        int ty = y;
        if (rotation == 180) {
            /* The whole panel row reversed: its last pixel first. */
            uint8_t rhi[EPD_STRIDE], rlo[EPD_STRIDE];
            for (size_t i = nbytes; i < EPD_STRIDE; i++) hi[i] = lo[i] = 0;
            for (int i = 0; i < EPD_STRIDE; i++) {
                rhi[i] = rev8[hi[EPD_STRIDE - 1 - i]];
                rlo[i] = rev8[lo[EPD_STRIDE - 1 - i]];
            }
            memcpy(hi, rhi, EPD_STRIDE);
            memcpy(lo, rlo, EPD_STRIDE);
            ty = EPD_H - 1 - y;
        }
        const size_t cmp = rotation == 180 ? EPD_STRIDE : nbytes;
        if (memcmp(hi, wanted_hi[ty], cmp) == 0 && memcmp(lo, wanted_lo[ty], cmp) == 0)
            continue;
        memcpy(wanted_hi[ty], hi, cmp);
        memcpy(wanted_lo[ty], lo, cmp);
        wanted_rows[ty] = true;
        rows++;
    }
    drawn_any = true;
    if (new_screen && rows) full_asked = true;
    if (rows) wanted_new = true;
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
    int64_t us = esp_timer_get_time() - t0;
    ESP_LOGD(TAG, "flush rows %d-%d: %d changed, %lld us", y0, y1 - 1, rows, (long long)us);
    static bool first = true;
    if (first) {
        ESP_LOGI(TAG, "first flush: %d rows, %lld us", rows, (long long)us);
        port_report_memory("first flush");
        first = false;
    }
    if (lat_name) {
        printf("[e200-lat] %s: %lld us to the end of the flush; flush %lld us, %d rows\n",
               lat_name, (long long)(esp_timer_get_time() - lat_arrived), (long long)us, rows);
        lat_name = NULL;
    }
}

/* The screen dump, in the CoreS3-SE's format (port/cores3/main/hal_display.c),
 * which tools/device_screenshot.py reads: what the editor drew, 2 bits a
 * pixel, four pixels a byte with the leftmost in the top two bits. Read
 * without the lock: the console's task asks for it between keys. */
#define DUMP_BYTES ((EPD_W + 3) / 4)
void port_display_dump(void)
{
    if (!drawn_any) {
        printf("\n[e200-screen none: nothing shown yet]\n");
        fflush(stdout);
        return;
    }
    static const char hex[] = "0123456789abcdef";
    static char line[2 * DUMP_BYTES + 2];
    uint32_t sum = 2166136261u;
    const bool turned = rotation == 180;
    printf("\n[e200-screen %d %d 2]\n", EPD_W, EPD_H);
    for (int row = 0; row < EPD_H; row++) {
        const int y = turned ? EPD_H - 1 - row : row;
        for (int i = 0; i < DUMP_BYTES; i++) {
            uint8_t b = 0;
            for (int k = 0; k < 4; k++) {
                const int x = turned ? EPD_W - 1 - (4 * i + k) : 4 * i + k;
                const unsigned bit = 7u - (unsigned)(x & 7);
                const unsigned sh = ((wanted_hi[y][x >> 3] >> bit) & 1u) << 1 |
                                    ((wanted_lo[y][x >> 3] >> bit) & 1u);
                b |= (uint8_t)(sh << (6 - 2 * k));
            }
            line[2 * i] = hex[b >> 4];
            line[2 * i + 1] = hex[b & 15u];
            sum = (sum ^ b) * 16777619u;
        }
        line[2 * DUMP_BYTES] = '\n';
        fwrite(line, 1, 2 * DUMP_BYTES + 1, stdout);
    }
    printf("[e200-screen end fnv1a=%08lx]\n", (unsigned long)sum);
    fflush(stdout);
}
