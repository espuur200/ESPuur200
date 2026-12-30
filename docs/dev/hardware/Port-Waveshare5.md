# Port: Waveshare ESP32-S3-Touch-LCD-5

Written for people working on ESPuur200's code or hardware.

Kept building, no longer developed (since the three targets were chosen on 2026-12-05).

`port/waveshare5` is the project for Waveshare's
ESP32-S3-Touch-LCD-5 (800×480, Rev 1.2): the
editor runs on its panel, typed on the Tab5 Keyboard (on the terminal
block's I2C, wired as [below](#the-tab5-keyboards-wiring)) or from the USB
console, with the notes and the dictionary on its SD card, so Japanese
input works offline as on the CoreS3-Lite. Wi-Fi, completion and the tailnet
work as there; it has no Bluetooth, as BLE does not fit in its internal
RAM beside Wi-Fi and the panel, so its keyboard is the I2C one. Its one USB-C socket is the
console, as on the CoreS3-Lite. Waveshare says the screen alone draws about
550 mA; on a PC port that gives less than 500 mA, keep the battery switch
off.

```sh
idf.py -C port/waveshare5 build
```

## The SD card

On the Waveshare board the card is alone on SPI2 (MOSI G11, SCK G12, MISO
G13, 20 MHz) and its CS is the CH422G's EXIO4, held low from start-up on,
as Waveshare's demo does: switching it over I2C for each transfer would be
far too slow, and nothing else is on the bus. The slot is described to
`storage_sd.c` with no CS pin. With CS always low the card never sees the
clocks with CS high that an SPI host sends before CMD0, and its supply stays
on across a restart of the chip, so it kept whatever state it was in: the
first mounts failed with a CRC error on a command and then with no answer
to CMD0. `storage.c` therefore raises CS through the CH422G and sends 128 clocks
before each mount, and with that the card (a 488 MB SD v1 card, FAT16)
mounts in about 210 ms. That was not enough for resets during saves: with
the card still selected and powered, a reset in the middle of a write left
it in that write, and a directory sector of `e200test` was found reading as
0xFF, after which every save there failed. So before each mount the port
now also, with CS low, sends 600 bytes of 0xFF (a block the card was still
receiving is completed and refused, as its CRC, on since the last CMD59,
does not match), then the stop token 0xFD (ending a multiple-block write;
an idle card takes it as an unknown command and refuses it), then clocks
until the card has sent eight 0xFF bytes in a row. On a freshly formatted
card, 40 resets during saves then gave 0 failures (saves of 16-64 KB, median
107 ms, longest 198 ms). Without a way to cut the card's supply, a crash in
the middle of a write is the case these steps exist for; a real power cut
(the battery switch) takes the card down with the chip, as on the
CoreS3-Lite. The slot's supply cannot be switched, so the storage checks'
card removal does not run there. With the card mounted, internal RAM after
the first flush is 70,263 bytes free (minimum 39,780), about 13 KB less
than without it.

## The Tab5 Keyboard

The Tab5 Keyboard on the Waveshare board is on the terminal block's SDA
and SCL, which reach the board's bus (G8/G9) through an NDC7002N level
shifter set to 3.3 V by jumper H8, and is powered from its VOUT (3.3 V as
shipped). The board has no free GPIO for its interrupt line, so for now
`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO` is -1: the keyboard is read every
5 ms, and only the reset button wakes the board from deep standby; the
touch panel stays on its socket H1. The line to use later is G15, the CAN
transceiver's TXD: the TJA1051T/3 (U12) has its logic side at 3.3 V (VIO on
3V3), TXD is an input with a pull-up to VIO, and G15 is an RTC GPIO, so it
can both signal reports and wake the board. The wire goes to U12 pin 1 on
the board's underside, or the module's IO15 pad; CAN is then unusable and
its termination switch should stay off. G0, the BOOT button,
cannot serve: it is a panel data line and a strapping pin. Checked on the board
(2026-12-04): the keyboard answers at 0x6D beside the touch controller,
the clock and the I/O expander; letters, digits, shifted symbols and Enter
type as on the CoreS3-Lite, and a key brings the backlight back after the
60 s screen-off. With no interrupt line the 5 ms poll also wakes the chip
from light sleep 200 times a second; its cost is for W7 to measure.

## The Tab5 Keyboard's wiring

