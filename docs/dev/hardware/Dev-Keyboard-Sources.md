# Keyboard sources on the device

Written for people working on ESPuur200's code or hardware.

## The serial console

Keys come from the serial console and, since 13h, from a Bluetooth LE
keyboard (below), both at once (`hal_keys.c`): the USB Serial/JTAG driver is installed so that input can
be read with a timeout, and the console's output moves onto it (with no host
listening, output is dropped after a short wait rather than blocking). The
bytes go through `e200_keyseq` (`core/src/keyseq.c`), a portable decoder of
what xterm-style terminals send: UTF-8, control characters as Ctrl chords
(0x00 is Ctrl+Space, 0x1C is Ctrl+\\), CR, LF and CR LF each as one Enter,
Esc and a key as Alt with that key, the CSI and SS3 forms of the cursor,
editing and function keys up to F10, xterm's modifier parameter, and the
"CSI u" form of fixterms and kitty (`ESC [ code ; modifier u`, any key by
its code point), for chords that have no byte of their own: Ctrl+Alt+= for
the brightness, Ctrl+Enter, Ctrl+Backspace, or Ctrl+] while 0x1D is the
dump request. `tools/device_screenshot.py` sends that form for those
chords.
Sequences it does not know (F11, F12, mouse and focus reports) are dropped
whole rather than typed. A lone Esc is told from the start of a sequence by
a 30 ms gap. `test_core` checks it, including that what the terminal app
sends for each key decodes back to that key.

## HID keyboards and BLE

The keyboard (13h). A HID keyboard reports only which keys are down: a
modifier byte, a reserved byte and up to six usages (the boot format, which
BLE keyboards also use in report mode). `e200_hidkbd`
(`core/src/hidkbd.c`, no HAL, tested in `test_core`) is shared by every
board: it finds the keys newly down, maps them through the US or JIS layout
(`E200_KEYBOARD`), applies Caps Lock (letters only), and repeats the last
key held after 500 ms at 33 ms, as a PC does; a caller that falls behind
gets one repeat, not a burst. Plain typing comes out as text with Shift
applied and no modifiers, as from the simulator and a terminal; a Ctrl or
Alt chord names the unshifted key and keeps Shift (Ctrl+Shift+S is `s`
with both). A report of all 0x01 usages (too many keys down) changes
nothing. On a JIS keyboard Hankaku/Zenkaku (0x35) and Katakana/Hiragana
are the Kana key, the yen key gives a backslash (so Ctrl+\ works from it),
and Shift+0 gives nothing; LANG1 (Kana on a Mac) is the Kana key in either
layout. Keys held with the GUI key give nothing.

`hal_keys.c` takes keys from one FreeRTOS queue: a reader task moves the
console's bytes into it (at most 126 per item, blocking when the queue is
full, so the driver's ring fills and the upload flow control works as
before), and the keyboard code posts reports into it as they are. The
editor's task decodes both and waits on the queue until the next key, the
caller's deadline or the next repeat. Bytes for a console command (screen
dump, uploads) are read from the same queue; keyboard reports that arrive
during one are dropped and every key counts as up.

