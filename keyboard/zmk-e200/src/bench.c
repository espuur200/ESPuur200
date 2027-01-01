/*
 * The command port: a USB serial port beside ZMK's HID keyboard, for the
 * bench and for scripts (tools/zmk.py, tools/i2c_keyboard.py). It takes
 * lines and answers each with one line starting with "ok" or "err", and
 * speaks the protocol of the I2C stand-in sketch (tools/i2c_kbd/i2c_kbd.ino)
 * so that this firmware can take its place on the bench:
 *
 *   st              "ok zmk e200 vN mode=i2c|wireless out=USB|BLE:n|None
 *                   connected=0|1 prefer=usb|ble|none ble=P/0|1 up=MS
 *                   bridge=0|1 from_board=N to_board=N
 *                   dropped=N rx_errors=N/0xR", out=I2C(USB) and the like
 *                   meaning I2C, with ZMK's own endpoint in brackets (in I2C
 *                   mode BLE does not advertise, so it is USB or None);
 *                   prefer is ZMK's preferred transport, ble its active
 *                   profile and whether that is connected (ZMK goes to BLE
 *                   only then: a host bonded on another profile can be
 *                   connected meanwhile); rx_errors counts receive errors from the board, R their
 *                   UART_ERROR_* reasons or'ed (breaks while it is in reset
 *                   show as framing errors)
 *   mode            "ok mode=i2c|wireless switch=i2c|wireless forced=0|1"
 *   mode i2c|wireless  restart in that mode whatever the switch says (until
 *                   the switch moves or the power goes)
 *   mode switch     restart in the mode the switch says
 *   uf2             restart into the UF2 bootloader (for tools that flash)
 *   reset           restart
 *   kbd press POS   press key position POS through ZMK's keymap
 *   kbd release POS release it
 *   out i2c         keyboard reports to the I2C link instead of USB or BLE
 *   out usb|ble|tog not to I2C, and the preferred of USB and BLE (kept in
 *                   ZMK's settings)
 *   bt clear        forget the active BLE profile's bond
 *   bt sel N        make BLE profile N the active one
 *   bt drop         disconnect the active profile's host (it reconnects)
 *   bt conns        the connection objects held (state, role, address)
 *   bt adv          advertising stopped and started afresh
 *   crash           the last fatal error, kept over the restart: "ok crash
 *                   none", or reason, PC, LR, uptime (ms), thread and, for
 *                   an assertion in the Bluetooth controller, file:line
 *   hog MS US [GAP] for MS ms, interrupts held off US microseconds in every
 *                   GAP (1000): a test of how ZMK's Bluetooth takes it
 *   i2c st          the I2C link's registers and traffic counts
 *   i2c log         its latest transactions (W10=03 a write, R70 a read, P a probe)
 *   i2c wait        how long reports waited until the main chip read them
 *                   (the last 128; the count starts again)
 *   i2c r HEX16     as "r", answered "ok" or "ok replaced"
 *
 * and the sketch's own (its header has the details):
 *
 *   r HEX16         queue an 8-byte boot report on the I2C link, past ZMK's
 *                   keymap: "ok T0 T1" (microseconds before and after), or
 *                   "err mode N" before the main chip has set the report mode;
 *                   with the I2C output off (the Wireless mode), send it as
 *                   ZMK's keyboard report to the connected BLE profile
 *                   instead, or "err not connected"
 *   wake            pull the link's interrupt line low for 20 ms
 *   gone SECS       stop answering on I2C for SECS seconds, then come back in
 *                   mode 0 and say "back T"
 *   bridge 1|0      pass the board's console through (see below); the port
 *                   closing ends it too
 *   run             restart the board (its RESET low for 50 ms)
 *   boot            restart it into the ROM loader (G0 held low across it)
 *   baud N          the bridge's baud rate (115200, 230400, 460800, 921600)
 *   raw 1|0         no wake bytes and the board's RX kept driven (esptool)
 *
 * It also says "mode N T" by itself when the main chip changes the link's
 * mode register. The sketch's Tab5 Keyboard ("tab5", "k") is not here.
 *
 * The bridge: while it is on, the port carries two streams, as the sketch's
 * does. To the host: what the board sends, as it comes, with each 0x1E sent
 * twice, and this port's own lines, each after a single 0x1E. From the host:
 * lines as before, and bytes for the board as frames: 0x1F, a length
 * (1-255), the bytes (src/bridge.c sends them). Reading from USB stops while
 * the queue to the board is short of room, so the host waits rather than
 * bytes being lost (esptool through the bridge).
 *
 * Steps K0-K4 of the keyboard plan (docs/dev/hardware/Dev-Keyboard-Firmware.md, "Keyboard
 * firmware").
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/fatal.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/retention/bootmode.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/ring_buffer.h>

#include <dt-bindings/zmk/hid_usage_pages.h>
#include <zmk/endpoints.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include <zmk/matrix.h>
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#include <zephyr/bluetooth/conn.h>
#endif
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
#include <e200/mode.h>
#endif
#if IS_ENABLED(CONFIG_E200_I2C_LINK)
#include <e200/i2c_link.h>
#endif
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
#include <e200/bridge.h>
#endif

LOG_MODULE_REGISTER(e200_bench, CONFIG_ZMK_LOG_LEVEL);

#define CMD_LINE_MAX 64
#define FROM_PORT 0x1E /* before each of this port's lines while bridging */
#define FRAME 0x1F     /* starts a frame of bytes for the board */
#define DTR_POLL_MS 200

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(e200_bench_uart));

