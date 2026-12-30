# Bench and measurement tools

Written for people working on ESPuur200's code or hardware.

Tools that type into the board, capture its screen, measure it and check its storage. Most talk to the board over its USB console; close `idf.py monitor` first.

## The log

The console logs start-up, the storage mounts, the first flush's time and, every 30 seconds, the memory use. The log has a line for each Wi-Fi
join, each TLS handshake (its time and the memory left) and each request
(`[e200-complete]`: when the first text and the whole answer arrived,
counted from the end of the pause or from Space).

## Screenshots

To capture the board's screen, close the monitor and run:

```sh
python3 tools/device_screenshot.py shot.png
python3 tools/device_screenshot.py --reset --keys 'Ctrl+Space "nihongo" Enter' --scale 2 shot.png
```

The board sends what its panel shows over the USB console when it gets
Ctrl+] (which the monitor never sends; followed by `S` it starts a
settings upload instead), and the tool saves it as PNG (it needs Pillow,
which ESP-IDF's Python lacks: run it with the system's), in the four
shades or in colour, or as PBM, black and white with the greys as patterns. `--keys` presses keys first, in the same
script syntax as the simulator's (see [Simulator](../../user/User-Simulator.md)), as a terminal would send
them. Chords with no byte of their own, such as Ctrl+Alt+= (brighter),
Ctrl+Enter or Ctrl+], go in the "CSI u" form (`ESC [ 61 ; 7 u`), which the
board reads too; only Menu, Quit and Fn are refused.
`--reset` restarts the board and waits for the editor first; `--dry-run`
prints the bytes a script sends. The dump can be switched off with
`CONFIG_ESP200_SCREEN_DUMP` (under "ESPuur200" in `idf.py menuconfig`).

## Settings on the bench

On the bench, where the PPK2 powers the board and it has no USB data
connection (see below), the console is the bridge's port: run
`i2c_keyboard.py bridge` and the PPK2 holder, then

```sh
python3 tools/device_settings.py -p $XDG_RUNTIME_DIR/esp200-console
```

## Conversion and latency

