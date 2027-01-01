# Port: M5Stack Tab5

Written for people working on ESPuur200's code or hardware.

Using the board is described in
[M5Stack Tab5 with its keyboard](../../user/devices/Device-Tab5.md); what
all boards share is in [Port layer](Dev-Port-Layer.md). The port is
`port/tab5`, an ESP-IDF project like the others, with `board.c`,
`hal_display.c`, `storage.c`, `touch.c` and `survey.c` in its `main`.
Panel bring-up follows Espressif's `m5stack_tab5` board support package
(Apache-2.0); the project keeps its own `hal_display.c` and uses no LVGL.

## The board

- ESP32-P4 (two RISC-V cores and an LP core, 360 MHz, 40 MHz crystal),
  16 MB flash (QIO 80 MHz), 32 MB hex PSRAM. The units seen so far are
  revision v1.3, while ESP-IDF v6.1.1 defaults to v3, so
  `port/tab5/sdkconfig.defaults` sets `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`;
  without it esptool refuses to flash.
- No radio of its own: Wi-Fi 6 and BLE come from an ESP32-C6-MINI-1U over
  SDIO slot 1 (CLK G12, CMD G13, D0-D3 G11-G8, C6 reset G15, C6 IO2 G14),
  powered by WLAN_PWR_EN (expander 0x44, P0).
- Display: 5" 720×1280 portrait on MIPI-DSI, two lanes, backlight PWM on
  G22. Three production variants: ILI9881C with GT911 touch (0x14), ST7123
  and ST7121, both with touch in the display chip (0x55).
- Main I2C bus, G31 (SDA) and G32 (SCL): ES8388 0x10, ES7210 0x40, touch,
  BMI270 0x68, RX8130CE clock 0x32, INA226 battery monitor 0x41,
  PI4IOE5V6408 expanders 0x43 and 0x44, and unknown devices at 0x28 and
  0x36 (perhaps the camera).
- Expander 0x43: P0 antenna select, P1 speaker enable, P2 EXT5V_EN (5 V to
  Port A and the M-Bus), P4 LCD_RST, P5 touch reset, P6 camera reset, P7
  headphone detect (an input). LCD_RST must be driven while low and
  switched to an input with pull-up for high, or the bus misbehaves.
  Expander 0x44: P0 WLAN_PWR_EN, P3 USB5V_EN (USB-A power), P4 a power-off
  pulse (inferred, not tried), P5-P7 the IP2326 charger's lines (P6
  CHG_STAT an input). Both expanders answer with id 0xA0.
- microSD on SDMMC slot 0 (DAT0-3 G39-G42, CLK G43, CMD G44), its supply
  from the P4's on-chip LDO channel 4 at 3.3 V.
- The Type-C port is the P4's USB Serial/JTAG, so the console and every
  tool in `tools/` work as on the CoreS3-Lite. After a flash it comes back as
  a new `/dev/ttyACM*`, so use the `/dev/serial/by-id` name. A reset by RTS
  from a script can leave it in download mode; a watchdog reset
  (`esptool --after watchdog-reset`) gets it out.
- The power button goes to a small coprocessor (PMS150G-U06), not to a
  GPIO: a single click turns the board on, a double click off. With the
  USB cable in, a single click while it is on restarts the P4 with the
  screen dark, and a touch then restarts it again with the screen on (seen
  2026-12-17: the console drops and the log starts afresh each time); the
  firmware sees neither. Without the cable it behaves otherwise, not yet
  looked into.
- Grove Port A is G53/G54 with 5 V from EXT5V_EN; the M-Bus carries G31/G32
  (the internal bus), G5/G18/G19 (SPI) and G37/G38 (UART0). RS-485
  (G20/G21/G34) and the camera (MCLK G36) are not used.

## Differences from the ESP32-S3 boards

- `CONFIG_ESP200_NETWORK` decides whether `hal_net.c` (Wi-Fi) or `no_net.c`
  is built; the Tab5 builds Wi-Fi, the tailnet, SSH and the BLE keyboard,
  through the C6.
