/* The microphones and the recording LED.
 *
 * Two ICS-43434 share one I2S line, 24 bits in 32-bit slots: the left one
 * faces the user above the screen, the right one the room at the lid's
 * edge. At the 16 kHz the core asks for they run in their low-power mode
 * (6.25 to 18.75 kHz). Their clocks stopped, they sleep.
 *
 * With a headset in, its microphone takes over, through the codec
 * (codec.c) on an I2S line of its own. Headphones without a microphone
 * look the same to the plug's switch, so that is found out by giving the
 * microphone its supply and watching for the step. That takes about a
 * second, in which the board's own microphones are heard, so a recording
 * starts at once and loses nothing.
 *
 * The red LED at the lid's edge is lit whenever any of them runs, for
 * memos and dictation as for long recordings. */
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "palmtop.h"
#include "port.h"

static const char *TAG = "audio";

/* Stereo frames read at a time: 20 ms at 16 kHz. */
#define MIC_FRAMES 320
/* From a 32-bit slot to 16 bits: 16 would be no gain; each step less is
 * 6 dB. The microphones give -26 dBFS at 94 dB SPL, so speech at 60-65 dB
 * is near -57: 24 dB here. To be set by ear on the board. */
#define MIC_SHIFT 12

static i2s_chan_handle_t mic_rx; /* the board's own microphones */
static i2s_chan_handle_t hs_rx;  /* the codec, for the headset's */
static int mic_rate;
static int32_t *mic_buf; /* MIC_FRAMES stereo frames, in PSRAM */
/* DMA buffers that overflowed because nobody read them in time (samples
 * lost), and the frames read, for the log at the end. */
static volatile uint32_t mic_overflows;
static uint32_t mic_frames_read;
static int64_t mic_started_us;

/* Low while nothing plays or records. */
static const int quiet[] = {PIN_MIC_BCLK, PIN_MIC_WS, PIN_CODEC_BCLK, PIN_CODEC_FS,
                            PIN_CODEC_TO, PIN_CODEC_MCLK, PIN_REC_LED};
#define QUIET (sizeof quiet / sizeof quiet[0])

esp_err_t audio_start(void)
{
    for (size_t i = 0; i < QUIET; i++) {
        gpio_hold_dis(quiet[i]); /* audio_standby */
        ESP_RETURN_ON_ERROR(board_output(quiet[i], 0), TAG, "G%d", quiet[i]);
    }
    return ESP_OK;
}

/* Left floating, the chips' inputs would draw current. The I2S driver
 * leaves its pins joined to it, so they are made plain outputs again. */
void audio_standby(void)
{
    port_mic_stop();
    for (size_t i = 0; i < QUIET; i++) {
        board_output(quiet[i], 0);
        gpio_hold_en(quiet[i]);
    }
}

static IRAM_ATTR bool mic_overflow(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
{
    (void)h;
    (void)e;
    (void)ctx;
    mic_overflows++;
    return false;
}

static esp_err_t rx_open(const i2s_std_gpio_config_t *pins, i2s_chan_handle_t *rx)
{
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 240; /* 6 x 240 x 8 bytes = 11.3 KB of DMA memory, 90 ms */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, NULL, rx), TAG, "I2S channel");
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)mic_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = *pins,
    };
    esp_err_t err = i2s_channel_init_std_mode(*rx, &sc);
    const i2s_event_callbacks_t cbs = {.on_recv_q_ovf = mic_overflow};
    if (err == ESP_OK) err = i2s_channel_register_event_callback(*rx, &cbs, NULL);
    if (err == ESP_OK) err = i2s_channel_enable(*rx);
    if (err != ESP_OK) {
        i2s_del_channel(*rx);
        *rx = NULL;
    }
    return err;
}

static void rx_close(i2s_chan_handle_t *rx)
{
    if (!*rx) return;
    i2s_channel_disable(*rx);
    i2s_del_channel(*rx);
    *rx = NULL;
}

static esp_err_t own_open(void)
{
    static const i2s_std_gpio_config_t pins = {
        .mclk = I2S_GPIO_UNUSED, .bclk = PIN_MIC_BCLK, .ws = PIN_MIC_WS,
        .dout = I2S_GPIO_UNUSED, .din = PIN_MIC_DATA};
    return mic_rx ? ESP_OK : rx_open(&pins, &mic_rx);
}

static void own_close(void)
{
    rx_close(&mic_rx);
    /* Plain outputs again, and low: the microphones sleep. */
    board_output(PIN_MIC_BCLK, 0);
    board_output(PIN_MIC_WS, 0);
}

/* ---- The headset's microphone -------------------------------------------- */

static enum {
    HS_NONE,   /* no headset, or none with a microphone */
    HS_SETTLE, /* the codec is on, the microphone without its supply */
    HS_TEST,   /* the supply just given: a step means a microphone */
    HS_REST,   /* the step dies away */
    HS_WARM,   /* at the gain for speech, not used yet */
    HS_LIVE,   /* this one is recorded */
} hs;
static int64_t hs_until_us; /* the end of this stage */
static int hs_plug;         /* the plug as acted on, -1 before the first look */
static int hs_changed;      /* reads in a row that saw it otherwise */
static int hs_peak;

/* A step of an eighth of full scale, about 0.18 V. The microphone's supply
 * is 3 V through 2.2 kOhm, which leaves an electret 2 V or so; headphones
 * without one hold that contact at ground. */
#define HS_STEP 4096

static void hs_stage(int stage, int ms)
{
    hs = stage;
    hs_until_us = esp_timer_get_time() + ms * 1000;
}

