# Port layer

Written for people working on ESPuur200's code or hardware.

Use ESP-IDF in C with its integrated FreeRTOS and no Arduino layer. The
version pin is v6.1.1 (v6.1 until 2026-11-16, moved for a fix to the BLE
keyboard host); v5.5.6 is a fallback candidate requiring its own
component/API validation. Keep the portable core as a shared component and
reuse the host source list and font generation. Zephyr is worth revisiting
if other MCU families become a concrete requirement; standalone FreeRTOS
would add platform integration work without a current benefit.

The port lives in `port/`. `port/components/e200core` is the core as an
ESP-IDF component: it takes its source list and font generation from
`cmake/e200core.cmake`, the same file the top `CMakeLists.txt` uses, so a
new core file reaches both builds or neither. `port/components/e200port`
is the port code every board shares (split out 2026-11-24): the start-up
(`main.c`), keys from the console and the keyboards, Wi-Fi and TLS, the
uploads over the console, the flash partition, the storage checks, power
states and the tailnet, with the Kconfig options and the pinned registry
components. Each board is an ESP-IDF project beside it (`port/cores3`, and
`port/waveshare5` for the Waveshare 5 inch board, and so on) whose `main` component
holds only that board's own files: `board.c` (power and I/O start-up, and
the I2C bus the keyboard is on), `hal_display.c` and `storage.c` (the SD
card). `e200port/port.h` is the boundary: it lists what each board
defines, and a board without something (a power key, a switch on the
card's supply, a battery gauge) returns `ESP_ERR_NOT_SUPPORTED` or the
value given there, so the shared code carries on without it. Calls between
a board's own files are in its `board.h`. The [Palmtop](Port-Palmtop.md)'s
project compiles the CrowPanel's `hal_display.c`, as the two have the same
panel on the same pins. A board's own buttons send keys with
`port_keys_post_key`, and `port_wake_sources` adds lines that end deep
standby. Both port components are linked
as whole archives, because each calls the other and the core, which links
after them, calls them both. The core is compiled as GNU C11
with the desktop warnings except `-Wpedantic`, which ESP-IDF's own libc
headers trip, and ESP-IDF's `-Werror`. Its system headers must exist on
both: `<sys/poll.h>`, not `<poll.h>`, which ESP-IDF lacks.

## Storage

Storage (the card in `port/components/e200port/storage_sd.c`, with each
board's slot and SPI bus in its `storage.c`, and the flash partition in
`port/components/e200port/storage_flash.c`): the SD card is mounted at
`/sdcard`, the storage root, and the `settings` partition at `/flash`,
through wear levelling; it holds `settings.env`, `learn.tsv`, `ssh_config`,
`ssh_key`, `ssh_key.pub` and `known_hosts`, and is formatted if it has no file system (the card
never is). A board without a mounted partition reports no settings
file. When no card is found at start-up, the editor still runs and saving
fails; the mount is tried again each time the editor starts.

The smoothed fonts (`port/components/e200port/fonts.c`, ADR-0007) are a
fonts file in the data partition `fonts`, after `settings` on the
CoreS3-Lite (8 MB at 0x510000), the Tab5 (8 MB at 0x710000) and the
CrowPanel (3008 KB at 0x510000), so that nothing moved when it came;
`tools/device_fonts.py` writes it with esptool, at the offset the board's
own partition table gives. At start `port_fonts_start` reads the header,
maps only the file's length (`esp_partition_mmap`, about 0.1 ms) and
hands it to the core, which checks its structure (7 ms for 2.8 MB on the
CrowPanel); the decoded glyphs' caches and the inflater are allocated in
PSRAM. The CRC is checked too only with `CONFIG_ESP200_FONTS_CHECK_CRC`,
off by default: it took 205 ms for those 2.8 MB, at every start and every
wake from deep standby, while a damaged glyph is only drawn as a missing
character. The `[e200-fonts]` log line gives the size, the faces and the
times; a board without the partition or a file in it has the bitmap fonts
only. The Waveshare board has no `fonts` partition.

The slot has no card-detect line, and ESP-IDF's disk driver never
initialises a card again, so a card pulled out and put back would stay
dead. The port registers its own FatFs disk driver for the card: the
status FatFs asks for on each call sends CMD13, and a card that does not
answer, or whose transfer has failed, is reported "not initialised";
FatFs then asks to initialise it, the port runs the card's start-up again,
and FatFs mounts the volume afresh, so a card put back is read from
scratch and files open across the change report errors. A failed transfer
is retried once after initialising the card again: after a cut in its
supply, a card was seen to fail its first writes, and to answer CMD13
while failing every transfer, until it was initialised again. Looking for
a card that is not there takes about 3 s (ESP-IDF's wait for the card to
finish starting), so after a failed attempt the port does not look again
for 2 s and calls fail at once; a card put back is found by the first
access after that.

Bench checks on the real FAT stack are built in behind
`CONFIG_ESP200_STORAGE_TEST` (`storage_test.c`, read by
`tools/storage_test.py`), all in `e200test` folders: overwrites, each
leftover state, card removal (the SD slot's supply, the AXP2101's ALDO4,
switched off and on, also in the middle of saves) and full storage (the
flash partition, filled). `CONFIG_ESP200_STORAGE_TEST_LOOP` instead saves
one note endlessly, a new self-checking version each time, so that the
board can be reset or have its power cut at any moment and the note
checked at the next start; the start also reports the folder as broken if
it holds anything but the note and the safe save's two side files. Real power cuts checked on 2026-11-26 on the
PPK2 bench (`storage_test.py --watch` through the bridge, `ppk2.py cycle`
every 4-9 s, the output off 1 s; saves of 16-65 KB taking 95-220 ms): 31
starts, the note whole every time, 24 at the last version saved and 7 at
the one being saved when the power went.

## The screen dump

The screen dump is the device's debugging view, the counterpart of the
simulator's `--screenshot`. With `CONFIG_ESP200_SCREEN_DUMP` (on by
default), the byte 0x1D (Ctrl+]) on the console is not a key: the key
reader calls `port_display_dump`, which writes the display driver's copy of
what the panel shows as hex rows between a header,
`[e200-screen W H BITS]`, and a line with a 32-bit FNV-1a checksum of the
rows' bytes. BITS is 2 for the four shades (4 pixels a byte, the leftmost
in the top two bits, 0 white to 3 black), 16 for the colour build (RGB565,
high byte first), and absent for 1 bit a pixel (PBM rows, 1 for ink), which
the e-paper boards send until their drivers take the greys. Dumping that copy rather than the app's framebuffer shows
what the panel really got, and it outlives the editor's run loop. The byte
is taken in order with the keys, so every key sent before it has been drawn
when the dump goes out. `tools/device_screenshot.py` sends keys (in the
simulator's key script syntax, encoded as a terminal would send them, with
a pause after a lone Esc), asks for the dump, checks it, asks again if a log
line or a dropped byte broke it, and saves the image: PNG in the four
shades or in colour, or PBM in black and white with the greys as the
patterns the e-paper boards show. idf.py monitor uses
Ctrl+] to exit and never sends it, so the dump does not get in the way of
typing.

