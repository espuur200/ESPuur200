# Port: M5Stack CoreS3-Lite

Written for people working on ESPuur200's code or hardware.

Using the board is described in [M5Stack CoreS3-Lite](../../user/devices/Device-CoreS3-Lite.md); what all boards share is in [Port layer](Dev-Port-Layer.md).

The board was taken for a CoreS3-SE until 2026-12-30, so older commits and
comments in the code call it that. Every measurement on this and the other
pages was made on the same CoreS3-Lite; no CoreS3-SE has been tried.

## Configuration

On the CoreS3-Lite the configuration sets 16 MB flash, the 8 MB quad PSRAM
added to the heap, the console on USB Serial/JTAG, a 1 kHz tick and a
16 KB main-task stack. The partition table gives the app 4 MB and a 1 MB
FAT partition named `settings` for the settings, learned conversions and
the terminal's files, then 8 MB named `fonts` for the smoothed fonts
([Port layer](Dev-Port-Layer.md#storage)); the rest of the flash, about
3 MB, is spare. FatFs has long names
(up to 255 characters, buffer on the heap) and UTF-8 at its API, so note
names can be Japanese.

## The SD card

The card shares SPI2 with the LCD (SCK G36, MOSI G37, MISO G35, CS G4,
20 MHz). G35 is also the LCD's D/C line. esp_lcd in ESP-IDF 6.1 enables
the D/C output only for the length of each LCD transaction (its pre- and
post-transaction callbacks), and the SPI driver never runs two devices'
transactions at once, so the bus is set up with G35 as MISO and nothing
else is needed. The card's CS is driven high before the bus starts, so the
card never takes LCD traffic for commands.

## The speaker

An AW88298 amplifier (I2C 0x36, 16-bit registers, reset on the AW9523B's
P0_2) drives the speaker. Its I2S shares MCLK G0, BCLK G34 and WS G33
with the microphones, with the data on G13, so the board plays or records, never both.
It is powered down whenever nothing plays, and goes through its reset at
each start, as it keeps its state over a reset of the ESP32-S3. See
[Reading aloud](../software/Dev-Read-Aloud.md).

## The display

The CoreS3-Lite's display path (`port/cores3/main`): `board.c` opens the
internal I2C bus (SDA G12, SCL G11), switches on the AXP2101's LDOs for the
LCD and the SD slot, sets up the AW9523B expander and pulses the LCD reset
on its P1_1; the backlight is the AXP2101's DLDO1, switched on only after
the panel has been cleared. Its brightness has nine levels, one per 0.1 V
step of DLDO1 from about 2.5 V (below that the LEDs go dark) to 3.3 V;
level 7 (3.1 V) was the fixed level before it could be changed and is the
default. Ctrl+Alt with + or - (or = and _, as a chord's character comes
without Shift) steps it, after the HP 200LX's ON with + and - for contrast,
Ctrl+Alt standing in for ON. The run loop (`app_run.c`) takes those keys
before the app host, so they work in every app and question and never
reach the terminal's remote program, and calls `e200_hal_brightness`.
`hal_display.c` keeps the level in NVS (namespace `e200`, key `bright`),
read at start-up; erasing the `nvs` partition sets it back to 7. The
simulator returns -1 and leaves its window alone. Checked on the CoreS3-Lite with the Tab5
Keyboard 2026-11-21. `hal_display.c` drives the ILI9342C through
esp_lcd's SPI panel IO on SPI2 at 40 MHz (SCK G36, MOSI G37, CS G3, D/C
G35). It sends only standard MIPI DCS commands (reset, sleep out, 16-bit
colour, BGR order, inversion on, display on), because the board has
shipped with an ILI9342C and later an ILI9342E whose vendor commands
differ, and their defaults show black and white well; the greys and
colours on that reset gamma are still to be checked by eye on both kinds
of unit. A flush expands the dirty rectangle to RGB565 a strip at a time
(the four shades as the LCD greys of
[ADR-0006](../decisions/ADR-0006-Grey-in-the-Core.md), or the colour build's
pixels as they are, high byte first), in
two 12,800-byte DMA-capable internal buffers taken in turn, so one strip
is expanded while the other is sent. esp_lcd sends each command only after
the queued colour transfers have finished, so the buffer being filled is
never still in flight; the turn is kept across flushes for the same reason.
A full-screen flush takes about 31 ms, which is the wire time of 153,600
bytes at 40 MHz.

The editor draws the whole screen afresh for each key, so the dirty
rectangle is nearly always the whole panel. The driver therefore keeps a
copy of what the panel shows, in the framebuffer's own format (19,200
bytes of internal RAM for the four shades, 153,600 bytes of PSRAM in the
colour build; taken at the first flush), and sends only rows that differ
from it, narrowed to the pixels that differ and grouped into bands where
changed rows are fewer than five apart. A key then costs about 1 ms of
flushing instead of 31 (measured with one bit a pixel; the colour build's
cost is still to be measured). After a failed flush every row is compared
on the next one.

