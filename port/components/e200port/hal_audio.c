/* Sound for the core (hal.h): the microphone over the board's port_mic_*
 * functions, and the speaker over I2S on the board's pins (port_speaker).
 * While either runs the device holds full speed, which keeps it out of
 * light sleep (where I2S would stop), and out of deep standby, as while
 * files move (power.c). The two share the codec's clock lines on the
 * boards, so only one runs at a time, and the microphone goes first. */
#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pthread.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "e200/hal.h"
#include "e200/speech.h"
#include "port.h"

static const char *TAG = "audio";

/* Who has the sound: taken and given back with atomic_compare_exchange. */
enum { FREE, MIC, SPEAKER };
static atomic_int owner = FREE;
/* The microphone wants it: the speaker's user finds out at its next write. */
static atomic_bool wanted;

static bool take(int who)
{
    int none = FREE;
    return atomic_compare_exchange_strong(&owner, &none, who);
}

/* ---- The microphone ------------------------------------------------------ */

static bool mic_start(int rate)
{
    if (atomic_load(&owner) == MIC) return false; /* one user at a time */
    atomic_store(&wanted, true);
    bool got = take(MIC);
    for (int i = 0; i < 60 && !got; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        got = take(MIC);
    }
    atomic_store(&wanted, false);
    if (!got) {
        ESP_LOGW(TAG, "the speaker did not give way to the microphone");
        return false;
    }
    esp_err_t err = port_mic_start(rate);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no microphone (%s)", esp_err_to_name(err));
        atomic_store(&owner, FREE);
        return false;
    }
    port_power_transfer(true);
    ESP_LOGI(TAG, "recording at %d Hz", rate);
    return true;
}

static int mic_read(int16_t *buf, size_t n, int timeout_ms)
{
    return port_mic_read(buf, n, timeout_ms);
}

static void mic_stop(void)
{
    if (atomic_load(&owner) != MIC) return;
    port_mic_stop();
    atomic_store(&owner, FREE);
    port_power_transfer(false);
    ESP_LOGI(TAG, "stopped");
}

static const e200_audio_ops mic_ops = {mic_start, mic_read, mic_stop};

const e200_audio_ops *e200_hal_audio(void)
{
    return &mic_ops;
}

/* ---- The speaker --------------------------------------------------------- */

/* DMA's share: 6 buffers of 20 ms at 24 kHz, 5.8 KB of internal RAM. */
#define SPK_BUFS   6
#define SPK_FRAMES 480
#define SPK_BLOCK  240 /* samples written at a time */
#define TICK_MS    250

#define VOLUME_DEFAULT 6
#define NVS_SPACE      "e200"
#define NVS_VOLUME     "volume"

static i2s_chan_handle_t spk_tx;
static int spk_rate;
static TickType_t spk_ticked;
static atomic_int volume = -1; /* -1: not read from NVS yet */
static int spk_level;          /* the level the speaker was last set to */
static bool spk_hw_volume;     /* the codec sets it, not the samples */

__attribute__((weak)) const port_speaker_pins *port_speaker(void)
{
    return NULL;
}

__attribute__((weak)) esp_err_t port_speaker_on(int rate)
{
    (void)rate;
    return ESP_ERR_NOT_SUPPORTED;
}

__attribute__((weak)) void port_speaker_off(void)
{
}

__attribute__((weak)) void port_speaker_tick(void)
{
}

__attribute__((weak)) bool port_speaker_volume(int db)
{
    (void)db;
    return false;
}

void port_speaker_quiet(void)
{
    if (atomic_load(&owner) == SPEAKER) port_speaker_off();
}

/* The level for the threads that play. Their stacks are in PSRAM, from
 * where flash, NVS with it, must not be read: ESP-IDF aborts, and with the
 * amplifier on that was loud noise (2027-01-01). So never volume_load
 * here; e200_hal_speaker has done it. */
static int level_now(void)
{
    int level = atomic_load(&volume);
    return level < 0 ? VOLUME_DEFAULT : level;
}