`ble_keyboard.c` uses ESP-IDF's HID host on NimBLE. ESP-IDF builds the host
only with NimBLE's HID service, which needs the GATT server and so the
peripheral role, though only the central role is used. A task scans until
it sees a keyboard to take. The scan is fast (active, 30 ms in every 120) in
the first two minutes after start-up and for 30 s after a keyboard goes
away, and slow (passive, 60 ms in every 1.28 s) the rest of the time, since
the fast scan alone cost about 27 mA at 5 V, awake or in short idle, for as
long as a bonded keyboard was away (measured 2026-11-19). The slow scan
still sees a keyboard advertising to reconnect or in pairing mode within
about 1.3 s; the choice of keyboard reads the advertisement only, never the
scan response, so a passive scan finds what an active one does. In short
idle the slow scan is slower still (passive, 120 ms in every 5.12 s,
`port_power_idle`): there, with Wi-Fi off, the 1.28 s scan cost about 7 mA
at 5 V (15.8 mA median, 15.2 mean, against 8.7 mA with the source `i2c`),
and the idle pace brings it to 13.0 mA mean, with spikes to about 26 mA in
the second that holds a window and about 10 mA between them; that 1.3 mA
above the source `i2c` stays while BLE is on (2026-11-26). With Wi-Fi still
up (the first 5 minutes of short idle), the idle pace costs about 5.5 mA:
21.4 mA mean against 15.9 mA with the source `i2c` (two runs of 90 s each;
on 2026-11-19 the 1.28 s scan cost 11 mA there, 28.1 against 17 mA). The
scan costs more beside Wi-Fi than without it (4.3 mA), perhaps because the
two share the radio. A 120 ms window
holds at least one of a ZMK keyboard's advertisements (every 100-150 ms),
so the window after the keyboard comes back finds it: in 6 trials on the
bench it was connecting 2.3-6.0 s after the ZMK board was switched to
Wireless mode, its own restart included. A scan under way when the screen
goes off or on keeps its pace until it ends (30 s). A keyboard
to take is: one it
is bonded to, advertising (also directed) to be connected again, or one
advertising the HID service or a HID appearance in discoverable mode,
while pairing is allowed: while no keyboard is bonded, and in the first
two minutes after start-up, so that a neighbour's keyboard in pairing mode
is not taken later. It then opens the device through the HID host, which
connects, starts security and reads the report maps.

Setup's Bluetooth row (`e200_hal_ble_kbd_state`, `_forget` and `_pair` in
`hal.h`, built in `ble_keyboard.c`, stubs in `keyboard.c` for a build
without BLE) shows the keyboard and acts on it at once, outside the
settings file. Its name, which NimBLE's bonds do not keep, is written to
NVS (namespace `e200kbd`) when a keyboard with a new name opens, so that
the row can name it while it is away; a bond made before names were kept
shows as "A keyboard" until it next connects. **Pair new** opens a
two-minute pairing window with the fast scan, drops the link to the
keyboard in use, and passes over the bonded keyboards meanwhile: a ZMK
keyboard advertising to reconnect sets the same flags as in pairing mode,
so the old keyboard would otherwise come straight back. The first new
keyboard opened in the window replaces every other bond; if none comes,
the window ends and the bonded keyboards are taken again. **Forget**
clears every bond and drops the link, then allows no pairing until Pair
new or the next start: the forgotten keyboard still holds its half of the
bond, and without the hold its reconnecting would be taken as pairing at
once (no bond means pairing allowed). At the next start the first two
minutes allow pairing again, so a keyboard not cleared on its own side may
pair again then. The bench command `0x1D P f` still clears the bonds
without the hold.