- `e200port/CMakeLists.txt` takes `bt`, `esp_wifi_remote` and `esp_hosted`
  by target: on the P4, Bluetooth and Wi-Fi are remote.
- `power.c` has no AXP2101 here: the board's supplies cannot be switched
  off from the P4 (`port_rails_off` and `port_pmic_off` return not
  supported).
- The P4 wakes from deep sleep only on its RTC pins (G0-G15), and the
  keyboard's interrupt is G50, so deep standby is off on this board (see
  [Power](#power)).
- Files written often live on the card (see [The display](#the-display)).
- The core's display profile `640x360` (1280×720 drawn with doubled pixels,
  80 × 22 cells at 16 dots) is this board's; the simulator has it, with
  golden images.

## The display

The panel variant is read from the touch controller's firmware byte (0x55,
16-bit register 0, 4 bytes): 1 is the ST7121, 3 the ST7123. The sticker on
the back is not reliable: a unit labelled ST7123 has the ST7121, whose
start-up commands and DPI timings are its own
(`main/st7121_init_data.h`, vsync porches 24/20/200); with the ST7123's
commands the panel stays dark. A unit with the GT911 at 0x14 is the
ILI9881C, which the port refuses for now.

Start-up follows the BSP: LCD_EN released as an input with its pull-up
(never driven high), touch enabled, 500 ms, the DSI PHY's supply (LDO 3 at
2.5 V), a two-lane DSI bus at 1000 Mbps, the DBI link, the panel with its
variant's commands, then `esp_lcd_panel_disp_on_off(true)`, which must be
called even though the panel already reports "display on".

`hal_display.c` draws the editor's 640×360 framebuffer (the four shades as
the LCD greys of [ADR-0006](../decisions/ADR-0006-Grey-in-the-Core.md), or
RGB565 in the colour build) into a 16-bit frame in PSRAM, each pixel as a
2×2 block, turned to landscape on the way; the DSI bridge scans that frame out all the time. Brightness 1-9
is the backlight's PWM, kept in NVS (`e200`/`bright`). The screen dump
works as on the other boards. The framebuffer's format is chosen as on the
CoreS3-Lite ([Port: CoreS3-Lite](Port-CoreS3-Lite.md)): `ESP200_FB_FORMAT` in
`main/Kconfig.projbuild`, the colour build in `build-colour` with
`sdkconfig.colour`. With `CONFIG_ESP200_LATENCY_TRACE` it logs an
`[e200-lat]` line a key as the other boards do (`tools/font_bench.py`,
`tools/ime_bench.py`); a whole screen's flush into the frame takes 42-47 ms
(2026-12-09). Turned 180 degrees (`E200_ROTATION`,
`e200_hal_display_rotation`), each pixel (x, y) is drawn where (639 - x,
359 - y) would be, at the same cost; the screen dump stays the right way
up.