/* Receiving, in the interrupt: bytes into a line, whole lines to a queue,
 * frames to the bridge. */
static char rx_line[CMD_LINE_MAX];
static size_t rx_len;
static bool rx_long;
/* -1 not in a frame, 0 its length next; unused without the bridge */
static __maybe_unused int frame_left = -1;
static bool rx_paused;      /* the bridge's queue is short of room */
K_MSGQ_DEFINE(lines, CMD_LINE_MAX, 8, 1);

/* Sending: answers and the board's console into a ring that the interrupt
 * empties. */
RING_BUF_DECLARE(tx_ring, 4096);
static struct k_spinlock tx_lock;
static volatile bool bridge;
static uint32_t n_dropped;

static void run_lines(struct k_work *work);
static K_WORK_DEFINE(line_work, run_lines);

/* Microseconds, wrapping, as the sketch's micros(); unused without the
 * bridge and the I2C link. */
static __maybe_unused uint32_t micros(void) { return (uint32_t)k_ticks_to_us_floor64(k_uptime_ticks()); }

static void take_line_byte(uint8_t c) {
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

static void take_byte(uint8_t c) {
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
    if (frame_left == 0) {
        frame_left = c == 0 ? -1 : c;
        return;
    }
    if (frame_left > 0) {
        (void)e200_bridge_put(&c, 1); /* room was checked before reading */
        frame_left--;
        if (frame_left == 0) {
            frame_left = -1;
        }
        return;
    }
    if (c == FRAME) {
        frame_left = 0;
        return;
    }
#endif
    take_line_byte(c);
}

static void uart_isr(const struct device *dev, void *user_data) {
    ARG_UNUSED(user_data);
    while (uart_irq_update(dev) && uart_irq_is_pending(dev)) {
        if (!rx_paused && uart_irq_rx_ready(dev)) {
            uint8_t buf[32];
            int max = (int)sizeof(buf);
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
            size_t room = e200_bridge_room();
            if (room < sizeof(buf)) {
                /* The host waits (USB NAKs) until the bridge has sent some. */
                rx_paused = true;
                uart_irq_rx_disable(dev);
                max = 0;
            }
#endif
            int n = max > 0 ? uart_fifo_read(dev, buf, max) : 0;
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
    size_t at = 0;
    if (bridge) {
        buf[at++] = FROM_PORT;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + at, sizeof(buf) - at - 1, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    at += (size_t)n;
    if (at > sizeof(buf) - 2) {
        at = sizeof(buf) - 2;
    }
    buf[at++] = '\n';
    k_spinlock_key_t key = k_spin_lock(&tx_lock);
    if (ring_buf_put(&tx_ring, (const uint8_t *)buf, (uint32_t)at) < at) {
        n_dropped++;
    }
    k_spin_unlock(&tx_lock, key);
    uart_irq_tx_enable(uart);
}

#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
void e200_bench_from_board(const uint8_t *data, size_t n) {
    if (!bridge) {
        return; /* dropped, as the sketch does */
    }
    /* Copied in runs up to each 0x1E, which is sent twice (the board's,
     * not the start of a line). The lock holds off every interrupt, the
     * radio's included: a full 256 bytes put one at a time held it 750 us,
     * a run 30 us, and Zephyr's Bluetooth controller held off for 200 us
     * just as it starts advertising goes silent or asserts ("hog"). */
    k_spinlock_key_t key = k_spin_lock(&tx_lock);
    size_t i = 0;
    while (i < n) {
        const uint8_t *esc = memchr(&data[i], FROM_PORT, n - i);
        size_t run = esc != NULL ? (size_t)(esc - &data[i]) + 1 : n - i;
        if (ring_buf_space_get(&tx_ring) < run + (esc != NULL ? 1 : 0)) {
            n_dropped += (uint32_t)(n - i);
            break;
        }
        ring_buf_put(&tx_ring, &data[i], (uint32_t)run);
        if (esc != NULL) {
            ring_buf_put(&tx_ring, esc, 1);
        }
        i += run;
    }
    k_spin_unlock(&tx_lock, key);
    uart_irq_tx_enable(uart);
}

void e200_bench_room_made(void) {
    if (rx_paused && e200_bridge_room() >= 64) {
        rx_paused = false;
        uart_irq_rx_enable(uart);
    }
}

/* The host closing the port (DTR low) ends the bridge, as in the sketch. */
static void dtr_check(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(dtr_work, dtr_check);

static void dtr_check(struct k_work *work) {
    ARG_UNUSED(work);
    uint32_t dtr = 1;
    if (uart_line_ctrl_get(uart, UART_LINE_CTRL_DTR, &dtr) == 0 && !dtr) {
        bridge = false;
        e200_bridge_listen(false);
        return;
    }
    if (bridge) {
        k_work_reschedule(&dtr_work, K_MSEC(DTR_POLL_MS));
    }
}
#endif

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

#if IS_ENABLED(CONFIG_E200_BENCH_FATAL_TO_UF2)
/* What the last fatal error was, kept over the restart in RAM that start-up
 * does not clear, for the "crash" command. */
#define CRASH_MAGIC 0x0E200C4A
struct crash_rec {
    uint32_t magic;
    uint32_t reason, pc, lr, up_ms, line;
    char thread[16];
    char file[40];
};
static __noinit struct crash_rec crash_now;
static struct crash_rec crash_last;

#if IS_ENABLED(CONFIG_BT_CTLR_ASSERT_HANDLER)
/* An assertion in Zephyr's Bluetooth controller: where, then the fatal error. */
void bt_ctlr_assert_handle(char *file, uint32_t line) {
    const char *base = strrchr(file, '/');
    strncpy(crash_now.file, base != NULL ? base + 1 : file, sizeof(crash_now.file) - 1);
    crash_now.file[sizeof(crash_now.file) - 1] = '\0';
    crash_now.line = line;
    k_panic();
}
#endif

/*
 * Zephyr's default halts the chip on a fatal error, which on the bench
 * leaves the XIAO deaf on USB until someone double-presses its reset
 * button. Restart into the UF2 bootloader instead, so that a fixed image
 * can be copied over without hands (tools/zmk.py flash finds the drive).
 */
void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf) {
    crash_now.reason = reason;
    crash_now.pc = esf != NULL ? esf->basic.pc : 0;
    crash_now.lr = esf != NULL ? esf->basic.lr : 0;
    crash_now.up_ms = k_uptime_get_32();
    const char *name = k_thread_name_get(k_current_get());
    if (name != NULL && name[0] != '\0') {
        snprintf(crash_now.thread, sizeof(crash_now.thread), "%s", name);
    } else {
        snprintf(crash_now.thread, sizeof(crash_now.thread), "%p", (void *)k_current_get());
    }
    crash_now.magic = CRASH_MAGIC;
    LOG_PANIC();
    LOG_ERR("fatal error %u: restarting into the UF2 bootloader", reason);
    (void)bootmode_set(BOOT_MODE_TYPE_BOOTLOADER);
    sys_reboot(SYS_REBOOT_WARM);
    CODE_UNREACHABLE;
}
#endif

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
        err = e200_link_set_output(true);
        if (err < 0) {
            say("err out i2c: wireless mode");
        } else {
            say("ok");
        }
        return;
    }
    if (arg != NULL && (strcmp(arg, "usb") == 0 || strcmp(arg, "ble") == 0 ||
                        strcmp(arg, "tog") == 0)) {
        (void)e200_link_set_output(false);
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

#if IS_ENABLED(CONFIG_ZMK_BLE)
struct conns_line {
    char text[160];
    size_t at;
};

static void conns_one(struct bt_conn *conn, void *data) {
    struct conns_line *l = data;
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) != 0 || l->at >= sizeof(l->text)) {
        return;
    }
    const bt_addr_le_t *a = bt_conn_get_dst(conn);
    int n = snprintf(l->text + l->at, sizeof(l->text) - l->at, " %d/%d/..:%02x:%02x",
                     (int)info.state, (int)info.role, a->a.val[1], a->a.val[0]);
    if (n > 0) {
        l->at += (size_t)n;
    }
}
#endif

static void cmd_bt(const char *what, const char *arg) {
#if IS_ENABLED(CONFIG_ZMK_BLE)
    if (strcmp(what, "conns") == 0) {
        /* state (0 disconnected, 1 connecting, 2 connected, 3 disconnecting)
         * and role (1 peripheral) of each, the advertiser's spare included */
        struct conns_line l = {.at = 0};
        bt_conn_foreach(BT_CONN_TYPE_LE, conns_one, &l);
        say("ok conns%s", l.at ? l.text : " none");
        return;
    }
    if (strcmp(what, "clear") == 0) {
        zmk_ble_clear_bonds();
        say("ok");
        return;
    }
    if (strcmp(what, "adv") == 0) {
        /* Advertising stopped and started afresh, as ZMK does every
         * CONFIG_ZMK_BLE_ADV_REFRESH seconds while no host is connected. */
        int err = zmk_ble_adv_restart();
        if (err < 0) {
            say("err bt adv %d", err);
        } else {
            say("ok");
        }
        return;
    }
    if (strcmp(what, "drop") == 0) {
        /* The active profile's host is disconnected; ZMK advertises again
         * at once, as after a link loss. */
        int err = zmk_ble_prof_disconnect((uint8_t)zmk_ble_active_profile_index());
        if (err < 0) {
            say("err bt drop %d", err);
        } else {
            say("ok");
        }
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

/* "r HEX16" (sketch) when the answer has the times, "i2c r HEX16" when not. */
static void cmd_report(const char *arg, bool sketch) {
    uint32_t t0 = micros();
    uint8_t report[8];
    if (arg == NULL || strlen(arg) != 16) {
        say("err bad report");
        return;
    }
    for (int i = 0; i < 8; i++) {
        int hi = hex_digit(arg[2 * i]), lo = hex_digit(arg[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            say("err bad report");
            return;
        }
        report[i] = (uint8_t)(hi << 4 | lo);
    }
    if (!e200_link_output()) {
        /* Not on I2C (the Wireless mode): through ZMK's HID report, to the
         * endpoint it has chosen, which must be a connected BLE profile
         * (the bench build drops what would go to USB). The body is the
         * boot report (HKRO with 6 keys, checked in i2c_link.c). */
        struct zmk_endpoint_instance ep = zmk_endpoint_get_selected();
        if (ep.transport != ZMK_TRANSPORT_BLE) {
            say("err not connected");
            return;
        }
        memcpy(&zmk_hid_get_keyboard_report()->body, report, sizeof(report));
        int err = zmk_endpoint_send_report(HID_USAGE_KEY);
        if (err < 0) {
            say("err send %d", err);
        } else if (sketch) {
            say("ok %u %u", t0, micros());
        } else {
            say("ok");
        }
        return;
    }
    int ret = e200_link_queue(report);
    if (ret == -EAGAIN) {
        say("err mode %u", e200_link_mode());
    } else if (sketch) {
        /* A full queue has its newest report replaced, not "err full". */
        say("ok %u %u", t0, micros());
    } else {
        say(ret == 1 ? "ok replaced" : "ok");
    }
}

static void cmd_i2c(const char *what, const char *arg) {
    char text[180];
    if (strcmp(what, "st") == 0) {
        e200_link_status(text, sizeof(text));
        say("ok %s", text);
    } else if (strcmp(what, "log") == 0) {
        e200_link_log(text, sizeof(text));
        say("ok %s", text);
    } else if (strcmp(what, "wait") == 0) {
        e200_link_waits(text, sizeof(text));
        say("ok %s", text);
    } else if (strcmp(what, "r") == 0) {
        cmd_report(arg, false);
    } else {
        say("err i2c %s", what);
    }
}

void e200_link_mode_changed(uint8_t mode) { say("mode %u %u", mode, micros()); }

static void came_back(void) { say("back %u", micros()); }

static void cmd_gone(const char *arg) {
    /* Seconds, with a fraction allowed ("gone 2", "gone 0.5"), as atof. */
    char *end;
    double secs = arg != NULL ? strtod(arg, &end) : -1;
    if (arg == NULL || *end != '\0' || secs < 0 || secs > 3600) {
        say("err gone %s", arg ? arg : "");
        return;
    }
    if (e200_link_gone((uint32_t)(secs * 1000), came_back) < 0) {
        say("err gone: wireless mode");
        return;
    }
    say("ok");
}
#endif

#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
static void cmd_mode(const char *arg) {
    if (arg == NULL) {
        say("ok mode=%s switch=%s forced=%d", e200_mode_name(e200_mode()),
            e200_mode_name(e200_mode_switch()), e200_mode_forced() ? 1 : 0);
        return;
    }
    enum e200_mode m;
    if (strcmp(arg, "i2c") == 0) {
        m = E200_MODE_I2C;
    } else if (strcmp(arg, "wireless") == 0) {
        m = E200_MODE_WIRELESS;
    } else if (strcmp(arg, "switch") == 0) {
        m = 0;
    } else {
        say("err mode %s", arg);
        return;
    }
    say("ok");
    k_sleep(K_MSEC(50));
    e200_mode_force(m);
}
#endif

#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
/* "bridge", "baud", "raw", "run" and "boot"; false if cmd is none of them. */
static bool cmd_bridge(const char *cmd, const char *arg) {
    if (strcmp(cmd, "bridge") == 0 || strcmp(cmd, "raw") == 0) {
        if (arg == NULL || (strcmp(arg, "1") != 0 && strcmp(arg, "0") != 0)) {
            say("err %s %s", cmd, arg ? arg : "");
            return true;
        }
        bool on = arg[0] == '1';
        if (cmd[0] == 'b') {
            bridge = on; /* before the answer: it goes out marked as a line */
            e200_bridge_listen(on);
            if (on) {
                k_work_reschedule(&dtr_work, K_MSEC(DTR_POLL_MS));
            }
            say("ok bridge %u", on);
        } else {
            e200_bridge_raw(on);
            say("ok raw %u", on);
        }
    } else if (strcmp(cmd, "baud") == 0) {
        long b = number(arg);
        if (b < 0 || e200_bridge_baud((uint32_t)b) < 0) {
            say("err baud %s", arg ? arg : "");
        } else {
            say("ok baud %ld", b);
        }
    } else if (strcmp(cmd, "run") == 0 || strcmp(cmd, "boot") == 0) {
        e200_bridge_restart(cmd[0] == 'b');
        say("ok");
    } else {
        return false;
    }
    return true;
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
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
    const char *mode = e200_mode_name(e200_mode());
#else
    const char *mode = "i2c";
#endif
    uint32_t from = 0, to = 0, rx_errors = 0, rx_reasons = 0;
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
    e200_bridge_counts(&from, &to, &rx_errors, &rx_reasons);
#endif
    enum zmk_transport pref = zmk_endpoint_get_preferred_transport();
    const char *prefer = pref == ZMK_TRANSPORT_USB ? "usb" : pref == ZMK_TRANSPORT_BLE ? "ble" : "none";
    int ble_profile = -1, ble_connected = 0;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    ble_profile = zmk_ble_active_profile_index();
    ble_connected = zmk_ble_active_profile_is_connected() ? 1 : 0;
#endif
    say("ok zmk e200 v%d mode=%s out=%s connected=%d prefer=%s ble=%d/%d up=%lld bridge=%u "
        "from_board=%u to_board=%u dropped=%u rx_errors=%u/0x%x",
        CONFIG_E200_BENCH_VERSION, mode, out, zmk_endpoint_is_connected() ? 1 : 0, prefer,
        ble_profile, ble_connected, (long long)k_uptime_get(), bridge ? 1u : 0u, from, to,
        n_dropped, rx_errors, rx_reasons);
}

/* "hog": interrupts held off for hog_us every hog_gap microseconds, for
 * hog_ms, on a thread of its own so that the work queues run meanwhile. */
static volatile uint32_t hog_ms, hog_us, hog_gap;
static K_SEM_DEFINE(hog_sem, 0, 1);
static void hog_thread(void *a, void *b, void *c) {
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    while (true) {
        k_sem_take(&hog_sem, K_FOREVER);
        int64_t end = k_uptime_get() + hog_ms;
        while (k_uptime_get() < end) {
            unsigned int key = irq_lock();
            k_busy_wait(hog_us);
            irq_unlock(key);
            k_usleep((int32_t)hog_gap);
        }
    }
}
K_THREAD_DEFINE(e200_hog, 768, hog_thread, NULL, NULL, NULL, 10, 0, 0);

static void run_line(char *line) {
    char *save = NULL;
    char *cmd = strtok_r(line, " ", &save);
    char *a = strtok_r(NULL, " ", &save);
    char *b = strtok_r(NULL, " ", &save);
    if (cmd == NULL) {
        return;
    }
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE)
    if (cmd_bridge(cmd, a)) {
        return;
    }
#endif
    if (strcmp(cmd, "st") == 0) {
        cmd_st();
    } else if (strcmp(cmd, "uf2") == 0) {
        say("ok");
        restart(true);
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
    } else if (strcmp(cmd, "mode") == 0) {
        cmd_mode(a);
#endif
#if IS_ENABLED(CONFIG_E200_BENCH_FATAL_TO_UF2)
    } else if (strcmp(cmd, "crash") == 0) {
        if (crash_last.magic != CRASH_MAGIC) {
            say("ok crash none");
        } else {
            say("ok crash reason=%u pc=0x%08x lr=0x%08x up=%u thread=%s at=%s:%u",
                crash_last.reason, crash_last.pc, crash_last.lr, crash_last.up_ms,
                crash_last.thread, crash_last.file[0] ? crash_last.file : "-",
                crash_last.line);
        }
#endif
    } else if (strcmp(cmd, "hog") == 0) {
        char *g = strtok_r(NULL, " ", &save);
        long ms = number(a), us = number(b), gap = g != NULL ? number(g) : 1000;
        if (ms < 0 || ms > 60000 || us < 0 || us > 10000 || gap < 0 || gap > 1000000) {
            say("err hog MS US [GAP]");
        } else {
            hog_ms = (uint32_t)ms;
            hog_us = (uint32_t)us;
            hog_gap = (uint32_t)gap;
            k_sem_give(&hog_sem);
            say("ok");
        }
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
    } else if (strcmp(cmd, "r") == 0) {
        cmd_report(a, true);
    } else if (strcmp(cmd, "gone") == 0) {
        cmd_gone(a);
    } else if (strcmp(cmd, "wake") == 0) {
        e200_link_wake();
        say("ok");
#endif
    } else if (strcmp(cmd, "tab5") == 0 || strcmp(cmd, "k") == 0) {
        say("err %s: the Tab5 Keyboard is the sketch's (tools/i2c_kbd)", cmd);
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
#if IS_ENABLED(CONFIG_E200_BENCH_FATAL_TO_UF2)
    if (crash_now.magic == CRASH_MAGIC) {
        crash_last = crash_now;
    }
    memset(&crash_now, 0, sizeof(crash_now));
#endif
    if (!device_is_ready(uart)) {
        LOG_ERR("command port not ready");
        return -ENODEV;
    }
    uart_irq_callback_user_data_set(uart, uart_isr, NULL);
    uart_irq_rx_enable(uart);
    return 0;
}

SYS_INIT(bench_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