| Signal | Keyboard header (2×5) | Display board |
|---|---|---|
| 3V3 | 5 | terminal VOUT (3.3 V as shipped; a solder jumper can make it 5 V, so measure it first) |
| GND | 2, 3, 4 | terminal GND |
| SDA | 8 | terminal SDA (GPIO8, through the level shifter; H8 on 3V3) |
| SCL | 7 | terminal SCL (GPIO9, likewise) |
| INT | 9 | none (the board polls), or U12 pin 1 (GPIO15), as above |

## The display and measurements

The Waveshare ESP32-S3-Touch-LCD-5 (`port/waveshare5`, Rev 1.2, checked
2026-12-02) has a 16-bit RGB panel at 800×480 with no controller of its
own, so the S3's LCD peripheral scans it out all the time: 16 MHz pixel
clock, HSYNC and VSYNC 4/8/8 (pulse, back, front porch), data on PCLK's
falling edge, about 39 frames a second; pins and timings are Waveshare's
demo's. The reset and the backlight (on or off, no levels) are outputs of
the CH422G expander on the board's I2C bus (G8/G9), which also has the
PCF85063 clock (0x51) and the touch controller (0x5D, held in reset; touch
is not used). Two designs were tried on the board, with a 1-pixel grid on
the panel while 4 KB flash sectors were erased and written for 30 s and
then while both cores copied 256 KB blocks in PSRAM for 30 s:

- A, the driver's usual way: a 768,000-byte RGB565 frame in PSRAM, copied
  by the driver's interrupt into two 10-row bounce buffers in internal
  RAM. The image shimmered without a break in both phases: while flash is
  written the cache is off and the copy from PSRAM stalls, and under PSRAM
  load the copy falls behind. The editor itself looked right.
- B, kept: no frame buffer. The driver's refill callback expands rows of
  the 1-bit image (48,000 bytes, internal RAM, in `.bss`) straight into two
  4-row bounce buffers (6,400 bytes each), a byte to eight pixels through a
  4 KB table. The callback, the table and the image are in internal RAM and
  `CONFIG_LCD_RGB_ISR_IRAM_SAFE` is on, so the scan neither touches PSRAM
  nor stops for flash writes: both phases were stable, and refills went on
  at the same 4,700 a second throughout. A refill costs about 5,200 cycles,
  about 10 % of one core at 240 MHz. A flush only copies changed rows into
  the image (about 1.4 ms for a whole screen). The image is also the
  screen dump's source.

B's 4-row buffers leave about 200 µs for each refill. In the editor the
picture flickered: power management's frequency changes between 80 and
240 MHz held the refill interrupt off for up to about 0.5-0.7 ms, and some 3
refills a second came after the scan had run out of data (until
`CONFIG_LCD_RGB_RESTART_IN_VSYNC`, also on, restarted it at the next frame).
With the CPU held at 240 MHz the longest gap between refills was 280 µs and
none was late. `hal_display.c` therefore holds an `ESP_PM_CPU_FREQ_MAX`
lock while the panel is lit and releases it in short idle, when the
backlight is off and a glitch cannot be seen. Buffers long enough to ride
out the switches would cost about 50 KB of internal RAM. The RGB driver
also holds a no-light-sleep lock for as long as the panel exists, and has
no call to stop the scan short of deleting the panel, so light sleep and a
stopped scan in idle are left to W7.

Cost in internal RAM: after the first flush with BLE up and no Wi-Fi,
83,783 bytes free (minimum 47,616, largest block 31,744), against 107,615
(minimum 71,448) with design A and 111,395 (minimum 79,364) on the
CoreS3-Lite. The difference from A is roughly the image and B's bounce
buffers less A's 32,000 bytes of them, and it is the budget to check when Wi-Fi and TLS come in
(W6). PSRAM gives nothing to the panel.

Key to screen in W2, measured with the latency trace and keys over the
console 0.6 s apart: 33 ms on a short note and 166-171 ms with the screen
full of text (about 3,000 characters), of which the flush was 1.5 ms. The
rest was the core drawing all 100 × 30 cells for each key, five times the
CoreS3-Lite's 40 × 15.

