/*
 * The bench bridge to the ESPuur200 board, as tools/i2c_kbd/i2c_kbd.ino does
 * it (an "e200,bench-bridge" node).
 *
 * The board's console, on its UART0 in a build with
 * port/cores3/sdkconfig.bench_uart, comes in on a Zephyr UART (the XIAO's
 * uart0, RX only, on D7) in the asynchronous mode, two DMA buffers in turn
 * with the bytes counted by a TIMER (the shield's .conf: the enhanced mode
 * restarts the receiver at pauses and garbles bytes that start meanwhile),
 * and goes to the command port (e200_bench_from_board()). What the host
 * sends the board is queued here and sent by a thread on UARTE1, driven
 * through its registers, on D6. D6 is driven only while frames go out and
 * let go (input, no pull) 50 ms after the last one, so that it does not feed
 * the board through its RX pin when the board has no power. After 500 ms
 * with nothing sent, a frame comes after six 0xF8 bytes spread over 6 ms:
 * they wake the board from light sleep (by edges on its RX line, so they are
 * lost themselves), and the board drops those it does receive. In raw mode
 * (esptool) neither happens.
 *
 * RESET and G0 are open drain, let go except while restarting the board.
 * While the board has no supply (Wireless mode on the Palmtop, whose
 * keyboard turns the display board off: src/mode.c), bytes for it are
 * dropped rather than sent, so that D6 never feeds it.
 *
 * With E200_BENCH_BRIDGE_ON_DEMAND (the Keyboard Board) the UART receives
 * only while the bridge is on.
 *
 * Step K4 of the keyboard plan.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/ring_buffer.h>

#include <hal/nrf_gpio.h>
#include <hal/nrf_uarte.h>
#include <soc_nrf_common.h>

#include <e200/bridge.h>
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
#include <e200/mode.h>
#endif

LOG_MODULE_REGISTER(e200_bridge, CONFIG_ZMK_LOG_LEVEL);

#define BRIDGE DT_INST(0, e200_bench_bridge)
#define TX_UARTE_NODE DT_NODELABEL(uart1)

BUILD_ASSERT(!DT_NODE_HAS_STATUS(TX_UARTE_NODE, okay),
             "the bridge drives UARTE1 itself: leave uart1 disabled");

#define QUIET_MS 500
#define IDLE_MS 50
#define WAKE_BYTE 0xF8
#define WAKE_BYTES 6
#define FRAME_MAX 255
#define RX_BUF_LEN 256
#define RX_TIMEOUT_US 200

static const struct device *const rx_uart = DEVICE_DT_GET(DT_PHANDLE(BRIDGE, uart));
static const struct gpio_dt_spec reset_pin = GPIO_DT_SPEC_GET(BRIDGE, reset_gpios);
static const struct gpio_dt_spec boot_pin = GPIO_DT_SPEC_GET(BRIDGE, boot_gpios);
static const uint32_t tx_psel = NRF_DT_GPIOS_TO_PSEL(BRIDGE, tx_gpios);
static NRF_UARTE_Type *const tx_uarte = (NRF_UARTE_Type *)DT_REG_ADDR(TX_UARTE_NODE);

static uint32_t baud = DT_PROP(DT_PHANDLE(BRIDGE, uart), current_speed);
static bool raw;
static bool listening = !IS_ENABLED(CONFIG_E200_BENCH_BRIDGE_ON_DEMAND);
static bool tx_on;
static int64_t last_tx_ms = -QUIET_MS - 1;
static uint32_t n_from_board, n_to_board, n_rx_errors, rx_reasons_seen;

/* To the board: filled by the command port's interrupt, emptied here. */
RING_BUF_DECLARE(to_board, 1024);
static struct k_spinlock to_board_lock;
static K_SEM_DEFINE(to_board_sem, 0, 1);
static K_SEM_DEFINE(tx_done, 0, 1);
static uint8_t tx_dma[FRAME_MAX]; /* EasyDMA reads RAM only */

/* From the board. */
static uint8_t rx_bufs[2][RX_BUF_LEN];
static uint8_t rx_next;
static struct k_work_delayable rx_restart;

static nrf_uarte_baudrate_t baud_reg(uint32_t b) {
    switch (b) {
    case 115200:
        return NRF_UARTE_BAUDRATE_115200;
    case 230400:
        return NRF_UARTE_BAUDRATE_230400;
    case 921600:
        return NRF_UARTE_BAUDRATE_921600;
    default:
        return NRF_UARTE_BAUDRATE_460800;
    }
}

/* Whether the board at the other end has its supply (src/mode.c): bytes for
 * a board without it are dropped, as sending them would feed it through its
 * RX pin. */
static bool board_powered(void) {
#if IS_ENABLED(CONFIG_E200_MODE_SWITCH)
    return e200_display_powered();
#else
    return true;
#endif
}

size_t e200_bridge_put(const uint8_t *data, size_t n) {
    if (!board_powered()) {
        return n;
    }
    k_spinlock_key_t key = k_spin_lock(&to_board_lock);
    uint32_t put = ring_buf_put(&to_board, data, (uint32_t)n);
    k_spin_unlock(&to_board_lock, key);
    if (put > 0) {
        k_sem_give(&to_board_sem);
    }
    return put;
}