static void set_level(int level)
{
    spk_level = level;
    spk_hw_volume = port_speaker_volume((level - E200_VOLUME_MAX) * E200_VOLUME_DB);
}

static void spk_close(void)
{
    if (spk_tx) {
        i2s_channel_disable(spk_tx);
        i2s_del_channel(spk_tx);
        spk_tx = NULL;
    }
    atomic_store(&owner, FREE);
}

static bool spk_start(int rate)
{
    const port_speaker_pins *p = port_speaker();
    if (!p || atomic_load(&wanted) || !take(SPEAKER)) return false;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num = SPK_BUFS;
    cc.dma_frame_num = SPK_FRAMES;
    cc.auto_clear = true; /* silence, not the last buffer again, when dry */
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = p->mclk, .bclk = p->bclk, .ws = p->ws, .dout = p->dout,
                     .din = I2S_GPIO_UNUSED},
    };
    sc.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    esp_err_t err = i2s_new_channel(&cc, &spk_tx, NULL);
    if (err == ESP_OK) err = i2s_channel_init_std_mode(spk_tx, &sc);
    if (err == ESP_OK) err = i2s_channel_enable(spk_tx);
    if (err == ESP_OK) {
        set_level(level_now());
        err = port_speaker_on(rate);
        if (err != ESP_OK) port_speaker_off();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no speaker (%s)", esp_err_to_name(err));
        spk_close();
        return false;
    }
    spk_rate = rate;
    spk_ticked = xTaskGetTickCount();
    port_power_transfer(true);
    port_power_net_hold(true); /* the rest of the sound is still to come */
    return true;
}

static int spk_write(const int16_t *buf, size_t n, int timeout_ms)
{
    if (!spk_tx || atomic_load(&wanted)) return -1;
    if (xTaskGetTickCount() - spk_ticked >= pdMS_TO_TICKS(TICK_MS)) {
        spk_ticked = xTaskGetTickCount();
        port_speaker_tick();
    }
    int16_t out[SPK_BLOCK];
    if (n > SPK_BLOCK) n = SPK_BLOCK;
    const int level = level_now();
    if (level != spk_level) set_level(level);
    /* Level 0 is silence in the samples on every board. */
    const int gain = e200_volume_gain(spk_hw_volume && level > 0 ? E200_VOLUME_MAX : level);
    for (size_t i = 0; i < n; i++) out[i] = (int16_t)(buf[i] * gain / 32768);
    size_t done = 0;
    esp_err_t err = i2s_channel_write(spk_tx, out, n * sizeof *out, &done, (uint32_t)timeout_ms);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) return -1;
    return (int)(done / sizeof *out);
}

static void spk_stop(bool drain)
{
    if (atomic_load(&owner) != SPEAKER) return;
    if (drain) vTaskDelay(pdMS_TO_TICKS(SPK_BUFS * SPK_FRAMES * 1000 / spk_rate + 10));
    port_speaker_off();
    spk_close();
    port_power_net_hold(false);
    port_power_transfer(false);
}

static const e200_speaker_ops spk_ops = {spk_start, spk_write, spk_stop};

const e200_speaker_ops *e200_hal_speaker(void)
{
    if (!port_speaker()) return NULL;
    static bool ready;
    if (!ready) {
        ready = true;
        e200_hal_volume(0); /* read here, on the editor's stack (level_now) */
        if (esp_register_shutdown_handler(port_speaker_quiet) != ESP_OK)
            ESP_LOGW(TAG, "a restart will not silence the speaker");
    }
    return &spk_ops;
}

