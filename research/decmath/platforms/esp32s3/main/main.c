/* Decimal engine study firmware: the test drivers' line protocol
 * (dm_proto.c) over the USB Serial/JTAG console, so the host's suites run
 * unchanged on the board (the tests/ drivers with --serial PORT), plus:
 *
 *   #BENCH [backend|-] [op|-] [fast] [slow]   the benchmark (bench.c), CSV lines, then "#END"
 *   #MEM                                       heap and stack figures
 *   #MEMSTART / #MEMSTOP                       lowest free heap between the two
 *   #SIZES                                     bytes of one number per backend at its precisions
 *
 * The console is USB Serial/JTAG, or UART0 with sdkconfig.bench_uart.
 * Every answer is one line; "#READY" is printed at start. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bench.h"
#include "dm.h"
#include "dm_proto.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TASK_STACK 32768

static void out(const char *s)
{
    fputs(s, stdout);
    fputc('\n', stdout);
}

static void mem(void)
{
    printf("#MEM free_internal=%u min_free_internal=%u largest_internal=%u stack_unused=%u stack_size=%u\n",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)TASK_STACK);
}

static void sizes(void)
{
    static const int precs[] = {12, 16, 34, 50, 100};
    for (int i = 0; dm_backends[i]; i++) {
        for (size_t k = 0; k < sizeof precs / sizeof precs[0]; k++) {
            dm_ctx c;
            dm_round r = DM_R_HALF_EVEN;
            if (dm_open(&c, dm_backends[i], precs[k], r) != 0 &&
                dm_open(&c, dm_backends[i], precs[k], r = DM_R_HALF_UP) != 0)
                continue;
            dm_parse(&c, 0, "3.1415926535897932384626433832795028841971693993751058209749445923078164");
            printf("#SIZE %s %d %u\n", dm_backends[i]->name, precs[k], (unsigned)c.b->num_size(&c, 0));
            dm_close(&c);
        }
    }
    printf("#SIZE END\n");
}

static void worker(void *arg)
{
    (void)arg;
    static char line[8192];
    printf("#READY %s\n", "decmath_s3");
    fflush(stdout);
    for (;;) {
        if (!fgets(line, sizeof line, stdin)) {
            vTaskDelay(1);
            continue;
        }
        if (line[0] == '#') {
            char *tok[6] = {0}, *save = NULL;
            int n = 0;
            line[strcspn(line, "\r\n")] = 0;
            while (n < 6 && (tok[n] = strtok_r(n ? NULL : line, " ", &save)) != NULL) n++;
            if (!strcmp(tok[0], "#BENCH")) {
                bench_cfg cfg = {NULL, NULL, 1000, 200};
                if (n > 1 && strcmp(tok[1], "-")) cfg.only_backend = tok[1];
                if (n > 2 && strcmp(tok[2], "-")) cfg.only_op = tok[2];
                if (n > 3) cfg.samples_fast = atoi(tok[3]);
                if (n > 4) cfg.samples_slow = atoi(tok[4]);
                int cases = bench_run(&cfg);
                printf("#END %d\n", cases);
            } else if (!strcmp(tok[0], "#MEM")) {
                mem();
            } else if (!strcmp(tok[0], "#MEMSTART")) {
                heap_caps_monitor_local_minimum_free_size_start();
                printf("#OK\n");
            } else if (!strcmp(tok[0], "#MEMSTOP")) {
                printf("#MEMLOCAL min_free_internal=%u\n",
                       (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
                heap_caps_monitor_local_minimum_free_size_stop();
            } else if (!strcmp(tok[0], "#SIZES")) {
                sizes();
            } else {
                printf("#BADCMD\n");
            }
        } else {
            dm_proto_line(line, out);
        }
        fflush(stdout);
    }
}

void app_main(void)
{
#if CONFIG_ESP_CONSOLE_UART
    /* The PPK2 bench: UART0 through the XIAO bridge. */
    uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 8192, 8192, 0, NULL, 0);
    uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
#else
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = 8192;
    cfg.tx_buffer_size = 8192;
    usb_serial_jtag_driver_install(&cfg);
    usb_serial_jtag_vfs_use_driver();
#endif
    setvbuf(stdin, NULL, _IONBF, 0);
    xTaskCreatePinnedToCore(worker, "dm", TASK_STACK, NULL, 5, NULL, 1);
}