size_t e200_bridge_room(void) {
    k_spinlock_key_t key = k_spin_lock(&to_board_lock);
    uint32_t room = ring_buf_space_get(&to_board);
    k_spin_unlock(&to_board_lock, key);
    return room;
}

static void tx_isr(const void *arg) {
    ARG_UNUSED(arg);
    if (nrf_uarte_event_check(tx_uarte, NRF_UARTE_EVENT_ENDTX)) {
        nrf_uarte_event_clear(tx_uarte, NRF_UARTE_EVENT_ENDTX);
        nrf_uarte_int_disable(tx_uarte, NRF_UARTE_INT_ENDTX_MASK);
        k_sem_give(&tx_done);
    }
}

static void tx_bytes(const uint8_t *data, size_t n) {
    memcpy(tx_dma, data, n);
    k_sem_reset(&tx_done);
    nrf_uarte_tx_buffer_set(tx_uarte, tx_dma, n);
    nrf_uarte_event_clear(tx_uarte, NRF_UARTE_EVENT_ENDTX);
    nrf_uarte_int_enable(tx_uarte, NRF_UARTE_INT_ENDTX_MASK);
    nrf_uarte_task_trigger(tx_uarte, NRF_UARTE_TASK_STARTTX);
    /* 255 bytes take 22 ms at 115200 baud. */
    if (k_sem_take(&tx_done, K_MSEC(100)) != 0) {
        LOG_ERR("UARTE1: no ENDTX");
    }
}

static void tx_start(void) {
    if (tx_on) {
        return;
    }
    /* The pin is driven high before the UARTE takes it, so that the line
     * shows no start bit. */
    nrf_gpio_pin_set(tx_psel);
    nrf_gpio_cfg_output(tx_psel);
    nrf_uarte_txrx_pins_set(tx_uarte, tx_psel, NRF_UARTE_PSEL_DISCONNECTED);
    tx_uarte->CONFIG = 0; /* 8N1, no flow control */
    nrf_uarte_baudrate_set(tx_uarte, baud_reg(baud));
    nrf_uarte_enable(tx_uarte);
    tx_on = true;
}

static void tx_stop(void) {
    if (!tx_on) {
        return;
    }
    nrf_uarte_event_clear(tx_uarte, NRF_UARTE_EVENT_TXSTOPPED);
    nrf_uarte_task_trigger(tx_uarte, NRF_UARTE_TASK_STOPTX);
    for (int i = 0; i < 1000 && !nrf_uarte_event_check(tx_uarte, NRF_UARTE_EVENT_TXSTOPPED);
         i++) {
        k_busy_wait(1);
    }
    nrf_uarte_disable(tx_uarte);
    nrf_uarte_txrx_pins_set(tx_uarte, NRF_UARTE_PSEL_DISCONNECTED, NRF_UARTE_PSEL_DISCONNECTED);
    nrf_gpio_cfg_default(tx_psel); /* input, disconnected, no pull */
    tx_on = false;
}

static void to_board_thread(void *a, void *b, void *c) {
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    uint8_t frame[FRAME_MAX];
    while (true) {
        (void)k_sem_take(&to_board_sem, tx_on && !raw ? K_MSEC(IDLE_MS) : K_FOREVER);
        while (true) {
            k_spinlock_key_t key = k_spin_lock(&to_board_lock);
            uint32_t n = ring_buf_get(&to_board, frame, sizeof(frame));
            k_spin_unlock(&to_board_lock, key);
            if (n == 0) {
                break;
            }
            e200_bench_room_made();
            tx_start();
            if (!raw && k_uptime_get() - last_tx_ms > QUIET_MS) {
                static const uint8_t wake = WAKE_BYTE;
                for (int i = 0; i < WAKE_BYTES; i++) {
                    tx_bytes(&wake, 1);
                    k_sleep(K_USEC(1000));
                }
                k_sleep(K_MSEC(2));
            }
            tx_bytes(frame, n);
            n_to_board += n;
            last_tx_ms = k_uptime_get();
        }
        if (tx_on && !raw && k_uptime_get() - last_tx_ms >= IDLE_MS) {
            tx_stop();
        }
    }
}

K_THREAD_DEFINE(e200_to_board, 1024, to_board_thread, NULL, NULL, NULL, 5, 0, 0);