To measure conversion and key-to-screen times, turn on "Log the time from
each key to the end of its screen update" (`CONFIG_ESP200_LATENCY_TRACE`)
under ESPuur200 in menuconfig, flash, close the monitor and run
`python3 tools/ime_bench.py` (`--passes N`, `--json FILE`, `--font 12` for the
editor's font). It restarts the board, switches completion off and types a
fixed set of sentences. It turns Japanese input on with Ctrl+\, so start
it with Japanese input off (the session keeps the mode across restarts).
`python3 tools/font_bench.py` (same build) times a page's redraw in each
font: it sets Character Size through the menus, pages through the open
note with PgDn and PgUp and reads each key's time; `--file-sizes` names
the sizes above 16 in the board's fonts file, and `16s` is the smoothed
16, switched for the run only by the bench command `0x1D P g` (Setup
would write the settings). It types nothing and puts the size back to 16.
`0x1D P B` puts the smoothed fonts' Bold before Regular at every size and
draws the bitmap fonts bold, also for the run only, to compare the weights
(a file made with `--weights regular,bold` has both).
`python3 tools/load_bench.py` types the same sentences without a restart,
with completion off, then on (a few paid requests), then while Wi-Fi goes
off and on again, and checks key, conversion and memory limits; open a
scratch note first, and an SSH session behind the editor if it should
be part of the load.

## Storage checks

Storage bench checks are built in but off. Turn on "Check storage at
start-up" (`CONFIG_ESP200_STORAGE_TEST`) under ESPuur200 in
`idf.py -C port/cores3 menuconfig`, flash, close the monitor and run:

```sh
python3 tools/storage_test.py               # overwrites, recovery, card out and back, full flash
python3 tools/storage_test.py --loop 100    # with the "save over and over" option: 100 resets mid-save
python3 tools/storage_test.py --watch       # the same, while you unplug and replug the power
```

They write only in `e200test` folders on the card and in flash, and fill
only the flash partition, never the card.

## Power states

To try the states without waiting, close the monitor and run:

```sh
python3 tools/device_power.py idle                    # the screen off now
python3 tools/device_power.py standby --wake Right    # deep standby, then a key on the I2C stand-in
python3 tools/device_power.py standby --wake Right --net   # also wait for Wi-Fi
python3 tools/device_power.py button                  # as a press of the power button
```

The board leaves the USB bus in deep standby and when off, and comes back
as a new device; pass `-p /dev/serial/by-id/...` if it no longer appears as
`/dev/ttyACM0`. The tool prints when the editor was ready after the wake
(counted from the chip's start) and when Wi-Fi was up.

## Measuring the e-paper panel with a camera

What the CrowPanel's glass shows cannot be read back from the board (the
screen dump gives what the editor drew), so ghosts and, later, grey levels
are measured with a camera pointed at the panel. `tools/ink_camera.py`
needs numpy, scipy, Pillow and pyserial (a venv is fine) and ffmpeg, and
reads any UVC camera at 1920×1080 (`--camera`, or `ESP200_CAMERA`):

```sh
python tools/ink_camera.py tone 200            # the camera at 1/200; then 100, 50, 25, 13
python tools/ink_camera.py tone --fit          # the camera's tone curve from those steps
python tools/ink_camera.py calibrate          # white, black and markers: where the panel is
python tools/ink_camera.py check --rounds 3   # how far repeated measurements agree
python tools/ink_camera.py measure out.png --rect 40,40,80,80   # L* of the panel and of areas
python tools/ink_camera.py screen m           # a bench screen: w k m r h, 0 the editor's
python tools/ink_camera.py grid --start k      # grey: the transition grid, measured
python tools/ink_camera.py tune --rounds 3     # grey: the frame table fitted by sweeps
python tools/ink_camera.py cycle --rounds 10   # grey: the whole panel through K L D W
python tools/ink_camera.py walk --steps 60     # grey: the grid's cells along random paths
python tools/ink_camera.py fit --rounds 3      # grey: the frame table fitted on walks
python3 tools/check_epd_safety.py              # the e-paper code never programs the OTP
```

The board shows the bench screens on the console's `0x1D 'E' 'T'` and a
letter (see [CrowPanel 5.79-inch e-paper](Port-CrowPanel-579.md)).
Calibration fits the map from panel dots to camera pixels to the markers'
centres and keeps each camera pixel's own white and black, so uneven light
and the room's reflections in the glass fall out of the figures; a
measurement is the panel's light between those two as L*, white 100, in
areas given in panel dots. The camera's exposure, white balance and focus
must be fixed by hand. A camera's picture style makes its output far from
sRGB, so its tone curve is measured once for its settings: `tone 200`,
`tone 100` and so on at shutter speeds one stop apart (1/200 to 1/13; the
person at the camera sets each), then `tone --fit`, then `calibrate`.
Without it the output is taken as sRGB and only differences between areas
can be trusted. Calibrate again whenever the camera or the light has
moved; the board logs `bench screen X on the glass` when a screen is up,
which the tool waits for before each picture.

The grey commands drive the CrowPanel's grey mode (step E9, bench only;
[CrowPanel 5.79-inch e-paper](Port-CrowPanel-579.md) says how it works).
`grid` puts up the transition grid's two phases, first every cell from the
starting shade (`--start`, white by default) to its row's shade, then to
its column's, and prints each cell's L* after each; `--set WL>D=15`
changes an entry of the frame table first (names below), until the board restarts, and `--rate 66` grey
mode's frame rate byte. `tune` puts each
starting shade up and pushes the grid's 32 cells 0 to 63 frames towards
black or white (two sweeps, `0x1D 'E' 'G' 'n'` or `'N'`, the second with
32 frames added by `0x1D 'E' 'b'`), sets each entry to
the count that comes nearest its target L* (K 35.5, D 55, L 77, W 98.5,
black and white aimed a little past), and after the rounds asked for
prints the table for `hal_display.c` (`--table` starts from another); a
round of 22 sweeps takes about 11 minutes. `cycle` takes the
whole panel through K, L, D and W round after round, to see whether the
shades drift. `walk` gives each of the grid's cells a shade of its own,
screen after screen (grey screen `x`, its seed set by `0x1D 'E' 'x'`), so
that every cell goes along a random path of shades, and prints how far
each shade's cells spread at each step and over the whole walk. `fit`
measures a response curve each way, then walks (40 screens a round) and
moves each entry of the table along its curve by how far its moves
missed their target (`--step` frames at most a round); it prints the
table for `hal_display.c`. Entries are named by the shade before, the
shade and the shade to go to: `--set WL>D=15` for light grey reached from
white going to dark grey, `--set L>D=15` for every light grey whatever
came before, `--set W>K=63` for white after a full refresh. Bench
arguments go as single bytes, and the CrowPanel's console drops bytes
from 0xF8 up, so walk seeds stay below 248. `check_epd_safety.py` reads the display code's commands and
fails if any could program the controllers' one-time memory; run it after
changing `hal_display.c`.

