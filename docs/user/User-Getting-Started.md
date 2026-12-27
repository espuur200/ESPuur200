# Getting started

Written for people using an ESPuur200.

## Choosing a board

ESPuur200 runs on three boards: the M5Stack CoreS3-SE and the M5Stack
Tab5 with its keyboard, both ready-made, and Elecrow's CrowPanel 5.79",
the test bed for the project's own device, the Palmtop, around its 5.79" 792×272
e-paper panel.

Each board has a page of its own: [M5Stack CoreS3-SE](devices/Device-CoreS3-SE.md), [M5Stack Tab5 with its keyboard](devices/Device-Tab5.md) and [CrowPanel 5.79-inch e-paper](devices/Device-CrowPanel-579.md). Without a board, the [simulator](User-Simulator.md) runs the same software on a PC.

## Putting the firmware on it

The firmware is built from this repository with ESP-IDF v6.1.1. With ESP-IDF installed under `~/esp` (the setup is in the ESP-IDF
documentation; install it for the `esp32s3` target, and `esp32p4` for the Tab5):

```sh
. ~/esp/esp-idf/export.sh                      # in each shell that builds firmware
idf.py -C port/cores3 build                    # build output in port/cores3/build
idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
idf.py -C port/tab5 build                      # the Tab5
idf.py -C port/crowpanel579 build              # the CrowPanel e-paper board
idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash
```

Each board's page has its port and flashing details. More on the builds is in [Building and testing](../dev/Dev-Building-and-Testing.md).

## The first start

