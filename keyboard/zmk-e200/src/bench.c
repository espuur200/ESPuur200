/*
 * The command port: a USB serial port beside ZMK's HID keyboard, for the
 * bench and for scripts (tools/zmk.py). It takes lines and answers each
 * with one line starting with "ok" or "err", as the I2C stand-in sketch
 * (tools/i2c_kbd/i2c_kbd.ino) does:
 *
 *   st              "ok zmk e200 vN out=USB|BLE:n|None connected=0|1 up=MS", or
 *                   out=I2C(USB) and the like: I2C, and ZMK's own endpoint
 *   uf2             restart into the UF2 bootloader (for tools that flash)
 *   reset           restart
 *   kbd press POS   press key position POS through ZMK's keymap
 *   kbd release POS release it
 *   out i2c         keyboard reports to the I2C link instead of USB or BLE
 *   out usb|ble|tog not to I2C, and the preferred of USB and BLE (kept in
 *                   ZMK's settings)
 *   bt clear        forget the active BLE profile's bond
 *   bt sel N        make BLE profile N the active one
 *   i2c st          the I2C link's registers and traffic counts
 *   i2c log         its latest transactions (W10=03 a write, R70 a read, P a probe)
 *   i2c r HEX16     queue an 8-byte boot report on it (once the main chip has
 *                   set the report mode), past ZMK's keymap
 *   wake            pull the link's interrupt line low for 20 ms
 *
 * Step K0 of the keyboard plan has the first ones, K1 and K2 the link's; K4 adds the sketch's bridge
 * commands (docs/architecture.md, "Keyboard firmware").
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/retention/bootmode.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/ring_buffer.h>

#include <zmk/endpoints.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/matrix.h>
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#endif
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
#include <e200/i2c_link.h>
#endif

LOG_MODULE_REGISTER(e200_bench, CONFIG_ZMK_LOG_LEVEL);

#define CMD_LINE_MAX 64

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(e200_bench_uart));

/* Receiving, in the interrupt: bytes into a line, whole lines to a queue. */
static char rx_line[CMD_LINE_MAX];
static size_t rx_len;
static bool rx_long;
K_MSGQ_DEFINE(lines, CMD_LINE_MAX, 4, 1);

/* Sending: answers into a ring that the interrupt empties. */
RING_BUF_DECLARE(tx_ring, 512);
static struct k_spinlock tx_lock;

static void run_lines(struct k_work *work);
static K_WORK_DEFINE(line_work, run_lines);

static void take_byte(uint8_t c) {
    if (c == '\n' || c == '\r') {
        if (rx_len > 0 && !rx_long) {
            rx_line[rx_len] = '\0';
            if (k_msgq_put(&lines, rx_line, K_NO_WAIT) == 0) {
                k_work_submit(&line_work);
            }
        }
        rx_len = 0;
        rx_long = false;
    } else if (rx_len < CMD_LINE_MAX - 1) {
        rx_line[rx_len++] = (char)c;
    } else {
        rx_long = true; /* dropped whole at its end */
    }
}

static void uart_isr(const struct device *dev, void *user_data) {
    ARG_UNUSED(user_data);
    while (uart_irq_update(dev) && uart_irq_is_pending(dev)) {
        if (uart_irq_rx_ready(dev)) {
            uint8_t buf[32];
            int n = uart_fifo_read(dev, buf, sizeof(buf));
            for (int i = 0; i < n; i++) {
                take_byte(buf[i]);
            }
        }
        if (uart_irq_tx_ready(dev)) {
            k_spinlock_key_t key = k_spin_lock(&tx_lock);
            uint8_t *data;
            uint32_t n = ring_buf_get_claim(&tx_ring, &data, 64);
            if (n == 0) {
                uart_irq_tx_disable(dev);
            } else {
                int sent = uart_fifo_fill(dev, data, (int)n);
                ring_buf_get_finish(&tx_ring, sent > 0 ? (uint32_t)sent : 0);
            }
            k_spin_unlock(&tx_lock, key);
        }
    }
}

static void say(const char *fmt, ...) {
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n > sizeof(buf) - 2) {
        n = (int)sizeof(buf) - 2;
    }
    buf[n++] = '\n';
    k_spinlock_key_t key = k_spin_lock(&tx_lock);
    ring_buf_put(&tx_ring, (const uint8_t *)buf, (uint32_t)n);
    k_spin_unlock(&tx_lock, key);
    uart_irq_tx_enable(uart);
}

/* A restart after the answer has had time to leave. */
static void restart(bool to_bootloader) {
    k_sleep(K_MSEC(50));
    if (to_bootloader) {
        int err = bootmode_set(BOOT_MODE_TYPE_BOOTLOADER);
        if (err < 0) {
            LOG_ERR("bootmode_set: %d", err);
        }
        sys_reboot(SYS_REBOOT_WARM);
    }
    sys_reboot(SYS_REBOOT_COLD);
}

/* A whole number from text, or -1. */
static long number(const char *s) {
    char *end;
    if (s == NULL || *s == '\0') {
        return -1;
    }
    long v = strtol(s, &end, 10);
    return (*end == '\0' && v >= 0) ? v : -1;
}