## The tailnet

With
`E200_TAILNET_TEST` set, `python3 tools/tailnet_test.py serve` runs the
test service on the dev machine and `tailnet_test.py watch` sums up the
board's fetches; `E200_TAILNET_TEST_RELAY=on` keeps the board on the relay
even where a direct path exists, to check the relayed one (see
[Networking and the tailnet](../software/Dev-Networking-and-Tailnet.md)).

## A BLE keyboard stand-in

For tests without hands, a Seeed XIAO nRF52840 running CircuitPython can
stand in for the keyboard (`tools/ble_keyboard.py`, with its board-side
script in `tools/ble_kbd/`):

```sh
python3 tools/ble_keyboard.py install       # copy the script to the XIAO's drive, then reset it
python3 tools/ble_keyboard.py keys 'Ctrl+Space "nihongo" Space Enter'
python3 tools/ble_keyboard.py latency -n 200   # needs CONFIG_ESP200_LATENCY_TRACE
python3 tools/ble_keyboard.py reconnect     # the keyboard drops, goes quiet, restarts
```

`keys` takes the simulator's key script syntax and sends each key as a
press and a release on a US layout, so Ctrl+Enter and the like work too.
`latency` and `reconnect` restart the board and read its log as well.
The keyboard's ZMK firmware (`tools/zmk.py`) in its Wireless mode works
with the same commands when no CircuitPython XIAO is plugged in (through
the bench bridge while one runs), except the quiet cases of `reconnect`.

## An I2C keyboard stand-in

