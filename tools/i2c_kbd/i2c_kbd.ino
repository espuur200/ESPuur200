// A stand-in for the keyboard controller on I2C (keyboard plan, step 2), on
// a Seeed XIAO nRF52840 with Seeed's nRF52 Arduino core. It is an I2C
// target at 0x6D on D4 (SDA) and D5 (SCL), with the register frame that
// port/components/e200port/i2c_keyboard.c reads:
//
//   0x00 R/W  interrupt enable (bit 3: reports)
//   0x01 R/W  interrupt status (bit 3 is set when a report is queued);
//             writing 0 clears it, but bit 3 comes back at once while
//             reports are still queued
//   0x02 R/W  reports queued, 0-32; writing 0 empties the queue
//   0x10 R/W  mode; 3 is the report mode, and setting it empties the queue
//   0x70 R    the oldest report (8 bytes), taken off the queue by the read;
//             all 0xFF when the queue is empty
//   0xFE R    firmware version
//
// With "tab5 1" it plays M5Stack's Tab5 Keyboard instead: it ignores a
// mode above 2, takes mode 0, and in mode 0 queues single key events
// (bit 7 pressed, bits 6-4 row, bits 3-0 column) read at 0x20, one per
// read and 0xFF when the queue is empty, with interrupt bit 0.
//
// The interrupt line is D2, open drain (the device pulls it up): low while
// the status has a bit that is enabled, as on the Tab5 Keyboard.
//
// Over its USB serial port it takes lines, as tools/ble_kbd/code.py does,
// and answers each with one line starting with "ok" or "err":
//
//   r HEX16    queue this 8-byte boot report (only in the report mode,
//              that is once the device has found the keyboard)
//   k HEX2     queue this Tab5 key event (only as the Tab5, in mode 0)
//   tab5 1     play the Tab5 Keyboard ("tab5 0": the report keyboard);
//              both start over in mode 0, as at power-up
//   gone SECS  stop answering on I2C for SECS seconds, then come back in
//              mode 0, as a keyboard unplugged and plugged in again
//   st         say how things are
//   i2c wait   how long the latest reports (up to 128) waited until the
//              board read them, as the ZMK firmware's; the count starts again
//   wake       pull the interrupt line low for 20 ms, which wakes the board
//              from deep standby whatever the mode
//   bridge 1   pass the board's console on UART0 through (see below);
//              "bridge 0", or the port closing, ends it
//   run        restart the board (its RESET low for 50 ms)
//   boot       restart the board into the ROM loader (G0 held low across
//              the reset), for esptool
//   baud N     the bridge's baud rate (115200, 230400, 460800, 921600)
//   raw 1      frames go out as they are, with no wake bytes, and D6 is
//              kept driven (for esptool); "raw 0" ends it
//   uf2        restart into the UF2 bootloader (to put CircuitPython back)
//   reset      restart
//
// Times are micros(). tools/i2c_keyboard.py builds, flashes and drives it.
//
// The bridge: with the board's console on UART0 (a build with
// port/cores3/sdkconfig.bench_uart), its TX (G43) goes to D7 and its RX
// (G44) comes from D6, at BRIDGE_BAUD; D8 goes to its RESET and D9 to G0,
// both on the M5-Bus and both open drain here. The USB serial port then
// carries two streams, which "i2c_keyboard.py bridge" takes apart again:
//
//   to the host    what the board sends, as it comes, with each 0x1E sent
//                  twice, and this sketch's own lines, each after a single
//                  0x1E
//   from the host  this sketch's lines as before, and bytes for the board
//                  as frames: 0x1F, a length (1-255), the bytes
//
// D6 is driven only while frames go out, by UARTE1, and is let go (input,
// no pull) 50 ms after the last one, so that it does not feed the board
// through its input when the board has no power. D7 has no pull either,
// for the same reason. After BRIDGE_QUIET_MS with nothing sent, each
// frame comes after a few 0xF8 bytes spread over 6 ms: they wake the board
// from light sleep (by edges on its RX line, so they are lost themselves)
// and the board drops the ones it does receive (bytes from 0xF8 up never
// occur in UTF-8).
//
// The core's Wire library is not used: as a target it passes on what was
// written only at a STOP, and the device writes the register number and
// reads after a repeated start, with no STOP between. TWIS0 is driven here
// directly.
#include <Arduino.h>
#include <Adafruit_TinyUSB.h> // Serial is the TinyUSB library's