The framebuffer's format is a Kconfig choice, `ESP200_FB_FORMAT` (in
`main/Kconfig.projbuild`): the four shades by default, or RGB565 full
colour, which the build in its own folder takes from `sdkconfig.colour`:

```sh
idf.py -C port/cores3 -B port/cores3/build-colour -D SDKCONFIG=build-colour/sdkconfig \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.colour" build
```

The ESP-IDF component `e200core` then compiles the core for that one
format (`E200_FB_GREY2` or `E200_FB_RGB565`).

Turned 180 degrees (`E200_ROTATION`, `e200_hal_display_rotation`), the
panel's MADCTL gets MY and MX besides BGR (0xC8 for 0x08): the controller
then reverses its own row and column addressing, so windows are still sent
in the framebuffer's coordinates and the flush costs the same. A change
sends MADCTL at once and marks the copy of what the panel shows unknown, so
the next flush sends every row; the screen dump stays the right way up.

## Power measurements

Measured on the bench (2026-11-18, USB connected, so no light sleep; I2C
stand-in on Port A, BLE scanning, Wi-Fi joined):

- Deep standby, woken by a key on the I2C stand-in: the editor waiting for
  keys 0.96 s after the chip starts (955-964 ms in some 80 wakes; 2.35 s
  before the PSRAM test and the image check were cut), with the note,
  the cursor and unsaved text back (`Recovered`). Wi-Fi up 6.7-6.8 s
  after the start, of which association 4.8 s (a scan of every channel)
  and DHCP 1.2 s; remembering the access point's channel and BSSID across
  deep sleep could cut the association.
- Short idle, woken by a key on the I2C stand-in: 18-21 ms from the key
  arriving to the end of its flush, the panel's wake included (5 runs).
  Left in short idle, Wi-Fi went off 5 minutes after the last key; the
  next key started it again, and it was up 6.06 s later (association 4.85
  s, one run).
- Typing with frequency scaling, over I2C: key to display 13.7 ms median,
  p90 17.2, worst 29 (200 keys; 13.4 median before).
- Internal heap after the first flush with BLE and Wi-Fi: 116,059 B free,
  minimum 84,028, largest block 43,008.
- Not checked then (all since checked, below and in K6): light sleep itself (needs the board off the USB data
  lines), the power button (needs a hand on it), a BLE keyboard with BLE
  modem sleep, and every current.

The measurement bench was wired and checked on 2026-11-19: the PPK2 at
5000 mV on VUSB through the power-only breakout, the LiPo out, no USB data
to the board, the XIAO on Port A, Port B and the M5-Bus (G43, G44, RST,
G0), the bench UART build on the board. The board's log and screenshots
come through the bridge, `i2c_keyboard.py run` restarts it (editor ready
1.007-1.015 s after the start, 4 starts), and `tools/ppk2.py cycle`
(output off for 1 s) restarts it as a power cut does. Not tried yet:
`flash-board`. A first look at the current, not yet the baseline (the
firmware of step 13j, Wi-Fi joined, BLE scanning, the I2C stand-in
polled, no key typed, the log on the UART; with no USB host the log says
light sleep is allowed):