The firmware starts the editor on the board's panel, with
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
dictionary on the card ([Japanese input](User-Japanese-Input.md#the-dictionary)); without it, it gives kana only.

The smoothed fonts (Character Size's 20 to 32 dot, and Setup's smoothed
16-dot font) are copied into a flash partition of their own on the
CoreS3-SE, the Tab5 and the CrowPanel, once the firmware is flashed, from
a shell with ESP-IDF's environment:

```sh
python3 tools/device_fonts.py                        # build/fonts.bin, about 25 seconds
python3 tools/make_fonts.py --sizes 16,20,24,28 -o crowpanel-fonts.bin
python3 tools/device_fonts.py -p /dev/ttyUSB0 crowpanel-fonts.bin   # the CrowPanel's 3008 KB
```

The tool checks the file and that it fits, writes it and restarts the
board. Without it the board has the bitmap fonts only. The fonts are
under the SIL Open Font License; Help's About in Notes, Calc and Filer
leads to Fonts Licence, which shows the copyright and the licence's text
from the file on the board (a file made before 2026-12-10 carries no text
to show: make it again).

## Settings

The settings are a `.env`-style file, `settings.env`: on a PC `~/.config/esp200/settings.env` (readable by you only, `chmod 600`), and on the board a file in its flash.

[settings.env.example](../../settings.env.example) lists every setting with its
default; copy it as a start.

`OPENROUTER_API_KEY` in the environment takes precedence over the file.
`--config FILE` reads another file and `--no-config` reads none. Use a key
made for this purpose, with a spending limit.

Most settings can be changed on the board in the Setup app (see
[Setup](#setup) below); the SSH key and the host aliases, and settings it does
not list, still come over the console. To give it a settings file, close
the monitor and run:

```sh
python3 tools/device_settings.py                  # ~/.config/esp200/settings.env
python3 tools/device_settings.py a.env wifi.env   # several files, later ones win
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

### Wi-Fi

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

With a Wi-Fi network in the settings (`E200_WIFI_SSID` and
`E200_WIFI_PASSWORD`, see [Every setting](#every-setting)) the board
joins it at start-up and keeps trying while it is out of reach, and text
completion and LLM conversion work as in the simulator, over TLS with
ESP-IDF's bundle of root certificates.

### Every setting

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
| `E200_FONT_SMOOTH` | `on` for the smoothed 16-dot font (Noto Sans Mono CJK JP Bold) wherever text is 16 dots, when the device or the simulator has the smoothed fonts; `off` for the bitmap Shinonome | `off` |
| `E200_INK` | Device only (e-paper): how typing reaches the glass, `crisp` (each character black at once) or `soft` (it appears a little sooner and darkens a moment later) | `crisp` |
| `E200_ROTATION` | The picture turned on the panel, in degrees: `0`, or `180` for a device held or mounted the other way up (the CoreS3-SE, the Tab5, whose touch turns with it, and the CrowPanel; the simulator turns its window). Screenshots and screen dumps stay the right way up. | `0` |
| `E200_KEYBOARD_SOURCE` | Device only: the keyboards to start, `any` (every source in the build), `i2c`, `ble` or `none` (the serial console works with each) | the build's, normally `any` |
| `E200_TAILNET` | Device only (the CoreS3-SE): join the tailnet (`on` or `off`; see below) | `off` |
| `E200_TAILNET_AUTH_KEY` | Its auth key, needed only to join the first time; without it the board logs a login URL | none |
| `E200_TAILNET_NAME` | The device's name on the tailnet (letters, digits and hyphens) | `esp200` |
| `E200_TAILNET_TEST` | A test service as `host:port`, fetched every `E200_TAILNET_TEST_EVERY` seconds with the times logged | none |
| `E200_TAILNET_TEST_EVERY` | Seconds between those fetches, 1 to 3600 | `10` |
| `E200_TAILNET_TEST_RELAY` | `on`: the device uses Tailscale's relay only, never a direct path, for checking the relayed path | `off` |

The SSH settings are under [SSH terminal](User-Terminal.md), and Setup's own (formats, power, lock, the owner's card) under [Setup](#setup) below.

## The tailnet

The CoreS3-SE build joins the tailnet through MicroLink (a copy with local
changes in `third_party/microlink`) once Wi-Fi is up, when the settings say
`E200_TAILNET=on`; then the terminal and Filer reach any host on the
tailnet by its name or 100.x address, directly or through Tailscale's
relays (DERP) when no direct path is found. Make a reusable auth key
(tagged, for example `tag:esp200`, which also turns off its key expiry) and
copy it in a file of its own beside the usual settings:
`python3 tools/device_settings.py ~/.config/esp200/settings.env
~/.config/esp200/tailnet.env`. The board keeps its tailnet keys in NVS, so
erasing the `nvs` partition makes it join again as a new device.

## Keyboards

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
another keyboard, choose Bluetooth in Setup (below), then Pair new, and
put the new keyboard in pairing mode within two minutes (or restart the
board and do so). Keys
repeat after 500 ms, 30 times a second; Caps Lock works (its light does
not). The layout is US unless the settings say `E200_KEYBOARD=jis`; on a
JIS keyboard Hankaku/Zenkaku and Katakana/Hiragana switch Japanese input
(as Ctrl+Space and Ctrl+\ do), and on a Mac keyboard the Kana key does. F11, F12
and keys held with the Windows or Command key give nothing.

Each board's page says how to connect a keyboard to it; the I2C keyboard controller and M5Stack's Tab5 Keyboard are on the [CoreS3-SE's page](devices/Device-CoreS3-SE.md#keyboards). The keys themselves are in [Keys](User-Keys.md).

## Setup

Setup (S in the launcher), after the HP 200LX's, changes the settings
file on the device itself, without the USB console. Other names in the
file, comments and blank lines are kept as they are.

| Part | Settings (names in the file) |
|---|---|
| Wi-Fi | Up to four networks, the first preferred: a name and a password each (`E200_WIFI_SSID`, `E200_WIFI_PASSWORD`, `_2` to `_4`) |
| Clock | Date, time (sets the clock at once); Date format (`E200_DATE_FORMAT`: `YYYY-MM-DD`, `YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`); Time format (`E200_TIME_FORMAT`: `24h` or `12h`); Time zone (`E200_TZ`: a place from a list, or a POSIX rule) |
| Keyboard | Layout, US or JIS (`E200_KEYBOARD`); Source (`E200_KEYBOARD_SOURCE`); Bluetooth (not in the file: the keyboard paired, Forget and Pair new, used at once) |
| Power | Screen off after 30 s to 10 min, or never (`E200_SCREEN_OFF`, seconds, 60 by default); Standby after 5 min to an hour, or never (`E200_STANDBY`, minutes, 15 by default) |
| Lock | Password (`E200_PASSWORD`); Lock after 1 min to an hour without a key, or only at start (`E200_LOCK_AFTER`, minutes, 0 by default) |
| Owner | Name, Contact, Note (`E200_OWNER_NAME`, `_CONTACT`, `_NOTE`): the owner's card |
| Completion | On or off (`E200_COMPLETE`), the OpenRouter API key, the model |
| Hub | Its URL and key |
| Tailnet | On or off, its auth key, the device's name |
| Display | 16-dot font, Smoothed or Bitmap (`E200_FONT_SMOOTH`): the smoothed Noto Sans Mono CJK JP Bold or the bitmap Shinonome wherever text is 16 dots, when the device has the smoothed fonts; Rotation, Normal or Upside down (`E200_ROTATION`), on the boards that can turn the picture; on e-paper boards also E-paper, Crisp or Soft (`E200_INK`); all used at once when saved |

The date and time formats are how the launcher's clock, Filer's file times
(with a two-digit year), Calc's dates (see [Calculator](User-Calculator.md)) and the lock show dates and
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

Bluetooth, listed while the device looks for a Bluetooth keyboard
(Source Any or BLE, on a board built with Bluetooth), shows the keyboard
paired: its name when it is connected, `Away:` before it when it is not,
`None paired`, or `Pairing...`. Enter opens a box with what it is and two
buttons, both used at once, without saving:

- **Pair new** lets the keyboard in use go and, for two minutes, takes a
  new keyboard put in pairing mode; it then replaces the one paired. If
  none comes, the one paired connects again after the two minutes. To pair
  the same keyboard again, Forget it first.
- **Forget** (asked first) forgets the keyboard and drops it. The device
  then pairs with none until Pair new or the next start; clear the pairing
  on the keyboard too, or it may pair again in the first two minutes after
  a start.

Keys and passwords in Setup, and the lock, are described in [Lock and security](User-Lock-and-Security.md).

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