The same XIAO can stand in for that controller, with an Arduino sketch in
place of CircuitPython (`tools/i2c_kbd/`, built with `arduino-cli` and
Seeed's `Seeeduino:nrf52` core). Wire it to Port A and Port B, but not
either port's 5 V wire while the XIAO is powered from USB:

| Signal | XIAO nRF52840 | CoreS3-Lite |
|---|---|---|
| SDA | D4 | Port A, G2 |
| SCL | D5 | Port A, G1 |
| Ground | GND | Port A, GND |
| Interrupt | D2 | Port B, G8 (PB_IN) |
| Board's console out (bridge only) | D7 | M5-Bus, G43 (TXD0) |
| Board's console in (bridge only) | D6 | M5-Bus, G44 (RXD0) |
| Board's reset (bridge only) | D8 | M5-Bus, RST |
| Board's boot strap (bridge only) | D9 | M5-Bus, G0 |

The interrupt line is pulled low by the XIAO only (open drain) and held
high by the ESP32-S3's pull-up; both sides are 3.3 V.

```sh
python3 tools/i2c_keyboard.py flash         # build the sketch and copy it to the XIAO
python3 tools/i2c_keyboard.py keys 'Ctrl+Space "nihongo" Space Enter'
python3 tools/i2c_keyboard.py latency -n 200   # needs CONFIG_ESP200_LATENCY_TRACE
python3 tools/i2c_keyboard.py gone          # it goes away with a key held, and comes back
python3 tools/i2c_keyboard.py burst --gap 0.02   # 600 keys, the screen checked against the simulator
python3 tools/i2c_keyboard.py --keymap latency   # ZMK firmware: keys through its keymap
python3 tools/i2c_keyboard.py circuitpython IMAGE.uf2   # back to CircuitPython for BLE
python3 tools/i2c_keyboard.py wake          # pull G8 low: wakes the board from deep standby
python3 tools/i2c_keyboard.py bridge        # the board's UART console through the XIAO
python3 tools/i2c_keyboard.py flash-board   # esptool through the bridge (export.sh first)
python3 tools/i2c_keyboard.py run           # restart the board through the bridge
python3 tools/i2c_keyboard.py tab5 on       # play the Tab5 Keyboard (then run, to find it)
python3 tools/i2c_keyboard.py tab5 3.1 3.7 +3.0 0.1 -3.0   # its keys: Aa tap, h, Sym held with 1 (F1)
```

`latency` and `burst` empty the open note first (and `burst` restarts the
board); use a scratch note. `burst` types 30 numbered lines of 20 keys,
then compares the board's screen, at the end and page by page from the
top, with the simulator's (`build/esp200-sim`) for the same keys, shade for
shade (in black and white for a board that dumps 1 bit a pixel); `--gap`
sets the pause after each key (none by default: as fast as the XIAO takes
commands, some 460 keys a second, which overflows the keyboard's queue).
With the ZMK firmware, `--keymap` presses key positions through its keymap
(read from the test shield's `e200_test.keymap`) instead of queueing
reports past it, and `latency` also prints how long reports waited on the
XIAO until the board read them (`i2c wait`, which the sketch has too).

## The UART bridge

`bridge` is for running the board with no USB data connection, as for
current measurements. The board needs a build with its console on UART0
(G43/G44), kept apart from the usual build:

```sh
idf.py -C port/cores3 -B port/cores3/build-uart -D SDKCONFIG=build-uart/sdkconfig \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.bench_uart" build flash
```

In that build the log also goes out over USB and keys come from both, so
it can be tried with the cable in. While `bridge` runs, it makes two ports
in `$XDG_RUNTIME_DIR`: `esp200-console`, the board's console, which the
other tools take with `-p` (`device_power.py`, `device_screenshot.py`,
`device_settings.py`), and `esp200-kbd`, which `i2c_keyboard.py` uses by
itself. The tools restart the board through it (the XIAO pulses RESET
where USB would use RTS), and `flash-board` flashes `port/cores3/build-uart`
with esptool: the XIAO holds G0 low across a reset to start the ROM loader,
tries 460800 baud and then 115200, and restarts the board afterwards. The
first flash of the bench build is over USB. The dictionary upload needs
USB.

## Current measurements

For current measurements the board is powered from a Nordic Power
Profiler Kit II in source meter mode, with no USB data cable: its VOUT and
GND go to the board's USB-C socket (5 V and ground) through a power-only
breakout, and the board's internal LiPo is unplugged first, or the
AXP2101 charges it from the PPK2 and runs on it when the PPK2 is off.
Never connect the PC's USB cable to the board while the PPK2 powers it.
`tools/ppk2.py` drives the PPK2; it needs the `ppk2-api` package, so run
it with a Python that has it (for example a venv):

```sh
python -m venv ~/.local/share/esp200/ppk2-venv
~/.local/share/esp200/ppk2-venv/bin/pip install ppk2-api
~/.local/share/esp200/ppk2-venv/bin/python tools/ppk2.py hold --log current.log &
python3 tools/ppk2.py cycle    # output off for a second and on: the board restarts
python3 tools/ppk2.py stop     # output off; the holder exits
```

The PPK2 keeps its output on only while a program holds its serial port
(it drops off the bus and comes back with the output off when the port
closes), so `hold` runs until stopped: it sets 5000 mV, turns the output
on and prints the mean and peak current each second. The PPK2 and the
XIAO are both `/dev/ttyACM*`; the tools find each by its name in
`/dev/serial/by-id`.

`flash` and `circuitpython` restart the XIAO into its UF2 bootloader
without a button and copy the image to its drive, so that drive has to
mount without a password prompt. CircuitPython's own files on the XIAO are
kept. Save the bootloader drive's `CURRENT.UF2` before the first `flash`
to get CircuitPython back exactly as it was.