- From the editor's start until light sleep is allowed (6 s, `power: no
  USB host`): about 160 mA in each 1 s mean, peaks to 1.1 A; it falls to
  about 115-145 mA as Wi-Fi joins.
- Editor waiting, Wi-Fi up, before short idle: 115.5 mA (50 s; 1 s means
  110.6-125.0 mA).
- Short idle (backlight and panel off, from 60 s after the start; Wi-Fi
  still on, as it stops only after 5 minutes): 45.5 mA (200 s; 1 s means
  40.7-56.3 mA), against the provisional 25 mA target.

The baseline (2026-11-19, the same bench, 1 s means; light sleep allowed 6 s
after the start):

| State | I2C keyboard, offline | I2C keyboard, Wi-Fi up | `any`, Wi-Fi up, bonded BLE keyboard away: fast scan | the same, slow scan |
|---|---|---|---|---|
| Editor waiting | 75.5 mA | 86 mA | 113-115 mA | 93.5 mA |
| Typing, about 8 characters a second | 87 mA | | | |
| Short idle (Wi-Fi still on) | 10.0 mA | 17 mA | 43.5-45.5 mA | 28.1 mA (1 s means 20.9-46.6) |
| Deep standby | 5.2 mA (4.1 mA since 2026-11-26) | | | |

The panel and backlight are about 65 mA of the 75.5. Woken from deep
standby by the keyboard line, the editor was ready at 880 ms.

Typing with light sleep, on the same bench (2026-11-26,
`CONFIG_ESP200_LATENCY_TRACE`, `i2c_keyboard.py latency`, keys 50-150 ms
apart, completion off): key report to the end of its flush 10.7-13.2 ms
median, p90 16-20 ms (13.7 ms median on USB without light sleep), so light
sleep costs nothing noticeable. Two kinds of slow key, both left as
possible fine tuning:

- About 30 s into steady typing, one key takes 360-375 ms (key 246 and 250
  of 300 in two runs): most likely the session file written at the latest
  every 30 s (`/flash`, through `safefile.c`) on the editor's own task,
  holding up the key behind it. Over the combined-load check's 250 ms
  limit; runs of 200 keys (about 24 s) never reached it. Writing it from
  another task, or putting the 30 s write off to the next gap between
  keys, would take it off the key path.
- Keys 3, 9, 15, 25 and 30 of the test sentence (spaces after the first
  words, the first time through only; the space after "fox" is not one)
  take 60-120 ms, the same keys in every run. Not yet explained.

Deep standby, looked into on 2026-11-26 (the same bench, 15 s medians;
4.9 mA before, with the ZMK board as the stand-in): the touch controller
(FT6336U, on the chip's own 3.3 V, which stays on) kept scanning, and
putting it into hibernate in `port_rails_off` brought standby to 4.1 mA.
With the AXP2101 switched off (`b`) the input draws 1.1 mA, so about 3 mA is
on the 3.3 V side. None of these changed it: every XIAO wire unplugged
(4.17 mA, so the bench adds nothing), the IMU and light sensor put to sleep,
the ES7210 powered down, the AW88298 held in reset, DCDC3 off, the internal
I2C pull-ups off, the RTC peripherals left unpowered (no keyboard wake), the
SPI pins to the panel and the card floated or held low, the AXP2101's fuel
gauge, charger and ADCs off. Driving every expander output low raised it
(4.6 mA), and making them all inputs switched something on (66 mA). The
rest is not found from the firmware; it misses the provisional 3 mA target
by 1.1 mA. A measurement on the battery's side would tell whether the 1.1
mA on VUSB applies on battery at all. Accepted as it is for the CoreS3-Lite on 2026-11-26:
the only CoreS3 figure found published is about 12 mA at 4.2 V at the
battery with M5Stack's own touch-to-wake sleep, and nobody reports lower. Left 15 minutes without a key on the
same day (Wi-Fi up, the source `any` with a bond): backlight on 60-70 mA,
short idle 40-45 mA, Wi-Fi off 12-18 mA (the slow BLE scan), then deep
standby.