Two faults in ESP-IDF v6.1's HID host on NimBLE (`nimble_hidh.c`) kept
every key from arriving; both were found with the scripted keyboard below.
A misplaced brace from the commit "Address review comments for hidd / hidh
code" makes service discovery skip every characteristic of the HID
service, so a keyboard opens with no reports. v6.1.1 fixes it ("Fix nimble
HID service discovery"), and the project moved its pin to v6.1.1 for it
(2026-11-16; for one commit before that, an override component built
v6.1.1's file on v6.1). The second fault is still there in v6.1.1: the host starts security when
the link comes up but reads the services at once, and a keyboard that
lets only an encrypted link read its report map (HOGP asks for that) gives
an empty one. NimBLE's `GATTC_AUTO_PAIR` does not help, since pairing is
already under way when the read fails. The port wraps the host's call to
`ble_gap_connect` (`-Wl,--wrap`), so that the link's events reach
`ble_keyboard.c` first: it starts encryption itself and passes the connect
event on only once the link is encrypted (240-270 ms after connecting to a
bonded keyboard); a failure or a drop before that reaches the host as a
failed connection. The host's own security request then fails harmlessly
as already done (it logs a warning). A keyboard that has lost its half of
the bond is paired again while pairing is allowed and dropped otherwise,
and the same holds when one asks to pair again. The open call also
returns before the host's open event, so the task counts the keyboard as
connected from just before the call (and again not connected if it fails);
before, it scanned again, found the keyboard's last advertisement and tried
to open it a second time. A close event during the call counts too: the
first fix set the flag after the call returned, which undid a close that
came while the host was still subscribing to the reports, and the board
never looked for the keyboard again (found with the ZMK keyboard, K6,
2026-11-19). Two more such races were found with ZMK restarted at set points of
the board's connect (2026-12-12). When the link drops while the host is
still reading the services, the host still reports the open as a success
and never closes the device, so the next open of the same address failed
with "Already Connected": the task now sees the open succeed with no link,
counts the keyboard gone and frees the host's device before the next open
(`esp_hidh_dev_free_inner`, from ESP-IDF's private header, as the public
free does nothing). And NimBLE reports a link the board opened only once
it has read the peer's version and features; one lost before that
(0x3E) gives only a disconnect event, NimBLE tries the connection again
by itself, and the host, never told, waited for good ("CLOSE received for
unknown device"). The wrapper now notes when a connection is awaited,
and a disconnect before its connect event cancels NimBLE's retry and
reaches the host as a failed connection. The HID host connects with NimBLE's default timing, which the
controller makes a 50 ms interval; the wrapper gives it a 15 ms interval,
peripheral latency 30 and a 4 s supervision timeout instead (what ZMK and
Zephyr's HID defaults ask for), since ZMK's own request was seen to land 2
to 45 s after connecting, and until then keys were slower and the service
discovery took 3 s instead of about 1. A keyboard that wants other values
asks for them as before. The HID host sets
pairing up for a passkey typed on this side and injects a fixed one; the
device has nothing to type it on, so the port changes that to Just Works
(no input, no output), with Secure Connections, bonding, and the
encryption and identity keys both ways. Bonds are kept in NVS (four at
most; a keyboard that lost its bond may pair again). Keyboard reports of
at least 8 bytes go to `hal_keys.c`; a shorter or N-key bitmap report is
logged once and not understood. When the keyboard goes away every key is
let go and the scan starts again. The log names the keyboard but gives only
the last two bytes of its address. A keyboard with a resolvable private
address is not recognised when it reconnects unless it advertises to this
device directly (the port has no resolving list); not seen yet.

Memory is the cost of BLE. The controller takes about 28 KB of internal RAM
when started (33.5 KB before advertising, BLE 5 features, the test mode and
most of the duplicate filter were turned off, with at most three
activities), and about 19 KB of static RAM; the HID host's event task and
NimBLE's host task about 9 KB more. NimBLE's own allocations and the keyboard
task's stack are in PSRAM. That left 57 KB of internal heap at worst after
the first flush, because ESP-IDF serves every `malloc` of up to 16 KB from
internal RAM first, and the editor's small buffers took 64 KB of it. With
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` at 2 KB they go to PSRAM (the editor
then takes 19.5 KB); drivers that need internal or DMA memory ask for it.
Typing did not get slower measurably: in `tools/ime_bench.py` with BLE
scanning, a warm conversion is 48 ms median from Space to the end of the
flush (p90 67-70, worst 74; 45-48 in 13g), a key while composing 14 ms
(p90 16, worst 40), a candidate list 25 ms, and cold conversions are as
before.

Memory with Wi-Fi, BLE scanning and the dictionary, after the first flush:
internal heap free 138,339 B (minimum 106,308, largest block 65,536), PSRAM
4,269,472 B free; while completion requests ran, 98,732 B at the lowest.
Completion with BLE on: the TLS handshake 1,615 ms; a full suggestion 3.49 s
after the pause on a new connection and 0.83-0.91 s on the kept one (four
requests). Image 2.2 MB of 4 MB.

Tried with a scripted keyboard: a Seeed XIAO nRF52840 running CircuitPython
10.3.2 with `tools/ble_kbd/code.py` (a keyboard-only report map, report ID
1, key codes up to 0xFF so that LANG1 is in range), driven over USB by
`tools/ble_keyboard.py`, which also reads the board's log. It pairs with
Just Works and bonds; the link runs at the 30 ms interval the XIAO asks
for, with no peripheral latency. Key to display (from the command leaving
the dev machine to the board's `[e200-lat]` line arriving back, 200 keys
at random gaps, completion off): 34 ms median, p90 54, worst 88, of which
the board's own part, from the report reaching `hal_keys.c` to the end of
the flush, is 9.6 ms median (p90 12.8); the USB legs take about 3 ms. With
the board asking for a 15 ms interval it was 24 ms median, p90 34, worst
56; the port left the interval to the keyboard then (since K6 it connects
at 15 ms, above). Reconnecting
(three times each): from the keyboard advertising again to the board
finding it 0.01-0.3 s, and to the keyboard open 2.2-2.8 s, whether the link
was dropped or the keyboard was quiet for 5 or 30 s; after the keyboard
restarts, 6.8-7.2 s from its reset (4.4 s of that its own start-up). Of the
2.4 s, connecting takes about 0.9 s and encryption 0.25 s, and the rest is
the HID host discovering and reading the services, which it does again on
every connection (NimBLE's GATT cache is not used). After the board
restarts, the keyboard is back 2.8-5.2 s after the editor is up, depending
on when the keyboard notices that the old link is gone (4 s supervision
timeout). The first key after a reconnection arrives as quickly as any
other. Japanese input works from it (Kana, romaji, Space, Enter), and so
do keys the console cannot send, such as Ctrl+Enter. With the keyboard
connected, completion took 2.98 s on a new connection (1.73 s connecting
and TLS) and 1.29-1.58 s on the kept one (three requests); internal heap
132,347 B free afterwards, 95,648 B at the lowest, largest block 57,344 B.

CircuitPython on the XIAO has three traps: its BLE file-transfer workflow
holds the only advertising set until `boot.py` turns it off; its
`advertising` flag can stay set after an advertisement became a connection,
so the script restarts advertising itself whenever the link goes; and after
a soft reload (Ctrl+D) its advertisement may not go out at all, so the tool
restarts it with a hard reset (`reset`). The XIAO's own bootloader carries
SoftDevice S140 7.3.0, which CircuitPython's build for this board (S140
7.0.1) works with.

USB keyboards are not done. ESP-IDF 6.1 no longer includes the USB Host
Library; it comes from the component registry (`espressif/usb`, and
`espressif/usb_host_hid` for HID), so it adds a downloaded dependency to
pin. The board's 5 V output for the keyboard (the AXP2101 and AW9523B lines
behind BUS_OUT and USB OTG) has to be confirmed against M5Stack's sources,
and while the Type-C port is a USB host the console and flashing need a
USB-serial adapter on Port C (G17/G18).

## Keyboard plan: a keyboard controller on I2C (decided; the I2C source built)

The Palmtop's keyboard gets its own microcontroller, which scans
the keys and sends HID boot-format reports to the ESP32-S3 over I2C with an
interrupt line. The reasons:

- Memory. A BLE keyboard costs the main chip about 57 KB of internal RAM
  (above), more than half of what is left for MicroLink and SSH. I2C costs
  almost nothing: the driver is already there for the power chips. A USB
  host has not been measured (an estimate is 10-20 KB) and takes the
  ESP32-S3's only USB port.
- Wake-up. The interrupt line can wake the main chip from sleep; a BLE
  radio that is off cannot.
- The keyboard can become its own project: I2C inside this device, BLE and
  a USB cable to any other computer.

The controller is an nRF52840 (prototype board: Seeed XIAO nRF52840) with
ZMK as its firmware and an I2C output to be added to it. Considered and
dropped: the nRF54L15 (no USB), the ESP32-C3, C6 and H2 (their USB port is
serial/JTAG only and cannot be a keyboard), and any ESP32 for the current
it draws while holding a BLE connection.

On the main chip every source (I2C and BLE now, a USB host perhaps later)
posts boot reports into the queue in `hal_keys.c`, and `e200_hidkbd`
decodes them all. The settings choose which run; see "Keyboard sources"
below.

The I2C side is built first against M5Stack's Tab5 Keyboard (70 keys in a
14 × 5 matrix, STM32F030, 3.3 V, address 0x6D, an interrupt pin; firmware
under MIT in `m5stack/M5Tab5-Keyboard-Internal-FW`). Its protocol, read
from the protocol sheet (V1.0) and the firmware source:

| Register | Access | Content |
|---|---|---|
| 0x00 | R/W | Interrupt enable: bit 0 normal mode, bit 1 HID mode, bit 2 character mode (default 0x07) |
| 0x01 | R/W | Interrupt status, the same bits; writing 0 clears it and lets the line go high |
| 0x02 | R/W | Events queued in the current mode, 0-32; one less after each event read; writing 0 empties the queue |
| 0x03 | R/W | LED brightness, 0-100 (default 20) |
| 0x10 | R/W | Mode: 0 normal, 1 HID, 2 character; changing it empties the queue |
| 0x11 | R/W | LED mode: 0 the firmware's status lights (default), 1 the colours from 0x60 |
| 0x20 | R | Normal-mode event, 1 byte: bit 7 pressed, bits 6-4 row (0-4), bits 3-0 column (0-13); 0xFF when the queue is empty |
| 0x30 | R | HID-mode event, 2 bytes: modifier, key code; 0xFF 0xFF when empty |
| 0x40, 0x50 | R | Character mode: length, then modifier and up to 9 characters |
| 0x60 | R/W | LED colours, 7 bytes: B, G, R of the first LED, a pad byte, B, G, R of the second |
| 0xFE | R | Firmware version |
| 0xFF | R/W | I2C address |

Every setting but the address goes back to its default at power-up.
`i2c_keyboard.c` turns the two LEDs off each time it finds the keyboard
(LED mode 1, the colours 0, the brightness 0).

The interrupt line is high at rest, goes low when an event is queued and
stays low until the status register is cleared; it goes low again if
events are still queued.

The register frame suits this project and its own keyboard will copy it.
The HID mode does not suit an editor:

- An event is one modifier byte and one key code, not the set of keys down.
- A release is key code 0 and does not say which key, so letting one key
  go while another is held ends the held key's repeat.
- There is no Shift key. Aa and Sym are sticky layers inside the firmware,
  which adds Shift to the modifier for symbols by itself; Shift with an
  arrow key cannot be typed. Only Ctrl and Alt are real modifiers.
- There are no function keys, and the editor's screens are on F1-F10.

The normal mode loses nothing (every key's press and release, including
Aa, Sym, Ctrl and Alt), so the test bed uses it, with a key map on the
port's side that keeps the set of keys down and builds boot reports: Aa as
Shift and Sym as a layer for F1-F10 and the missing keys. The addresses
are the firmware source's (`user_i2c_reg.h`, which also has a
firmware-update register at 0xFD). The Tab5 Keyboard itself works on the
CoreS3-Lite (2026-11-21, below).

The project's own keyboard queues whole 8-byte boot reports in the same
frame, which ZMK already makes for USB and BLE. It adds one mode and two
registers:

| Register | Access | Content |
|---|---|---|
| 0x00, 0x01 | R/W | Interrupt enable and status: bit 3 is the report mode's |
| 0x02 | R/W | Reports queued, 0-32 |
| 0x10 | R/W | Mode 3: boot reports (setting it empties the queue) |
| 0x70 | R | The oldest report, 8 bytes (modifiers, 0, six key codes), taken off the queue by the read; all 0xFF when it is empty |
| 0x71 | R | From version 17 (0xFE) on, the battery behind the keyboard's gauge, 4 bytes: percent, flags (bit 0: the gauge answered; bit 1: USB power), millivolts, low byte first. All 0 from a keyboard without a gauge |

The ESP32-S3 reads 0x71 every 30 seconds (`port_keyboard_battery`); only
the [Palmtop](Port-Palmtop.md)'s board file uses it, for the battery in the
status row.

A read of a register is a write of its number, then a read after a
repeated start. Empty is told by the second byte, which is 0 in every boot
report.

`i2c_keyboard.c` (step 2 below, done 2026-11-17) runs this on its own bus
on Port A (SDA G2, SCL G1, 100 kHz, the chip's own pull-ups). While nothing
answers at 0x6D, a task probes once a second; a probe that finds nothing
logs nothing. When a device answers, the task reads its version, sets mode
3 and reads the mode back. The Tab5 Keyboard ignores the write (it takes
modes 0-2 only), so the task then sets its normal mode, 0, and reads the
mode back again; a device that takes neither is left alone. In mode 0 the
task reads register 0x20 one byte at a time (0xFF when empty; interrupt
bit 0) and the core's `e200_tab5kbd` (`core/src/tab5kbd.c`) makes each
press or release into a boot report: it keeps every key held with the
usage it had when pressed, Ctrl and Alt as modifiers, Aa as Shift while
held, a tap of Aa alone as Shift for the next key and a second tap as Caps
Lock (sent as a press and release of the Caps Lock usage), and Sym as a
layer with the second symbols printed on the keys, F1-F12 on the top row,
Page Up and Down, Home and End on the arrows, the screen-off key (usage
0x66, Keyboard Power) on Del, Insert on Backspace and the
launcher (F20) on `&`. Keys whose
printed symbol is shifted (`+`, the row of `! @ #`, `_`, and Sym's `? < >`)
carry Shift in the report while held. The usages are US ones. Checked
2026-11-19 with the XIAO stand-in playing the Tab5 Keyboard (`tab5 1` in
the sketch: it ignores modes above 2 and serves single events at 0x20),
and on 2026-11-21 with the Tab5 Keyboard itself, wired to the M-Bus as in
docs/user/devices/Device-CoreS3-Lite.md, with its own firmware: the board finds it in matrix mode and
typing works well. The interrupt line comes in on Port B's G8
(`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO`): a falling edge wakes the task,
which reads the count and the reports until the count is 0, then writes 0
to the status. As on the Tab5, the keyboard sets the status bit again at
once if a report came in meanwhile, so the line stays low and the task
goes round again; an edge between reading the level and waiting is kept
by the semaphore the interrupt gives. Without an edge the task still reads
the count once a second, which notices a keyboard that has gone and any
edge that was missed. With the option at -1 (no line) it polls the count
every 5 ms instead. The reports go into `hal_keys.c`'s queue as the BLE
keyboard's do. Three failed reads in a row, 5 ms apart, mean the keyboard
is gone: every key goes up and probing starts again. It costs about 1 KB of internal RAM (the bus driver; the
task's 3 KB stack is in PSRAM): internal heap free after the first flush
135,111 B, with BLE scanning and Wi-Fi as in 13h.

The stand-in is the XIAO nRF52840 with an Arduino sketch
(`tools/i2c_kbd/i2c_kbd.ino`, Seeed's nRF52 core 1.1.13) that takes report
lines over USB serial as the CircuitPython BLE script does, and is driven
by `tools/i2c_keyboard.py`. CircuitPython could not do it: its nRF port has
no I2C target module. The core's `Wire` library could not either: as a
target it passes on what was written only at a STOP, so it cannot tell
which register a write-then-read asks for. The sketch drives TWIS0 itself
and takes the register number at the READ event. Results on the bench
(2026-11-17), with the XIAO wired to Port A by loose wires:

- Typing, F-keys, Japanese input (F9, romaji, Space, Enter) work; no bus
  errors over some 14,000 transactions.
- Key to display 15.7 ms median, p90 19.5, worst 61 (200 keys); the board's
  own part 10.7 ms median. The other 5.4 ms is USB both ways, the XIAO and
  the wait for the next poll (2.5 ms on average). BLE, for comparison: 34
  ms median at the keyboard's 30 ms interval.
- A key held while the keyboard went away stopped repeating; the board saw
  it gone about 20 ms later and found it again within the probe interval.
- With the interrupt line (same day, sketch version 2): key to display
  13.4 ms median, p90 16.5 (200 keys); the part off the board fell from
  5.4 to 3.2 ms median, the 5 ms poll's wait gone. Idle traffic fell from
  200 reads a second to one. A keyboard that goes away is now seen at the
  next once-a-second read (220 ms in the runs, by chance of timing), and
  its held keys still go up. Typing and Japanese input as before; no bus
  errors. The polled build (`-1`) builds clean.

Next steps, in order:

1. BLE half of 13h, scripted: a XIAO nRF52840 on the dev machine's USB
   running CircuitPython with a script that takes key names over USB
   serial and sends them as a BLE HID keyboard (ZMK cannot take keys from
   the host). Done 2026-11-16 (results above, where it found two faults in
   ESP-IDF's HID host). Pairing a keyboard by hand is still to be
   tried.
2. I2C source in the port (`i2c_keyboard.c`), with the same XIAO as a
   stand-in that queues boot reports in the frame above. It is wired to
   Port A (G2 SDA, G1 SCL, ground; not the 5 V wire while the XIAO is
   powered from USB), which has no wire for the interrupt, so the port
   polls at first; the interrupt goes to a Port B pin later. Done
   2026-11-17 (results above), and the interrupt the same day: XIAO D2
   to Port B's G8 (PB_IN), open drain on the XIAO's side with the
   ESP32-S3's pull-up; G8 is free on the CoreS3-Lite and can wake the chip
   (an RTC GPIO), which is not used yet.
3. The source setting and the Kconfig switches; internal heap measured
   for each configuration. Done 2026-11-17 ("Keyboard sources" below).
4. The Tab5 Keyboard in normal mode with the key map. Built 2026-11-19
   (above) and checked with the stand-in; the keyboard itself, bought the
   same day, tried on the CoreS3-Lite 2026-11-21 and works well.
5. ZMK on the XIAO with an I2C output. Planned 2026-11-19 ("Keyboard
   firmware" below).
6. USB host last; it may be dropped.

## The source setting

The setting `E200_KEYBOARD_SOURCE` (core `settings.c`: `i2c`, `ble`,
`any` or `none`; empty when not set) names the keyboard sources the board
starts. `port/components/e200port/keyboard.c` reads it with the layout
(`E200_KEYBOARD`) once, after the flash partition is mounted, and calls
the chosen sources' start functions and no others, so a source not chosen
has no task, no driver and no heap. `any` starts every source in the
build, so that whichever keyboard is there types without the file being
changed: the I2C source probes Port A once a second and BLE scans for its
bonded keyboard. It is meant for one keyboard at a time: both sources post
into one decoder, so keys held on two keyboards at once would mix up, and
a keyboard going away lets go of every key. The serial console's keys work
with any choice, `none` included. Without the setting the build's default
runs (`CONFIG_ESP200_KEYBOARD_DEFAULT_*`, `any` unless changed; the final
device will want `i2c`, to keep BLE's heap free). A setting that names a source the build leaves out is
logged (`keyboard: this build has no ble keyboard; using i2c`) and the
default runs instead, so a settings file shared between builds cannot
leave the board without its keyboard. The log line `keyboard: source i2c,
layout us` says which one runs.

Each source has a Kconfig switch, `CONFIG_ESP200_I2C_KEYBOARD` and
`CONFIG_ESP200_BLE_KEYBOARD`; a source switched off is left out of the
build (`port/components/e200port/CMakeLists.txt` drops its file, and BLE's `--wrap` goes with
it). The BLE switch depends on NimBLE's HID service, so it goes when
Bluetooth is turned off, and only that removes Bluetooth's own static RAM
and code. `port/cores3/sdkconfig.no_ble` holds that one line, to be added
after the defaults in a build directory of its own:

```sh
idf.py -C port/cores3 -B build_no_ble -D SDKCONFIG=build_no_ble/sdkconfig \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.no_ble" build
```

Measured on the CoreS3-Lite (2026-11-17), with Wi-Fi joining and the
dictionary open, internal heap free after the first flush (minimum so far,
largest block), and the image:

| Build | Source | Internal free | Minimum | Largest | Image |
|---|---|---|---|---|---|
| Both sources, Bluetooth on | `i2c` | 172,231 | 140,200 | 98,304 | 2,262,928 |
| Both sources, Bluetooth on | `ble` (scanning, one bond) | 135,743 | 103,712 | 63,488 | 2,262,928 |
| Both sources, Bluetooth on | `none` | 173,279 | 141,248 | 98,304 | 2,262,928 |
| Both sources, Bluetooth on | `any` (I2C keyboard found, BLE scanning) | 134,695 | 102,664 | 61,440 | 2,262,928 |
| Bluetooth off (`sdkconfig.no_ble`) | `i2c` | 191,943 | 159,912 | 118,784 | 2,016,400 |
| I2C source off | (not run) | | | | 2,258,752 |

So BLE costs 36.5 KB of heap when started and 19.7 KB of static RAM
whenever Bluetooth is built (56 KB in all, as estimated in 13h), plus 246
KB of image; the I2C source 1 KB of heap and 4 KB of image. The build
without Bluetooth with `E200_KEYBOARD_SOURCE=ble` fell back to I2C as
above. With `any`, the XIAO typed over I2C, then (switched to
CircuitPython) over BLE, then over I2C again, into the same note with no
change to the settings or a restart.
