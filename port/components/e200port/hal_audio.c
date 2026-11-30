/* The microphone for the core (hal.h's e200_audio_ops) over the board's
 * port_mic_* functions. While it runs the device holds full speed, which
 * keeps it out of light sleep (where I2S would stop), and out of deep
 * standby, as while files move (power.c). */
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pthread.h"

#include "e200/hal.h"
#include "port.h"

static const char *TAG = "mic";
static atomic_bool running;

static bool mic_start(int rate)
{
    if (atomic_load(&running)) return false; /* one user at a time */
    esp_err_t err = port_mic_start(rate);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no microphone (%s)", esp_err_to_name(err));
        return false;
    }
    atomic_store(&running, true);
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
    if (!atomic_exchange(&running, false)) return;
    port_mic_stop();
    port_power_transfer(false);
    ESP_LOGI(TAG, "stopped");
}

static const e200_audio_ops ops = {mic_start, mic_read, mic_stop};

/* For the recorder's Opus writer (recorder.h, 40 KB): its stack in PSRAM,
 * where the encoder ran as fast in opus_bench.c. ESP-IDF's pthreads take
 * the stack's memory from the calling thread's pthread settings. */
void e200_hal_slow_stacks(bool slow)
{
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    if (slow) cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    esp_pthread_set_cfg(&cfg);
}

const e200_audio_ops *e200_hal_audio(void)
{
    return &ops;
}
