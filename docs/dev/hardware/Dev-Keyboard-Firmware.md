# Keyboard firmware (ZMK)

Written for people working on ESPuur200's code or hardware.

Planned 2026-11-19. Built so far (K0-K4, on the bench XIAO since the
same day): the workspace, the test shield, the command port, the I2C
link and ZMK's reports on it, the mode switch and the sketch's bench
protocol, described below; K5, the bench checks in I2C mode; and K6, the
Wireless mode with the ESPuur200's BLE source, checked. The keyboard's nRF52840 runs ZMK,
which already makes boot-format reports for USB and BLE, with an I2C output
added.

**Layout of the code.** ZMK is pinned at a release and stays unchanged
apart from patches kept in this repository and applied by a script, so no
public fork is needed. Under `keyboard/` (to move to a repository of its own
when the keyboard stands alone):

- `keyboard/patches/`: four small patches. ZMK's outputs are a fixed list in
  `endpoints.c` (USB and BLE), which a module cannot extend, so the first
  adds a third output that hands each keyboard report to a hook. The second
  adds a hook that keeps BLE from advertising. The third starts advertising
  afresh every 10 s while no host is connected (2026-12-12, below). The
  fourth saves a change of output or profile at soft off (the ON key,
  below).
  `keyboard/patches/zephyr/` holds one over ZMK's Zephyr: its nRF TWIS
  driver did not build with `CONFIG_PM_DEVICE`, which soft off selects
  (the ON key, below).
- `keyboard/zmk-e200/`: a Zephyr module with the I2C output, the mode
  switch, the ON key's behaviour and a test key injector.
- `keyboard/config/`: the board overlay (XIAO nRF52840 first) and the
  keymap.

**Modes.** A three-position slide switch:

