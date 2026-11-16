// A stand-in for the keyboard controller on I2C (keyboard plan, step 2), on
// a Seeed XIAO nRF52840 with Seeed's nRF52 Arduino core. It is an I2C
// target at 0x6D on D4 (SDA) and D5 (SCL), with the register frame that
// port/cores3/main/i2c_keyboard.c reads:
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
// The interrupt line is D2, open drain (the device pulls it up): low while
// the status has a bit that is enabled, as on the Tab5 Keyboard.
//
// Over its USB serial port it takes lines, as tools/ble_kbd/code.py does,
// and answers each with one line starting with "ok" or "err":
//
//   r HEX16    queue this 8-byte boot report (only in the report mode,
//              that is once the device has found the keyboard)
//   gone SECS  stop answering on I2C for SECS seconds, then come back in
//              mode 0, as a keyboard unplugged and plugged in again
//   st         say how things are
//   uf2        restart into the UF2 bootloader (to put CircuitPython back)
//   reset      restart
//
// Times are micros(). tools/i2c_keyboard.py builds, flashes and drives it.
//
// The core's Wire library is not used: as a target it passes on what was
// written only at a STOP, and the device writes the register number and
// reads after a repeated start, with no STOP between. TWIS0 is driven here
// directly.
#include <Arduino.h>
#include <Adafruit_TinyUSB.h> // Serial is the TinyUSB library's

#define KBD_ADDRESS  0x6D
#define VERSION      2
#define INT_PIN      2 // D2
#define QUEUE_LEN    32
#define MODE_REPORTS 3
#define INT_REPORTS  0x08

static volatile uint8_t int_enable = INT_REPORTS, int_status, mode;
static uint8_t queue[QUEUE_LEN][8];
static volatile uint8_t q_head, q_len;
static volatile uint32_t n_reads, n_writes, n_errors, n_taken;
static volatile bool answering = true;

static uint8_t reg;                // the register the next read starts at
static uint8_t rx[8];
static uint8_t tx[8];
static volatile bool rx_pending;   // a write's bytes not yet acted on
static volatile bool line_low;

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
    if (mode == MODE_REPORTS && q_len > 0) int_status |= INT_REPORTS;
    update_line();
    break;
  case 0x02: if (v == 0) empty_queue(); break;
  case 0x10: mode = v; empty_queue(); break;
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
  case 0x02: tx[0] = mode == MODE_REPORTS ? q_len : 0; return 1;
  case 0x10: tx[0] = mode; return 1;
  case 0xFE: tx[0] = VERSION; return 1;
  case 0x70:
    if (mode != MODE_REPORTS || q_len == 0) {
      memset(tx, 0xFF, 8);
    } else {
      memcpy(tx, queue[q_head], 8);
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
        Serial.println("err bad report");
        return;
      }
      r[i] = (uint8_t)(a << 4 | b);
    }
    if (!answering || mode != MODE_REPORTS) {
      Serial.printf("err mode %u\n", mode);
      return;
    }
    bool ok;
    NVIC_DisableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    ok = q_len < QUEUE_LEN;
    if (ok) {
      memcpy(queue[(q_head + q_len) % QUEUE_LEN], r, 8);
      q_len++;
      int_status |= INT_REPORTS;
      update_line();
    }
    NVIC_EnableIRQ(SPIM0_SPIS0_TWIM0_TWIS0_SPI0_TWI0_IRQn);
    if (ok)
      Serial.printf("ok %lu %lu\n", (unsigned long)t0, (unsigned long)micros());
    else
      Serial.println("err full");
  } else if (strncmp(line, "gone ", 5) == 0) {
    float secs = atof(line + 5);
    twis_stop();
    answering = false;
    update_line();
    Serial.println("ok");
    delay((uint32_t)(secs * 1000));
    mode = 0;
    answering = true;
    empty_queue();
    twis_start();
    Serial.printf("back %lu\n", (unsigned long)micros());
  } else if (strcmp(line, "st") == 0) {
    Serial.printf("ok i2c mode=%u queued=%u status=0x%02x line=%s reads=%lu writes=%lu"
                  " taken=%lu errors=%lu\n", mode, q_len, int_status,
                  line_low ? "low" : "high", (unsigned long)n_reads, (unsigned long)n_writes,
                  (unsigned long)n_taken, (unsigned long)n_errors);
  } else if (strcmp(line, "uf2") == 0) {
    Serial.println("ok");
    Serial.flush();
    delay(100);
    enterUf2Dfu();
  } else if (strcmp(line, "reset") == 0) {
    Serial.println("ok");
    Serial.flush();
    delay(100);
    NVIC_SystemReset();
  } else if (line[0]) {
    Serial.printf("err %s\n", line);
  }
}

void setup()
{
  Serial.begin(115200);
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
  if (mode != last_mode) {
    Serial.printf("mode %u %lu\n", mode, (unsigned long)micros());
    last_mode = mode;
  }
  while (Serial.available()) {
    int c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[len] = 0;
      command(line);
      len = 0;
    } else if (len < sizeof line - 1) {
      line[len++] = (char)c;
    }
  }
}