W5 (2026-12-04) found where that went, with timing marks in the render on
the board, a full screen of Latin text at 16 dots: wrapping to find the
cursor's row 18-30 ms (a note written as one 3,300-character line is
wrapped from its start three times a key; with paragraphs, 3 ms), filling
the text area 7 ms, drawing the text 46-130 ms (about 10,000 cycles a
glyph: a pixel-at-a-time blit into the framebuffer in PSRAM, three font
lookups by binary search, a UTF-8 encode and decode per character). The
changes, in the order measured (median key to display, full screen at 16
dots / short note):

| Change | Full screen | Short note |
|---|---|---|
| Before | about 200 ms | 84 ms |
| Byte and word blits, whole-byte fills, direct ASCII lookups | 63 | 12.7 |
| Byte-aligned glyphs copied a byte per row | 30 | 12.1 |
| One lookup per glyph, no second fill of the content area | 26.7 | 10.4 |
| Flash in quad I/O | 24.9 | 9.0 |
| Rows kept as drawn (`e200_rowcache`) | 18.4 | 8.5 |

At 12 dots (133 × 40 cells, 6-pixel cells off byte boundaries) a full
screen took 66 ms before the word-wide path for unaligned glyphs and
21.5 ms with everything above. Moving the framebuffer to internal RAM, as
an experiment, saved only 2-4 ms (mostly the clear), and there is no room
for it there with BLE up. What is left is the editor's work per character
that a cached row still needs to find its hash (decoding, Markdown styling)
and the clear: about 9 ms on a full screen.

Japanese input then, with the dictionary on the card and
`tools/ime_bench.py` (12 sentences, 2 passes, completion off, BLE scanning,
no Wi-Fi), at 16 and at 12 dots alike: a key while composing 8.9 ms median
in the first pass and 12-13 in the second (p99 under 16, worst 16.4);
Space to the converted text 247 ms median cold (worst 585) and 48 ms warm
(worst 71); the candidate list 15-19 ms; Enter 9-12 ms. All within the
limits agreed for the CoreS3-Lite (a key median 25 ms, p99 100, worst 250;
warm conversion median 80 ms; any conversion 800 ms), and the conversion
times are the CoreS3-Lite's (13g), as the card and the dictionary cache are
the same. The dictionary went on with `tools/device_dict.py` in 88 s
(338 KB/s; the CoreS3-Lite's card took 68 s). Internal RAM after the first
flush is unchanged at 70.4 KB free (minimum 39.8 KB).

W6 (2026-12-04/05): Wi-Fi, completion and the tailnet, with the usual
settings (`E200_KEYBOARD_SOURCE=i2c`) and the CoreS3-Lite's MicroLink
options. Wi-Fi came up 3.8 s after the start (-70 dBm); completion took
2.4-2.7 s on a new connection (TLS handshake 1.5 s) and 0.7-1.0 s on the
kept one; the tailnet joined 20.7 s after Wi-Fi the first time and 6.7-7.2 s
afterwards (its keys in NVS), and the test service answered every probe:
direct 28 ms median (worst 126), relayed through DERP 210 ms median with
the first, which sets up the path, 6.2 s. Internal RAM was the problem:

| Build, with the tailnet up and completion | Free | Lowest | Largest block |
|---|---|---|---|
| MicroLink as on the CoreS3-Lite, Bluetooth built, not started | 16.7 KB | 6.2 KB | 7.7 KB |
| `ml_coord`'s stack in PSRAM too | 28.0 KB | 20.1 KB | 15.9 KB |
| and Bluetooth left out of the build (kept) | 47.7 KB | 35.7 KB | 31.7 KB |

BLE started beside Wi-Fi (source `any`) left 9.9 KB at the first flush;
with the tailnet MicroLink could not start, and without it TLS completed
its handshake with 6.3 KB left and failed on its first write (`esp-aes:
Failed to allocate memory`). The panel's image and bounce buffers (about
65 KB) are what the CoreS3-Lite does not spend, and BLE takes 36.5 KB when
started and 19.7 KB when only built. So the Waveshare build has no
Bluetooth (the owner's choice, 2026-12-05): the I2C keyboard is its
keyboard, and the source `any` means just that. `ml_coord` never touches
flash (the keys are written by `microlink_init` on the caller's task), so
its 12 KB stack joined `ml_net_io`'s and `ml_derp_tx`'s in PSRAM under the
same local option, on both boards (`third_party/microlink/README.md`).
Stack margins were unchanged: `ml_coord` 5,496 of 12,288 B. The lowest
point is now the card's mount at start-up (39.8 KB), not the network.