void port_speaker_test(int ms)
{
    if (!e200_hal_speaker() || !spk_start(24000)) {
        ESP_LOGW(TAG, "no speaker, or it is in use");
        return;
    }
    int16_t buf[24]; /* one turn of 1 kHz */
    for (int i = 0; i < 24; i++) buf[i] = (int16_t)(16000 * sinf(6.2831853f * (float)i / 24));
    bool ok = true;
    for (int i = 0; i < ms && ok; i++) {
        int done = 0;
        while (done < 24 && ok) {
            int w = spk_write(buf + done, (size_t)(24 - done), 200);
            if (w > 0) done += w;
            else ok = false;
        }
    }
    spk_stop(ok);
    printf("[e200-spk tone of %d ms at volume %d: %s]\n", ms, e200_hal_volume(0),
           ok ? "played" : "broke off");
}

/* ---- The volume ---------------------------------------------------------- */

#define TONE_MS   90
#define LINGER_MS 400 /* the speaker stays on between quick steps */

static atomic_int tones; /* asked for and not played yet */
static atomic_bool tone_on;

/* A task of its own, so that a key never waits for the codec to start. */
static void tone_task(void *arg)
{
    (void)arg;
    const int rate = 24000;
    const size_t n = (size_t)rate * TONE_MS / 1000;
    int16_t *buf = heap_caps_malloc(n * sizeof *buf, MALLOC_CAP_SPIRAM);
    if (buf && spk_start(rate)) {
        int idle = 0;
        while (idle < LINGER_MS) {
            if (atomic_exchange(&tones, 0) == 0) {
                if (atomic_load(&wanted)) break;
                vTaskDelay(pdMS_TO_TICKS(10));
                idle += 10;
                continue;
            }
            idle = 0;
            /* The tone has its level already: spk_write would add it. */
            e200_volume_tone(buf, n, rate, E200_VOLUME_MAX);
            size_t at = 0;
            while (at < n) {
                int w = spk_write(buf + at, n - at, 200);
                if (w <= 0) break;
                at += (size_t)w;
            }
            if (at < n) break;
        }
        spk_stop(false);
    }
    free(buf);
    atomic_store(&tones, 0);
    atomic_store(&tone_on, false);
    vTaskDelete(NULL);
}

static void volume_load(void)
{
    int level = VOLUME_DEFAULT;
    nvs_handle_t h;
    uint8_t v;
    if (nvs_flash_init() == ESP_OK && nvs_open(NVS_SPACE, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, NVS_VOLUME, &v) == ESP_OK && v <= E200_VOLUME_MAX) level = v;
        nvs_close(h);
    }
    atomic_store(&volume, level);
}

int e200_hal_volume(int delta)
{
    if (!port_speaker()) return -1;
    if (atomic_load(&volume) < 0) volume_load();
    int was = atomic_load(&volume), level = was + delta;
    if (delta == 0) return was;
    if (level < 0) level = 0;
    if (level > E200_VOLUME_MAX) level = E200_VOLUME_MAX;
    if (level != was) {
        atomic_store(&volume, level);
        nvs_handle_t h;
        if (nvs_open(NVS_SPACE, NVS_READWRITE, &h) == ESP_OK) {
            if (nvs_set_u8(h, NVS_VOLUME, (uint8_t)level) != ESP_OK || nvs_commit(h) != ESP_OK)
                ESP_LOGW(TAG, "volume not kept");
            nvs_close(h);
        }
        ESP_LOGI(TAG, "volume %d/%d", level, E200_VOLUME_MAX);
    }
    if (level > 0) {
        atomic_fetch_add(&tones, 1);
        if (!atomic_exchange(&tone_on, true) &&
            (atomic_load(&owner) != FREE ||
             xTaskCreate(tone_task, "tone", 3584, NULL, 6, NULL) != pdPASS)) {
            atomic_store(&tones, 0);
            atomic_store(&tone_on, false);
        }
    }
    return level;
}

/* For the recorder's Opus writer (recorder.h, 40 KB) and the reader's
 * threads (speech.h): their stacks in PSRAM, where the encoder ran as fast
 * in opus_bench.c. ESP-IDF's pthreads take the stack's memory from the
 * calling thread's pthread settings. */
void e200_hal_slow_stacks(bool slow)
{
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    if (slow) cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    esp_pthread_set_cfg(&cfg);
}