#define KBD_ADDRESS  0x6D
#define VERSION      3
#define INT_PIN      2 // D2
#define QUEUE_LEN    32
#define MODE_REPORTS 3
#define INT_REPORTS  0x08
#define INT_KEYS     0x01

static volatile uint8_t int_enable = INT_REPORTS, int_status, mode;
static uint8_t queue[QUEUE_LEN][8];
static volatile uint8_t q_head, q_len;
static volatile uint32_t n_reads, n_writes, n_errors, n_taken;
// When each queued report went in, and how long the latest waited until
// the board asked for them ("i2c wait"), in microseconds.
#define WAITS 128
static uint32_t stamp[QUEUE_LEN];
static uint16_t waits[WAITS];
static volatile uint32_t n_waits;
static volatile bool answering = true;
static volatile bool tab5;         // playing the Tab5 Keyboard

// Whether the queue holds items in the current mode, and their interrupt bit.
static bool queue_mode(void)
{
  return tab5 ? mode == 0 : mode == MODE_REPORTS;
}

static uint8_t queue_bit(void)
{
  return tab5 ? INT_KEYS : INT_REPORTS;
}

static uint8_t reg;                // the register the next read starts at
static uint8_t rx[8];
static uint8_t tx[8];
static volatile bool rx_pending;   // a write's bytes not yet acted on
static volatile bool line_low;

#define BRIDGE_BAUD     460800
#define BRIDGE_TX_PIN   6 // D6, UARTE1 (transmit only)
#define RESET_PIN       8 // D8: the board's RESET (EN)
#define BOOT_PIN        9 // D9: the board's G0
#define BRIDGE_QUIET_MS 500
#define BRIDGE_IDLE_MS  50
#define WAKE_BYTE       0xF8
#define WAKE_BYTES      6
#define FROM_SKETCH     0x1E
#define FRAME           0x1F
static bool bridge;
static bool raw;
static uint32_t baud_reg = UARTE_BAUDRATE_BAUDRATE_Baud460800;
static bool tx_on;
static uint32_t last_tx_ms;
static uint32_t n_from_board, n_to_board;

static void from_board(void);
static void tx_idle(void);
static void set_baud(uint32_t reg);

// D6 to D10 are on port 1 (P1.11 to P1.15), numbered 32 and up in the
// pin map; the others used here are on port 0.
static NRF_GPIO_Type *port_of(uint32_t p)
{
  return p < 32 ? NRF_P0 : NRF_P1;
}

// An open-drain line to the board: low, or let go.
static void pull(int pin, bool low)
{
  uint32_t p = g_ADigitalPinMap[pin];
  if (low)
    port_of(p)->OUTCLR = 1UL << (p & 31);
  else
    port_of(p)->OUTSET = 1UL << (p & 31);
}

