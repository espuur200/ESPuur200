/* The benchmark's platform hooks on the ESP32-S3: the CPU cycle counter
 * (32 bits, extended to 64 here; a timed call never spans a wrap at
 * 240 MHz, 17.9 s), and output over the console after each case. */
#include <stdio.h>

#include "bench.h"
#include "esp_clk_tree.h"
#include "esp_cpu.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static uint32_t last;
static uint64_t high;

uint64_t bench_ticks(void)
{
    uint32_t c = (uint32_t)esp_cpu_get_cycle_count();
    if (c < last) high += 1ull << 32;
    last = c;
    return high | c;
}

double bench_ticks_per_us(void)
{
    uint32_t hz = 0;
    esp_clk_tree_src_get_freq_hz(SOC_MOD_CLK_CPU, ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, &hz);
    return hz / 1e6;
}

void bench_emit(const char *line)
{
    printf("%s\n", line);
}

void bench_yield(void)
{
    fflush(stdout);
    vTaskDelay(1);
}
