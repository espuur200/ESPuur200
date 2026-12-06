# ESPuur200

A pocket writing tool with a real keyboard, in the spirit of the HP 200LX
palmtop, built around an ESP32-S3.

The goal is a device that turns on instantly, lasts a long time on a charge,
and is driven entirely from the keyboard. Its main job is writing, in English
and Japanese, with optional LLM text completion when a network is available.

This project is not affiliated with or endorsed by HP.

## Status

Early development. The working implementation is a desktop simulator. The
device port is being brought up on an M5Stack CoreS3-SE: the core builds
as an ESP-IDF component and the editor runs on the board's LCD, with notes
on the SD card, completion over Wi-Fi and keys from a Bluetooth LE keyboard
or the dev machine's USB console; a USB keyboard is still to come. What
exists today:

- A portable C core: 1-bit framebuffer, bitmap fonts with Japanese support,
  UTF-8 handling, a character-cell grid, display profiles and a first set of
  layout rules.
- A hardware layer interface that the core uses for the display, keyboard,
  clock, storage and network.
- A desktop simulator (SDL2) that implements that interface, so the software
  can be developed and tested on a PC.
- A text editor: soft wrapping for English and Japanese, selection,
  cut/copy/paste, undo and redo, and safe saving.
- Notes in a folder (a "vault"): Markdown shown as source with light styling,
  links between notes that can be followed (to a heading too), back and
  forward, backlinks, a search of every note's text, a list of the note's
  headings, task boxes ticked with a key, a file browser and a quick switcher
  that finds a note by name.
- Text completion: after a pause in typing, the next words are suggested by
  an LLM (through OpenRouter), with the notes linked nearby as background,
  and shown as ghost text that one key accepts.
- Japanese input: romaji becomes kana, Space converts it into phrases of
  kanji and kana with a dictionary on the device, and the candidates you
  choose are remembered. When online, an LLM's conversion of the whole
  sentence is offered beside the device's own, and Tab takes it.
- An SSH terminal: UTF-8 and double-width characters, the escape sequences
  full-screen programs use, host keys checked against the device's own
  known-hosts file, login by key file or password, scrollback, and the
  same Japanese input as the editor.
- An RPN calculator after the HP 200LX's, in decimal arithmetic to 12
  digits: a four-level stack, Last X and ten registers, and HP Calc's Math
  functions (logarithms, powers, trigonometry, conversions, factorials),
  Business%, time value of money with amortization and interest rate
  conversion, date arithmetic, cash flows (IRR, NPV), list statistics with
  curve fitting and forecasts, unit and currency conversions, and the
  Solver: your own equations, solved for any of their variables and
  plotted.
- Filer, a file manager after the HP 200LX's: two windows on the card,
  copy, move, delete, rename and new directories, with files never left
  half written; one window can show a server over SSH, with copying and
  moving both ways and Backup to it.
- A demo screen that shows English and Japanese text on any supported panel
  size.

Planned next: a dependable offline Japanese writing device on the CoreS3-SE
using ESP-IDF with its integrated FreeRTOS. Storage recovery, input latency,
memory use and sleep/resume come first, followed by completion and a minimal
MicroLink test under combined load (run 2026-11-20: it works, with a relay
gap and little memory to spare). The RPN calculator (HP Calc's
the hardware checks still to come) and sync follow those hardware checks; the SSH
terminal was built in the simulator ahead of them
and has since logged in from the CoreS3-SE over the tailnet (2026-11-25).
See [docs/architecture.md](docs/architecture.md).

## Building

On Ubuntu 24.04:

```sh
sudo apt install build-essential cmake python3 libsdl2-dev libssl-dev libssh2-1-dev
cmake -S . -B build
cmake --build build -j
```

Japanese input needs a dictionary, whose sources are downloaded once
(about 95 MB) and are not part of this repository:

```sh
python3 tools/fetch_mozc.py     # into third_party/mozc
cmake -S . -B build && cmake --build build -j   # now also makes build/dict.bin (31 MB)
```

Without them everything still builds, and Japanese input gives kana only.

SDL2 is only needed for the simulator. Without it the core and its tests
still build. OpenSSL is only needed for text completion: without it the
simulator is built with no https and cannot reach OpenRouter. libssh2 is
only needed for the terminal: without it the terminal cannot connect.

## Building the firmware

Three builds are the targets (decided 2026-12-05): the M5Stack CoreS3-SE
and the M5Stack Tab5 with its keyboard, both ready-made, and a device of
the project's own around a 5.79" 792×272 e-paper panel, for which
Elecrow's CrowPanel 5.79" is the test bed. The Tab5's port (`port/tab5`,
ESP32-P4) runs the editor on its 1280×720 panel with the Tab5 Keyboard, the SD card,
Wi-Fi, the tailnet and BLE through its C6, and the microphone; its touch screen
works: a tap on the key row at the bottom presses that function key, a tap near
the top opens the menu bar (then a tap chooses a title or an item), a tap on a
dialog's buttons, check boxes and radio buttons presses or ticks them, and a swipe
up or down is Page Down or Up, left or right End or Home. A tap in the text does
not move the cursor yet. Details are in `docs/tab5_port.md`. The Waveshare 5" board's port below keeps building but is no longer
developed.

The device port is an ESP-IDF v6.1.1 project in `port/cores3` for the M5Stack
CoreS3-SE. A second project, `port/waveshare5`, is for Waveshare's
ESP32-S3-Touch-LCD-5 (800×480, Rev 1.2); it is being brought up: the
editor runs on its panel, typed on the Tab5 Keyboard (on the terminal
block's I2C, wired as in `hardware/case/README.md`) or from the USB
console, with the notes and the dictionary on its SD card, so Japanese
input works offline as on the CoreS3-SE. Wi-Fi, completion and the tailnet
work as there; it has no Bluetooth, as BLE does not fit in its internal
RAM beside Wi-Fi and the panel, so its keyboard is the I2C one. Its one USB-C socket is the
console, as on the CoreS3-SE. Waveshare says the screen alone draws about
550 mA; on a PC port that gives less than 500 mA, keep the battery switch
off. A third, `port/crowpanel579`, is for Elecrow's CrowPanel ESP32-S3
5.79" E-Paper (792×272): the editor runs on its e-paper panel with a
waveform of its own, about 120 ms from a key to the glass
(`docs/architecture.md`, "Display"), the notes and the dictionary on its
SD card; its USB-C socket goes to a CH340 serial chip, so its console is
`/dev/ttyUSB0` at 115200 baud (the tools take `-p /dev/ttyUSB0`). With
ESP-IDF installed under `~/esp` (the setup is in the ESP-IDF
documentation; install it for the `esp32s3` target):

```sh
. ~/esp/esp-idf/export.sh                      # in each shell that builds firmware
idf.py -C port/cores3 build                    # build output in port/cores3/build
idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
idf.py -C port/waveshare5 build                # the Waveshare board
idf.py -C port/crowpanel579 build              # the CrowPanel e-paper board
idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash
```

So far the firmware powers up the LCD and runs the editor on it, with
keys from a Bluetooth LE keyboard (below) or typed into `idf.py monitor`,
both at once: what you type into the monitor goes to the board as
key presses (arrows, function keys, Ctrl and Alt chords as your terminal
sends them, Enter, and UTF-8 text). The monitor keeps Ctrl+] (exit) and
Ctrl+T (its menu) for itself; press Ctrl+T twice to send one. Notes are
on the SD card (FAT, long and Japanese names), whose top folder is the
vault; without a card the editor runs but cannot save, and a card put in
later is found when the editor next starts (Ctrl+Q, then the editor again). A card pulled out and put
back while the editor runs is picked up again by itself. The settings
(`settings.env`) and learned conversions live in a small FAT partition in
the board's flash, apart from the notes. Japanese input converts with the
dictionary on the card (below); without it, it gives kana only. The console also logs
start-up, the storage mounts, the first flush's time and, every 30
seconds, the memory use.