static void cmd_kbd(const char *what, const char *arg) {
    long pos = number(arg);
    bool press = strcmp(what, "press") == 0;
    if ((!press && strcmp(what, "release") != 0) || pos < 0 || pos >= ZMK_KEYMAP_LEN) {
        say("err kbd %s %s", what, arg ? arg : "");
        return;
    }
    raise_zmk_position_state_changed(
        (struct zmk_position_state_changed){.source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
                                            .state = press,
                                            .position = (uint32_t)pos,
                                            .timestamp = k_uptime_get()});
    say("ok");
}

static void cmd_out(const char *arg) {
    int err;
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    if (arg != NULL && strcmp(arg, "i2c") == 0) {
        e200_link_set_output(true);
        say("ok");
        return;
    }
    if (arg != NULL && (strcmp(arg, "usb") == 0 || strcmp(arg, "ble") == 0 ||
                        strcmp(arg, "tog") == 0)) {
        e200_link_set_output(false);
    }
#endif
    if (arg != NULL && strcmp(arg, "usb") == 0) {
        err = zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_USB);
    } else if (arg != NULL && strcmp(arg, "ble") == 0) {
        err = zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
    } else if (arg != NULL && strcmp(arg, "tog") == 0) {
        err = zmk_endpoint_toggle_preferred_transport();
    } else {
        say("err out %s", arg ? arg : "");
        return;
    }
    if (err < 0) {
        say("err out %d", err);
    } else {
        say("ok");
    }
}

static void cmd_bt(const char *what, const char *arg) {
#if IS_ENABLED(CONFIG_ZMK_BLE)
    if (strcmp(what, "clear") == 0) {
        zmk_ble_clear_bonds();
        say("ok");
        return;
    }
    long n = number(arg);
    if (strcmp(what, "sel") == 0 && n >= 0 && n <= UINT8_MAX) {
        int err = zmk_ble_prof_select((uint8_t)n);
        if (err < 0) {
            say("err bt sel %d", err);
        } else {
            say("ok");
        }
        return;
    }
    say("err bt %s", what);
#else
    ARG_UNUSED(what);
    ARG_UNUSED(arg);
    say("err no ble");
#endif
}

#if IS_ENABLED(CONFIG_E200_I2C_LINK)
static int hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void cmd_i2c(const char *what, const char *arg) {
    char text[180];
    if (strcmp(what, "st") == 0) {
        e200_link_status(text, sizeof(text));
        say("ok %s", text);
    } else if (strcmp(what, "log") == 0) {
        e200_link_log(text, sizeof(text));
        say("ok %s", text);
    } else if (strcmp(what, "r") == 0 && arg != NULL && strlen(arg) == 16) {
        uint8_t report[8];
        for (int i = 0; i < 8; i++) {
            int hi = hex_digit(arg[2 * i]), lo = hex_digit(arg[2 * i + 1]);
            if (hi < 0 || lo < 0) {
                say("err bad report");
                return;
            }
            report[i] = (uint8_t)(hi << 4 | lo);
        }
        int ret = e200_link_queue(report);
        if (ret == -EAGAIN) {
            say("err mode");
        } else {
            say(ret == 1 ? "ok replaced" : "ok");
        }
    } else {
        say("err i2c %s", what);
    }
}
#endif

static void cmd_st(void) {
    char out[24];
    zmk_endpoint_instance_to_str(zmk_endpoint_get_selected(), out, sizeof(out));
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    if (e200_link_output()) {
        char zmk_out[16];
        zmk_endpoint_instance_to_str(zmk_endpoint_get_selected(), zmk_out, sizeof(zmk_out));
        snprintf(out, sizeof(out), "I2C(%s)", zmk_out);
    }
#endif
    say("ok zmk e200 v%d out=%s connected=%d up=%lld", CONFIG_E200_BENCH_VERSION, out,
        zmk_endpoint_is_connected() ? 1 : 0, (long long)k_uptime_get());
}

static void run_line(char *line) {
    char *save = NULL;
    char *cmd = strtok_r(line, " ", &save);
    char *a = strtok_r(NULL, " ", &save);
    char *b = strtok_r(NULL, " ", &save);
    if (cmd == NULL) {
        return;
    }
    if (strcmp(cmd, "st") == 0) {
        cmd_st();
    } else if (strcmp(cmd, "uf2") == 0) {
        say("ok");
        restart(true);
    } else if (strcmp(cmd, "reset") == 0) {
        say("ok");
        restart(false);
    } else if (strcmp(cmd, "kbd") == 0 && a != NULL) {
        cmd_kbd(a, b);
    } else if (strcmp(cmd, "out") == 0) {
        cmd_out(a);
    } else if (strcmp(cmd, "bt") == 0 && a != NULL) {
        cmd_bt(a, b);
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
    } else if (strcmp(cmd, "i2c") == 0 && a != NULL) {
        cmd_i2c(a, b);
    } else if (strcmp(cmd, "wake") == 0) {
        e200_link_wake();
        say("ok");
#endif
    } else {
        say("err %s", cmd);
    }
}

static void run_lines(struct k_work *work) {
    ARG_UNUSED(work);
    char line[CMD_LINE_MAX];
    while (k_msgq_get(&lines, line, K_NO_WAIT) == 0) {
        run_line(line);
    }
}

static int bench_init(void) {
    if (!device_is_ready(uart)) {
        LOG_ERR("command port not ready");
        return -ENODEV;
    }
    uart_irq_callback_user_data_set(uart, uart_isr, NULL);
    uart_irq_rx_enable(uart);
    return 0;
}

SYS_INIT(bench_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
