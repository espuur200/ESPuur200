# The ESPuur200 Palmtop

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

The ESPuur200 Palmtop is a device of the project's own around the 5.79-inch 792×272 e-paper panel, with the [CrowPanel 5.79](../dev/hardware/Port-CrowPanel-579.md) as its test bed ([ADR-0003](../dev/decisions/ADR-0003-Three-Target-Boards.md)). Which parts go in the lid and which in the base, for a board with a 5-inch panel, is worked out in [`hardware/board_split.md`](../../hardware/board_split.md).

## Choosing the panel

**Panel memory decides the internal RAM (W6, 2026-12-05).** A panel with
no memory of its own (a parallel RGB panel such as the Waveshare board's)
must be scanned out all the time, and the image it is scanned from has to
be in internal RAM: PSRAM cannot be read while flash is written, and a
frame in PSRAM shimmered under load (W2, design A). With the 1-bit image,
two 4-row RGB565 bounce buffers and the byte-to-pixels table, that costs
about W × H / 8 + 16 × W + 4 KB of internal RAM, 65 KB at 800×480. A panel
that keeps its own image (a controller with frame memory on SPI or 8080,
as on the CoreS3-SE; a memory-in-pixel LCD; e-paper) is sent only the rows
that changed, so the framebuffer stays in PSRAM and the panel costs a few
KB of transfer buffers whatever its size.

That decides whether Bluetooth fits beside Wi-Fi, completion and the
tailnet. On the Waveshare board, with Bluetooth built but not started, the
lowest internal heap under the tailnet and completion was 20.1 KB; starting
BLE takes about 36.5 KB more (the CoreS3-SE's figure), against the 16 KB
floor agreed for combined load. A memory-less panel can therefore cost
about 30 KB (±5) at most if BLE is to stay:

| Resolution | Image | Bounce buffers | Total | BLE beside Wi-Fi |
|---|---|---|---|---|
| 800 × 480 | 48.0 KB | 12.8 KB | 65 KB | no |
| 640 × 480 | 38.4 KB | 10.2 KB | 53 KB | no |
| 800 × 320 | 32.0 KB | 12.8 KB | 49 KB | no |
| 640 × 240 | 19.2 KB | 10.2 KB | 33 KB | borderline |
| 640 × 200 | 16.0 KB | 10.2 KB | 30 KB | just |
| 480 × 320 | 19.2 KB | 7.7 KB | 31 KB | just |
| 320 × 240 | 9.6 KB | 5.1 KB | 19 KB | yes |

So a memory-less panel fits BLE only up to about 75,000 pixels, below the
640-pixel, 80-column target at any useful height, and then with no room
for SSH. For a large screen with BLE, choose a panel that keeps its own
image. The price is that a whole-screen redraw goes out over the bus
rather than being free. Ways to keep a memory-less panel all have a visible
cost: 2-row bounce buffers save 6.4 KB but risk the flicker of W2, and an
image in PSRAM saves 48 KB but glitches the screen at every flash write.

## Two boards or one

**Two (decided 2026-12-12).** The keyboard board in the base has the
nRF52840, the keys, the battery and its charger and fuel gauge, USB-C,
the 3.3 V supply and a thumbwheel at the front edge (a rotary encoder
whose dial pushes in, added 2026-12-13). The display board in the lid has the ESP32-S3, the
5.79-inch panel, the microSD card, two microphones, a small speaker
and a 2.5 mm headset jack on one codec (2026-12-26), the driver and connector for a front light
(2026-12-27; the light guide itself is still to be quoted), the clock, and the memo button, recording switch and
recording LED (added 2026-12-13). A 10-wire harness
through the hinge joins them with the I2C link and its interrupt line,
3.3 V, a serial bridge (the ESP32-S3's console, EN and IO0, so it is
flashed through the keyboard's USB-C) and ground. The blocks, pins,
harness, case and bill of materials are in
[`hardware/own_device`](../../hardware/own_device/README.md), and the
boards' schematics in
[`hardware/keyboard_pcb`](../../hardware/keyboard_pcb/README.md) and
[`hardware/display_pcb`](../../hardware/display_pcb/README.md). The
paragraph below is how the question stood before.


[`hardware/board_split.md`](../../hardware/board_split.md) worked out the
split for a clamshell with a 5-inch parallel RGB panel: the ESP32-S3
behind the panel in the lid, the keyboard's nRF52840, the battery and
USB-C in the base, and seven to nine thin wires through the hinge (power,
the keyboard's I2C link and interrupt, reset, and USB if the lid is
flashed through the base). An e-paper or memory LCD panel needs only a few
SPI lines, which could cross a hinge, so with the 5.79-inch e-paper panel
one board in the base becomes possible again; that page's open points
say what else is still to choose.

## Its keyboard

The keyboard is the project's own: ZMK on an nRF52840, reaching the main
chip over I2C with an interrupt line, or over Bluetooth LE
([ADR-0002](../dev/decisions/ADR-0002-Keyboard-Controller-on-I2C.md),
[Keyboard firmware](../dev/hardware/Dev-Keyboard-Firmware.md)). The board
with its switches, the one-piece keypad after the HP 200LX's, and the
parts under consideration are in
[Keyboard hardware](../dev/hardware/Dev-Keyboard-Hardware.md) and
[`hardware/keyboard_pcb`](../../hardware/keyboard_pcb/README.md). The key
matrix and keymap wait on the key layout.