## Bring-up checks

Validate the MicroLink revision against the chosen IDF version early. Its
upstream README names IDF 5.3 as tested, which does not establish compatibility
or memory headroom for this application on 6.1.

At each bring-up stage, measure internal heap (free, minimum and largest free
block), PSRAM consumption and task stack margins. Set the completion pthread
stack from measurements. Include large notes, undo history and dictionary
caches; the simulator's 4 MB note limit is not a proven device capacity.
Measure cold/warm conversion and input-to-display latency under shared SPI
traffic, then with BLE, TLS handshakes and VPN reconnects. Define numeric
latency and memory-margin limits before accepting the combined workload.

`tools/load_bench.py` runs the combined workload without restarting the
board, so that an SSH session opened by hand stays open behind the editor:
the sentences of `tools/ime_bench.py` with completion off, then English
lines and conversions with completion on (a few paid requests), then
again with Wi-Fi switched off and on while typing (bench commands `n`,
`N`), with a memory report (`m`) after each phase. Its limits (in the
script): a key while composing median 25 ms, p99 100 ms, worst 250 ms;
warm conversion median 80 ms; any conversion 800 ms; internal heap at
least 16 KB, largest free block 8 KB. First run 2026-11-25 on the
tailnet build with `top` in an SSH session: all met; keys 12-18 ms
median, worst 66 ms; conversion worst 627 ms (cold); heap at least
19,268 B, largest block 15,360 B; the tailnet back 15 s after Wi-Fi, the
SSH session kept.