| Position | What runs |
|---|---|
| Off | The supply is cut |
| I2C | The I2C target at 0x6D with the interrupt line. BLE never advertises, so no host connects and the radio does not transmit (it is enabled, as Zephyr's settings need; K3). USB still enumerates when a cable is in, but reports go to I2C only |
| Wireless | Stock ZMK: USB when a cable is in, otherwise BLE with its profiles, the ESPuur200's BLE source being one of them |

The I2C and Wireless positions are read at start-up on a GPIO, and moving
between them restarts the chip (well under a second), so the mode never
changes within a run. Meanwhile the ESP32-S3
sees the keyboard gone, lets go of every key and finds it again within its
once-a-second probe, as it already does. On the bench XIAO the pin has a
pull-up and the switch grounds it for Wireless; the Palmtop's Keyboard
Board drives it both ways (high through 100 kΩ, low), so its node has no
pull and the switch draws no current in either position.

**The display board in Wireless mode.** On the Palmtop the keys go to
another computer in Wireless mode, so the keyboard turns the display board
off: with `display-power-gpios` on the mode switch node (the display
supply's load switch), `src/mode.c` drives it on in I2C mode and off in
Wireless, as it reads the switch. The board's pull-up keeps the display
board on until then, so it is on for the moment the chip takes to start
and then loses its supply as it would at Off. While it is off, the bench
bridge drops what is sent to it rather than feed it through its RX pin
(`e200_display_powered()`); its RESET and G0 are open drain and harmless.
The bench shields have no such pin, and nothing changes for them.

**The I2C output** uses Zephyr's I2C target API on TWIS and serves the
frame in [Keyboard plan](Dev-Keyboard-Sources.md#keyboard-plan-a-keyboard-controller-on-i2c-decided-the-i2c-source-built) above as it stands: 0x00 and 0x01 interrupt enable
and status (bit 3), 0x02 the count, 0x10 mode 3, 0x70 the oldest report,
0xFE the version. It queues up to 32 boot reports and holds the line low
until the status is cleared. A full queue has its newest report replaced
rather than a report dropped, so a release is never lost. The report is
ZMK's 6-key HKRO keyboard report, whose body is the 8-byte boot report;
consumer (media) reports do not go over I2C for now. `i2c_keyboard.c`
needs no change; it may log the version to tell the ZMK firmware from the
stand-in.

**The bench bridge and testing without hands.** The module also does
what the stand-in sketch does for the bench, so the ZMK XIAO takes the
sketch's place on the same wires (Port A, G8, UART0, RESET and G0) and
`tools/i2c_keyboard.py`, `tools/board_port.py` and the PPK2 runs do not
change:

- A USB CDC port beside ZMK's HID speaks the sketch's protocol as it is:
  command lines answered with `ok` or `err`, the board's console framed
  with 0x1E and 0x1F, and the commands `bridge`, `run`, `boot`, `baud`,
  `raw`, `wake`, `uf2` (the restart into the UF2 bootloader that ZMK's
  `&bootloader` does), `gone` and `r HEX16` (a raw report, past the
  keymap).
- New commands `kbd press POS` and `kbd release POS` raise ZMK's position
  events, so the host types through the whole of ZMK (keymap, HID, output).
- The UART is uart0 receiving on D7 and UARTE1 sending on D6, as in the
  sketch (K4, below); D6 is let go between frames (input with no pull),
  so it does not feed the board when the board has no power; the 0xF8 wake
  bytes keep the sketch's timing. RESET and G0 are open drain on D8 and D9.
- ZMK prefers USB when a cable is in, so in Wireless mode on the bench keys
  would go to the dev machine instead of over BLE. A bench build leaves
  ZMK's USB HID out and keeps only the CDC port.
- Pins on the XIAO: D2 interrupt, D4 and D5 I2C, D6 and D7 UART, D8 and D9
  RESET and G0; of D0, D1, D3 and D10, one takes the switch's I2C/Wireless
  pole and the rest test buttons on direct GPIOs. A real matrix needs a
  larger nRF52840 module. Off cannot be tried on the bench, where the XIAO
  runs from the PC's USB.
- A restart of the nRF52840 (the switch moved, a flash, a fault) takes the
  bridge and the board's log down for that moment; RESET and G0 float
  meanwhile and the board's pull-ups hold them.

The sketch stays for playing the Tab5 Keyboard, on the other XIAO. In the
final device the same module is how the nRF52840 resets and flashes the
ESP32-S3.

**What K0 built.** `tools/zmk.py setup` makes the west workspace with
`keyboard/` as its top (`keyboard/config/west.yml`; `zmk/`, `zephyr/`
and `modules/`, about 3 GB, are git-ignored), installs Zephyr's Python
requirements into `~/.local/share/esp200/zmk-venv` and applies
`keyboard/patches/` (none yet) as commits over the pin. ZMK is pinned at a
commit on main (2026-11-13) rather than the v0.3.0 tag: v0.3.0 is on Zephyr
3.5, main moved to Zephyr 4.1 in December 2025, and the patches are to be
written once. The toolchain is Zephyr SDK 0.16.9 with only the ARM
toolchain (`~/.local/share/esp200/zephyr-sdk-0.16.9`), as ZMK's CI uses.
`tools/zmk.py build` builds for `xiao_ble/nrf52840/zmk` with the shield
`e200_test` (`keyboard/zmk-e200/boards/shields/`): four keys on direct
GPIOs D0, D1, D3 and D10 (positions 0-3: E, 2, 0, Enter), and positions
4-11 with no pin (Space, Shift, Backspace, the output, BLE bonds, the
bootloader). ZMK's USB name is "ESPuur200 test", and its USB is still the
legacy Zephyr stack, so the command port is a `zephyr,cdc-acm-uart` node
(`e200_bench_uart`) as in ZMK's own logging snippet. The port
(`src/bench.c`) has `st` (`ok zmk e200 v1 out=USB|BLE:n connected=0|1
up=MS`), `uf2`, `reset`, `kbd press POS` and `kbd release POS` (a
position event raised on the system work queue, so it goes through the
keymap as a scanned key does), `out usb|ble|tog`, `bt clear` and `bt sel N`.
`tools/zmk.py flash` and `i2c_keyboard.py flash` each find the other's
firmware by its `st` answer and send `uf2`, so the XIAO moves between the
sketch and ZMK without a button (sketch to ZMK checked). On USB it is five
interfaces: the board's Zephyr console (`-if00`, where a crash report
would go), HID (`-if02`) and the command port (`-if03`). Checked from the
dev machine on 2026-11-19: it pairs with BlueZ (Just Works, bonded, an
input device made from its HID service), taps go out over USB and over
BLE without errors, and it reconnects 4.2-8.5 s after a restart (BlueZ's
scan is most of it). The reports themselves were not seen: the dev
machine's only desktop is a remote one with no input devices, and its
`/dev/input` and `hidraw` nodes are root's. The image is 205 KB of flash and 55 KB of
RAM.

**What K1 built.** The I2C link (`src/i2c_link.c`, on when the device
tree has an `e200,i2c-link` node) serves the register frame of "Keyboard
plan" on the XIAO's I2C pins with the TWIS (`xiao_i2c` with compatible
`nordic,nrf-twis`, the `TWIS_SDA` and `TWIS_SCL` pin functions on D4 and
D5 and the nRF's pull-ups, as the sketch had them), with the interrupt line
on D2, open drain. Zephyr 4.1's driver (`i2c_nrfx_twis.c`, buffer mode)
was the open question: nrfx raises "write done" with the bytes written
before "read request" when a repeated start turns the write into a read,
and the TWIS holds the clock low until each buffer is given, so the
register number is known when the reply is asked for, even when another
interrupt delays ours. Both callbacks run in the TWIS interrupt under a
spin lock shared with the queue. A report is taken off the queue when the
read is asked for, not when it ends, since the driver passes nothing on
after that. Register 0xFE says 16 (`CONFIG_E200_I2C_LINK_VERSION`; the
sketch says 1-3). A full queue has its newest report replaced. The command
port adds `i2c st` (registers and counts of probes, reads and writes),
`i2c log` (the last 16 transactions, such as `W10=03`, `R70`, `P`), `i2c r
HEX16` (a report queued past the keymap) and `wake` (the line low for 20
ms). Checked on the bench 2026-11-19 with the board's bench UART build:
after `wake` the board left deep standby and made `P Rfe W10=03 R10 W02=00
W00=08`, then `R02 W01=00` once a second; two reports queued were read
as `R02 R70 R02 W01=00` each, and the line went high again. The board's
own log could not be read (the bridge is the sketch's), so whether it
logged the keyboard as found is not seen. The driver has a slip that does
not matter yet: its suspend path calls `shim_nrf_twis_disable()` without
its argument, which fails to build with `CONFIG_PM_DEVICE` on (ZMK's sleep
turns it on; K7).

**What K2 built.** The first patch
(`keyboard/patches/0001-endpoints-external-output.patch`) adds
`CONFIG_ZMK_ENDPOINT_EXTERNAL` to ZMK: while the module's
`zmk_endpoint_external_active()` returns true, `endpoints.c` hands each
keyboard report to `zmk_endpoint_external_send_keyboard()` and each
consumer report to `_consumer()` instead of USB or BLE, and drops mouse
reports. ZMK's own endpoint selection carries on underneath (USB with a
cable, BLE when connected), but its changes no longer clear the reports
while the external output is on: a first version let a BLE reconnection or
a profile switch put an empty report into the I2C queue, which lets go of
every held key on the ESP32-S3. The I2C link is that output
(`src/i2c_link.c`): the report body, 8 bytes with HKRO and 6 keys (checked
at build time), goes into the queue as it is, and nothing is queued until
the main chip has set the report mode, as a USB report goes nowhere with
no host. Consumer reports are dropped. The output was on from the start
(`CONFIG_E200_I2C_LINK_OUTPUT`) until K3's switch decided it (now on in
I2C mode and off in Wireless); on the
command port `out i2c` turns it on and `out usb|ble|tog` off, each letting
every key go on the side left and the side taken (one empty report each),
and `st` says `out=I2C(BLE:0)` and the like. `i2c st` adds the reports
queued, those made before the report mode, and the last read from 0x70;
`i2c log` shows each report read as `R70:MM.KK` (modifiers, first key).
The test shield has Right and Left at positions 12 and 13, keys that change
no text in the note. Checked on the bench 2026-11-19 from the keyboard's
side: Right and Left through the keymap were read as `R70:00.4f` and
`R70:00.50` with their releases, a key held across an endpoint change got
no extra report, and `out ble` then `out i2c` gave one empty report each
way. Not seen yet: the keys arriving in the editor, as the board's log
and screen need the bridge (K4).

**What K3 builds (2026-11-19, checked on the bench XIAO the same day).** The mode switch
(`src/mode.c`, an `e200,mode-switch` node) is read once at start-up,
before ZMK's BLE and the I2C link: active means I2C, inactive Wireless.
The test shield takes D10 for it (open, pulled up: I2C; to ground:
Wireless), so the bench XIAO with nothing on D10 runs in I2C mode, and
its Enter key (position 3) has no pin any more. A move of the switch
restarts the chip after 30 ms of debounce. In the Wireless mode the I2C
target is never registered and the line is left alone, so the ESP32-S3
finds no keyboard on I2C, and the I2C output is off (`out i2c` is
refused). For the bench, `mode i2c|wireless` on the command port restarts
in that mode whatever the switch says, and `mode switch` goes back to the
switch; the choice is kept in GPREGRET2, which a restart keeps and a
power-up clears (GPREGRET is the UF2 bootloader's), and a move of the
switch clears it too. `mode` alone says the mode, the switch and whether
it was forced, and `st` starts with `mode=`.

The second patch (`keyboard/patches/0002-ble-hold-off.patch`,
`CONFIG_ZMK_BLE_HOLD_OFF`) makes `update_advertising()` ask the module's
`zmk_ble_hold_off()` and not advertise while it says so. The plan was to
skip `bt_enable()` altogether, and the first build did that; it halted the
XIAO at every start-up. ZMK loads all settings in `main()`, and Zephyr's
`bt/` handlers run even before `bt_enable()`. With a bond stored, the GATT
hash commit compares the stored hash with one that cannot be computed yet
(PSA crypto is started by `bt_enable()`), calls `sc_indicate()`, and that
schedules `gatt_sc.work`, which only `bt_enable()` initialises; the system
work queue then calls a null handler. Zephyr's default fatal handler halts
the chip, and USB stops answering, so the XIAO could not be reached
without a double press of its reset button. Bluetooth is therefore
enabled in both modes and kept silent in I2C mode; what the enabled host
and an idle controller cost is for K7. The command port's firmware now
also has `CONFIG_E200_BENCH_FATAL_TO_UF2`: a fatal error restarts into
the UF2 bootloader, so that a bad image can always be replaced from the
command line.

Checked on the bench: in I2C mode the dev machine, bonded on profile 0,
stays disconnected and the board finds the keyboard; after `mode
wireless` the I2C target does not answer and the dev machine connects
(20-40 s after the restart, as BlueZ's background scan takes it); `mode
switch` goes back. ZMK sends to BLE only while its active profile is
connected, so a host bonded on another profile can be connected with
`out=USB` still; `st` shows the active profile and whether it is
connected (`ble=P/C`) and ZMK's preferred transport (`prefer=`). ZMK
picks USB while the cable is in, whose reports the bench build drops
(K4), so in the Wireless mode that build makes BLE the preferred
transport 2 s after the start. ZMK saves `bt sel` and `out` a minute
after the change (`CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE`), so a restart
sooner loses them. Not measured: the XIAO's current with the radio off,
as the PPK2 powers the board; for K7.

**What K4 builds (2026-11-19, checked on the bench the same day).** The sketch's
bench protocol in the module, so that the ZMK XIAO takes the sketch's place
on the same wires. `src/bridge.c` (an `e200,bench-bridge` node) receives
the board's console on uart0 (D7, RX only in its pinctrl, no pull, 460800
at start), in Zephyr's asynchronous mode with two 256-byte DMA buffers and
a 200 µs timeout: the legacy UARTE shim's interrupt-driven mode takes one
byte per interrupt, which at 460800 baud is a byte every 22 µs. The bytes
are counted by TIMER2 through PPI (`CONFIG_UART_0_NRF_HW_ASYNC`, which
Zephyr calls deprecated): the shim's default enhanced mode stops and
starts the receiver at every pause as long as the timeout, and when the
board's output came in bursts (its radio starting, about 1.3 s after each
start) a byte now and then began during the restart; the receiver took up
the middle of it, a framing error stopped it again, and a stretch of the
line came out bit-shifted, in a third of the starts. The sketch's single
continuous DMA receive never showed it on the same wires. An error stops
the shim's receiving; a lone one starts it again at once, while errors in
a row (the board in reset, in deep standby or without power, which leave
its TX line low or floating) wait 50 ms each time, about 20 restarts a
second, with `rx_errors=N/0xR` in `st` counting them. The shield's
`.conf` also has `CONFIG_UART_0_INTERRUPT_DRIVEN=n`, while the USB
command port keeps the interrupt-driven API, and
`CONFIG_UART_USE_RUNTIME_CONFIGURE`, which ZMK turns off, for `baud`. What
goes to the board is sent by a thread on UARTE1 through its registers (the
`uart1` node stays disabled), as the sketch does: the pin is driven high
and given to the UARTE before a frame and let go 50 ms after the last,
since letting go through a pinctrl sleep state would need
`CONFIG_PM_DEVICE`, which the TWIS driver does not build with. RESET and
G0 are open drain on D8 and D9 (`run`, `boot`). The command port
(`src/bench.c`) parses the 0x1F frames in its USB interrupt and puts
their bytes on a 1 KB queue to the board; when that queue is short of room
it stops reading USB until the thread has sent some, so the host waits
rather than losing bytes (esptool's stream). The board's bytes go to USB
with 0x1E doubled, and the port's own lines start with 0x1E while the
bridge is on; DTR going low ends the bridge. The sketch's `r HEX16`
(answered `ok T0 T1` in microseconds, for `latency`), `gone SECS` (the
TWIS target unregistered, then registered again in mode 0, with a `back
T` line), `bridge`, `run`, `boot`, `baud`, `raw` and the unsolicited `mode
N T` lines are there; `tab5` and `k` are not (the Tab5 Keyboard stays the
sketch's). Two differences: a full queue replaces its newest report rather
than answering `err full`, and `gone` does not hold up other commands.
`CONFIG_E200_BENCH_NO_USB_HID` drops the reports ZMK would send over USB
(through the external output), so on the bench keys never reach the
computer the XIAO is plugged into. `tools/i2c_keyboard.py` finds the ZMK
firmware as well as the sketch, and `tools/zmk.py` goes through the
bridge's pty while a bridge holds the port.

Checked on the bench with the board on the PPK2, the ZMK XIAO in the
sketch's place: the bridge carried the board's log through 17 starts with
no byte wrong; `flash-board` wrote the bench build twice (2 min 42 s each,
the hashes verified); `run` restarts the board; `latency` gave key to
display 14.7 ms median, p90 16.7, worst 38 (100 keys; the sketch's 13.7,
17.2 and 29 over 200); `gone` was seen by the board after 180-220 ms and
the keyboard found again 90-210 ms after it came back; deep standby at
5.0 mA was left by a key (`keys 'Right'`, woken by the keyboard line,
editor ready at 988 ms) and by `wake`, and after `ppk2.py cycle` the board
started and found the keyboard. The 600-key burst is K5's. Found on the
way, in the tools: `i2c_keyboard.py -p` now defaults to the bridge's
console while a bridge runs (`/dev/ttyACM0` was the PPK2, and a `latency`
run opening it made the PPK2 drop its output and the holder exit), its
`latency` and `gone` send `run` through their open keyboard port (the
reader on it took the answer from a second opener), and `zmk.py` expects
the port to go away after `mode ...`.

**What K5 found (2026-11-20, on the bench with the board on the PPK2).**
The ZMK XIAO in I2C mode, the board's bench build with
`CONFIG_ESP200_LATENCY_TRACE`. So that scripts type through ZMK's keymap
as scanned keys would, the test shield's keymap now has 91 positions: 0-13
as before, then A-Z (14-39), 1-0 (40-49), the punctuation keys (50-60,
GRAVE at 57), Tab, Esc, Ctrl, Alt, the arrows and editing keys and Menu
(61-72), F1-F10 (73-82), and LANG1, LANG2, INT1-INT5 and LANG5 (83-90).
`i2c_keyboard.py --keymap` reads the positions from the keymap file and
presses them (`kbd press POS`, modifiers first) instead of queueing
reports past the keymap (`r`). Both firmwares now time each report from
queued to the board's read of 0x70 (`i2c wait`). Results:

- Key to display, 100 keys each, the note emptied first: ZMK through its
  keymap 14.5 ms median, p90 16.5 (four runs 14.4-14.6), the same as ZMK's
  raw reports; the stand-in sketch on the same bench the same night 13.3
  and 13.5 ms (its 13.4 of 13h). The board's own part is 8.6 ms with
  either. The note matters: without emptying it, each run adds 100
  characters to the recovered note and the board's part grew to 17 and 21
  ms, so `latency` now empties it after F1 (K4's 14.7 was taken on a short
  note). The 1.1 ms between the two firmwares is not at the link: a report
  waits 2.0-2.1 ms median from queued to read with ZMK (1.0-3.9 ms) and
  1.95 ms with the sketch (whose clock counts in steps of 0.98 ms); the
  command port answers 0.2 ms slower in ZMK, and the rest is, by
  elimination, the board's trace line coming back through ZMK's bridge
  (UART receive with a 200 µs timeout, then USB). Neither path exists in
  the device, so ZMK costs nothing measurable over the stand-in for key to
  display.
- 600 keys in a burst (`burst`: 30 numbered lines of 20 keys, a capital
  and a comma in each, then the board's screen at the end and on each page
  from the top compared with the simulator's): none lost at 31, 45 and 57
  keys a second (every screen identical), lost from about line 10 at 95 a
  second (269 of 1,260 reports replaced in the full queue), and most of
  them at the command port's full speed of 463 a second (952 replaced).
  The board drains about 130 reports a second, some 60 keys, because the
  editor draws and flushes after every key (`core/src/app_run.c`) and the
  drawing grows with the note; above that rate the keyboard's 32 reports
  fill and a full queue replaces its newest, so taps go and no key is left
  held. 57 keys a second is three times the fastest typing, but the 13d
  burst over the console ("faster than it is handled") passed only because
  the console has a 4 KB ring. Since then (same day) the editor takes
  every key already waiting before it draws (`app_run.c`, for up to
  100 ms): none lost at 155 keys a second, 1-8 of 1,260 reports replaced
  at 231-232 a second, 127 at 307 and 368 at 496, where the I2C link and
  the reads of the report count are the limit rather than the drawing.
  Key to display 14.8-15.0 ms median, the board's part 8.9 ms (8.6 before):
  the look for a waiting key costs about 0.3 ms. A first build lost 0.6 ms
  more, as the look gave the CPU's speed back to power management and took
  it again, and waited one tick, which `ticks()` makes of 0 ms. `burst`
  now waits 2.5 s after the board goes quiet before it pages: the recovery
  copy of the unsaved text is written 2 s after the last change and holds
  keys while it is written (160-315 ms for a short note, 863 ms for the 30
  lines), and a page key in that time came after its screen dump.
- The keyboard going away with a key held (`--keymap gone -n 5`): seen
  gone after 178-221 ms, found again 106-191 ms after it came back. Once,
  after a burst run, the board's first probe at start-up missed the
  keyboard and the next, a second later, found it, after the editor's
  first flush; `start_with_keyboard` now takes the two in either order.
- Deep standby (0x1D `P` `s` over the bridge) and a key through the
  keymap, three times: woken by the keyboard line each time, editor ready
  at 1,025-1,033 ms, the note, the cursor and the unsaved text back. The
  waking key is not typed (the wake is a restart), as designed.
- Japanese keys through the keymap, on the US layout: LANG1, INT2
  (Katakana/Hiragana) and LANG5 switch Kana (日本語 from "nihongo", あい);
  INT1 gives `\` and `_`, INT3 `\` and `|`; LANG2, INT4 and INT5 do
  nothing; GRAVE gives a backtick. With `E200_KEYBOARD=jis`: GRAVE
  (Hankaku/Zenkaku) and LANG1 switch Kana, INT1 and INT3 as before,
  Shift+2 gives `"`. All as `hidkbd.c` decodes them; ZMK's 6-key report
  takes usages up to 0xFF.

**What K6 found (2026-11-19, on the bench with the board on the PPK2).**
The ZMK XIAO in the Wireless mode (`mode wireless`), on BLE profile 1 (the
dev machine has profile 0), and the board's bench build with the default
source `any`. Restarted with no bond, the board took ZMK's advertisement in
its pairing window, paired with Just Works and opened it: ESP-IDF's HID
host takes ZMK's report map (report IDs, keyboard and consumer reports),
and keys through ZMK's keymap (`zmk.py tap`) and as raw reports reached
the editor. For scripted keys over BLE, the command port's `r HEX16` now
sends the report through ZMK's HID to the connected BLE profile when the
I2C output is off (`err not connected` otherwise), and `bt drop`
disconnects the active profile; `tools/ble_keyboard.py` drives the ZMK
firmware as it does CircuitPython (through the bridge while one runs), with
no quiet cases in `reconnect`. Two board-side changes came out of it (BLE
source, above): connecting at a 15 ms interval with latency 30, and the
connected flag set before the open, as a drop during the open left the
board deaf for good. Measured with `CONFIG_ESP200_LATENCY_TRACE` in the
bench build, `ble_keyboard.py latency -n 100`: at the old 50 ms start the
whole run, key to display 48.6 ms median, p90 81, worst 111; at 15 ms,
29.9 ms median, p90 38, worst 61, of which the board's own part 13.1 ms
median (8.3 at 50 ms; not explained). The command and the board's line
pass the bridge both ways, which the CircuitPython runs did not. Opening a
bonded keyboard, from found to ready: 1.1-2.0 s (4.3-5.0 s at 50 ms; the
HID host's service discovery is a run of round trips). `reconnect -n 5`:
after `bt drop`, found 0.64-1.61 s and connected 1.68-3.46 s after the
drop, including one drop during the open; after a restart of the XIAO,
connected 5.5-6.2 s after its reset, found only 4.5-5.3 s after it,
because the board notices the old link gone at the 4 s supervision timeout
while ZMK advertises again after about 1 s. The first key after
reconnecting 28-58 ms. Profiles: `bt sel 0` leaves the board's link up and
its keys stop; `bt sel 1` and the next key reaches the board at once, with
no reconnection. A key woke the board from short idle (21 ms to the end
of the flush). Current with the keyboard connected at 15 ms, Wi-Fi up
(PPK2, 1 s means): editor waiting 113-121 mA, about 116 (93.5 mA with the
bonded keyboard away and the slow scan, 86 mA with I2C only); short idle
39-54 mA, mostly 40-45 (28.1 and 17 mA). ZMK asks for 15 ms whatever the
board connects with, so this is the steady state with this keyboard; a
longer interval in short idle (asked for by the board, at the cost of a
slower first key) is the obvious saving, not tried. Internal heap in the
bench build: 108,987 B free after the first flush, 68,128 B at the lowest
during a TLS handshake, largest block 32,768 B at idle; lower than 13h's
figures (138,339 B), not looked into.

**What 2026-12-12 found (ZMK not advertising again).** After the board
dropped the link (a restart, Setup's Pair new), ZMK sometimes never
advertised again: `st` said no host was connected, BlueZ and the board
saw nothing on the air, and only a restart of the XIAO brought it back.
The command port gained `bt conns` (Zephyr's connection objects, as
`state/role/..:xx:xx`), `bt adv` (advertising stopped and decided afresh,
`zmk_ble_adv_restart()`), `crash` (the last fatal error, kept over the
restart into UF2 in a `__noinit` record: reason, PC, LR, uptime, thread,
and the file and line of a controller assertion through
`bt_ctlr_assert_handle`) and `hog MS US [GAP]` (a thread that holds
interrupts off US microseconds at a time, GAP apart, for MS
milliseconds); the bench version is 6. What they showed:

- The silent state is a spare connection object (`1/0/..:ff:ff`) held for
  advertising while the controller sends nothing. `hog` reproduces it:
  interrupts held off 200 us or more just as ZMK starts advertising after
  a disconnection gave it 4 times in 4 (at 200 and 400 us), 100 us never
  (5 runs). Longer holds also trip the controller's assertions
  (`lll_adv.c:1180`, the radio not ready; `lll_conn.c:489`), which restart
  ZMK into UF2: these are the test's, not seen without `hog` since.
- The bridge did it on the bench. `e200_bench_from_board` put the board's
  bytes into the USB queue one at a time under a spin lock, which masks
  the radio's interrupt too: 748 us for a 256-byte buffer, measured with
  the cycle counter. It now copies runs up to each 0x1E (30 us), and 80
  restarts of the board with screen dumps going through the bridge had
  ZMK back every time. This probably also explains K6's board that did
  not find ZMK after a flash through the bridge (open points).
- ZMK's own recovery was missing: `bt adv` brought the silent state back
  at once, so the third patch does the same every 10 s while the active
  profile has no host (`CONFIG_ZMK_BLE_ADV_REFRESH`); with `hog` at 400 us
  the board was back 10-11 s after each of 5 drops.
- The command port itself went silent after some hours in the logging
  build. Zephyr's legacy USB stack has 4 transfer slots
  (`CONFIG_USB_MAX_NUM_TRANSFERS`); each CDC ACM port holds one to
  receive and one while sending, and `cdc_acm.c` drops a send that finds
  none, leaving that port silent until a restart. The shields' `.conf`
  now ask for 8 (the command port and the console need 4, the logging
  snippet's port 2 more).
- The board's side had two faults of its own, fixed in `ble_keyboard.c`
  ([Dev-Keyboard-Sources](Dev-Keyboard-Sources.md)): a link lost during
  the HID host's open, and one lost before NimBLE reported it up. With
  ZMK restarted at set points of the board's connect (0 to 1.5 s after
  it began), the board was back 3-6 s later every time.

One crash of ZMK's controller is not explained: at the board's
reconnect after a flash through the bridge, with the new copy, before
`crash` existed. Watch for it with `crash`.

**The ON key (2026-12-18).** `src/behavior_standby.c`
(`e200,behavior-standby`, on the LXM5x5's ON key through its sideband
kscan) puts the ESPuur200 into deep standby and then the keyboard off. A
press sends the ESPuur200's standby key, keyboard usage 0xA5, and the
release lets it go; once the key is out, ZMK's soft off turns the keyboard
off (on the release, as ZMK's own soft off does, since a key still held
would wake the chip at once), and a press of the ON key starts it again.
0xA5 is reserved in the HID tables, so other computers ignore it; Keyboard
Power (0x66), which the ESPuur200 already takes as the screen off, would
be Linux's power key, and the dev machine is bonded to the keyboards. The
board takes 0xA5 as `E200_KEY_STANDBY` (`core/src/hidkbd.c`), which
`hal_keys.c` keeps from the apps and `power.c` turns into deep standby, or
the screen off on a board without deep standby (the Tab5). Out means read
by the main chip on the I2C link (the queue empty, within a second), or
half a second over BLE or USB, where ZMK hands reports to work queues of
their own. On the link the key goes only while the main chip is reading
the keyboard (`e200_link_listening`: a read in the last 2.5 s; it reads
the count every second while it runs), so an ON press with the board
already in deep standby does not wake it; and the line is let go first
(`e200_link_off`), as the nRF keeps its pins as they are in System OFF.
To wake the board again, the link pulls the line low for 20 ms at each
start in I2C mode, so the keyboard turned on, from soft off, by its switch
or a reset, wakes the board from deep standby too. Over BLE nothing can
wake the board, whose radio is off in deep standby: it needs its own wake
(the CrowPanel's MENU button, the reset button), the compromise taken.
The LXM5x5 has no I2C link, so it goes over BLE or USB only; the own
device's keyboard is the one that will have both. The test shield has the
behaviour at position 92 (`zmk.py tap 92`), woken by a key on D0, D1 or
D3. Checked over BLE with the CrowPanel (2026-12-18): the board logged the
standby key and deep standby 0.7 s later, the XIAO left USB, and after
D0 and the CrowPanel's MENU both came back, the note recovered and the
keyboard connected again. ZMK saves a change of profile (`bt sel`) or
output only a minute later, and soft off did not save it first, so an ON
press within that minute lost the change (seen in that check: the XIAO
came back on its earlier profile); the fourth ZMK patch
(`0004-fix-pm-save-pending-settings-before-soft-off.patch`) saves both in
`zmk_pm_soft_off()`, checked on the LXM5x5 with Fn+S or Fn+A and ON at
once, back on the new profile each time. A long press of ON to wake the
LXM5x5 turned it off again as the key came up, the kscan reporting the
key still held at its first scan; a press in the first second after the
start is now let be with its release, checked with a 2 s press. Over the I2C link with the CoreS3-Lite
(the same evening): the board logged the standby key and left USB a second
later; D0 started the XIAO and its pulse woke the board 0.6 s after; and
an ON press with the board already in deep standby turned only the XIAO
off, the board staying asleep. The LXM5x5 with the CrowPanel over BLE
(the same evening): a press of its ON key put the board into deep standby
(the standby key, then deep standby 0.7 s later, its sleep screen at
once) and the keyboard off; ON again lit the red ON LED and the keyboard
came back; MENU woke the board, which found the keyboard 3 s after.

**Open points:**

- ~~Whether Zephyr's nRF TWIS target driver (buffer mode only) hands over
  the register number of a write-then-read before the read is served.~~
  It does (K1, above).
- ~~Whether ESP-IDF's HID host takes ZMK's BLE report map (report IDs, as
  CircuitPython's had).~~ It does (K6, above).
- Once in K6 the board did not find ZMK: after the board spent 4 minutes
  flashing (its link to ZMK lost), it started and scanned for 90 s without
  taking ZMK's advertisement, though the dev machine saw ZMK advertising
  on the bonded address and nothing was connected to it; a restart of ZMK
  and the board connected at once. Holding the board in its ROM loader for
  3 minutes and restarting it did not do it again (found 2.5 s after the
  start). Not explained; watch for it. Probably the bridge's copy holding
  interrupts off while the board's log poured through it (2026-12-12,
  above); not seen since that was fixed.
- ~~Keys faster than the board handles them (K5). The board takes about
  60 keys a second, as the editor draws and flushes after each key.~~ The
  editor now takes every key already waiting before it draws: about 200
  keys a second (K5, above). The keyboard still queues only 32 reports
  (16 keys), so a stall of the editor longer than about a second of fast
  typing would still cost taps; the recovery copy of a long note (863 ms
  for 30 lines) and a save come near it. A longer queue on the keyboard
  (1 KB per 128 reports; the count register goes to 255) is the remaining
  answer, not done.
- ~~The mode pin's pull-up draws about 0.25 mA while the switch holds it to
  ground.~~ The Palmtop's Keyboard Board drives the pin both ways
  (2026-12-13, above); the bench XIAO keeps its pull-up.
- Sleep in I2C mode. A wake from ZMK's system off restarts the chip and
  loses the key that woke it. With the ON key that costs nothing (its
  press is the wake, and the link's pulse at start wakes the ESP32-S3,
  2026-12-18, above), but any other key would be lost. Idle with
  interrupt-driven scanning may be low enough for the other keys; to be
  measured with the PPK2 powering the XIAO before deciding. The LXM5x5's
  current in soft off is not measured either: the PCF8575's pins as the
  matrix leaves them could draw through its pull-ups.
- The key matrix and keymap wait on the key layout. The Tab5 Keyboard
  cannot run ZMK (its STM32F030 has its own firmware).

## The Keyboard Board

The project's own board (`e200_keyboard`; rev A, keyboard plan K8): a Raytac MDBT50Q-P1MV2
(nRF52840) with the battery and its gauge, 82 keys in a 14 × 6 matrix, the
ON key, a thumbwheel that pushes in, the Off/I2C/Wireless switch, a
backlight and four indicator LEDs. It is the base of the
[Palmtop](../../future/Future-Palmtop.md) and, by itself, the Folio.

**State (2027-01-01): written and building, not yet run**; no board was on
hand.

```sh
python3 tools/zmk.py build --board      # in keyboard/build-e200_keyboard
python3 tools/zmk.py flash --board      # over USB, once it has its bootloader
```

`flash --board` goes only to a device named plain "ESPuur200", and `flash`
without it never to one, as every nRF52840's bootloader takes the other's
image. The files are in `keyboard/zmk-e200/boards/e200/e200_keyboard`.

- **Keys.** The keymap is the 5×5 prototype's. The wheel is Up and Down and
  its push Enter; with Fn they set the backlight (a push switches it on and
  off). In I2C mode they reach the ESP32-S3 as those keys.
- **The switch** chooses the mode as on the bench (`e200,mode-switch`). The
  board drives the switch's line both ways, so it has no pull. The Display
  Board is powered in I2C mode only (P0.11).
- **Indicators** (`e200,pwm-indicators`, `src/pwm_indicators.c`): Caps Lock,
  Shift, Fn, and a status LED lit for a second at start. Caps Lock follows
  the computer's state over USB or BLE; in I2C mode nothing tells it, and it
  stays dark.
- **The battery** (`src/battery.c`): ZMK reports it over BLE, and in I2C mode
  the ESP32-S3 reads it in register 0x71
  ([Keyboard sources](Dev-Keyboard-Sources.md#keyboard-plan-a-keyboard-controller-on-i2c-decided-the-i2c-source-built)).
- **The bridge** to the Display Board's console receives only while it is
  asked for (`CONFIG_E200_BENCH_BRIDGE_ON_DEMAND`), as its receiver would
  keep the high-frequency clock running on the battery.
- **USB.** Unlike the bench build, in Wireless mode this one types into a
  computer over the cable as well as over BLE.

**The first flash.** A new module is empty. It needs the
[Adafruit nRF52 UF2 bootloader](https://github.com/adafruit/Adafruit_nRF52_Bootloader)
with Nordic's S140 7.3.0 once, over the SWD pads (a debug probe and a
Tag-Connect TC2030-NL cable), before the board goes into its case. Its board
definition is in `keyboard/bootloader/e200_keyboard`:

```sh
python3 tools/zmk.py bootloader         # in keyboard/build-bootloader
pyocd erase -t nrf52840 --chip
pyocd flash -t nrf52840 keyboard/build-bootloader/e200_keyboard_bootloader-0.11.0_s140_7.3.0.hex
```

The first command needs the bootloader's source, and says how to get it. The
`.hex` is the whole image for SWD; `update-*.uf2` is the bootloader alone,
for the drive of a board that has one already. Then the drive `E200-BOOT`
appears, the status LED breathes, and `zmk.py flash --board` puts ZMK on it.

- **The way back** from a firmware that does not start: hold the wheel's push
  while switching the board on, and the drive appears. The case has no reset
  button.
- **The USB numbers** are pid.codes' ones for private testing (1209:0001). A
  device given to others needs its own. The bootloader refuses an update of
  itself over the drive when they differ, so settle them before then.
- **SWD afterwards.** Newer nRF52840 revisions lock the debug port at a reset
  unless the firmware opens it, which neither this bootloader nor ZMK's
  configuration does. The probe then has to erase the whole chip first, as
  above; the keyboard's bonds and settings go with it.

Checked on the image (2027-01-01), not on a board: its addresses and the
UICR's (bootloader at 0xF4000), that the SoftDevice in it is Nordic's file
unchanged and puts the application at 0x27000, and that ZMK's image fits
there.

To check at bring-up: the bootloader, and the wheel's push held at start; the wheel's direction; the LEDs' levels; that the ON
key ends System OFF; and what plugging in USB does in that state, as USB
power also wakes an nRF52840, which would wake the ESP32-S3 with it. Open:
what the switch's I2C position should do in the Folio, which has no Display
Board.

## The 5×5 prototype (shield `lxm5x5`)

The LXMechKey5x5 Xiao is a prototype from 2024: 82 6×6 mm tactile
switches on a 14 × 6 grid at 10.6 mm pitch and an ON key, with a XIAO
nRF52840, a PCF8575 I2C expander for most rows and columns, and a PCA9685
for the LEDs. Since 2026-12-06 it runs this repository's ZMK as a BLE (and USB) keyboard:
`tools/zmk.py flash --shield lxm5x5`, built in `keyboard/build-lxm5x5`.
The pins come from its board file (the schematic's netlist has a column
too many) and its KMK firmware: the matrix's diodes have the anode on the
row, rows 0-2, 4 and 5 and columns 0-10 are on the PCF8575 (0x20), row 3
and columns 11-13 on D1, D6, D9 and D0. ZMK scans it with its own matrix
driver, `col2row` with every pin active low (columns sunk one at a time,
rows read with the expander's weak pull-ups), polled every 10 ms because
the expander's INT is not connected; a scan is about 40 I2C transfers at
400 kHz. Zephyr's `pcf857x` driver cannot do this (it writes 0 to a pin
configured as an input, which on this chip drives it low, and refuses the
pull-up flag), so the module has its own small GPIO driver for the chip
(`src/pcf8575.c`, compatible `e200,pcf8575`). The PCA9685 (0x40) comes
out of reset with its outputs pushed and low, which lights the Fn, Shift
and ON LEDs (wired from the battery to the pins), and asleep it holds every
output in its off state, which is that same low: the first version, which
put the chip to sleep with the outputs as they come from reset, kept all
three lit whenever no LED was meant to be. `src/pca9685_indicators.c`
therefore makes the outputs open-drain and inverted (MODE2 INVRT, OUTDRV
clear), so that off is floating and on sinks: it lights the ON LED for a
second at start, the Fn LED while the Fn layer is on and the Shift LEDs
while a Shift is in the report, and puts the chip to sleep (it draws
milliamps awake) while all are dark. The backlight's BSS138 gate has a 10 k
pull-down, so its floating channel keeps it off; open-drain outputs could
not light it. A press of the ON key (D10 to ground) sends the ESPuur200's standby key
and turns the keyboard off (`e200,behavior-standby` through a sideband
kscan, "The ON key" above;
until 2026-12-18 a 2 s hold, ZMK's soft off alone), and a press wakes it. EN5V
(NFC1) is held low, so the TrackPoint's charge pump stays off; the
TrackPoint, the encoder and the backlight are not used. The keymap is the
KMK firmware's Mac layout with Fn momentary instead of a toggle, ESPuur200's
app keys on Fn+1-0, - and = (as in `e200_test`), the KMK firmware's
output, bond, restart and bootloader keys on Fn+Q-T, BLE profiles on
Fn+A-G, PgUp, PgDn, Home and End on Fn and the arrows, and Ctrl+Alt+R
(the e-paper's full refresh) on Fn+Space. The command port
is in (`zmk.py st`, `tap`, `uf2`), so the tools reach it as they reach the
bench XIAO; its USB and BLE name is "ESPuur200 LXM5x5". The KMK files on the
XIAO's CircuitPython drive were saved before the first flash.
Checked 2026-12-06: both chips answer, the matrix scans with no I2C
errors and no phantom keys, it pairs with the dev machine's BlueZ (an input
device made from its HID service) and keys pressed through the keymap go
out over BLE without errors. Presses by hand all reached the expected
positions, the Fn layer included, and the ON key's hold took the keyboard
off USB and a press brought it back (seen in the log; with the first LED
driver nothing on the board showed it).
