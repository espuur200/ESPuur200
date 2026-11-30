/* Opus encoding timed on the board (CONFIG_ESP200_OPUS_BENCH), for step
 * 20h: whether a long recording can be kept as Opus rather than WAV.
 *
 * At start-up, before the editor, 10 s of a speech-like signal (a voice of
 * 100-220 Hz with a moving formant, hiss, and pauses) is encoded at 16 and
 * 24 kbit/s for complexities 0, 3, 5 and 8, in a task whose stack is in
 * internal RAM and then in PSRAM, through oggopus.c into a file in memory.
 * One line each:
 *
 *   [e200-opus] stack=internal kbps=16 complexity=3 frame_us avg=.. max=.. load=..% bytes=.. stack_used=..
 *
 * load is the share of one core: the average frame's time over 20 ms. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "port.h"

#include "e200/oggopus.h"
#include "opus.h"

#if CONFIG_ESP200_OPUS_BENCH

#define SECONDS 10
#define STACK_BYTES (48 * 1024)

static const char *TAG = "e200-opus";
static int16_t *signal_buf; /* SECONDS of 16 kHz, in PSRAM */
static SemaphoreHandle_t done;

static void make_signal(void)
{
    const int n = SECONDS * E200_OGGOPUS_RATE;
    double phase = 0, lp = 0, bp1 = 0, bp2 = 0;
    uint32_t seed = 1;
    for (int i = 0; i < n; i++) {
        double t = (double)i / E200_OGGOPUS_RATE;
        /* Two words a second with a gap between: voiced, then hissing. */
        double in_word = fmod(t, 0.5);
        double voiced = in_word < 0.3 ? 1.0 : 0.0;
        double hiss = in_word >= 0.3 && in_word < 0.38 ? 1.0 : 0.0;
        double f0 = 100 + 120 * (0.5 + 0.5 * sin(2 * M_PI * 0.7 * t));
        phase += f0 / E200_OGGOPUS_RATE;
        double pulse = phase >= 1.0 ? 1.0 : 0.0;
        if (phase >= 1.0) phase -= 1.0;
        seed = seed * 1664525u + 1013904223u;
        double noise = ((double)(seed >> 9) / 4194304.0) - 1.0;
        double x = voiced * pulse * 6.0 + hiss * noise * 0.3 + noise * 0.003;
        /* A formant that moves, by a resonator. */
        double fc = 500 + 1500 * (0.5 + 0.5 * sin(2 * M_PI * 1.3 * t));
        double r = 0.97, w = 2 * M_PI * fc / E200_OGGOPUS_RATE;
        double y = x + 2 * r * cos(w) * bp1 - r * r * bp2;
        bp2 = bp1;
        bp1 = y;
        lp = 0.9 * lp + 0.1 * y;
        double v = (y - lp) * 1200.0;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        signal_buf[i] = (int16_t)v;
    }
}

static const char *stack_name;

static void bench_task(void *arg)
{
    (void)arg;
    static const int rates[] = {16, 24};
    static const int complexities[] = {0, 3, 5, 8};
    for (size_t r = 0; r < 2; r++) {
        for (size_t c = 0; c < 4; c++) {
            char *mem = NULL;
            size_t memlen = 0;
            FILE *f = open_memstream(&mem, &memlen);
            e200_oggopus *o = f ? e200_oggopus_open(f, rates[r] * 1000, complexities[c], 1) : NULL;
            if (!o) {
                ESP_LOGE(TAG, "cannot start the encoder");
                if (f) fclose(f);
                free(mem);
                continue;
            }
            int64_t total = 0, worst = 0;
            int frames = SECONDS * E200_OGGOPUS_RATE / E200_OGGOPUS_FRAME;
            for (int i = 0; i < frames; i++) {
                int64_t t0 = esp_timer_get_time();
                e200_oggopus_write(o, signal_buf + i * E200_OGGOPUS_FRAME, E200_OGGOPUS_FRAME);
                int64_t dt = esp_timer_get_time() - t0;
                total += dt;
                if (dt > worst) worst = dt;
            }
            uint64_t bytes = 0;
            e200_oggopus_close(o, &bytes);
            fclose(f);
            free(mem);
            int64_t avg = total / frames;
            printf("[e200-opus] stack=%s kbps=%d complexity=%d frame_us avg=%lld max=%lld "
                   "load=%lld.%lld%% bytes=%llu stack_used=%u\n",
                   stack_name, rates[r], complexities[c], (long long)avg, (long long)worst,
                   (long long)(avg * 100 / 20000), (long long)(avg * 1000 / 20000 % 10),
                   (unsigned long long)bytes,
                   (unsigned)(STACK_BYTES - uxTaskGetStackHighWaterMark(NULL)));
        }
    }
    xSemaphoreGive(done);
    vTaskDeleteWithCaps(NULL);
}

void port_opus_bench(void)
{
    signal_buf = heap_caps_malloc(SECONDS * E200_OGGOPUS_RATE * sizeof *signal_buf, MALLOC_CAP_SPIRAM);
    done = xSemaphoreCreateBinary();
    if (!signal_buf || !done) return;
    make_signal();
    printf("[e200-opus] encoder state %d bytes, internal free %u\n", opus_encoder_get_size(1),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    static const struct {
        const char *name;
        UBaseType_t caps;
    } where[] = {{"internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT}, {"psram", MALLOC_CAP_SPIRAM}};
    for (size_t i = 0; i < 2; i++) {
        stack_name = where[i].name;
        TaskHandle_t t;
        if (xTaskCreatePinnedToCoreWithCaps(bench_task, "opus", STACK_BYTES, NULL, 5, &t, 1,
                                            where[i].caps) != pdPASS) {
            ESP_LOGE(TAG, "no task with its stack in %s", where[i].name);
            continue;
        }
        xSemaphoreTake(done, portMAX_DELAY);
    }
    heap_caps_free(signal_buf);
    vSemaphoreDelete(done);
}

#endif