Verification proceeds from existing host tests to board storage fault tests,
then combined-load latency/memory tests and power/resume tests. Preserve the
firmware configuration, component revisions, card model, note sizes and
sentence set alongside measurements so later boards can be compared.

## Power states

Power states and targets (step 13j, agreed 2026-11-17; figures for the
CoreS3-Lite development board, measured at its 5 V USB input, not targets for
the final device):

| State | When | What is on | Wakes on |
|---|---|---|---|
| Offline writing | typing, Wi-Fi off | CPU scaled 80-240 MHz with automatic light sleep between keys, backlight on | the I2C keyboard's interrupt (G8), timers |
| Connected writing | typing, Wi-Fi joined | as offline, with Wi-Fi modem sleep and the connection kept | as offline, and Wi-Fi |
| Short idle | 60 s without a key (`E200_SCREEN_OFF`, 0 for never), or at once by the screen-off key (`E200_KEY_SCREEN_OFF`, HID usage 0x66: Sym+Del on the Tab5 Keyboard), which `hal_keys.c` takes before the apps | backlight off, panel asleep, light sleep; Wi-Fi in modem sleep, dropped after 5 minutes | any key; RAM is kept, nothing to restore |
| Deep standby | 15 minutes without a key (`E200_STANDBY`, 0 for never), or at once by the standby key (`E200_KEY_STANDBY`, HID usage 0xA5: the ESPuur200 keyboards' ON key, [Dev-Keyboard-Firmware](Dev-Keyboard-Firmware.md)), which `hal_keys.c` takes before the apps; a board without deep standby (the Tab5) turns the screen off for it | the session written (`e200_app_checkpoint`), the touch controller hibernated, every AXP2101 LDO off, deep sleep | the I2C keyboard's G8 (EXT1) or the reset button, then a full start |
| Off | a short press of the power button | the session written, then the AXP2101 off | the power button, then a full start |

- Wake to edit: from short idle the screen is back within 150 ms and the
  key that woke it is kept; from deep standby the editor is usable within
  2.5 s with the note, the cursor and any unsaved text back (the waking key
  may be lost), and Wi-Fi is back in the background within 8 s.
- Unsaved text: the session's recovery copy (see "Session and recovery
  copy"): a reset or power cut loses at most what was typed since the last
  2 s pause (30 s of steady typing at worst); deep standby and off lose
  nothing. If the session cannot be written the board stays on.
- Current, provisional until today's firmware is measured as a baseline:
  offline writing at most 120 mA on average, short idle at most 25 mA, deep
  standby at most 3 mA.
- A BLE keyboard wakes the board from short idle only; its radio is off in
  deep standby and off. Its ON key still sends the board into deep
  standby, from which the board's own wake (the I2C line, a wake button or
  the reset button) brings it back.
- The power button reaches only the AXP2101's PWRON, and the AXP2101's IRQ
  pin no GPIO (M5Unified's CoreS3 notes say the same; touch, through the
  AW9523B on G21, is the only wake pin it uses). So the button cannot wake
  the chip from deep sleep. While the board runs, `power.c` reads the
  AXP2101's latched key status (register 0x49) every 250 ms over I2C; a
  short press writes the session and turns the AXP2101 off (register 0x10
  bit 0), which the button itself undoes. From deep standby the button does
  nothing until it is held for 4 s, the AXP2101's own power-off, after
  which a press starts the board. The final device should route its power
  key to a GPIO that can wake the chip. Not done: ESP32-S3's ULP could read
  the AXP2101 over I2C in deep sleep and wake the chip on a press.