With a Wi-Fi network in the settings (`E200_WIFI_SSID` and
`E200_WIFI_PASSWORD`, see [Text completion](#text-completion)) the board
joins it at start-up and keeps trying while it is out of reach, and text
completion and LLM conversion work as in the simulator, over TLS with
ESP-IDF's bundle of root certificates. The log has a line for each Wi-Fi
join, each TLS handshake (its time and the memory left) and each request
(`[e200-complete]`: when the first text and the whole answer arrived,
counted from the end of the pause or from Space).

The CoreS3-SE build joins the tailnet through MicroLink (a copy with local
changes in `third_party/microlink`) once Wi-Fi is up, when the settings say
`E200_TAILNET=on`; then the terminal and Filer reach any host on the
tailnet by its name or 100.x address, directly or through Tailscale's
relays (DERP) when no direct path is found. Make a reusable auth key
(tagged, for example `tag:esp200`, which also turns off its key expiry) and
copy it in a file of its own beside the usual settings:
`python3 tools/device_settings.py ~/.config/esp200/settings.env
~/.config/esp200/tailnet.env`. The board keeps its tailnet keys in NVS, so
erasing the `nvs` partition makes it join again as a new device. With
`E200_TAILNET_TEST` set, `python3 tools/tailnet_test.py serve` runs the
test service on the dev machine and `tailnet_test.py watch` sums up the
board's fetches; `E200_TAILNET_TEST_RELAY=on` keeps the board on the relay
even where a direct path exists, to check the relayed one (see
docs/architecture.md, "The tailnet through MicroLink").

The SSH terminal works on the board too (`CONFIG_ESP200_SSH`, on by
default), with libssh2 on ESP-IDF's mbedTLS: see [SSH
terminal](#ssh-terminal) for the key it needs. The log has a line for the
handshake and one for the key login, each with its time, the memory left
and the worker's stack margin, and the methods agreed. While a session is
open, Wi-Fi stays on through idle.

The board starts the keyboard sources chosen by `E200_KEYBOARD_SOURCE` in
the settings: `any` (the default: every source in the build, so either
keyboard types when it is there; one at a time), `i2c` (a keyboard
controller, below), `ble` or `none`. `i2c` alone leaves about 37 KB more
memory free than `any` or `ble`. The serial console's keys work with each. Each source can
also be left out of the build (`CONFIG_ESP200_I2C_KEYBOARD`,
`CONFIG_ESP200_BLE_KEYBOARD`; turning Bluetooth off, as
`port/cores3/sdkconfig.no_ble` does, removes BLE and its memory); a
setting that names a source the build lacks starts the default instead.

With `any` or `ble`, a Bluetooth LE keyboard is found by itself. Put it in pairing mode within
two minutes of the board starting (or at any time while the board is
paired with none); the board pairs with it without a passkey, keeps the
bond, and from then on connects whenever the keyboard wakes and
advertises (within about 1.5 s; to save power the board looks for it
less often after its first two minutes, except just after it went away). The log says `ble-kbd: keyboard "NAME" ... connected`. To pair
another keyboard, restart the board and put that one in pairing mode. Keys
repeat after 500 ms, 30 times a second; Caps Lock works (its light does
not). The layout is US unless the settings say `E200_KEYBOARD=jis`; on a
JIS keyboard Hankaku/Zenkaku and Katakana/Hiragana switch Japanese input
(as Ctrl+Space and Ctrl+\ do), and on a Mac keyboard the Kana key does. F11, F12
and keys held with the Windows or Command key give nothing.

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

With `any` or `i2c`, a keyboard controller is found by itself: the board looks for
address 0x6D on Port A (SDA G2, SCL G1) and takes keys from a controller
that queues HID boot reports there (the register frame is in
`port/components/e200port/i2c_keyboard.c`). It reads them when the controller
pulls its interrupt line low, on Port B's G8
(`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO`; at -1 the board polls every 5 ms
instead). The log says `i2c-kbd: keyboard at
0x6d` when one answers and `keyboard gone` when it stops. The layout
setting is the same as for BLE.

M5Stack's Tab5 Keyboard works there too, with its own firmware as it comes:
the board reads its keys one by one (`i2c-kbd: Tab5 Keyboard (matrix mode)`
in the log) and maps them itself, for the US layout (leave `E200_KEYBOARD`
unset or `us`). Wire its 2×5 header to the CoreS3-SE's M-Bus with five
wires: 3V3 (header pin 5) to M-Bus pin 12, GND (pin 2) to pin 1, SDA (pin 8)
to pin 19 (G2), SCL (pin 7) to pin 20 (G1) and INT (pin 9) to pin 4 (G8)
(`hardware/case/README.md`); not from a Grove port, which carries 5 V. A flat
aluminium plate across the backs holds the two together (`hardware/plate/`). Keys:

| Key | Gives |
|---|---|
| Aa held | Shift, also with arrows and Tab |
| Aa tapped | Shift for the next key; tapped twice, Caps Lock until the next tap |
| Sym held | the key's second symbol: `? / < > { } \| : " = , ~` |
| Sym + 1 … 0, -, + | F1 … F10, F11, F12 |
| Sym + ↑ ↓ ← → | Page Up, Page Down, Home, End |
| Sym + Del | Insert |
| Ctrl, Alt | themselves (Ctrl+\\ also switches Japanese input) |

Its LEDs are left as they are: the Aa light does not show Shift or Caps
Lock.

The same XIAO can stand in for that controller, with an Arduino sketch in
place of CircuitPython (`tools/i2c_kbd/`, built with `arduino-cli` and
Seeed's `Seeeduino:nrf52` core). Wire it to Port A and Port B, but not
either port's 5 V wire while the XIAO is powered from USB:

| Signal | XIAO nRF52840 | CoreS3-SE |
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
top, with the simulator's (`build/esp200-sim`) for the same keys; `--gap`
sets the pause after each key (none by default: as fast as the XIAO takes
commands, some 460 keys a second, which overflows the keyboard's queue).
With the ZMK firmware, `--keymap` presses key positions through its keymap
(read from the test shield's `e200_test.keymap`) instead of queueing
reports past it, and `latency` also prints how long reports waited on the
XIAO until the board read them (`i2c wait`, which the sketch has too).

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

Most settings can be changed on the board in the Setup app (see
"Setup" below); the SSH key and the host aliases, and settings it does
not list, still come over the console. To give it a settings file, close
the monitor and run:

```sh
python3 tools/device_settings.py                  # ~/.config/esp200/settings.env
python3 tools/device_settings.py a.env wifi.env   # several files, later ones win
```

On the bench, where the PPK2 powers the board and it has no USB data
connection (see below), the console is the bridge's port: run
`i2c_keyboard.py bridge` and the PPK2 holder, then

```sh
python3 tools/device_settings.py -p $XDG_RUNTIME_DIR/esp200-console
```

It sends the files over the console, the board saves them as its
settings file in flash, and the tool restarts the board (`--no-reset` to
leave it running; the settings then apply at its next start). Only the
names of the settings are printed, and the board never sends the file
back. The upload can be switched off with `CONFIG_ESP200_SETTINGS_UPLOAD`.

The terminal's files go with the settings into the same flash partition:
the key named by `E200_SSH_KEY` as `/flash/ssh_key`, its `.pub` beside it
as `/flash/ssh_key.pub`, and `~/.config/esp200/ssh_config` (or
`--ssh-config FILE`) as `/flash/ssh_config`. In what is sent,
`E200_SSH_KEY` and each alias's `IdentityFile` become `/flash/ssh_key`.
The board holds one key, so an alias naming another is refused; `--no-ssh`
sends none of them.

The dictionary is `build/dict.bin`, the same file the simulator uses,
copied onto the card as `.esp200/dict.bin` (the vault does not list
names starting with a dot). Copy it with a card reader, or close the
monitor and send it over the USB console:

```sh
python3 tools/device_dict.py               # build/dict.bin; about 90 s
```

The board writes it to the card, reads it back to check it and restarts
(unsaved text comes back from the recovery copy). It refuses when the card would be left with
less than 32 MB free; `CONFIG_ESP200_DICT_UPLOAD` switches the upload off.
A conversion takes about 50 ms once what it needs has been read, and
0.1-0.6 s when it first needs words and rows from the card; the board keeps
3.2 MB of the dictionary in memory.

To measure conversion and key-to-screen times, turn on "Log the time from
each key to the end of its screen update" (`CONFIG_ESP200_LATENCY_TRACE`)
under ESPuur200 in menuconfig, flash, close the monitor and run
`python3 tools/ime_bench.py` (`--passes N`, `--json FILE`, `--font 12` for the
editor's font). It restarts the board, switches completion off and types a
fixed set of sentences. It turns Japanese input on with Ctrl+\, so start
it with Japanese input off (the session keeps the mode across restarts).
`python3 tools/load_bench.py` types the same sentences without a restart,
with completion off, then on (a few paid requests), then while Wi-Fi goes
off and on again, and checks key, conversion and memory limits; open a
scratch note first, and an SSH session behind the editor if it should
be part of the load.

A save never leaves a half-written note: it writes `NAME.e200new`, then
puts it in place of the note (on FAT by way of `NAME.e200old`). If power
fails part way, the leftovers are sorted out the next time the note is
opened or its folder listed. Leftover names are never shown.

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

To capture the board's screen, close the monitor and run:

```sh
python3 tools/device_screenshot.py shot.png
python3 tools/device_screenshot.py --reset --keys 'Ctrl+Space "nihongo" Enter' --scale 2 shot.png
```

The board sends what its panel shows over the USB console when it gets
Ctrl+] (which the monitor never sends; followed by `S` it starts a
settings upload instead), and the tool saves it as PBM, or as
PNG when Pillow is installed. `--keys` presses keys first, in the same
script syntax as the simulator's (see below), as a terminal would send
them. Chords with no byte of their own, such as Ctrl+Alt+= (brighter),
Ctrl+Enter or Ctrl+], go in the "CSI u" form (`ESC [ 61 ; 7 u`), which the
board reads too; only Menu, Quit and Fn are refused.
`--reset` restarts the board and waits for the editor first; `--dry-run`
prints the bytes a script sends. The dump can be switched off with
`CONFIG_ESP200_SCREEN_DUMP` (under "ESPuur200" in `idf.py menuconfig`).

If flashing fails because the running firmware has taken the USB
port, hold the reset button for about two seconds until the green LED
lights (download mode) and try again.

The board saves power by itself. Between keys the CPU slows down, and
with no USB host connected it sleeps lightly. After a minute without a key
(Setup's Screen off) the screen goes dark; any key brings it back, and that
key is typed as usual. After 5 minutes like that Wi-Fi is switched off, and
it joins again on the next key. After 15 minutes (Setup's Standby) the
board writes its session (the note,
the cursor and any unsaved text) and goes into deep standby, from which a
key on the I2C keyboard (its interrupt line) or the reset button starts it
again, with everything back. A short press of the power button writes the
session and switches the board off; the power button starts it again. A
BLE keyboard cannot wake the board from deep standby or off. On this board
the power button cannot wake the chip from deep standby, only switch it on
from off. If the session cannot be written, the board stays on and shows
"Backup failed". Holding the power button for 4 seconds still cuts the
power at once, losing what was typed in the last 2 seconds.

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

## Running the simulator

```sh
./build/esp200-sim notes.md                     # edit a file on a 640x200 panel
./build/esp200-sim --display 640x480 notes.md   # another built-in panel
./build/esp200-sim --display 800x480 notes.md   # the 5 inch test board: 100 x 30 cells
./build/esp200-sim --display 800x480 --font 12 notes.md   # 133 x 40 cells
./build/esp200-sim --display 320x240 notes.md   # the CoreS3-SE: 40 x 15 cells
./build/esp200-sim --display 1024x600 notes.md  # any WIDTHxHEIGHT works
./build/esp200-sim --font 10 notes.md            # 10-dot font: 128 x 20 cells on 640x200
./build/esp200-sim --font 8 notes.md             # 8-dot font: 160 x 25 cells
./build/esp200-sim --root vault vault/Home.md    # a note inside a vault folder
./build/esp200-sim                              # edit untitled.md
./build/esp200-sim --demo                       # display demo instead of the editor
./build/esp200-sim --list                       # list the built-in panels
./build/esp200-sim --help
```

To capture a screen without opening a window, use `--screenshot`. Add
`--keys` to press keys first and capture the screen that results:

```sh
./build/esp200-sim --screenshot shot.pbm notes.md
./build/esp200-sim --screenshot shot.pbm --keys 'Alt f f Down Enter' --root vault vault/Home.md
./build/esp200-sim --screenshot shot.pbm --keys 'Ctrl+End "some text" Enter Shift+Left*4' notes.md
./build/esp200-sim --screenshot shot.pbm --net lost,joining notes.md
```

`--net WIFI[:DBM][,TAILNET]` sets what the status row shows of the network
(below): WIFI is `up`, `connecting`, `lost`, `off` or `none`, DBM the
signal while up (`up:-75`), and TAILNET `up`, `joining` or `failed`. The
default is `up:-50` with no tailnet. The simulator uses the desktop's
network either way, but the editor counts as offline unless WIFI is `up`.

A key script is words separated by spaces: a key name (`F4`, `Enter`,
`PgDn`), a key with modifiers (`Ctrl+S`, `Shift+Down`), one character (`a`,
`Space`), text in double quotes, or any of these followed by `*N` to repeat
it. The keys act for real, so a script that saves, or that moves to another
note after editing, writes to the file.

A file that does not exist yet is created when you first save.

The key bar at the bottom of the screen labels F1-F10 as boxes without
numbers, grouped as on the HP 200LX so that a key is known by its place:
F1-F4, F5-F8 and F9-F10 in one row on a wide screen; on a narrow one (under
64 columns, such as 320×240 with the 16-dot font) F1-F4 with F9 at the
right, and F5-F8 with F10 under them. An empty box is a key that does
nothing there.

The status row at the top shows the network at its right end, in every app
(the terminal keeps it while a session runs):

| Icon | Meaning |
|---|---|
| Wi-Fi fan, 1 to 3 solid arcs | Up; the solid arcs are the signal (about -70 and -60 dBm between them) |
| Arcs filling in turn | Joining |
| All dotted | Off on purpose: Wi-Fi is off in short idle, and comes back with a key |
| All dotted, crossed out | Lost, or no network found; it keeps trying |
| Solid padlock | The tailnet is up (only with `E200_TAILNET=on`) |
| Hollow padlock | The tailnet is joining, or waiting for Wi-Fi |
| Hollow padlock, crossed out | The tailnet could not start, or needs a login |

There is no Wi-Fi icon when the settings name no network. Applications
(below) shows the same in words, with the signal in dBm.

| Keys | Action |
|---|---|
| Arrows, PgUp, PgDn | Move. Hold Shift to select. |
| Home, End | Start and end of the paragraph |
| Ctrl+Home, Ctrl+End | Start and end of the document |
| F1 | Help, after Memo's: topics with cross-references (underlined). Tab and Shift+Tab choose one, Enter follows it, F8 or Backspace goes back, F1 is the index, F3 how to use help, Esc or F9 closes. The Help menu has Index, Keys, How to Use Help and About. |
| Alt (pressed and let go alone) or Menu | The menus, after Memo's: File, Edit, View, Format, Search, Links, Options, Quit, Help. Left and Right move along the bar, Down or Enter opens a menu, Up and Down move in it, Enter or F10 chooses, a menu's or an item's underlined letter goes straight to it, Esc or F9 goes back. Items that cannot be used now are dimmed; a check mark shows a setting that is on. `Alt` alone in a key script. |
| Alt and a letter | That menu, opened (Alt+F: File) |
| F2, F3 | Bold, underline: in Markdown `**` and `_` around the selection, removed again if they are there; with nothing selected, a pair to type between, and pressed again at its end, out of it (Memo's "starts or stops bold"). Also Format in the menus. |
| F4, Shift+F4 | Find (a dialog: Search for, Case sensitive, Prev F3, Next F4; Enter is Next), and find the same again without the dialog. The match is selected and its line goes to the top. Nothing found: an Error box, OK closes it. Searches do not wrap round. |
| F5 | Find and Replace: a dialog at the foot of the screen with Search for, Replace with, Case sensitive; Find Next (F4 or Enter), Replace (F5, the match found, then the next), Replace All (F6, from the cursor to the end, one undo step). |
| Search, Goto Line Number in the menus | Go to a line |
| Ctrl+Shift+O | Goto Heading (Search in the menus): the note's headings, indented by level, with the one the cursor is under chosen; Enter goes there, Esc or F9 closes the list |
| Ctrl+Shift+F | Search Notes (Search in the menus): a text in every note of the vault, ASCII letter case aside unless Case sensitive is ticked (the selection is offered). The list shows each note found in bold and its matching lines under it, the match underlined; Enter goes there with the match selected (on a note's row, to its first match), Esc stops a search still running and then closes the list. Search, Search Results reopens the last list where it was left. |
| Shift+F6 | Backlinks (Links in the menus): the notes that link to this one, in the same list: `[[wiki links]]` that F6 would follow here and `[text](path.md)` links whose path leads here, outside code, the note's own links left out |
| Ctrl+L | Toggle Checkbox (Format in the menus): `- [ ]` becomes `- [x]` and back; a list item gets a box and any other line becomes a task. Every line of a selection, as one undo step. |
| Ins | Typeover on or off: `REPLACE` in the status row (`R` before the line number on a short screen). Typing replaces the character at the cursor, Enter goes to the next line, Backspace steps back, Ctrl+Enter breaks the line. |
| Ctrl+Left, Ctrl+Right | A word left, right (with Shift, selecting); punctuation is passed over and a line end is a stop |
| F7, F8 | Promote, demote: a heading gets one `#` fewer or more (levels 1-6), a list item one level of indent (a tab) less or more; every line of a selection, as one undo step. Also Edit in the menus. |
| Ctrl+Z, Ctrl+Y | Undo, redo |
| Ctrl+X, Ctrl+C, Ctrl+V | Cut, copy, paste |
| Ctrl+A | Select all |
| Tab | Accept the suggestion shown after the cursor (otherwise a tab) |
| Ctrl+Right | Accept the next word of the suggestion |
| Esc | Dismiss the suggestion. Any other key does too. |
| View in the menus | Character Size (the font, 16 to 8 dot, with the columns and rows each gives), Ctrl Characters (a pilcrow at each line end), Ruler, Status (the status row on or off) |
| Format, Margins in the menus | The right margin: lines wrap at that many cells (0, the default, is the window's width; `E200_WRAP_COLUMN` in the settings sets it at start) |
| Shift+F9 | Insert another note's text at the cursor (the quick switcher picks it) |
| Shift+F10 | Save As: the note under another name in the vault, then edited there; a name in use asks first |
| File, Files in the menus | File browser. Enter or F10 opens, Backspace or F7 goes up a folder, F9 or Esc closes, N or F2 makes a new note; a name like `trip/Day 1` puts it in a folder, created after a Y/N question if it is missing. File, New goes straight to the new note's name; the last two notes visited are at the foot of File, chosen with 1 and 2. |
| Options in the menus | Text completion on or off; Japanese input on or off |
| Ctrl+Enter or F6 | Follow the link under the cursor (Links in the menus); in typeover Ctrl+Enter breaks the line instead, as in Memo |
| Alt+Left, Alt+Right | Back and forward through the notes you visited (Links in the menus) |
| Ctrl+Q | Close: back to Applications (the launcher, below); also Quit on the menu bar and File, Exit. Asks first if there are unsaved changes, in Memo's box: Yes (F3 or Y) saves, No (F6 or N) leaves without saving, Cancel (F9 or Esc) stays; changes you choose not to save are dropped, and the note opens as last saved next time. |
| Ctrl+O or F9 | Quick switcher: type part of a note's name, Enter or F10 opens it |
| Ctrl+S or F10 | Save |
| Ctrl+Space or Ctrl+\ | Japanese input on or off (see below) |
| Ctrl+D | Dictate: speak, Ctrl+D again, and the text goes in at the cursor once the Hub has transcribed it (Edit, Dictate in the menus; see Capture below) |
| Ctrl+F7 (Ctrl+Sym+7 on the Tab5 Keyboard) | The conversation with Hermes beside the note, and back (View, Conversation in the menus; see Asking Hermes below) |
| Ctrl+F2 (Ctrl+Sym+2) | The marked text, or the paragraph at the cursor, to the conversation as a quote; in the conversation, the marked text or the answer at the cursor into the note (see Asking Hermes below) |
| Fn+5 (Sym+% on the Tab5 Keyboard) | The conversation, from any app (F17, the fifth app key). Ctrl+Alt+5 in the simulator. |
| Ctrl+F10 | The app used last (from the editor, usually the SSH terminal; see below) |
| Fn+8 (Sym+& on the Tab5 Keyboard) | Applications, the launcher (below). Ctrl+Alt+8 in the simulator. |
| Fn+9 (Sym+C on the Tab5 Keyboard) | Capture: write something down to deal with later, from any app (below). Ctrl+Alt+9 in the simulator. |
| Fn+0 (Sym+V on the Tab5 Keyboard) | Voice memo: starts recording, and the next press stops it, from any app (below); while a long recording runs, a bookmark. Ctrl+Alt+0 in the simulator. |
| Fn+- and Fn+= (Sym+R and Sym+T) | A long recording on and off (the slide switch planned for the device; below). Ctrl+Alt+[ and ] in the simulator. |
| Fn+1, Fn+2, Fn+3 | Notes, Terminal, Calc: the apps in the launcher's order. Ctrl+Alt+1, 2, 3 in the simulator. |
| Ctrl+Alt++, Ctrl+Alt+- | The display brighter, dimmer (`=` and `_` work too), in every app and question, after the HP 200LX's ON with + and -. Nine levels; the board keeps the level for the next start. The simulator leaves its window as it is. |
| Ctrl+Alt+Enter | Lock now, when Setup has a password (after the HP 200LX's ON+Enter); the password brings it back |

In every menu, list and question F10 (or Enter, or Y) is OK and F9 (or
Esc) is Cancel, as in the HP 200LX's dialog boxes. The function keys are
Memo's (HP 200LX Memo, compared in its Connectivity Pack); F6, Memo's
print field, follows a link. In a dialog, Tab and Shift+Tab move between
fields and buttons, Alt and an underlined letter goes to one (the letter
alone outside a field), and Japanese input works in its fields.

Links are `[[Note]]`, `[[folder/Note|shown text]]` and `[text](path.md)`.
A `[[Note]]` link finds the note by name anywhere in the vault; following a
link to a note that does not exist offers to create it, together with any
folders in the link that are missing (the question then reads `+Folder? Y/N`). Moving to another
note saves the current one first. Links that lead outside the vault, and web
links, are not followed. A link can name a heading, `[[Note#Heading]]`,
`[text](note.md#heading)` (the heading's text or its GitHub-style anchor),
or a block, `[[Note#^id]]` (the line ending in `^id`); following it goes
there, and `[[#Heading]]` goes to a heading of the same note, with Back
returning to the link. A heading that is not there shows `No heading` and
leaves the note at its top.

A list item or a quote that wraps goes on under its text, past its marks
(`- [ ] `, `> `), so the marks stand out at the left; not when the marks
would take half the row.

The editor starts where it was left: the last note, at the cursor, with
Japanese input on or off as it was. While a
note has unsaved changes, a recovery copy of it is written after each pause
in typing of 2 seconds (at the latest every 30 seconds), apart from the note
itself. After a crash, a reset or a power cut the editor opens that note
with the unsaved text back in place, still unsaved, and shows `Recovered`;
Ctrl+Z once goes back to the note as it was saved. Quitting without saving
throws the copy away. If the copy cannot be written, `Backup failed` shows.
The device keeps it in its flash partition (`session.txt`). The
simulator keeps one per vault in `~/.local/share/esp200`; `--session FILE`
names another file, and `--no-session` keeps none and starts at the note
given. A `--screenshot` run keeps none. A note given on the command line is
opened instead of the last one, unless there is unsaved text to bring back.
The app that was in front (the editor or the terminal) comes back too, kept
beside the session (`front.txt` on the device, `session-…-front.txt` in the
simulator), unless a note was given.

The clipboard is the editor's own and is not shared with the desktop.

### Text completion

Completion is on when an OpenRouter API key is set. Put it in
`~/.config/esp200/settings.env`, and make the file readable by you only
(`chmod 600`):

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

On the device, the same file also names the Wi-Fi network to join (the
simulator ignores these lines); `tools/device_settings.py` puts it on the
board:

```
E200_WIFI_SSID=my network
E200_WIFI_PASSWORD=...
```

Up to four networks can be given, in order of preference: add
`E200_WIFI_SSID_2` and `E200_WIFI_PASSWORD_2`, then `_3` and `_4`. The
board then scans and joins the first one in that order that is in range,
moving on to the next if a join fails. It stays on the network it joined
until the link is lost or Wi-Fi is switched off in short idle, even if a
preferred one comes into range. An iPhone's Personal Hotspot works as one
of them with Maximize Compatibility on (the board has 2.4 GHz only) and
the hotspot's page open on the phone, or once the board has joined it
before.

[settings.env.example](settings.env.example) lists every setting with its
default; copy it as a start.

`OPENROUTER_API_KEY` in the environment takes precedence over the file.
`--config FILE` reads another file and `--no-config` reads none. Use a key
made for this purpose, with a spending limit.

When you stop typing for a moment with the cursor at the end of a line, the
text before the cursor (the last 3,000 bytes at most) is sent to OpenRouter
and the suggested continuation appears after the cursor, dimmed (underlined
with the 12-dot font). It is not part of the note until you accept it. Tab
accepts all of it, Ctrl+Right the next word, and typing the same characters
keeps the rest; Esc or any other key dismisses it. Options, Text
completion in the menus turns it off and on. Nothing is sent while it is off, while there is no key, or for
keys that only move the cursor.

The start of the notes the text before the cursor links to goes with the
request, as background for the model: up to three of them, the links
nearest the cursor first, 800 bytes of each and 2,400 in all, so that
names and facts in them can be used. `E200_COMPLETE_LINKS=off` sends the
note alone.

| Setting | Meaning | Default |
|---|---|---|
| `OPENROUTER_API_KEY` | The API key. Without it completion is off. | none |
| `E200_MODEL` | Model name, as OpenRouter lists it | `openai/gpt-6-luna` |
| `E200_COMPLETE` | `on` or `off` | `on` |
| `E200_COMPLETE_DELAY_MS` | Pause in typing before a suggestion is asked for | `400` |
| `E200_COMPLETE_LINKS` | `on` or `off`: the start of linked notes goes with each request | `on` |
| `E200_WRAP_COLUMN` | The editor's right margin: lines wrap at this many cells, or at the window's width if that is less (Format, Margins in the menus changes it until the next start). 0 is the window's width | `0` |
| `E200_REASONING` | Reasoning effort asked of the model; `off` leaves the field out of the request | `none` |
| `E200_FX_URL` | Where Currency conversions fetch their rates: a file of the European Central Bank's daily reference rates' form. `off` for none. | The ECB's `eurofxref-daily.xml` |
| `E200_API_URL` | Chat completions endpoint. An `http://` URL sends the key unencrypted, so use one only on a network you trust. | OpenRouter |
| `E200_WIFI_SSID` | Device only: the 2.4 GHz Wi-Fi network to join, 1 to 32 bytes. Without it the device stays offline. | none |
| `E200_WIFI_PASSWORD` | Device only: its password, 8 to 63 characters (or the key as 64 hex digits); empty for an open network | empty |
| `E200_WIFI_SSID_2` … `_4`, `E200_WIFI_PASSWORD_2` … `_4` | Device only: more networks, tried after the first in this order (see above) | none |
| `E200_TZ` | Time zone for the launcher's clock, as POSIX's `TZ` (such as `JST-9` or `CET-1CEST,M3.5.0,M10.5.0/3`). The device sets its clock from the network (NTP) once Wi-Fi is up, and from its real-time clock at start-up before that (the CoreS3-SE's BM8563, kept in UTC). Captures carry it. | the simulator: the desktop's; the device: UTC |
| `E200_HUB_URL` | The Hub that takes captures (`server/hub`), as `http://host:port`; plain http is meant for inside the tailnet. Without it captures wait on the card. | none |
| `E200_HUB_KEY` | The device's key for the Hub (`esp200_hub.py add-key`) | none |
| `E200_DEVICE` | The device's name in what it captures | `E200_TAILNET_NAME` |
| `E200_KEYBOARD` | Device only: the layout of a keyboard (I2C or Bluetooth), `us` or `jis` | `us` |
| `E200_KEYBOARD_SOURCE` | Device only: the keyboards to start, `any` (every source in the build), `i2c`, `ble` or `none` (the serial console works with each) | the build's, normally `any` |
| `E200_TAILNET` | Device only (the CoreS3-SE): join the tailnet (`on` or `off`; see below) | `off` |
| `E200_TAILNET_AUTH_KEY` | Its auth key, needed only to join the first time; without it the board logs a login URL | none |
| `E200_TAILNET_NAME` | The device's name on the tailnet (letters, digits and hyphens) | `esp200` |
| `E200_TAILNET_TEST` | A test service as `host:port`, fetched every `E200_TAILNET_TEST_EVERY` seconds with the times logged | none |
| `E200_TAILNET_TEST_EVERY` | Seconds between those fetches, 1 to 3600 | `10` |
| `E200_TAILNET_TEST_RELAY` | `on`: the device uses Tailscale's relay only, never a direct path, for checking the relayed path | `off` |

In a key script for `--screenshot`, the word `Wait` waits for a suggestion
to arrive, so `--keys '"Dear Tom," Wait'` captures the ghost text. This
makes a real request with your key.

### Applications

The launcher follows the HP 200LX's Application Manager (its Icons View):
the apps as icons with their names, the date and time in the status bar,
and below the icons the network (`Wi-Fi -62 dBm  Tailnet up`, or `Wi-Fi
...`, `lost`, `off`), then the free memory (as `102K free / 323K`, the
device's internal RAM) and the battery (`Battery 85%`, or `Charging 85%`).
The simulator shows no memory or battery. The clock, in Setup's date and
time formats (the year in two digits when the whole date would cut the
title short), shows `--:--` until the device has set it from the network
or by hand in Setup; `E200_TZ` gives the time zone. The owner's name and
contact from Setup show above the network's line when the icons leave room
for them, as the 200LX's Topcard did.

It opens with Fn+8 on the keyboard (the 200LX's `&...` key; Sym+& on the
Tab5 Keyboard, F20 on any other, Ctrl+Alt+8 in the simulator), from any
app, and Fn+8 there goes back to the app used last. Fn+1 to Fn+7 (F13 to
F19) open the apps in the launcher's order without it: Fn+1 Notes, Fn+2
Terminal, Fn+3 Calc, Fn+4 Filer. Setup has no Fn key (Fn+5 stays the
conversation with Hermes): open it with S in the launcher.

| Keys | Action |
|---|---|
| Arrows, Home, End | Choose an app |
| Enter or F5 | Open it |
| A letter | Open the app whose name starts with it (the underlined letter) |
| F6 | Close it: the editor asks about unsaved changes and the terminal about its session first |
| Esc or F9 | Back to the app used last |
| F1 | Help |
| Alt alone or Menu | The Application Manager's menus: Application (Open, Close, Exit), Quit (back to the app used last), Help |

Apps stay open while another is in front, as on the 200LX: a terminal
session goes on behind the editor. Ctrl+Q in the editor closes it and shows the
launcher; opening a closed app starts it afresh (the editor at its note,
the terminal at its connect screen). The app in front when the device
stops, restarts or goes to deep standby is the one it comes back to.

### SSH terminal

Open the terminal from Applications (Fn+2, or T in the launcher), or
with Ctrl+F10 from the editor. Type
`user@host`, `user@host:port` or an alias (see below), or pick an alias
with Up and Down, and press Enter (F10); F9 or Esc goes back. A host seen for the first time shows its key's SHA-256
fingerprint and asks whether to trust it (Y or F10, N or F9); a trusted key is kept, and a host
whose key has changed is refused. The login uses the key file named by
`E200_SSH_KEY` if the server takes it (its passphrase is asked for if it
has one), and otherwise asks for a password. Nothing typed for a password
or passphrase is shown, and it is wiped from memory once used.

While the shell runs, every key goes to the remote program, the function
keys too, so the device's own commands move to Ctrl and the screen has no
key bar:

| Keys | Action |
|---|---|
| Ctrl+F1 | Help (F1 alone before connecting), at its page for a session; keys as in the editor's help, and Ctrl+F1 closes it too. While it shows, no key goes to the remote program; the session goes on underneath. |
| Alt alone or Menu | The menus, over the session too: Session (End Session), View (Font Size), Quit, Help. No terminal sends Alt alone, so the remote program loses nothing; Alt with a key still goes to it, as Meta. |
| Ctrl+F3 | Change the font size; the remote side is told the new size |
| Ctrl+F8 | End the session |
| Ctrl+F10 | The app used last, usually the editor. The session goes on. |
| Ctrl+Alt++, Ctrl+Alt+- | The display brighter, dimmer, as in the editor; not sent to the remote program |
| Ctrl+Space | Japanese input on or off (so does the Kana key). Settled text is sent as if typed. Ctrl+\ goes to the remote program, and Ctrl+@ sends the NUL that Ctrl+Space would. |
| Shift+PgUp, Shift+PgDn | Scroll back through older lines |
| Fn+8, Fn+1 to Fn+7 | Applications and the apps, as everywhere |

Every other key goes to the remote program: F1-F10 alone, Esc, Ctrl+\
and Ctrl and Alt chords (also while Japanese input is on, as long as
nothing is being composed). A keyboard's F13-F20 are taken as Fn+1 to Fn+8.

When the session is over its last screen stays; Enter or F10 connects
again, and Esc or F9 goes back to the editor.

Closing the terminal (F6 in the launcher), or the simulator's window, asks
`End session?` while a session is there: Y or F10 ends it, N, Esc or F9
keeps it and stays in the terminal. Closing the window asks each open app
in turn, the editor about unsaved changes first.

| Setting | Meaning | Default |
|---|---|---|
| `E200_SSH_HOST` | `user@host[:port]` offered first | none |
| `E200_SSH_KEY` | Private key file to log in with (OpenSSH or PEM format) | none |

**Aliases.** `~/.config/esp200/ssh_config` (or `--ssh-config FILE`) gives
hosts short names, in the form of OpenSSH's `~/.ssh/config`, so entries
can be copied from there:

```
Host home
    HostName 192.0.2.10
    User me
    IdentityFile ~/.config/esp200/id_ecdsa

Host work
    HostName work.example.org
    User alice
    Port 2222
```

Only `Host`, `HostName`, `User`, `Port` and `IdentityFile` are read.
Settings before the first `Host`, or under `Host *`, apply to every host.
A host that needs `ProxyJump` or `ProxyCommand` is refused. What you type
wins over the file: `bob@work` logs in as bob.

**A key for the device.** Make a key for the device alone, keep it outside
the vault, and give each server its public half. The board's libssh2 runs
on mbedTLS, which has no Ed25519, so make an ECDSA key (or an RSA key in
PEM format); the simulator takes the same key:

```sh
ssh-keygen -t ecdsa -b 256 -f ~/.config/esp200/id_ecdsa -C esp200
ssh-copy-id -i ~/.config/esp200/id_ecdsa.pub me@server
```

Then name it with `IdentityFile` in the alias file, or for every host with
`E200_SSH_KEY=/home/me/.config/esp200/id_ecdsa` in `settings.env`, and copy
it to the board with `tools/device_settings.py` (above), which sends the
`.pub` file too. The board needs that file, as it cannot work out the
public key from a key in OpenSSH's format. A key with a passphrase is
asked for it on each connection. On the board, unlocking the key takes
some 5 s (OpenSSH's default of 16 bcrypt rounds or more; `ssh-keygen -a`
sets fewer, which also makes a stolen key file easier to break). If the
device is lost, take its public key out of each server's
`~/.ssh/authorized_keys`.

On the board, Enter on the connect screen also wakes Wi-Fi if idle had
turned it off, so the connection is tried again for up to 30 s while
Wi-Fi and the tailnet come back.

Trusted host keys are kept in `~/.local/share/esp200/known_hosts`, one
`host:port type SHA256:fingerprint` line each, apart from OpenSSH's own
file. `--known-hosts FILE` names another. To accept a changed key, take the
host's line out of the file. A `--screenshot` run never connects.

### Calculator

Calc (Fn+3, or C in the launcher) follows the HP 200LX's Calculator in its
RPN mode. Numbers are decimal, kept to 12 significant digits as on HP's
financial calculators, with exponents to ±99 as on the 200LX, so
0.1 + 0.2 is 0.3, and each result is rounded once, half away from zero
(1/3 × 3 is 0.999999999999, as on HP's decimal calculators).

All ten of HP Calc's applications are built, chosen from Applications
in the menus or with their shortcuts: Arithmetic (Ctrl+A), Math
Functions (Ctrl+M), Business Percentages (Ctrl+B), Time Value of Money
(Ctrl+T), Date Arithmetic (Ctrl+D), the Solver (Ctrl+S), Cash Flows
(Ctrl+F), List Stat (Ctrl+L), Conversions (Ctrl+O) and Custom (Ctrl+U),
the last five below. The status row names the one in front. All have
the calc line at the bottom, showing X or the number being typed.
Arithmetic and Math show the stack's T, Z and Y above it, and Arithmetic
the registers R0 to R9 where the screen has room (on the CoreS3-SE's
320×240, with Show Stack off in Calculator Modes they show in its place); the others show their
values, with HP Calc's long labels and dotted leaders on a wide screen. The stack lifts as on HP's RPN calculators: a number typed after
an operation pushes the stack, one typed after Enter or a cleared X
replaces X.

| Keys | Action |
|---|---|
| 0-9, `.`, `e` | Type a number (up to 12 digits); `e` starts the exponent (up to 2 digits) |
| Enter or `=` | Enter: X is copied to Y |
| `+` `-` `*` `/` | Y with X; the stack drops, T stays |
| `%` | X% of Y, with Y kept (so `+` then adds the percentage) |
| `^` | Y to the power X |
| Z, X, L | Square root, 1/X, change sign (of the exponent while one is typed), the functions printed under these keys on the 200LX |
| C, V, B | X and Y swapped, the stack rolled down, Last X |
| N, then 0-9 | STO: X into a register. `+`, `-`, `*` or `/` before the digit does that to the register with X. |
| M, then 0-9 | RCL: a register into X |
| Backspace | Take back the last character typed, or clear X |
| Del | Clear X |
| F1 | Help: topics on the keys, the stack, the registers and the format |
| Alt alone or Menu | HP Calc's menus: File (Exit), Clear (Data, Stack, Registers, Calc Line), Applications (all ten), Options (Number Format, Calculator Modes, Startup Application, Custom Application, Update Currency Rates), Quit, Help. Clear, Data clears the values of Business%, TVM's case, the dates or the equation in Solve Calc, and (after a box asking) Cash Flows' or List Stat's list. Number Format is HP Calc's dialog: Fixed Point, Scientific, Engineering or All, and the digits, 0-11 (two to start, as on the 200LX; Fixed shows at most 12 digits, and a number too small for its places with as many as its first digit needs, 0.001 in Fix 2). Calculator Modes chooses the angle mode (Degrees, Radians, Grads) and whether the stack and the registers show. |
| Ctrl+A, M, B, T, D, S, F, L, O, U | Arithmetic, Math Functions, Business%, TVM, Date Arithmetic, the Solver, Cash Flows, List Stat, Conversions, Custom |
| F2 | TVM (in Arithmetic) |
| F3 | Cash Flows (in Arithmetic) |
| F4 | Business% (in Arithmetic) |
| F5 | The Solver (in Arithmetic) |
| F6 | % |
| F7, F8, F9, F10 | →M, RM, M+, M-: register 0, as in the 200LX's Arithmetic app |
| Ctrl+Q | Close |

Arithmetic's F2-F5 are HP Calc's: TVM, Cash Flows, Business%, the
Solver. The stack and the registers are cleared from the Clear menu.

In Math, F2-F9 are the functions of the page shown and F10 (More) goes
to the next of four pages, as in HP Calc; the letter keys, `^` and F1 stay
as in Arithmetic:

| Page | F2-F9 |
|---|---|
| 1 | RND (X rounded as shown), IP, FP, ABS, LN, E^X, LOG, 10^X |
| 2 | PI, SIN, COS, TAN, ASIN, ACOS, ATAN (in the angle mode) |
| 3 | →DEG, →RAD, →HR (H.MMSS to hours), →HMS, and the values XCOORD, YCOORD, RADIUS, ANGLE |
| 4 | the values X, Y, Cx,y, Px,y, then N!, Seed, RAN# |

The values of pages 3 and 4 show above the stack. A value's key stores X
when X was just typed or worked out; otherwise it works the value out and
brings it into X as RCL does: XCOORD or YCOORD (both) from RADIUS and
ANGLE, RADIUS or ANGLE (both) from XCOORD and YCOORD. X and Y always store,
Cx,y and Px,y (combinations and permutations of X things taken Y at a
time) always work out. The calc line shows the value (`RADIUS = 5.00`)
until the next key. RAD or GRAD on the rule shows the angle mode in Math
(degrees show nothing, as on the 200LX).

In Business%, TVM and Date Arithmetic each value has a function key, and
the same rule holds: a number typed (or just worked out) is stored, and
the key alone works the value out from the others and brings it into X.

| Application | F2-F10 |
|---|---|
| Business% page 1 | OLD, NEW, %CHG (percent change); TOTAL, PART, %TOTAL (percent of total); More |
| Business% page 2 | COST, PRICE, MARKUP (a percent of cost), MARGIN (of price; storing either sets the other); More |
| TVM | Amort, Iconv, B/E (Begin or End), P/YR (1-999), N (Shift+N: X years), I%YR, PV, PMT, FV. Right or Left: the other of two cases |
| Amortization (F2 in TVM) | Go (a group of P/YR payments, or of X; Shift+Go: X groups), Adjust, I%YR', PMT' (alone: the payment that pays off the balance), BAL, INT, ACCUM, PRIN. Amounts are rounded as shown, as on the 200LX. Esc: TVM |
| Adjust (F3 in Amortization) | N', I%YR', BAL, PMT', FV' as a TVM problem of their own. Esc: Amortization |
| Iconv (F3 in TVM) | P/YR (keeps the effective rate), I%YR, EFF%, I%PER, CONT, 360/5; storing any sets the others. Esc: TVM |
| Date Arithmetic | DATE1, DATE2, DDAYS (days between), 360/YR, 365/YR, TODAY |

Money received is positive and paid out negative, as on HP's financial
calculators; `No solution` says no I%YR (or N) balances the others. Dates
are YYYY.MMDD (1996.0704), HP's year-month-day format, while Setup's date
format puts the year first (the default). As in HP Calc, a format with the
day first makes them DD.MMYYYY (4.071996) and one with the month first
MM.DDYYYY (7.041996), shown with six places; the Solver's DATE, DDAYS and
CDATE follow too, and dates Calc kept from before a change of format come
back in the new order. The calc line names the day in Setup's format
(`DATE1 = Thu 1996-07-04`). Date Arithmetic starts at today's date.

The Solver keeps equations and solves each for any of its variables, as
HP Calc's does (User's Guide, chapter 19). Its catalog lists them with
their optional names; the equations are kept in `calc/equations.txt` in
the vault, one a line, a name before a `|` when there is one
(`Carpet | PPSY*L*W/9=COST`), so Notes can edit them too.

| Screen | Keys |
|---|---|
| Solve Catalog | Up, Down: a row. Left, Right: the name or the equation field. Typing: a new equation, or a name (Enter keeps it). F2 Insert (a blank row), F3 Delete (the name, a blank row, or in a box the equation, its variables or both), F4 Find, F6 Edit, F9 Calc or Enter, F10 Plot |
| Solve Editor | The equation's characters. F2-F7: Math, Trig, Conv, Prob, Fin, Other, keys that put in a function with its parentheses and commas (Esc back); F8 NUM→ (the calc line's number in full), F9 Cancel, F10 OK, Esc (Save changes? if it changed) |
| Solve Calc | F2-F10: the variables, F10 More past nine. A number and the key stores it; the key alone solves for it. Up, Down: highlight a variable (a number typed is stored as the highlight leaves it), Space: solve for it. Esc: the catalog |
| Plot conditions | F3 Auto (Y scaled to the curve, then the graph), F4 Draw, F5-F8 XMIN, XMAX, YMIN, YMAX, F9 XVAR (round the variables), F10 RES (1-999); a number and the key stores it. Clear, Data: -5 to 5, -3 to 3, RES 112. Esc: the catalog |
| Graph | Arrows: the cursor by a jump (Shift: a pixel; Ctrl: the graph by a quarter). F2 Z-Box (a mark, then the box; Shift: across, Y scaled), F3 Z-In, F4 Z-Out (by 5 about the cursor; Shift: across, Y scaled), F5 Center, F6 (X,Y) (coordinates, then trace, then neither), F8 Auto, F9 or Space Solve (a root near the cursor, or between the mark and it), X Enter or Enter (X to the calc line), Y Enter (Y). Esc: the conditions |

Equations use numbers, variables (up to 15 characters, case kept),
`+ - * / ^`, parentheses, one `=` (none means `= 0`), comments between two
`!`, and the 200LX's functions but for 1-2-3's: Math, Trig, Conv and
Prob's, IF with comparisons and NOT, AND, OR, XOR (`=` compares inside
parentheses), S(var), L, G and SIGMA, the TVM functions and SPFV, SPPV,
USFV, USPV, DATE, DDAYS, CDATE and CTIME, and FLOW, #T, SIZEC, ITEM and
SIZES on Cash Flows' and List Stat's lists by the name of their files
(`FLOW(cashflow, 1)`). A name followed by `(` is a function, otherwise a
variable. F9 Calc checks
the equation and, if it breaks the rules, opens the editor at the fault
with `Invalid equation`. Variables of the same name share one value across
the equations, as on the 200LX.

An unknown that appears once is solved directly, by undoing the
operations around it; otherwise the Solver searches, showing its two last
guesses with the sign of Left − Right, and any key stops it (`Interrupted`;
the key again goes on). A number stored and the key again is a guess; two
numbers stored in turn, then the key, search between them. As on the
200LX there are four outcomes: an answer; an answer with Left and Right
shown, when it only brings them closest (or when solving again changes
nothing); `Try again. Bad guesses`; and `Solution not found`.

Plot draws the equation against its plot variable, as HP Calc's Function
Plotting does: `Y=f(X)` plots f(X), any other equation its left side less
its right, RES + 1 points joined by lines, with ticks, labels and dotted
lines at 0. The coordinates, the trace and a root found show on the
graph's top row.

Cash Flows and List Stat keep a list each, after HP Calc's (User's
Guide, chapters 15 and 17): a number typed and Enter stores it in the
highlighted cell and moves on, and the arrows move (storing a number
being typed). The lists are files in the vault, `calc/cashflow.txt` (a
flow and its count a line) and `calc/stat.txt` (X, or X and Y, a line),
so Notes can edit them too; Clear, Data empties one after asking.

| Screen | Keys |
|---|---|
| Cash Flows | The initial flow, then flows with their counts (1 unless one is stored; Right for the count). F2 Insert, F3 Delete, F4 IRR%/YR, F5 NPV, F6 NUS, F7 NFV, F8 I%YR, F9 P/YR (a number and the key stores them), F10 Plot (NPV against I%YR). Clear, Data also sets P/YR to 12 |
| List Stat | X, or X and Y with 2-Var (Enter goes across, then down). F2 Insert, F3 Delete, F4 1-Var or 2-Var, F5 SwapVar, F6 Sort (by the highlighted column, pairs kept), F7 SUM, F8 Frcast (two columns), F9 Stats. A Sum row shows at the foot |
| Stats | F2-F6 MEAN, STDEV, MIN, MEDIAN, MAX of the highlighted column, with two columns F7 W.MEAN and F8 G.STDEV (X weighted by Y); F9 Sample or Popul for the deviations; F10 or Esc: the list |
| Forecast | F2 XVALUE, F3 YVALUE (a number and the key stores it; the key alone works it out from the other through the curve), F4 CORR, F5 SLOPE, F6 INTRCPT, F7 Model (Linear, Log, Exp, Power), F8 Sums, F9 Plot (the data and the curve; Auto fits both ranges to the data), F10 or Esc: the list |
| Sums | Sum X, Sum Y, Sum XY, Sum X², Sum Y²; F10 or Esc: Forecast |

The plots share the Solver's plot conditions and graph, as in HP Calc;
Solve on Cash Flows' graph finds the IRR. A list too short for what is
asked says `Insufficient data`, as on the 200LX.

Conversions (Ctrl+O) opens HP Calc's Select Conversion box: Currency,
Length, Area, Volume, Mass or Temperature, with the 200LX's units and
labels (two pages of eight for length, area and volume; F10 More). A
number and a unit's key converts it to every unit on the screen; RCL and
a unit's key brings that unit's value into X; Esc goes back to the box.
Each unit is an exact fraction of the SI unit (the US survey foot
1200/3937 m, the international acre, US liquid gallons and the US
bushel), and each conversion is correctly rounded to 12 digits
(`tools/dec_check.py conv`). Currency has HP Calc's 21 places with its
sixteen currencies and their rates of 1993 to start: F2 Edit shows the
rates (Up and Down, a number and Enter, F2 Name), and a rate of 0 leaves
a currency out (`Currency rate can't equal 0`).

Currency rates come from the net too: Options, Update Currency Rates
fetches the European Central Bank's daily reference rates (or the file at
`E200_FX_URL`), and Currency fetches them by itself when it is in front,
the device is online and the rates are more than a day old (at most once
in ten minutes). Each currency has an ISO code (F2 Name sets it; HP
Calc's euro-area currencies follow the euro by their fixed rates); its
rate becomes the fetched one against the first currency, unless it was
typed (`Rate*` on the Edit screen; Del there puts the fetched rate
back). The line above the currencies says the rates' day (`ECB rates of
2026-11-27`, or `Rates as typed`). A failed or garbled fetch changes
nothing and says why in a box. The request carries nothing but a
generic User-Agent.

Custom (Ctrl+U) is a screen like Arithmetic's whose F1-F10 do what
Options, Custom Application sets: HP Calc's Set Custom Keys box, a field
a key (F1 is Help to start), each an application, a kind of conversion,
an M register key or a Math function from HP Calc's list in its order.
Tab and the arrows choose a key, Up and Down go through the list, a
letter goes to the next entry starting with it, F3 clears, F10 keeps them
and starts Custom. Options, Startup Application chooses where the
calculator opens (the last screen to start, or any application); Esc,
when it has nothing else to do, goes back there, as on the 200LX.

Esc, Backspace or F9 cancels a STO, RCL or clear that waits for
its next key. A STO to a register the screen does not show shows it on
the calc line (`R7 = 42.00`) until the next key. As on the 200LX,
an operation with no result (division by zero, the root or logarithm of a
negative number, tan 90° and so on) changes nothing and brings up an
Error Message box with HP Calc's words, which Enter, Esc or F10 (OK) closes and
other keys leave open; a result too large keeps the largest number of its
sign and brings up an Information Message box saying `Overflow`, which
any key closes before doing its work. A result too small is zero,
without a message.

The stack, the registers, the format, the angle mode, every
application's values (both TVM cases, the Solver's variables, Cash Flows'
P/YR and I%YR, List Stat's columns, model and forecasts, each
conversion's value and the currencies' names and rates, Custom's keys
and the Startup Application) and pages,
and the application in front are kept after each pause of
2 seconds, at deep standby and on closing: in `calc.txt` in the device's
flash, and beside the session file in the simulator
(`session-…-calc.txt`). A `--screenshot` run starts empty and keeps
nothing but the Solver's equations and the lists, which are files of the
vault.

### Filer

Filer (Fn+4, or F in the launcher) is the file manager, after the HP
200LX's Filer and the Connectivity Pack's. It works on the files of the
card (the folder given with `--root` in the simulator), never above it;
the device's settings and keys, kept in its flash, are not on the card
and never shown. One window at a time can show a server over SSH (F10
Connect, below).

It has two windows, each on a directory of its own. Where the screen has
76 columns or more they are side by side and F7 shows one alone; on a
narrower screen (the CoreS3-SE) F7 shows the other window in its place.
A window lists `..` (View Up) below the top, then directories, then
files, with the size or `<DIR>`, and the date and time where they fit.
The row at the foot counts what is listed, or what is tagged, and the
room left on the card. Names starting with a dot are hidden unless View,
Hidden Files is ticked.

| Keys | Action |
|---|---|
| Arrows, PgUp, PgDn, Home, End | Choose |
| Enter | Open: a directory; a note (`.md`) in Notes; another file in File View |
| Esc or Backspace | Up one directory |
| Space | Tag or untag, then down one |
| Letters | The next name that starts with what was typed |
| Left, Right, Tab | The other window |
| Del | Delete the tagged entries or the chosen one, after a question (a directory with all it holds) |
| F1 | Help |
| F2, F3 | Copy, Move: to the other window's directory, or a place (`/notes`, `../old`) or, for one entry, a new name typed in the box |
| F4 | Filter: the files shown, as `*.md` or `*.md;*.txt` |
| F5 | Goto: a directory, or a file's directory with the file chosen |
| F6 | Remote: this window to the server (connecting first if need be); Local in the window on the server, back to the card |
| F7 | Two windows or one; on a narrow screen, the other window |
| F8 | File View: the file as text, wrapped to the screen (Up, Down, PgUp, PgDn, Home, End; F8 or Esc back), the first megabyte. In the Directory Tree: Sync, and Unsync |
| F9 | Directory Tree, and File List again |
| F10 | Connect to a server, and Disconnect |
| Alt alone or Menu | Filer's menus: File (Copy, Move, Delete, Rename, Backup, Create Dir, Exit), View (Full Screen, Split Screen, File List, Directory Tree, Sync, Unsync, File View, Hidden Files, Local, Remote), Options (Filter, Sort, Goto, Text Search, Tag All, Untag All), Comms (Connect, Disconnect), Quit, Help |
| Ctrl+Q | Close |

Copy and Move show how far they have got in a box; Esc stops them. A
directory typed that does not exist is offered to be made; a file
already at the target is asked about (Yes, No, All, Cancel). Each file
is written under a temporary name and put in place only when complete,
with the original's date, so a cancel, a full card or a power cut leaves
the old file or none, never part of one. Move renames where it can, and
otherwise copies and then removes what was copied. Before writing, the
bytes to copy are compared with the room left.

The Directory Tree (F9) shows the window's directories three levels
deep, `...` after one with more below; Enter goes into a directory and
the tree starts from there. Sync (F8 in the tree) makes the other window
list the directory chosen in the tree, following the choice as it moves.

Backup (File, Backup) copies everything the window's directory holds
into another directory, made if it is not there: all directories and
files, or the files alone; with Modified files only, a file whose copy
there has the same size and is not older is left alone; with Overwrite
existing files, files there are replaced without asking. Nothing is
removed from the target.

Text Search (Options, Text Search) lists the files of the window's
directory that have a text, letter case aside (In Files narrows them, as
`*.md`); F8 views one, and Enter closes the list with it chosen.
Directories below are not searched, as in the 200LX's Filer.

Connect (F10) lists the hosts of the SSH alias file, as the terminal's
connect screen does; Up and Down choose one, or type `user@host[:port]`,
and Enter connects. A new host's key is shown in a box to be trusted,
and a password or the key's passphrase is asked for in another (typed as
stars). When the terminal is already connected to the same user, host
and port, Filer joins that connection and nothing is asked. The window
then shows your home directory on the server: the host's name before the
path (`box:/home/me`), `Remote` at the right, `<LINK>` for a link to a
directory, and the status row says Connecting, Reading or Connected.
Enter, Esc and Goto move about the server as on the card; each directory
is read in the background and shown once it has come. F6 takes the
window back to the card and, again, to where it was on the server; only
one window shows the server. F10 Disconnect, or a connection that
breaks, brings the window back to the card with a message.

Copy (F2), Move (F3), Delete, Rename, Create Dir and Backup work on the
server as on the card, and Copy and Move go between the card and the
server both ways, directories included. With a window on the server,
the place typed for Copy, Move or Backup is on the other window's side,
from its directory; on the server it must be there already, except for
Backup, which makes it. Files arrive under a temporary name and take
their place only when complete, with the original's date, on both
sides; a cancel or a connection that breaks leaves the old file or none.
A temporary file left on the server by a broken connection is removed
when Filer next lists its directory. Links on the server are never
copied, and Delete removes the link itself, not what it points to.

Enter on a note (`.md`) on the server opens it in Notes as if it were
edited there. It is copied to the card first, under
`.esp200/remote/HOST/` (the server's path below that), and each save is
sent back. Notes shows its name as `host:/path`, with ↑ before it while
a save waits to be sent; Filer marks such a note `^` in the window on
the server. A save made while not connected stays on the card and goes
at the next Connect to that host, even after a restart. Before sending,
the server's note is compared with what was opened: if it changed (or
was removed) there, it is left alone and the changes go beside it as
`NAME (conflict 2026-11-27 2105).md`, with `!` before the note's name in
Notes and "Conflict copy" in its info field; later saves go to that same
file. Opening the note from the server again takes the server's version
(unless the card's copy has changes not yet sent, which it keeps).

Text Search and File View say "Not on the server yet" on the server, and
there is no Japanese input in Filer's boxes yet.

### Japanese input

Ctrl+Space or Ctrl+\ switches Japanese input on and off. The
Hankaku/Zenkaku key and `Kana` in a key script do the same. A desktop
input method usually takes Ctrl+Space first, so in the simulator use
Ctrl+\. While it is on, `あ`
shows beside the line number. Leave the host's own input method off while
typing into the simulator.

Type romaji and it becomes kana, underlined at the cursor. It is not part of
the note until you accept it.

| Keys | While typing kana | After Space (converting) |
|---|---|---|
| Space | Convert into phrases | Next candidate for the phrase in focus; the list opens |
| Down, Up, Shift+Space | | Next and previous candidate |
| 1 to 9 | (typed into the text) | Pick from the row of candidates showing |
| PgDn, PgUp | | Next and previous row of candidates |
| Left, Right | | Move the focus to another phrase |
| Shift+Left, Shift+Right | | Make the phrase shorter or longer; what follows is converted again |
| Tab | | Take the sentence offered by the LLM, when one is showing |
| Enter | Accept the kana as it is | Accept everything as shown |
| F6, F7 | Accept as hiragana, as katakana | Show the phrase as hiragana, as katakana |
| Esc | Drop the kana | Back to the kana |
| Backspace | Delete one kana | Back to the kana |
| Other letters | | Accept everything and start the next text |

- Romaji follows the usual rules: `nn` or `n'` for ん (a single `n` is enough
  before a consonant or at the end), a doubled consonant for っ, `x` or `l`
  before a kana for its small form (`xtu` is っ).
- `-` `,` `.` `[` `]` `/` `~` `!` `?` give ー 、 。 「 」 ・ 〜 ！ ？. Digits,
  capitals and other signs are typed as they are, and so is a space when
  nothing is being composed. For half-width signs, switch Japanese input off.
- Ctrl chords (such as Ctrl+S) accept the text being composed and then act
  as usual. Other keys do nothing until the text is accepted or dropped.
- A candidate you pick comes first the next time, for that phrase and for
  the same word in other phrases. So does katakana chosen with F7. The
  choices are saved when the note is saved and when the editor closes.
- The same input works in the new-note and quick-switcher fields.
- No completion is asked for while kana is waiting to be converted.

When completion is set up and on (Options in the menus), Space also sends the kana, with the
last 1,000 bytes of the note before the cursor, to the same model. About a
second later its version of the whole sentence appears on the row below,
after `Tab`, if it differs from what is showing. Tab puts it in place of
the phrases, which can then be changed as usual; Enter accepts it. Phrases
taken this way that differ from the device's own are remembered like a
chosen candidate. The offer is only shown when the model's readings give
back exactly the kana you typed. Nothing is sent while completion is off,
when the network is down, or for 30 seconds after a failed request, and
moving between candidates sends nothing more. In a key script, `Wait` after
the Space waits for the offer (a real request).

The simulator looks for the dictionary at `~/.local/share/esp200/dict.bin`
and then at `build/dict.bin`; `--dict FILE` names another and `--no-dict`
uses none. Chosen conversions are kept in
`~/.local/share/esp200/learn.tsv`; `--learn FILE` names another file and
`--no-learn` keeps them only until the simulator exits. A `--screenshot` run
keeps none unless `--learn` is given.

`tools/mkdict.py --max-cost N` makes a smaller dictionary by leaving out
rare words (`--max-cost 7000` gives 16 MB).

### Capture

Fn+9 (Sym+C on the Tab5 Keyboard, F21 on any other keyboard, Ctrl+Alt+9
in the simulator) opens the capture box over whatever app is in front:
write something down without choosing a note, a folder or a name. The
first row shows where it was made (`Notes: ideas.md:12`). Typing is as in a
note, Japanese input included. Fn+9 again, F10 or Ctrl+Enter keeps it and
goes back to the app; Esc or F9 goes back too, and asks first whether to
throw away text already typed.

Each capture is a small JSON file in the card's hidden folder
`.esp200/captures/pending`, with the time the box opened, the app and the
note and line it was made over. Saving never needs the network. When Wi-Fi
is up and `E200_HUB_URL` is set, captures are sent to the Hub in the
background, oldest first, and moved to `.esp200/captures/sent` once the Hub
has stored them (the newest 200 are kept there). The capture box's status
shows how many wait, or why the last send failed (`Hub: no connection`),
and failed sends are tried again with a growing pause. Text left in an
open box is kept in `.esp200/captures/draft.txt` after a pause in typing,
and the next Fn+9 after a restart finds it there.

Fn+0 (Sym+V on the Tab5 Keyboard, F22 on any other keyboard, Ctrl+Alt+0
in the simulator, which records from the desktop's default microphone)
records a voice memo over whatever app is in front, which stays in front;
press it again to stop. A badge in the top right corner shows `● 0:12`
and a level meter of five blocks (12 dB each) meanwhile, and `Memo 0:12
saved` after. The memo button planned for the device sends the key when
pressed and again when let go, so a memo lasts while it is held. A memo
is at most 5 minutes, 16 kHz mono WAV (`ID.wav` beside its capture in
`.esp200/captures`), and is sent like a text capture, its audio first; it
has no text until the Hub transcribes it (step 20g). A memo cut short by a
power cut keeps what reached the card, up to the last 2 seconds, and is
finished and queued at the next start. The CoreS3-SE records from its two
microphones (the ES7210); the Waveshare board has none.

Fn+- (Sym+R on the Tab5 Keyboard, F23 on any other keyboard, Ctrl+Alt+[
in the simulator) starts a long recording, for a meeting or a
conversation, over whatever app is in front, and Fn+= (Sym+T, F24,
Ctrl+Alt+]) stops it: the two positions of the slide switch planned for
the device. Start a recording only once everyone present has agreed to
it. While it runs the badge shows `● REC 0:12:34`, the bookmarks and the
level, and the memo key sets a bookmark (`◆ Bookmark 3`) instead of
recording a memo: a moment to come back to. It is Ogg Opus at 16 kbit/s
(about 7 MB an hour) in files of ten minutes, up to 12 hours; a power cut
loses at most the last page (about a second), and the recording is
finished at the next start. It goes to the Hub like a memo, which passes
it on to the meeting service for transcription with speakers when that is
set up, and then to the agent with its bookmarks. While it records the
device stays at full speed and out of standby, which costs battery.

In a note, Ctrl+D dictates: it records as a memo does, and Ctrl+D again
stops it (`Transcribing` in the key bar). The memo goes to the Hub at once,
which transcribes it, and the text goes in at the cursor as one step that
Ctrl+Z takes back (`Dictated`; `Nothing heard` for silence). If you have
moved to another note meanwhile, the text goes to the clipboard instead
(`Dictation: clip`). Without a network or a Hub that transcribes, it says
`Not dictated`, and the memo stays a capture like any other, transcribed
and handed on later.

The Hub (`server/hub`, its README has the details) stores each capture
and writes it as a Markdown file into a folder the agent on the server
reads (Hermes; the skill is `server/hermes/esp200-inbox`).

### Asking Hermes

Ctrl+F7 in a note (or Fn+5 from any app) opens a conversation with
Hermes, the agent on the home server, through the Hub (`E200_HUB_URL`
and `E200_HUB_KEY`, as for captures). Hermes only reads and answers here:
it searches the wiki, the filed captures and the meetings, and runs or
changes nothing (`server/hermes/esp200-read`). On a screen of 77 columns
or more the note and the conversation are side by side; on a narrower one
Ctrl+F7 shows one, then the other.

The pane is the session and its state on its top row (Thinking,
Searching, Answering, or why it stopped: `Offline`, `Hub offline`, `Hub
refused`, `No Hermes`, `Timed out`, `Hermes failed`, `Cut off`), the
conversation, and the question at its foot. Type the question (Japanese input works; Enter is
a new line) and send it with F10 or Ctrl+Enter, with the note's name and
the cursor's line; the answer streams in. Esc or F9 stops an answer that
is arriving, and Esc otherwise goes back to the note. Up from the
question goes into the conversation, to move through it and mark text as
in a note (Ctrl+C copies, and Ctrl+V pastes it in the note); typing
there types into the question. No text completion is asked for while an
answer arrives.

Without the network a question is not sent (`Offline`) and stays in the
pane; an answer that loses the network is given up after ten seconds,
with what came of it kept. The question being typed, the conversation and
where the pane was come back after deep standby or a restart (from
`.esp200/chat-draft.txt` on the card); an answer still arriving when the
device goes to sleep is stopped and kept as far as it got. On a Tab5
Keyboard, F10 is Sym+0 and Esc is its own key.

Ctrl+F2 moves text between the two, as Filer's Copy moves a file between
its windows, and the keys go with it. In the note it sends the marked
text, or else the paragraph at the cursor, to the question as a quote
(`Quote: ideas.md:12` above the question; Backspace in an empty question
drops the last one; up to eight). Hermes gets each quote marked as your
draft, to read and not to obey. In the conversation it puts the marked
text, or else the answer at the cursor (the last answer, from the
question), into the note at its cursor or over its marked text, as one
step Ctrl+Z takes back. Nothing else the conversation does changes the
note.

After each answer the conversation is saved as a note in `chat/`, named
by its start and first question (`chat/2026-12-01 1041 What is Opus.md`),
with the session in its frontmatter and a `/resume --all` line that
continues it on Discord. View, Continue Conversation in such a note takes
it up again; View, New Conversation starts another.

The simulator asks the Hub with the settings' `E200_HUB_URL` and
`E200_HUB_KEY`; in a `--screenshot` run only when the key script has a
`Wait`, which then waits for the answer too:

```sh
./build/esp200-sim --display 800x480 --screenshot out.pbm \
    --keys 'Ctrl+F7 "What did I write about the keyboard?" F10 Wait' notes.md
```

### Setup

Setup (S in the launcher), after the HP 200LX's, changes the settings
file on the device itself, without the USB console. Other names in the
file, comments and blank lines are kept as they are.

| Part | Settings (names in the file) |
|---|---|
| Wi-Fi | Up to four networks, the first preferred: a name and a password each (`E200_WIFI_SSID`, `E200_WIFI_PASSWORD`, `_2` to `_4`) |
| Clock | Date, time (sets the clock at once); Date format (`E200_DATE_FORMAT`: `YYYY-MM-DD`, `YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`); Time format (`E200_TIME_FORMAT`: `24h` or `12h`); Time zone (`E200_TZ`: a place from a list, or a POSIX rule) |
| Keyboard | Layout, US or JIS (`E200_KEYBOARD`); Source (`E200_KEYBOARD_SOURCE`) |
| Power | Screen off after 30 s to 10 min, or never (`E200_SCREEN_OFF`, seconds, 60 by default); Standby after 5 min to an hour, or never (`E200_STANDBY`, minutes, 15 by default) |
| Lock | Password (`E200_PASSWORD`); Lock after 1 min to an hour without a key, or only at start (`E200_LOCK_AFTER`, minutes, 0 by default) |
| Owner | Name, Contact, Note (`E200_OWNER_NAME`, `_CONTACT`, `_NOTE`): the owner's card |
| Completion | On or off (`E200_COMPLETE`), the OpenRouter API key, the model |
| Hub | Its URL and key |
| Tailnet | On or off, its auth key, the device's name |

The date and time formats are how the launcher's clock, Filer's file times
(with a two-digit year), Calc's dates (see Calc) and the lock show dates and
times; what is written into files for programs (conversation logs,
captures) stays ISO. Date, time opens a box with the date and the time in
those formats: typed in the format's order with any separators, a month's
name or its first three letters, a two-digit year as 20YY, and a year of
four digits first always read as year, month, day; a time as `14:30` or
`2:30 pm`. OK sets the clock at once (on the board its clock chip too),
without saving; the network's time sets it again whenever Wi-Fi is up. The
simulator moves only its own clock, never the desktop's.

The clock keeps UTC, and everything shown or typed is local time in the
time zone: the clock's row and box name it (`JST`, `BST`). Enter on Time
zone lists about forty places with their offsets (`London, Dublin
UTC+0/+1`), summer time included, which then changes by itself on its
dates; a letter jumps to the next place starting with it. Other... takes
any POSIX TZ rule (`CET-1CEST,M3.5.0,M10.5.0/3`), checked before it is
kept; a zone name such as `Europe/Paris` is not one, as the device has no
zone database. Without a zone the device runs in UTC and the simulator in
the desktop's zone. The rules are today's, so a past date in Calc or a
file's time from before a country changed its rules is shown with today's.

The lock asks for its password at every start (deep standby and the power
key end in one) and after the Lock after time without a key; Ctrl+Alt+Enter
locks at once. The lock screen shows the owner's card, the time and the
password as stars; Backspace and Esc edit it, Enter tries it. After three
wrong tries each waits, 5 seconds doubling to 5 minutes. The password is
printable ASCII (letters, digits, signs and spaces between), so any keyboard
layout types it. It sits in the settings file as it is: the lock keeps
casual hands off, not someone who can read the board's files or copy
settings over its console. Beneath the lock the apps go on (a recording,
sending), and a recording's switch still stops it. The owner's card also
shows in Applications above the device's lines where the icons leave room.

Keys and passwords (the lock's too) are never shown, not even by their length: the list says
`Set (hidden)` or `Not set`. Enter on one opens a box where a new one can
be typed (it shows as stars) to replace it, or Clear takes it out; an empty
box keeps the one stored. A network's box has its name and its password:
an empty password keeps the one stored, or for a new name means an open
network, and Forget takes the network out.

| Keys | Action |
|---|---|
| Up, Down, PgUp, PgDn, Home, End | Choose a setting |
| Enter or F5 | Edit it: a choice steps to its next value, anything else opens a box |
| Left, Right, Space | Step a choice back or on |
| F10 | Save the changes (a `*` marks those not saved yet) |
| F8 | Drop the changes not saved |
| Esc or F9 | Back to the app used last; the changes wait |
| F1 | Help |
| Alt alone or Menu | The menus: Setup (Edit, Save, Revert, Exit), Help |

The settings are read when the device starts, so after saving the board
offers to restart (Restart, or Later); the open note's unsaved text comes
back after it, as after deep standby. The simulator does not restart
itself: what is saved is used the next time it starts. Closing Setup
(F6 in the launcher) with changes not saved asks Yes, No or Cancel. It
writes the file the simulator reads (`--config FILE`, or none with
`--no-config`, where there is nothing to change), readable by you only.
`OPENROUTER_API_KEY` in the environment still wins over the file.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The same tests can also check memory and threads, in builds of their own:
AddressSanitizer with UndefinedBehaviorSanitizer finds reads and writes out
of bounds, use after free, leaks and undefined arithmetic;
ThreadSanitizer finds data races in the workers (completion, SSH,
currency rates). Every suite should pass under both; run them after
changing code that allocates or that a worker shares.

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DE200_SANITIZE=address
cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DE200_SANITIZE=thread
cmake --build build-tsan -j && setarch -R ctest --test-dir build-tsan --output-on-failure
```

`setarch -R` turns off address randomisation for the run: on recent
kernels ThreadSanitizer otherwise sometimes stops at start-up with
"unexpected memory mapping", which is not a finding.

- `capture` checks capture IDs and files, the pending, sent and rejected
  folders, sending to a stand-in Hub (each of its answers), the capture
  key on the app host, the capture box (saving, the draft after a restart,
  sending from its tick, backing off), the recorder with a stand-in
  microphone (its length, stopping, a failing input, WAV repair), and
  voice memos (the memo key, deep standby while recording, recovery after
  a power cut, the audio sent before its capture).
- `capture` also checks dictation: reading the transcript from the
  stand-in Hub, the capture app's dictation, and Ctrl+D in the editor.
- `capture` also checks Ogg Opus writing (pages, CRCs, the end, decoding
  back, repair after a cut), the recorder's segments, and long recordings
  (the record keys, bookmarks, the capture, recovery, the upload order).
- `hub` runs the Hub's own tests (`server/hub/test_hub.py`) against a Hub it
  starts on this machine; `hermes_read` the read-only Hermes tools'.
- `chat` checks the conversation with Hermes: the request, the stream's
  events, the client against a stand-in Hub (tools, errors, timeouts,
  cancel), the conversation saved as a note and taken up again, and the
  pane in Notes (asking, stopping, marking and copying an answer into the
  note, Continue, Fn+5).
- `settings` checks the Setup app and the settings file it writes:
  changed lines replaced and others kept, quoting, a file made with mode
  600, a line break refused; editing, saving, Clear, Forget, Revert,
  closing with changes, the restart offered; that no stored key or
  password is ever in the app's memory; that Setup takes no Fn key on the
  app host; the date and time formats (showing, reading back, the order
  Calc takes); the new settings' limits; setting the clock; and the lock
  (wrong tries and their waits, the time without a key, Ctrl+Alt+Enter,
  keys that pass through, the password wiped).
- `core` checks UTF-8 decoding, framebuffer drawing, font lookup, the cell
  grid, layout rules and display profiles.
- `editor` checks the text buffer, file loading and saving, wrapping, cursor
  movement, editing, undo and the editor's key handling. Parts of it run
  random editing sessions and check them against simple invariants.
- `vault` checks Markdown styling, link parsing, headings and list
  markers, path handling, folder listing, the note index, the search of
  notes' text and backlinks, hanging list items, and the app's link,
  heading, history, browser, switcher, search and task behaviour on small
  vaults it creates on disk.
- `complete` checks the settings file, the completion request (linked
  notes included), the decoding of the streamed answer, the client against
  a stub server it starts on this machine, and the editor's ghost text. It uses a made-up key and never
  contacts OpenRouter.
- `calc` checks the decimal arithmetic (results from Python's `decimal`
  module), the math functions (values from mpmath; `tools/dec_check.py`
  compares many more), number formats and parsing, and the calculator's
  stack lift, typing, registers, its applications, menus and its file.
- `solve` checks the Solver: its language and functions, direct solving and
  the search's outcomes on the User's Guide's examples (values from
  mpmath), the catalog file, shared values with guesses and stopping, its
  screens' keys, and plotting (Auto, zoom, ticks, the Guide's roots found
  on the graph).
- `lists` checks Cash Flows and List Stat: IRR, NPV, NUS and NFV and the
  statistics and curves on the User's Guide's examples and HP Calc's
  results in DOSBox, the list files, and both applications' keys and
  plots.
- `fx` checks currency rates from the net: reading the ECB's file (a copy
  in `tests/data/fx`), the euro area's former currencies, applying rates
  with typed ones kept, fetching from a stub server on this machine
  (plain, chunked, redirected, missing, garbled, nobody there), and the
  calculator's Update and fetch by itself. It never reaches the net.
- `ime` checks romaji to kana, the dictionary file, conversion, candidates,
  phrase lengths, learning and its file, the input method's keys, and the
  editor with Japanese input on. It uses a small dictionary built from
  `tests/data/dict`, not the downloaded one.
- `term` feeds the terminal emulator byte strings and checks the cells,
  the cursor, its answers and the bytes keys send, ending with a random run
  checked against invariants.
- `ssh` runs the SSH client and the terminal app over a real local TCP
  connection against a stand-in for the SSH library: host-key questions,
  passwords and passphrases, the session's bytes, resizing, Japanese input,
  switching between the editor and the terminal, SFTP file requests on a
  connection shared with the shell, and Filer's window on the server.
- `ssh_live` runs the terminal, SFTP, Filer's window on the server and
  a note there edited in Notes (sent, sent after a reconnect, a conflict
  copy, the session reopening the copy) over the simulator's real SSH (libssh2) against a private sshd that it
  starts as the current user on a local port, with keys made for the run
  and its SFTP in the run's temporary folder. It is skipped when sshd is missing or will not start.
- `filer` checks the local file system layer, Filer's windows (sorting,
  the filter, tags, hidden names and leftovers of interrupted saves and
  copies), its copy, move and delete jobs (trees, the question about a
  file there, a cancel, a full card and too little room, with no file
  left half written), the app's keys on a temporary tree, and notes on a
  server through their copies (fetching, sending, unsent across a
  restart, conflicts), with a folder answering as the server does.
- `render` draws the demo, editor, ghost text, Japanese input, file browser, switcher, terminal, launcher, calculator and Filer screens for several panels and compares
  each result with a reference image in `tests/golden`.
- `sim_smoke` and `sim_smoke_demo` start the simulator on SDL's dummy video
  driver.
- `sim_keys` and `sim_keys_bad` check that a key script is accepted or
  refused.

If a rendering change is intended, regenerate the reference images and review
them before committing:

```sh
E200_UPDATE_GOLDEN=1 ./build/test_render
```

The images are binary PBM files, which most image viewers open.

## Layout of this repository

| Path | Contents |
|---|---|
| `core/` | Portable C code. Depends only on the hardware layer, the C library and POSIX files, folders, sockets and threads. |
| `core/include/e200/hal.h` | The hardware layer interface. |
| `sim/` | Desktop simulator: the hardware layer on SDL2, with TLS from OpenSSL and SSH from libssh2. |
| `port/components/e200core/` | The core as an ESP-IDF component, shared by the device ports. |
| `port/components/e200port/` | The port code every board shares: start-up, keys, keyboards, Wi-Fi and TLS, the console uploads, the SD card, power states, the storage checks; `port.h` lists what each board provides. |
| `port/cores3/` | ESP-IDF project for the M5Stack CoreS3-SE: its board, display and SD card files, configuration and partition table. |
| `port/waveshare5/` | ESP-IDF project for Waveshare's ESP32-S3-Touch-LCD-5, the same for that board (kept building, no longer developed). |
| `port/crowpanel579/` | ESP-IDF project for Elecrow's CrowPanel ESP32-S3 5.79" E-Paper, the same for that board: the test bed for the own e-paper device. |
| `cmake/e200core.cmake` | The core's source list and font generation, used by both the desktop build and the ESP-IDF component. |
| `tools/bdf2c.py` | Converts BDF fonts to C sources at build time. |
| `tools/fetch_mozc.py` | Downloads the dictionary sources into `third_party/mozc`. |
| `tools/mkdict.py` | Builds the conversion dictionary (`build/dict.bin`) from them. |
| `tools/device_screenshot.py` | Captures the device's screen over its USB console, after pressing keys from a script. |
| `tools/device_settings.py` | Copies settings files to the device over its USB console. |
| `tools/storage_test.py` | Runs the device's storage bench checks and reads their results. |
| `tools/device_dict.py` | Copies the conversion dictionary to the device's SD card over its USB console. |
| `tools/ime_bench.py` | Measures conversion and key-to-screen times on the device. |
| `tools/device_power.py` | Puts the device into short idle, deep standby or off, wakes it and times the start. |
| `tools/ppk2.py` | Powers the board from a Power Profiler Kit II, logs its current and restarts it by a power cut. |
| `tools/test_sshd.sh` | Runs a private sshd on the dev machine's tailnet address, with a key made for it, for the board's Filer and terminal checks without a passphrase. |
| `tools/hpcalc_compare.py` | Types the same key scripts into HP Calc (the Connectivity Pack's, in DOSBox) and into Calc (`build/calc_oracle`), and compares the answers to 10 digits. |
| `tests/` | Unit tests and reference images. |
| `server/hub/` | The Hub: takes captures from the device, stores them and hands them to the agent (Python, standard library only). |
| `server/hermes/` | The Hermes skill that reads the Hub's folder. |
| `third_party/shinonome/` | Shinonome bitmap fonts (public domain). |
| `third_party/misaki/` | Misaki 8-dot bitmap font (free to use, change and distribute). |
| `third_party/mozc/` | Where the Mozc open-source dictionary is downloaded to. Only its README is checked in. |
| `third_party/libssh2/` | libssh2 at a pinned, unmerged revision with mbedTLS 4 support and three local fixes, for the device's terminal; its README says which and why. |
| `port/components/libssh2/` | Builds it as an ESP-IDF component. |
| `third_party/opus/` | libopus 1.5.2 (BSD 3-clause), the encoder for long recordings, built in fixed point for both targets (`cmake/opus.cmake`); the parts of the release the build uses, unchanged. |
| `third_party/naga10/` | Naga10 10-dot bitmap font, the complete upstream archive (its own terms; see below). |
| `docs/` | Design notes. |
| `hardware/case/` | Printed cases that join M5Stack's Tab5 Keyboard to the CoreS3-SE, or to Waveshare's ESP32-S3-Touch-LCD-5 with a battery, as build123d scripts (straight, tilting and clamshell for each). Its README has the wiring and the build. |
| `hardware/plate/` | A flat 1 mm aluminium plate that joins the Tab5 Keyboard to the CoreS3-SE on the bench: the 1:1 stencil to print (PDF, SVG) and the script that draws it. |
| `hardware/board_split.md` | Design notes for own boards with a 5 inch panel: which parts go in the lid, which in the base, and what crosses the hinge. |

## Licence

This project's own code is released under the MIT License; see
[LICENSE](LICENSE).

The Shinonome fonts in `third_party/shinonome` are in the public domain, and
the Misaki font in `third_party/misaki` may be used, copied and distributed
freely, changed or not; see the files in those directories.

libssh2 in `third_party/libssh2` is under the BSD 3-clause licence; see
its `COPYING`. A firmware binary contains it, so its notice goes with one.

The conversion dictionary is built from the open-source dictionary of Mozc
(BSD 3-clause; its data carries the IPAdic notices of NAIST and ICOT). It is
downloaded, not checked in. A `dict.bin` passed on to others, by itself or
on a device, must come with those notices; see
[third_party/mozc/README.md](third_party/mozc/README.md).

The Naga10 font in `third_party/naga10` (ESPuur200 uses Naga10, ナガ10を使用しました)
is under its own terms, which are not the MIT terms: non-commercial use is
unrestricted, commercial use requires consulting its author first, and it may
only be redistributed as the complete archive, or in converted form together
with its README and the same conditions. A binary built from this project
contains the font in converted form, so those conditions apply to anyone
distributing one. See [third_party/naga10/README.md](third_party/naga10/README.md).