static void rx_cb(const struct device *dev, struct uart_event *evt, void *user_data) {
    ARG_UNUSED(user_data);
    switch (evt->type) {
    case UART_RX_RDY:
        n_from_board += (uint32_t)evt->data.rx.len;
        e200_bench_from_board(evt->data.rx.buf + evt->data.rx.offset, evt->data.rx.len);
        break;
    case UART_RX_BUF_REQUEST:
        (void)uart_rx_buf_rsp(dev, rx_bufs[rx_next], RX_BUF_LEN);
        rx_next ^= 1;
        break;
    case UART_RX_STOPPED:
        n_rx_errors++;
        rx_reasons_seen |= (uint32_t)evt->data.rx_stop.reason;
        break;
    case UART_RX_DISABLED: {
        /* After an error, which stops receiving. A lone one starts again
         * at once, or what comes meanwhile is lost and receiving starts in
         * the middle of a byte. Errors in a row (a line low or floating
         * while the board is in reset, in deep standby or without power:
         * over a thousand a second otherwise) wait 50 ms each time; the
         * board's first readable lines come some 300 ms after its start. */
        if (!listening) {
            break; /* stopped on purpose */
        }
        static int64_t last_ms = -1000;
        int64_t now = k_uptime_get();
        bool lone = now - last_ms > 100;
        last_ms = now;
        if (lone) {
            rx_next = 1;
            if (uart_rx_enable(dev, rx_bufs[0], RX_BUF_LEN, RX_TIMEOUT_US) == 0) {
                break;
            }
        }
        k_work_reschedule(&rx_restart, K_MSEC(50));
        break;
    }
    default:
        break;
    }
}

static void rx_start(struct k_work *work) {
    ARG_UNUSED(work);
    if (!listening) {
        return;
    }
    rx_next = 1;
    int err = uart_rx_enable(rx_uart, rx_bufs[0], RX_BUF_LEN, RX_TIMEOUT_US);
    if (err < 0 && err != -EBUSY) {
        LOG_ERR("bridge RX: %d", err);
        k_work_reschedule(&rx_restart, K_MSEC(100));
    }
}

/* The bridge turned on or off at the command port. With
 * E200_BENCH_BRIDGE_ON_DEMAND the receiver runs only meanwhile, and never
 * from a board without its supply, whose line would be read as errors. */
void e200_bridge_listen(bool on) {
#if IS_ENABLED(CONFIG_E200_BENCH_BRIDGE_ON_DEMAND)
    on = on && board_powered();
    if (on == listening) {
        return;
    }
    listening = on;
    if (on) {
        k_work_reschedule(&rx_restart, K_NO_WAIT);
    } else {
        k_work_cancel_delayable(&rx_restart);
        (void)uart_rx_disable(rx_uart); /* -EFAULT when it was not receiving */
    }
#else
    ARG_UNUSED(on);
#endif
}

void e200_bridge_restart(bool boot) {
    if (boot) {
        gpio_pin_set_dt(&boot_pin, 1);
    }
    gpio_pin_set_dt(&reset_pin, 1);
    k_sleep(K_MSEC(50));
    gpio_pin_set_dt(&reset_pin, 0);
    if (boot) {
        k_sleep(K_MSEC(100)); /* the ROM reads G0 as it starts */
        gpio_pin_set_dt(&boot_pin, 0);
    }
}

int e200_bridge_baud(uint32_t b) {
    if (b != 115200 && b != 230400 && b != 460800 && b != 921600) {
        return -EINVAL;
    }
    struct uart_config cfg;
    int err = uart_config_get(rx_uart, &cfg);
    if (err == 0) {
        cfg.baudrate = b;
        err = uart_configure(rx_uart, &cfg);
    }
    if (err < 0) {
        return err;
    }
    baud = b;
    /* Between frames: the thread waits on the semaphore while this runs on
     * the command port's work queue, and a frame in flight finishes first
     * only by luck, as in the sketch. */
    nrf_uarte_baudrate_set(tx_uarte, baud_reg(b));
    return 0;
}

uint32_t e200_bridge_get_baud(void) { return baud; }

void e200_bridge_raw(bool on) {
    raw = on;
    k_sem_give(&to_board_sem); /* the thread lets D6 go if it may */
}

bool e200_bridge_is_raw(void) { return raw; }

void e200_bridge_counts(uint32_t *from, uint32_t *to, uint32_t *rx_errors,
                        uint32_t *rx_reasons) {
    *from = n_from_board;
    *to = n_to_board;
    *rx_errors = n_rx_errors;
    *rx_reasons = rx_reasons_seen;
}

static int bridge_init(void) {
    if (!gpio_is_ready_dt(&reset_pin) || !gpio_is_ready_dt(&boot_pin) ||
        !device_is_ready(rx_uart)) {
        LOG_ERR("bridge pins or UART not ready");
        return -ENODEV;
    }
    gpio_pin_configure_dt(&reset_pin, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&boot_pin, GPIO_OUTPUT_INACTIVE);
    nrf_gpio_cfg_default(tx_psel);
    IRQ_CONNECT(DT_IRQN(TX_UARTE_NODE), DT_IRQ(TX_UARTE_NODE, priority), tx_isr, NULL, 0);
    irq_enable(DT_IRQN(TX_UARTE_NODE));
    k_work_init_delayable(&rx_restart, rx_start);
    int err = uart_callback_set(rx_uart, rx_cb, NULL);
    if (err < 0) {
        LOG_ERR("bridge RX callback: %d", err);
        return err;
    }
    rx_start(NULL);
    return 0;
}

SYS_INIT(bridge_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