How it is built (`port/components/e200port/power.c`, step 13j):

- Frequency scaling and light sleep: `CONFIG_PM_ENABLE` with tickless idle,
  80-240 MHz. The key wait (`hal_keys.c`) holds a CPU-at-maximum lock from
  each key until it blocks for the next, so that the editor's work runs at
  240 MHz and only the waits run at 80 and may sleep; a TLS handshake holds
  one too (about 1.6 s of CPU at 240 MHz). BLE's controller keeps the chip
  out of light sleep unless it may sleep between connection events itself
  (`CONFIG_BT_CTRL_MODEM_SLEEP`, timed from the main crystal, which then
  stays on in light sleep).
- Pins in light sleep: ESP-IDF puts every GPIO in an isolated state in
  light sleep (`CONFIG_PM_SLP_DISABLE_GPIO`, selected with tickless idle on
  the S3), which would float the shared SPI bus with the LCD's and card's
  chip selects and the I2C buses (Port A's pull-ups are the chip's own).
  Each driver exempts its pins (`gpio_sleep_sel_dis`). The keyboard's
  interrupt line is a level interrupt rather than an edge, because only a
  level wakes the chip from light sleep; its handler masks it until the
  task waits again.
- USB host: the USB Serial/JTAG console stops working across light sleep.
  ESP-IDF's `CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION` holds the chip awake
  while the host sends USB frames, but lets go after 3 ms without one,
  counted in ticks; a flash erase or the radios hold the tick off that
  long, and in short idle the chip then slept with the host connected and
  dropped off the bus (seen at once on the bench). `power.c` instead holds
  its own lock until `usb_serial_jtag_is_connected()` has been false at
  every key wait for 2 s (5 s after a start, while the host enumerates the
  board again). So on the bench, with the USB cable in, light sleep never
  happens; current runs power the board from a Power Profiler Kit II on
  VUSB (the USB-C socket's 5 V) with no data connection and the internal
  LiPo unplugged (otherwise its charging is measured and a power cut cuts
  nothing), and type through the I2C stand-in.
- Bench UART: for those runs, a build with `sdkconfig.bench_uart` makes
  UART0 on the M5-Bus (G43 TX, G44 RX, 460800 baud) the console, with USB
  Serial/JTAG as ESP-IDF's secondary output, and `hal_keys.c` reads it as
  a second console. The XIAO passes it through its one USB serial port
  (`i2c_keyboard.py bridge`, which splits it into two ports on the PC
  again). UART0's RX on G44 is its IO_MUX pin, and its edges wake the chip
  from light sleep (three at the least), losing the bytes that do it: so
  after half a second with nothing sent, the XIAO sends six 0xF8 bytes
  (never in UTF-8, dropped by the board) over 6 ms before a frame, and
  each byte the board receives holds light sleep off for 2 s. The UART
  driver has no transmit ring, so it holds its APB lock only while a
  write fills the FIFO, and light sleep waits for the FIFO to empty: the
  log is never left in a ring across a sleep. The XIAO drives D6 only while
  it sends and puts no pull on D7, so neither feeds the board through its
  pins when the board has no power; in deep standby the board holds G43
  high (a pad hold, as G43 has no RTC pull; released by `hal_keys.c`, so
  the start's first lines after a wake are not sent) so that the XIAO does
  not read noise. With the log on the UART the start takes about 40 ms
  longer (editor ready 0.996 s after deep standby). The XIAO also has the
  board's RESET (D8) and G0 (D9), open drain: the tools restart the board
  through it (`tools/board_port.py`), and `i2c_keyboard.py flash-board`
  holds G0 low across a reset and runs esptool on the bridge, with the
  bytes passed unchanged (0x1E, which marks the sketch's own lines, is
  doubled when it comes from the board) and no wake bytes. UART0 is the
  ROM loader's UART, which is why the bench console is there and not on
  Port C's G17/G18. On the XIAO nRF52840, D6 to D10 are on GPIO port 1
  (P1.11 to P1.15, 43 to 47 in the core's pin map) and D0 to D5 on port
  0, so the sketch picks the port from the pin number: the first version
  wrote D8 and D9 on port 0, and the board's RESET and G0 never moved
  while the XIAO answered `ok`.
- Short idle: `power.c` marks it at one key wait and calls
  `port_display_sleep(true)` at the next, so that the run loop draws the
  screen in between: on a panel that keeps its picture
  (`E200_DISPLAY_SLOW_REFRESH`) that screen has the status row's crescent
  moon (`e200_hal_power_idle`, `e200_indicator_power`). On the CoreS3-Lite
  `port_display_sleep` turns the backlight (DLDO1) off and
  sends DISPOFF and SLPIN; the panel keeps its memory, and flushes go on.
  Waking sends SLPOUT (at least 120 ms after SLPIN), waits 5 ms, DISPON,
  backlight. In short idle the app's 250 ms waits are stretched to 1 s.
  Wi-Fi is stopped after 5 minutes (`port_net_pause`: no retries until it
  starts again) and started on the next key, unless an SSH session is open
  (`port_power_net_hold`, taken by `hal_ssh.c` from the handshake until the
  session is freed): a shell left untouched stays connected.
- Deep standby: every wake source is cleared first (automatic light sleep
  leaves a timer armed, which woke the board after a few seconds), then
  EXT1 on G8 low with the chip's pull-up, every AXP2101 LDO off and
  `esp_deep_sleep_start`. A board with a button that should wake it too
  sets `CONFIG_ESP200_WAKE_BUTTON_GPIO` (an RTC GPIO, low while pressed):
  EXT1 then wakes on either line going low, and the wake cause in the log
  says which (`wake button` or `keyboard line`); the CrowPanel's Menu
  button, G2, is one. A board with either line goes to deep standby on
  its timer; with neither, only the screen-off idle. Before
  `e200_hal_power_down`, once the session is written, the run loop draws
  the status row's standby icon on a panel that keeps its picture, and the
  board's `port_rails_off` waits for the panel to show it. The start after it is an ordinary one, which
  finds the session; `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP` skips
  the image check on that start (0.4 s) and the PSRAM test is off
  (`CONFIG_SPIRAM_MEMTEST=n`, 0.9 s of every start). The I2C keyboard's
  queue, with the key that woke the board, is emptied when the port takes
  the keyboard again.
- Bench commands: 0x1D 'P' and a letter on the console: `i` short idle now,
  `s` deep standby, `b` as the power button, `w` the wake cause and when the
  editor first waited, `l` the power-management locks
  (`tools/device_power.py`), `n` and `N` Wi-Fi off and on again (a
  network drop for `tools/load_bench.py`; a key does not undo `n`), `m` a
  memory report (the heap minimum is since the start).
- Echo at open: when the board comes back on the USB bus, the host's new
  tty starts with echo on (and 9600 baud), and the first program to open it
  sends back whatever arrives before it sets raw mode: log text sitting in
  the board's FIFO, which became keys in the note (seen: one `I`, once a
  whole `I (2836) power: U...`). While a program has the port open, the host
  asks the board for data all the time, and with none it never does:
  `hal_keys.c` looks for those requests (the IN token bit of the USB
  Serial/JTAG controller) from a tick hook, and drops console input while
  there are none and for 250 ms after the first. The tools wait 0.3 s after
  opening the port before sending. Until 2026-12-29 the sign of a closed port
  was a TX FIFO full for 20 ms. That missed an echo that came back within
  the tick in which the port was opened (on the Tab5, letters of the log in
  a note), and a screen dump, which keeps the FIFO full, set it off, so that
  a key or a command after a dump could be lost. The start no longer logs as the host
  takes the board back, which is what put text in the FIFO at that moment.