static void od_setup(int pin)
{
  uint32_t p = g_ADigitalPinMap[pin];
  port_of(p)->OUTSET = 1UL << (p & 31);
  port_of(p)->PIN_CNF[p & 31] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
                                (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos) |
                                (GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos) |
                                (GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
}

// A line of the sketch's own, marked as such while the bridge is on.
static void say(const char *fmt, ...)
{
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (bridge) Serial.write((uint8_t)FROM_SKETCH);
  Serial.write(buf);
  Serial.write('\n');
}

// Pull the interrupt line low, or let it go, as the status says.
static void update_line(void)
{
  uint32_t pin = g_ADigitalPinMap[INT_PIN];
  line_low = answering && (int_status & int_enable) != 0;
  if (line_low)
    NRF_P0->OUTCLR = 1UL << pin;
  else
    NRF_P0->OUTSET = 1UL << pin; // open drain: a 1 lets the line go
}

static void empty_queue(void)
{
  q_head = 0;
  q_len = 0;
  int_status = 0;
  update_line();
}

// What the device wrote: a register number, then maybe a value for it.
static void take_write(uint32_t n)
{
  if (n == 0) return;
  reg = rx[0];
  n_writes++;
  if (n < 2) return;
  uint8_t v = rx[1];
  switch (reg) {
  case 0x00: int_enable = v; update_line(); break;
  case 0x01:
    int_status = v;
    if (queue_mode() && q_len > 0) int_status |= queue_bit();
    update_line();
    break;
  case 0x02: if (v == 0) empty_queue(); break;
  case 0x10:
    if (tab5 && v > 2) break; // the Tab5 has modes 0-2 only
    mode = v;
    empty_queue();
    break;
  default: break;
  }
}

// Fill tx for a read at reg; returns its length.
static uint32_t prepare_read(void)
{
  n_reads++;
  switch (reg) {
  case 0x00: tx[0] = int_enable; return 1;
  case 0x01: tx[0] = int_status; return 1;
  case 0x02: tx[0] = queue_mode() ? q_len : 0; return 1;
  case 0x10: tx[0] = mode; return 1;
  case 0xFE: tx[0] = VERSION; return 1;
  case 0x20:
    if (!tab5 || mode != 0 || q_len == 0) {
      tx[0] = 0xFF;
    } else {
      tx[0] = queue[q_head][0];
      q_head = (uint8_t)((q_head + 1) % QUEUE_LEN);
      q_len--;
      n_taken++;
    }
    return 1;
  case 0x70:
    if (tab5 || mode != MODE_REPORTS || q_len == 0) {
      memset(tx, 0xFF, 8);
    } else {
      memcpy(tx, queue[q_head], 8);
      uint32_t us = micros() - stamp[q_head];
      waits[n_waits++ % WAITS] = (uint16_t)(us > 65535 ? 65535 : us);
      q_head = (uint8_t)((q_head + 1) % QUEUE_LEN);
      q_len--; // the status stays set until the device clears it
      n_taken++;
    }
    return 8;
  default:
    tx[0] = 0xFF;
    return 1;
  }
}

extern "C" void SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQHandler(void)
{
  NRF_TWIS_Type *t = NRF_TWIS0;
  if (t->EVENTS_WRITE) {
    t->EVENTS_WRITE = 0;
    t->RXD.PTR = (uint32_t)rx;
    t->RXD.MAXCNT = sizeof rx;
    rx_pending = true;
    t->TASKS_PREPARERX = 1;
  }
  if (t->EVENTS_READ) {
    t->EVENTS_READ = 0;
    // After a repeated start: the register number came just before.
    if (rx_pending) {
      rx_pending = false;
      take_write(t->RXD.AMOUNT);
    }
    t->TXD.PTR = (uint32_t)tx;
    t->TXD.MAXCNT = prepare_read();
    t->TASKS_PREPARETX = 1;
  }
  if (t->EVENTS_STOPPED) {
    t->EVENTS_STOPPED = 0;
    if (rx_pending) {
      rx_pending = false;
      take_write(t->RXD.AMOUNT);
    }
  }
  if (t->EVENTS_ERROR) {
    t->EVENTS_ERROR = 0;
    t->ERRORSRC = t->ERRORSRC;
    n_errors++;
    t->TASKS_STOP = 1;
  }
}

static void pin_setup(uint32_t pin)
{
  NRF_P0->PIN_CNF[pin] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
                         (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
                         (GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos) |
                         (GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
}

static void twis_start(void)
{
  uint32_t sda = g_ADigitalPinMap[PIN_WIRE_SDA], scl = g_ADigitalPinMap[PIN_WIRE_SCL];
  pin_setup(sda);
  pin_setup(scl);
  NRF_TWIS_Type *t = NRF_TWIS0;
  t->PSEL.SDA = sda;
  t->PSEL.SCL = scl;
  t->ADDRESS[0] = KBD_ADDRESS;
  t->CONFIG = TWIS_CONFIG_ADDRESS0_Msk;
  t->ORC = 0xFF;
  t->INTENSET = TWIS_INTEN_WRITE_Msk | TWIS_INTEN_READ_Msk | TWIS_INTEN_STOPPED_Msk |
                TWIS_INTEN_ERROR_Msk;
  NVIC_ClearPendingIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
  NVIC_SetPriority(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn, 2);
  NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
  t->ENABLE = TWIS_ENABLE_ENABLE_Enabled << TWIS_ENABLE_ENABLE_Pos;
}

static void twis_stop(void)
{
  NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
  NRF_TWIS0->ENABLE = TWIS_ENABLE_ENABLE_Disabled << TWIS_ENABLE_ENABLE_Pos;
  rx_pending = false;
}

static int hex(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void command(char *line)
{
  if (line[0] == 'r' && line[1] == ' ' && strlen(line) == 18) {
    uint32_t t0 = micros();
    uint8_t r[8];
    for (int i = 0; i < 8; i++) {
      int a = hex(line[2 + 2 * i]), b = hex(line[3 + 2 * i]);
      if (a < 0 || b < 0) {
        say("err bad report");
        return;
      }
      r[i] = (uint8_t)(a << 4 | b);
    }
    if (!answering || tab5 || mode != MODE_REPORTS) {
      say("err mode %u", mode);
      return;
    }
    bool ok;
    NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    ok = q_len < QUEUE_LEN;
    if (ok) {
      memcpy(queue[(q_head + q_len) % QUEUE_LEN], r, 8);
      stamp[(q_head + q_len) % QUEUE_LEN] = micros();
      q_len++;
      int_status |= INT_REPORTS;
      update_line();
    }
    NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    if (ok)
      say("ok %lu %lu", (unsigned long)t0, (unsigned long)micros());
    else
      say("err full");
  } else if (line[0] == 'k' && line[1] == ' ' && strlen(line) == 4) {
    uint32_t t0 = micros();
    int a = hex(line[2]), b = hex(line[3]);
    if (a < 0 || b < 0) {
      say("err bad event");
      return;
    }
    if (!answering || !tab5 || mode != 0) {
      say("err mode %u", mode);
      return;
    }
    bool ok;
    NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    ok = q_len < QUEUE_LEN;
    if (ok) {
      queue[(q_head + q_len) % QUEUE_LEN][0] = (uint8_t)(a << 4 | b);
      q_len++;
      int_status |= INT_KEYS;
      update_line();
    }
    NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    if (ok)
      say("ok %lu %lu", (unsigned long)t0, (unsigned long)micros());
    else
      say("err full");
  } else if (strcmp(line, "tab5 1") == 0 || strcmp(line, "tab5 0") == 0) {
    NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    tab5 = line[5] == '1';
    mode = 0;
    empty_queue();
    NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    say("ok tab5 %u", tab5);
  } else if (strncmp(line, "gone ", 5) == 0) {
    float secs = atof(line + 5);
    twis_stop();
    answering = false;
    update_line();
    say("ok");
    for (uint32_t t0 = millis(); millis() - t0 < (uint32_t)(secs * 1000);) {
      from_board();
      tx_idle();
      yield();
    }
    mode = 0;
    answering = true;
    empty_queue();
    twis_start();
    say("back %lu", (unsigned long)micros());
  } else if (strcmp(line, "run") == 0 || strcmp(line, "boot") == 0) {
    bool boot = line[0] == 'b';
    if (boot) pull(BOOT_PIN, true);
    pull(RESET_PIN, true);
    delay(50);
    pull(RESET_PIN, false);
    if (boot) {
      delay(100); // the ROM reads G0 as it starts
      pull(BOOT_PIN, false);
    }
    say("ok");
  } else if (strncmp(line, "baud ", 5) == 0) {
    uint32_t b = (uint32_t)atol(line + 5), reg;
    if (b == 115200) reg = UARTE_BAUDRATE_BAUDRATE_Baud115200;
    else if (b == 230400) reg = UARTE_BAUDRATE_BAUDRATE_Baud230400;
    else if (b == 460800) reg = UARTE_BAUDRATE_BAUDRATE_Baud460800;
    else if (b == 921600) reg = UARTE_BAUDRATE_BAUDRATE_Baud921600;
    else {
      say("err baud %lu", (unsigned long)b);
      return;
    }
    set_baud(reg);
    say("ok baud %lu", (unsigned long)b);
  } else if (strcmp(line, "raw 1") == 0 || strcmp(line, "raw 0") == 0) {
    raw = line[4] == '1';
    say("ok raw %u", raw);
  } else if (strcmp(line, "wake") == 0) {
    NRF_P0->OUTCLR = 1UL << g_ADigitalPinMap[INT_PIN];
    delay(20);
    update_line();
    say("ok");
  } else if (strcmp(line, "i2c wait") == 0) {
    // As the ZMK firmware's: how long the latest reports waited until the
    // board asked for them at 0x70; the count starts again.
    uint16_t v[WAITS];
    NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    uint32_t n = n_waits < WAITS ? n_waits : WAITS;
    memcpy(v, waits, n * sizeof v[0]);
    n_waits = 0;
    NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    for (uint32_t i = 1; i < n; i++)  // insertion sort: 128 at most
      for (uint32_t j = i; j > 0 && v[j - 1] > v[j]; j--) {
        uint16_t t = v[j];
        v[j] = v[j - 1];
        v[j - 1] = t;
      }
    if (n == 0)
      say("ok n=0");
    else
      say("ok n=%lu min=%u median=%u p90=%u max=%u us", (unsigned long)n, v[0], v[n / 2],
          v[(n * 9) / 10], v[n - 1]);
  } else if (strcmp(line, "st") == 0) {
    say("ok i2c tab5=%u mode=%u queued=%u status=0x%02x line=%s reads=%lu writes=%lu"
        " taken=%lu errors=%lu bridge=%u from_board=%lu to_board=%lu", tab5, mode, q_len,
        int_status, line_low ? "low" : "high", (unsigned long)n_reads,
        (unsigned long)n_writes, (unsigned long)n_taken, (unsigned long)n_errors, bridge,
        (unsigned long)n_from_board, (unsigned long)n_to_board);
  } else if (strcmp(line, "bridge 1") == 0 || strcmp(line, "bridge 0") == 0) {
    bridge = line[7] == '1';
    say("ok bridge %u", bridge);
  } else if (strcmp(line, "uf2") == 0) {
    say("ok");
    Serial.flush();
    delay(100);
    enterUf2Dfu();
  } else if (strcmp(line, "reset") == 0) {
    say("ok");
    Serial.flush();
    delay(100);
    NVIC_SystemReset();
  } else if (line[0]) {
    say("err %s", line);
  }
}

// Bytes for the board, out of D6.
static void tx_bytes(const uint8_t *data, uint32_t n)
{
  static uint8_t buf[255]; // EasyDMA reads RAM only
  memcpy(buf, data, n);
  NRF_UARTE_Type *u = NRF_UARTE1;
  u->TXD.PTR = (uint32_t)buf;
  u->TXD.MAXCNT = n;
  u->EVENTS_ENDTX = 0;
  u->TASKS_STARTTX = 1;
  while (!u->EVENTS_ENDTX) {}
}

static void to_board(const uint8_t *data, uint32_t n)
{
  NRF_UARTE_Type *u = NRF_UARTE1;
  if (!tx_on) {
    u->PSEL.TXD = g_ADigitalPinMap[BRIDGE_TX_PIN];
    u->ENABLE = UARTE_ENABLE_ENABLE_Enabled; // drives D6 high from here
    tx_on = true;
  }
  if (!raw && millis() - last_tx_ms > BRIDGE_QUIET_MS) {
    static const uint8_t wake = WAKE_BYTE;
    for (int i = 0; i < WAKE_BYTES; i++) {
      tx_bytes(&wake, 1);
      delayMicroseconds(1000);
    }
    delay(2);
  }
  tx_bytes(data, n);
  n_to_board += n;
  last_tx_ms = millis();
}

// Let go of D6 once nothing has gone out for a while.
static void tx_idle(void)
{
  if (!tx_on || raw || millis() - last_tx_ms < BRIDGE_IDLE_MS) return;
  NRF_UARTE_Type *u = NRF_UARTE1;
  u->EVENTS_TXSTOPPED = 0;
  u->TASKS_STOPTX = 1;
  while (!u->EVENTS_TXSTOPPED) {}
  u->ENABLE = UARTE_ENABLE_ENABLE_Disabled;
  u->PSEL.TXD = 0xFFFFFFFF;
  tx_on = false; // D6 is an input with no pull again (its reset state)
}

static void bridge_setup(void)
{
  // Serial1 (UARTE0) receives on D7; it also takes D6 for transmitting,
  // which is given to UARTE1 instead so that it can be let go.
  Serial1.begin(BRIDGE_BAUD);
  NVIC_DisableIRQ(UARTE0_UART0_IRQn);
  NRF_UARTE_Type *u = NRF_UARTE0;
  u->EVENTS_RXTO = 0;
  u->TASKS_STOPRX = 1;
  while (!u->EVENTS_RXTO) {}
  u->ENABLE = UARTE_ENABLE_ENABLE_Disabled;
  u->PSEL.TXD = 0xFFFFFFFF;
  u->ENABLE = UARTE_ENABLE_ENABLE_Enabled;
  u->EVENTS_ENDRX = 0;
  u->TASKS_STARTRX = 1;
  NVIC_EnableIRQ(UARTE0_UART0_IRQn);
  NRF_UARTE1->CONFIG = 0; // 8N1, no flow control
  NRF_UARTE1->BAUDRATE = baud_reg;
  NRF_UARTE1->PSEL.RXD = 0xFFFFFFFF;
  od_setup(RESET_PIN);
  od_setup(BOOT_PIN);
}

// Both directions at once, between bytes.
static void set_baud(uint32_t reg)
{
  baud_reg = reg;
  NRF_UARTE0->BAUDRATE = reg;
  NRF_UARTE1->BAUDRATE = reg;
}

// What the board sent: to the host while the bridge is on, else dropped.
static void from_board(void)
{
  uint8_t buf[128];
  size_t n = 0;
  while (n < sizeof buf - 1 && Serial1.available()) {
    uint8_t c = (uint8_t)Serial1.read();
    buf[n++] = c;
    if (c == FROM_SKETCH) buf[n++] = c; // sent twice: the board's, not a line
    n_from_board++;
  }
  if (n && bridge) Serial.write(buf, n);
}

void setup()
{
  Serial.begin(115200);
  bridge_setup();
  // The interrupt line: an output that drives low only, let go at first.
  uint32_t pin = g_ADigitalPinMap[INT_PIN];
  NRF_P0->OUTSET = 1UL << pin;
  NRF_P0->PIN_CNF[pin] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
                         (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos) |
                         (GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos) |
                         (GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
  twis_start();
}

void loop()
{
  static char line[64];
  static size_t len;
  static uint8_t last_mode;
  static uint8_t frame[255];
  static int frame_len = -1, frame_at; // -1: not in a frame; 0: its length next
  if (mode != last_mode) {
    say("mode %u %lu", mode, (unsigned long)micros());
    last_mode = mode;
  }
  if (bridge && !Serial.dtr()) bridge = false; // the host closed the port
  from_board();
  while (Serial.available()) {
    int c = Serial.read();
    if (frame_len == 0) {
      frame_len = c;
      frame_at = 0;
      if (frame_len == 0) frame_len = -1;
    } else if (frame_len > 0) {
      frame[frame_at++] = (uint8_t)c;
      if (frame_at == frame_len) {
        to_board(frame, (uint32_t)frame_len);
        frame_len = -1;
      }
    } else if (c == FRAME) {
      frame_len = 0;
    } else if (c == '\n' || c == '\r') {
      line[len] = 0;
      command(line);
      len = 0;
    } else if (len < sizeof line - 1) {
      line[len++] = (char)c;
    }
    from_board();
  }
  tx_idle();
}