static void hs_close(void)
{
    if (hs_rx) {
        codec_mic_off();
        rx_close(&hs_rx);
        board_output(PIN_CODEC_MCLK, 0);
        board_output(PIN_CODEC_BCLK, 0);
        board_output(PIN_CODEC_FS, 0);
    }
    hs = HS_NONE;
}

static void hs_open(void)
{
    static const i2s_std_gpio_config_t pins = {
        .mclk = PIN_CODEC_MCLK, .bclk = PIN_CODEC_BCLK, .ws = PIN_CODEC_FS,
        .dout = I2S_GPIO_UNUSED, .din = PIN_CODEC_FROM};
    esp_err_t err = rx_open(&pins, &hs_rx);
    if (err == ESP_OK) err = codec_mic_on(mic_rate);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "headset: %s", esp_err_to_name(err));
        hs_close();
        return;
    }
    hs_stage(HS_SETTLE, 300);
}

/* What the codec has sent so far, thrown away: the loudest of it. */
static int hs_drain(void)
{
    int peak = 0;
    for (int turn = 0; turn < 8; turn++) {
        size_t got = 0;
        i2s_channel_read(hs_rx, mic_buf, MIC_FRAMES * 2 * sizeof *mic_buf, &got, 0);
        for (size_t i = 0; i + 1 < got / sizeof *mic_buf; i += 2) {
            int v = mic_buf[i] >> 16;
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        if (got < MIC_FRAMES * 2 * sizeof *mic_buf) break;
    }
    return peak;
}

/* Called at each read: follow the plug, and take the headset's microphone
 * from one stage to the next. */
static void hs_step(void)
{
    int in = codec_plugged();
    if (hs_plug < 0 && !in) hs_plug = 0;
    if (in == hs_plug) {
        hs_changed = 0;
    } else if (hs_plug < 0 || ++hs_changed >= 5) { /* 0.1 s: it slides in */
        hs_plug = in;
        hs_changed = 0;
        if (hs == HS_LIVE) ESP_LOGI(TAG, "headset out: the board's own microphones");
        hs_close();
        if (in) hs_open();
    }
    if (hs == HS_NONE || hs == HS_LIVE) return;

    int peak = hs_drain();
    if (peak > hs_peak) hs_peak = peak;
    if (esp_timer_get_time() < hs_until_us) return;
    esp_err_t err = ESP_OK;
    switch (hs) {
    case HS_SETTLE:
        hs_peak = 0;
        err = codec_mic_bias();
        hs_stage(HS_TEST, 120); /* with what the DMA still holds */
        break;
    case HS_TEST:
        ESP_LOGI(TAG, "headset: a step of %d, %s", hs_peak,
                 hs_peak >= HS_STEP ? "a microphone" : "no microphone");
        if (hs_peak < HS_STEP) {
            hs_close();
            return;
        }
        err = codec_mic_rest();
        hs_stage(HS_REST, 300);
        break;
    case HS_REST:
        err = codec_mic_listen();
        hs_stage(HS_WARM, 300);
        break;
    case HS_WARM:
        own_close();
        hs = HS_LIVE;
        break;
    default:
        break;
    }
    if (err != ESP_OK) hs_close();
}

/* ---- What hal_audio.c calls ---------------------------------------------- */

esp_err_t port_mic_start(int rate)
{
    if (mic_rx || hs_rx) return ESP_ERR_INVALID_STATE;
    if (!mic_buf) {
        mic_buf = heap_caps_malloc(MIC_FRAMES * 2 * sizeof *mic_buf, MALLOC_CAP_SPIRAM);
        if (!mic_buf) return ESP_ERR_NO_MEM;
    }
    mic_rate = rate;
    mic_overflows = 0;
    mic_frames_read = 0;
    mic_started_us = esp_timer_get_time();
    hs = HS_NONE;
    hs_plug = -1;
    hs_changed = 0;
    esp_err_t err = own_open();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "microphones: %s", esp_err_to_name(err));
        own_close();
        return err;
    }
    gpio_set_level(PIN_REC_LED, 1);
    return ESP_OK;
}

int port_mic_read(int16_t *buf, size_t n, int timeout_ms)
{
    if (!mic_rx && !hs_rx) return -1;
    hs_step();
    const bool headset = hs == HS_LIVE;
    if (!headset && own_open() != ESP_OK) return -1; /* the headset went */
    if (n > MIC_FRAMES) n = MIC_FRAMES;
    size_t got = 0;
    esp_err_t err = i2s_channel_read(headset ? hs_rx : mic_rx, mic_buf, n * 2 * sizeof *mic_buf,
                                     &got, (uint32_t)timeout_ms);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) return -1;
    size_t frames = got / (2 * sizeof *mic_buf);
    mic_frames_read += (uint32_t)frames;
    if (headset) { /* in the left slot, its gain the codec's */
        for (size_t i = 0; i < frames; i++) buf[i] = (int16_t)(mic_buf[2 * i] >> 16);
        return (int)frames;
    }
    /* Both microphones together, held within range. */
    for (size_t i = 0; i < frames; i++) {
        int32_t v = (mic_buf[2 * i] >> MIC_SHIFT) + (mic_buf[2 * i + 1] >> MIC_SHIFT);
        buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return (int)frames;
}

void port_mic_stop(void)
{
    gpio_set_level(PIN_REC_LED, 0);
    if (!mic_rx && !hs_rx) return;
    ESP_LOGI(TAG, "microphones: %lu frames read in %lld ms, %lu DMA overflows",
             (unsigned long)mic_frames_read,
             (long long)((esp_timer_get_time() - mic_started_us) / 1000),
             (unsigned long)mic_overflows);
    hs_close();
    own_close();
}