A write to the internal flash freezes the cache that the scan-out reads the
PSRAM frame through, and the glass flashes blue (ESP-IDF's underrun log
does not fire). So the Tab5 keeps the files written often (the session,
the front app, Calc's state and the learned conversions) on the card in
`.esp200` (`port_state_on_card()`, `hal_system.c`), with the flash as the
fallback when no card is in. Settings, the SSH files and NVS (brightness,
bonds) are still written to flash, so a flash is possible when those
change. Anything new that writes often must go on the card on this board.

## Storage

`storage_sd.c` mounts through SDMMC when the board's `port_sd_sdmmc` fills
in a host and slot (the other boards use SPI). A 488 MB card mounts in
0.2 s at 20 MHz, `tools/storage_test.py` reports no failures on it or on
`/flash`, a small save takes about 97 ms, and the dictionary opens (1.29 M
entries) for Japanese input.

The `settings` partition (0x610000) holds the factory firmware's data on a
new board, which makes every write fail; erase it once
(`esptool erase-region 0x610000 0x100000`) and it is formatted at the
first mount (972 KB free).

## Keyboard

`port_keyboard_bus` gives Ext Port1: SDA G0, SCL G1, I2C port 1, and the
interrupt line on G50 (`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO`, whose range
goes to 54 for this board). The Tab5 Keyboard runs on 3.3 V there, not on
EXT5V. The BLE keyboard source runs NimBLE on the P4 over ESP-Hosted's VHCI
(`BT_NIMBLE_TRANSPORT_UART` off) and connects to a keyboard as on the
CoreS3-Lite; `0x1D P f` forgets every bond (a stale one gives "encryption
failed (1288)").

## Wi-Fi, the tailnet and the clock

Wi-Fi and TLS go through the C6 with `esp_wifi_remote` 1.6.5 and
`esp_hosted` pinned at 2.11.7. The C6's ESP-Hosted slave is a 2.x one that
reports version 0.0.0; with the 3.x host its feature-control call got no
answer and its streaming SDIO reads overflowed, so 3.x is not used (the
log still warns "Version mismatch" with 2.11). Completion works, and the
tailnet joins; it needs `CONFIG_LWIP_PPP_SUPPORT=y` as on the CoreS3-Lite
(without it the first WireGuard netif crashes in esp_netif's status
callback). "ECDSA peripheral not supported on this chip revision" during
the tailnet's handshakes is harmless: mbedTLS falls back to software.
Filer and the terminal over SSH have not been tried on the P4.

`port_rtc_read` and `port_rtc_write` use the RX8130CE, set from the network
and read back after a restart. `port_battery` reads the INA226: the voltage
gives a rough percentage, and the charging polarity is a guess.

## Microphone

`board.c`'s `port_mic_*` drive the ES7210 (0x40) with the CoreS3-Lite's
register set, over I2S on G30 (MCLK), G27 (BCLK), G29 (WS) and G28 (data
in). The DMA ring is 16 descriptors of 240 frames; 6 overflowed beside
Wi-Fi. `0x1D P r` records 4 s and logs the peak and RMS of each half second
(`[e200-mic ...]`): speech comes out at about 1,700-1,900 RMS and an empty
room at about 200; the first half second always has a start-up spike.
Dictation and memos work as on the CoreS3-Lite.

The speaker and the headphone jack are on the ES8388, which shares the
microphones' clocks (MCLK G30, BCLK G27, WS G29) and takes its data on G26.
Its output goes to the jack and to the speaker's amplifier, which
expander 0x43 switches (P1, on at 1); P7 is 1 while headphones are in, and
the amplifier is then off. The jack is looked at four times a second while
sound plays. The register values follow Espressif's codec driver; those
M5Unified uses for this board were taken by the chip and gave no sound
(2027-01-01), which the log does not show, so check a change there with a
microphone (`0x1D P t` plays 3 s of 1 kHz; another board's `0x1D P r` logs
the level it hears at 1 kHz). The expander and the ES8388 keep their state
over a reset of the P4, so `tab5_board_init` switches the amplifier off
first. [Reading aloud](../software/Dev-Read-Aloud.md)
has the rest.

## Touch

`touch.c` polls the touch controller (0x55) with Espressif's
`esp_lcd_touch_st7123`, which also works with the ST7121 (it reports
720×1280), every 20 ms while the screen is on, and
turns touches into keys through `port_keys_post_text`. While the screen is
off it does not read the controller and ignores touches ("Power" below).
Positions go from
the portrait panel to the 640×360 screen as `hal_display.c` draws it
(`to_logical`), turned with the picture when it is turned 180 degrees, so
that a tap still lands on what is drawn under it. A finger lands lower than the row it aims at, so the zones
are generous.

- A tap on the bottom row is F1-F10, by 64-pixel slot.
- A swipe of 60 px or more up or down is Page Down or Page Up; 80 px or more
  left or right is End or Home (finger moving left: End).
- Any other tap goes to the core as a pointer event (`E200_KEY_POINTER`, x in
  the low 16 bits of `ch` and y in the high 16, in framebuffer pixels; on the
  console `ESC [ 57420 ; x ; y u`, parsed in `keyseq.c`).
- `host.c`: with no menu bar or dialog shown (the last frame's touch targets,
  `e200_menu_touch_targets`, `e200_dialog_touch_targets`), a pointer event
  above pixel row 40 becomes Menu and any other is dropped.
- Menu bar (`menu.c`): `e200_menu_draw` records where each title and item
  went. A tap on a title drops its menu, on an item chooses it, below the
  menu closes the bar. The top 30 px count as the bar.
- Dialogs (`dialog.c`): `e200_dialog_draw` records each control's rectangle.
  A tap picks the nearest control in its columns and within a row: a button
  is pressed, a check box ticked, a radio button chosen, a field given the
  focus. A tap outside the controls does nothing, so a stray touch never
  cancels.
- Not done: placing the editor's cursor by a tap, and selecting by drag;
  each app has to say what a tap on its own content means.

## Power

Deep standby is on in `power.c` only when the keyboard's line is an RTC pin,
so on the Tab5 the standby timer, `E200_STANDBY` and `0x1D P s` do nothing
(the last logs a warning). What remains is the short idle: after
`E200_SCREEN_OFF`, or at once by Sym+Del (the screen-off key) or the
standby key (a keyboard's ON key, deep standby on the other boards), the
backlight and the panel go off, Wi-Fi after 5 minutes, and a key brings
the screen back.

Light sleep is on (`CONFIG_PM_ENABLE`) with the CPU fixed at 360 MHz (on the
P4 `min_freq_mhz` is the maximum: no scaling). ESP-IDF's DSI driver holds a
CPU-frequency lock and a no-light-sleep lock for as long as the panel
exists, so `hal_display.c` deletes the DSI link and the panel when the
screen goes off (`stop_panel`) and makes them again on the next key
(`start_panel`, a repaint of the framebuffer, then the backlight): the
screen is back about 1.2 s after the key. The keyboard's interrupt (G50)
wakes the chip from light sleep through the GPIO wake-up `i2c_keyboard.c`
arms, and a BLE key wakes it too.

A touch must not wake the dark screen: the panel is so large that a hand
holding the device is on it most of the time. `touch.c` therefore drops
every touch while `port_power_idle` says the screen is off, and after a wake
waits until no finger is on the panel before it counts one, so a hand that
was there all along, or a touch begun just before the screen went off, does
nothing. Do not rely on the touch controller being silent instead: it is in
the display chip and seemed to report nothing with the DSI link down
(2026-12-06), but touches were later seen to wake the screen (2026-12-29).

`CONFIG_ESP200_CONSOLE_KEEPS_AWAKE` is off: with the data cable in, the
chip stays awake anyway, so idle currents are measured with the PPK2 and
no data cable. The touch chip does not answer for about a second while the
panel restarts.

Measured with the PPK2 as the 5 V supply and no battery (2026-12-06):

| State | Without light sleep | With light sleep |
|---|---|---|
| Screen on, Wi-Fi on | about 290 mA | about 310 mA |
| Screen off, Wi-Fi on | 140-145 mA | 92-100 mA |
| Screen off, Wi-Fi off (after 5 min) | 126 mA | 80 mA |
| Screen off, BLE keyboard connected and idle | | 93-95 mA |
| Deep sleep (a timer wake every 30 s) | 58 mA | |

`survey.c` with `CONFIG_ESP200_POWER_SURVEY_AUTO` (append it to
`port/tab5/sdkconfig`, remove it afterwards) runs a power survey 30 s after
power-up, for the PPK2 with no data cable: screen on, off, Wi-Fi off, and a
deep sleep. The figures it keeps in RTC memory are lost in deep sleep on
the P4, so read the PPK2's log instead (`tools/ppk2.py hold --log`).

Not done: the power button (the coprocessor's double click cuts the power
without the session being written); a real off from the P4 (the 0x44
expander's power-off pulse); wake from deep sleep, which would need the
keyboard's interrupt on an RTC pin (G0-G15, where G0 and G1 are the
keyboard's own I2C) or ESP-Hosted's host-wake from the C6; how long a
battery lasts.
