# Tab5 port plan

Status 2026-12-05: stages 1-3 done (first contact, skeleton, display): the
editor runs on the Tab5 over the flash partition, shown on the glass and
in the screen dump, keys over the console. Next: the SD card (stage 4), then
the Tab5 Keyboard (5). See [Progress](#progress-2026-12-05-later) at the end. Facts below come from
M5Stack's Tab5 page, the Espressif `m5stack_tab5` BSP (v1.3.4) and its
dependency list; items marked (check) are not stated there and must be
confirmed on the board or in M5Stack's schematic before they are relied on.

## Hardware facts

- ESP32-P4 (two RISC-V cores, 360 MHz), 16 MB flash, 32 MB PSRAM. No radio:
  Wi-Fi 6 and BLE come from an ESP32-C6-MINI-1U over SDIO2
  (D0 G11, D1 G10, D2 G9, D3 G8, CMD G13, CLK G12; C6 reset G15, C6 IO2 G14),
  powered by WLAN_PWR_EN (expander 2, P0).
- Display: 5" 1280x720 on MIPI-DSI, two data lanes, backlight on G22.
  Three production variants: ILI9881C + GT911 touch (2025-05), ST7123 with
  integrated touch (2025-10), ST7121 (2026-04). The sticker on the back tells
  which; touch is at 0x14 (GT911) or 0x55 (ST7123/ST7121). The BSP has
  drivers `esp_lcd_ili9881c`, `esp_lcd_st7123`; the ST7121 variant is told
  from the others by probing the touch chip at 0x55. Native orientation,
  lane rate and timings are not documented (check; take them from the BSP's
  source, which is the reference for the start-up commands).
- I2C main bus G31 (SDA) / G32 (SCL): ES8388 0x10, ES7210 0x40, touch,
  BMI270 0x68, RX8130CE RTC 0x32, INA226 battery monitor 0x41, PI4IOE5V6408
  expanders 0x43 and 0x44.
- Expander 0x43: LCD_RST is bit 4 (stated; it must be driven push-pull or
  open-drain while low and switched to input pull-up for high, or the I2C
  bus misbehaves); inferred: P0 antenna select, P1 speaker enable, P2
  EXT5V_EN (Port A and M-Bus 5 V), P5 touch reset, P6 camera reset, P7
  headphone detect.
  Expander 0x44: P0 WLAN_PWR_EN (stated); inferred P3 USB5V_EN (USB-A
  power), P4 power-off pulse, P5-P7 IP2326 charger lines.
- microSD: SDIO DAT0-3 G39-G42, CLK G43, CMD G44 (SPI-mode names on the same
  pins). The card's I/O supply (an on-chip LDO channel?) is not stated (check).
- Console/USB: the Type-C port is "USB 2.0 device/OTG"; whether it is the P4's
  USB Serial/JTAG is not stated (check; it decides how every tool in
  `tools/` talks to the board). UART0 pins G37/G38 and G6/G7 are on the
  M-Bus. Download mode: hold the power button until the green LED blinks fast.
- Power button goes to a small coprocessor (PMS150G-U06), not to a stated GPIO
  (check). Single click on, double click off. Shut down before pulling power
  or the battery; wait 5 s before starting again or the IMU may not initialise.
- Grove Port A: G53 (yellow) / G54 (white), 5 V from EXT5V_EN. M-Bus pins
  listed on M5Stack's page (G31/G32 is the internal bus, G5/G18/G19 SPI,
  G37/G38 UART0). The Tab5 Keyboard (SDA G0, SCL G1, interrupt G50 in
  `docs/project_brief.md`'s notes) should be confirmed against the connector.
- RS-485 (G20/G21/G34), camera (G36 MCLK), audio (I2S G26-G30) exist and are
  not part of this port yet. The ES7210 microphones matter for dictation
  (step 15).

## What carries over

`port/components/e200port` is already the shared boundary (`port.h`). The
Tab5 project, `port/tab5`, follows `port/crowpanel579`: a `main` with only
`board.c`, `hal_display.c` and `storage.c`. The core is unchanged apart from
one display profile.

Things in the shared component that assume an ESP32-S3 and will need work
(all found by reading `e200port/CMakeLists.txt` and the sources):

- `CMakeLists.txt` requires `esp_driver_sdspi`, `bt`, `esp_hid`,
  `esp_driver_usb_serial_jtag`: on the P4 `bt` does not exist (Bluetooth is
  on the C6) and the build needs `esp_wifi_remote`/`esp_hosted` for
  `esp_wifi`. These dependencies need to become conditional on the target.
- `ble_keyboard.c` uses NimBLE and a `--wrap` of `ble_gap_connect`; on the P4
  this goes through hosted HCI. Untried; last in the order.
- `power.c` is written for the AXP2101 and the S3's light sleep and wake
  pins; the Tab5 has other chips and the P4 wakes from deep sleep only on its
  low-power pins. Expect a separate, smaller first version.
- `i2c_keyboard.c` takes SDA/SCL from `port_keyboard_bus()`, which the board
  supplies, so the keyboard's pins are a board matter. The interrupt pin is a
  Kconfig setting.
- Vendored `third_party/libssh2`, `microlink` and `opus` must build for
  `esp32p4` (opus is fixed-point and should); MicroLink over hosted Wi-Fi is
  untested.
- The simulator's display profile list gets `640x360` (1280x720 drawn with
  doubled pixels, 80 x 22 cells at 16 dots) with golden images.
  `hal_display.c` writes each changed row of the 1-bit framebuffer into a
  PSRAM frame twice over, in both directions, and rotates if the panel is
  portrait natively (check).

## Order of work

Each stage ends with something checked on the board.

1. **First contact.** Find the board on USB, read the chip and revision
   (`esptool chip-id`, `flash-id`), save the factory image
   (`~/.local/share/esp200/tab5-factory-16MB.bin`, as for the other boards),
   see which variant the sticker says, and read the I2C bus (expanders,
   touch, RTC, INA226). Settle the console question.
2. **Skeleton.** `port/tab5` with `idf.py set-target esp32p4`, the e200core
   and e200port components building (conditional requirements), a `board.c`
   that sets up the two expanders (LCD reset with the push-pull rule, touch
   reset, 5 V) and the PMIC-less rails, logging over the console.
3. **Display.** MIPI-DSI with the variant chosen by probing; backlight on
   G22; `640x360` profile; the flush; screen dump so
   `tools/device_screenshot.py` works. The Espressif BSP is the model for
   start-up commands; the project keeps its own `hal_display.c` (no LVGL).
4. **SD card on SDMMC** (`storage.c`): status checks and the put-back card
   recovery redone for the SDMMC host; storage checks rerun in `e200test`
   folders only, on a card the owner agrees is scratch (ask first; the
   cards on the other boards are the scratch ones).
5. **Tab5 Keyboard** through `i2c_keyboard.c` and `e200_tab5kbd`, pins from
   the connector; then the console keys. Together with 1-4 this is offline
   writing and Japanese input (the dictionary on the card): the milestone
   decided for the CoreS3-SE, reproduced here.
6. **Wi-Fi and TLS through the C6** (`esp_hosted`, `esp_wifi_remote`, pinned;
   the C6's firmware must match, and updating it may be needed). Then
   completion, MicroLink and SSH.
7. **BLE keyboard via the C6.** Least certain; may be dropped here since the
   keyboard is I2C.
8. **Power:** battery from the INA226, charger state, RTC clock
   (`port_rtc_*`), idle and deep standby; the power button via whatever
   reaches the coprocessor.
9. **Microphone** (ES7210) for dictation, speaker last.

Rough effort for 1-5 (offline writing): 2-3 days, 6-8 another 3-4; the
earlier estimate in `project_brief.md` (3-5 days) stands.

## First contact (2026-12-05)

Done after the cable was in: the board shows as an Espressif USB
Serial/JTAG device, `/dev/ttyACM0` (`/dev/serial/by-id` names it), so the
console question is settled and the tools can work as on the CoreS3-SE.

- Chip ESP32-P4 revision v1.3 (ROM "eco2"), dual core plus LP core, 40 MHz
  crystal, 16 MB flash (QIO 80 MHz), PSRAM is hex (16-line) type, 256 Mbit
  per die in the factory log. Revision v1.3 means the project must build
  with the P4 revision setting that covers it (check against ESP-IDF v6.1.1's
  default minimum revision).
- Factory image saved: `~/.local/share/esp200/tab5-factory-16MB.bin`
  (whole flash; `esptool write-flash 0 FILE` puts it back). Its partitions:
  nvs 0x9000, phy_init, factory app 0x10000 (10 MB), a face-detection
  model, a 2 MB `storage`. It was built with ESP-IDF v5.4.2 and contains
  `esp_hosted` (so the C6 is driven that way), `esp_lcd_ili9881c`,
  `esp_lcd_st7123`, `esp_lcd_st7121`, and the GT911 and ST712x touch
  drivers: all three display variants are tried at start-up.
- Display variant of this unit: the sticker on the back says ST7123, but the
  touch controller's firmware byte (0x55, 16-bit register 0, read 4 bytes)
  is 1, which Espressif's BSP takes as the ST7121 panel (3 is ST7123). With
  the ST7123 start-up commands the panel took its commands (power mode
  0x9C) and the host streamed video at 58 Hz, but the glass stayed dark.
  So the variant is told by that byte, not the sticker; ST7121 uses its own
  command table and DPI timings (`main/st7121_init_data.h`, vsync porches
  24/20/200).
- I2C scan (`port/tab5`, the probe firmware; reads only), main bus G31/G32:
  0x10 ES8388, 0x28 (unknown), 0x32 RX8130CE, 0x36 (unknown, perhaps the
  camera), 0x40 ES7210, 0x41 INA226, 0x43 and 0x44 the expanders, 0x55
  ST7123 touch (confirms the variant), 0x68 BMI270. No 0x14, as expected.
- Expander registers (id 0xA0; read just after a reset from the factory
  firmware, which had set them, so they show what it needed, not a reset
  state). 0x43: direction 0x7F (bit 7 input), output 0x76 (LCD_RST high,
  EXT5V_EN, speaker, TP_RST and CAM_RST high, bit 0 low). 0x44: direction
  0xB9 (bits 1, 2, 6 inputs), output 0x89 (WLAN_PWR_EN, USB5V_EN and CHG_EN
  high). This matches the inferred bit table above except that bit 7 on 0x43
  is an input (HP_DET) and CHG_STAT (0x44 bit 6) is an input.
- The factory demo's log shows the C6 answering over SDIO ("WLAN, HCI over
  SDIO, BLE only" features, slave chip id 12 = ESP32-C6). Its firmware
  version is not read yet.
- Building for this unit: ESP-IDF v6.1.1 defaults to P4 revision v3; the
  project sets `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` (in
  `port/tab5/sdkconfig.defaults`) or esptool refuses to flash a v1.3 chip.
  The probe firmware replaced the factory image on the board; the saved image
  restores it.

## Risks

- Display variants differ; an unsupported future variant would stay dark.
- Hosted Wi-Fi's memory and latency are unknown; the PSRAM/internal-RAM
  budgets measured on a P4 say little about the S3 devices.
- Early P4 silicon needs a chip-revision setting (check the revision at
  first contact).
- The expander bit positions above are inferred from a flattened table.
  Verify each by reading the expanders before driving them.

## Display bring-up log (2026-12-05)

The ST7121 panel lights and draws from `port/tab5` (a frame in PSRAM that the
DSI bridge scans, 720x1280 portrait turned to landscape in software). What it
took, in the order found:

- The variant is read from the touch controller (see above), not the sticker.
- Start-up as Espressif's BSP does it: LCD_EN released as an input with its
  pull-up (never driven high), touch enabled, 500 ms, DSI PHY supply (LDO 3
  at 2.5 V), a two-lane DSI bus at 1000 Mbps, the DBI link, the panel with
  its variant's commands, then `esp_lcd_panel_disp_on_off(true)` explicitly
  (the BSP's header says the caller must; the panel's status register
  already read "display on" without it, yet nothing showed).
- Not needed, and in the end left out: cycling LCD_EN and the touch enable
  off and on at start-up (the two runs with it, and with the register
  reads below, showed nothing; which of the three differences from the BSP
  was the culprit was not isolated, the call to switch the display on is the
  likely one).
- Reading the panel's registers over DBI (0x0A and others) after init
  worked, and the host then streamed video at 58 Hz, but nothing showed;
  those reads were taken out.
- Orientation: the first rotation was upside down; fixed in `hal_display.c`.

## Progress (2026-12-05, later)

`port/tab5` now builds the shared code (`e200core`, `e200port`) for the
P4 and runs the editor:

- `core/src/profile.c`: profile `640x360` (80 x 22 cells at 16 dots). No
  golden images for it yet.
- `e200port`: new `CONFIG_ESP200_NETWORK` (default on for the S3, off for the
  P4); with it off `no_net.c` replaces `hal_net.c`. The tab5's
  `sdkconfig.defaults` also turns off the tailnet, SSH and the BLE keyboard
  until the C6 link exists. The CoreS3-SE, CrowPanel and Waveshare projects
  and the desktop tests were rebuilt and pass.
- `port/tab5/main`: `board.c` (expanders, panel variant by the touch
  controller's firmware byte, the `port_*` calls with stubs for the RTC,
  microphone, battery, power key and rails), `hal_display.c` (ST7121 and
  ST7123 on MIPI-DSI, 1-bit framebuffer drawn as 2x2 blocks into a PSRAM
  frame, turned to landscape; brightness 1-9 on the backlight PWM; screen
  dump), `storage.c` (no SD slot yet). ILI9881C units are refused.
- Checked: boot log (internal heap 440 KB free, 31 MB PSRAM free, editor
  ready at 1.8 s), `tools/device_screenshot.py -p <by-id port>` returns the
  640x360 screen and `--keys` types into the editor. The glass was checked by
  eye only for the test pattern, not yet for the editor.
- Console: the Type-C port is the P4's USB Serial/JTAG; after a flash the
  board comes back as a new `/dev/ttyACM*`, so use the `/dev/serial/by-id`
  name. Resetting by RTS from a script can leave it in download mode; a
  watchdog reset (`esptool --after watchdog-reset`) gets it out.

## Progress (2026-12-05, evening)

- SD card: on SDMMC slot 0 (DAT0-3 G39-42, CLK G43, CMD G44) with its supply
  from on-chip LDO channel 4 (3.3 V), as in Espressif's BSP. `storage_sd.c`
  now mounts through SDMMC when the board's `port_sd_sdmmc` (weak default:
  not supported) fills in a host and slot; the other boards still use SPI.
  A 488 MB test card (the owner's agreement) mounts in 0.2 s at 20 MHz, and
  `tools/storage_test.py` reports 0 failures on it and on `/flash`. The
  conversion dictionary on the card opens (1.29 M entries) and Japanese input
  converts. A small save takes about 97 ms on the card.
- `/flash`: the "settings" partition (0x610000) still held data from the
  factory firmware (0 KB free), which made every write fail; erased with
  `esptool erase-region 0x610000 0x100000`, after which it is formatted at the
  first mount (972 KB free).
- Keyboard: `port_keyboard_bus` gives Ext Port1 (SDA G0, SCL G1, I2C port 1,
  EXT5V_EN on) and the interrupt line is G50 (`ESP200_I2C_KEYBOARD_INT_GPIO`,
  range widened to 54). A scan of that bus at start-up, in both pin orders,
  found no device, and G50 reads low: the connector's pins, or the
  keyboard's 5 V, need checking with the keyboard in hand.

- Wi-Fi, TLS and completion work through the ESP32-C6: `esp_wifi_remote`
  1.6.5 with `esp_hosted` pinned at **2.11.7** (SDIO slot 1: CLK G12, CMD G13,
  D0-D3 G11-G8, reset G15; the C6's supply is expander 2 bit 0, which
  `board.c` turns on). The C6's ESP-Hosted slave is a 2.x one that reports
  version 0.0.0; with the 3.1.0 host its feature-control RPC got no answer
  every 5 s and its streaming SDIO reads overflowed, so 3.x is not used
  (the log still warns "Version mismatch" with 2.11). The tailnet and SSH
  are built in; the tailnet joins (as a device named `esp200`) and
  `CONFIG_LWIP_PPP_SUPPORT=y` is needed here as on the CoreS3-SE (without it
  the first WireGuard netif crashes in esp_netif's status callback). The
  "ECDSA peripheral not supported on this chip revision" errors during the
  tailnet's handshakes are harmless (software fallback). Filer and the
  terminal over SSH are not tried on the P4 yet.
- Bluetooth LE: NimBLE on the P4 over esp_hosted's VHCI (`BT_NIMBLE_TRANSPORT_UART`
  off); the BLE keyboard source starts ("looking for a keyboard") but no
  keyboard has been paired yet.
- Clock: `port_rtc_read/write` talk to the RX8130CE (0x32), set from the
  network and read back after a restart. Battery: `port_battery` reads the
  INA226 (0x41): the voltage gives a rough percent; the charging polarity is
  a guess; neither has been looked at in the launcher.
- Backlight level is kept in NVS (`e200`/`bright`).

Not done: the keyboard (above), power button and power states (PM is off, no
frequency scaling or light sleep), microphone (ES7210), touch, golden images
for 640x360, SSH checks.

## Blue flash at app switches and after typing (2026-12-05, fixed)

The glass flashed blue at every app switch and after each pause in typing.
It was not the display code: slicing the frame writes, writing only changed
pixels, a lower pixel clock (which flickered at rest), 128-byte L2 lines
(which flickered at rest) and the SD clock all made no or a small difference.
Skipping the two writes the editor and the host make at those moments (the
session file and the front-app file) made it vanish. Both were in the
internal flash (`/flash`); a flash write freezes the cache, and the DPI
scan-out reads the PSRAM frame through it, so it stalls (the IDF's underrun
log did not fire). The Tab5 now keeps the session, front-app, calc and
learned-conversions files on the card in `.esp200` (`port_state_on_card()`,
`hal_system.c`), with the flash as the fallback when no card is in. Settings,
the SSH config, known hosts and NVS (brightness, bonds) are still written to
flash, so a flash flash is possible when those change. Anything new that
writes often must go on the card on this board.

## Touch and microphone (2026-12-06, checked on the board)

- Tab5 Keyboard: it works on 3.3 V, not EXT5V (checked by the owner); it is
  seen on Ext Port1 (SDA G0, SCL G1, interrupt G50).
- Microphone: `board.c` has `port_mic_*` for the ES7210 (0x40) with I2S on
  G30 (MCLK), G27 (BCLK), G29 (WS) and G28 (data in), the register set of the
  CoreS3's ES7210. The pins come from M5's documentation. `0x1D P r` records 4 s
  and logs the peak and RMS of each half second (`[e200-mic ...]`). The first
  half second always shows a start-up spike (peak about 6800). Checked
  2026-12-06: speech comes out at about 1700-1900 rms, an empty room at about
  200; Ctrl+D dictation in a note inserts the Hub's transcript, and Sym+V (the
  memo key) sends a memo to the Hub, whose text goes to the inbox, not the
  note. The DMA ring is 16 descriptors of 240 frames (6 overflowed 86 times
  in 4 s beside Wi-Fi).
- Touch: `touch.c` reads the ST7123/ST7121 touch (0x55) by polling every 20 ms
  with Espressif's `esp_lcd_touch_st7123` (it works with the ST7121 panel: it
  reports 720x1280) and turns it into keys through `port_keys_post_text`.
  Positions go from the portrait panel to the 640x360 screen as `hal_display.c`
  draws it (`to_logical`). A finger lands lower than the row it aims at (taps
  on the title row came at y 12-36 of 360), so the zones are generous.
  - A tap on the bottom row is F1-F10 (by 64 px slot).
  - A swipe of 60 px or more up or down is Page Down or Page Up; a swipe of
    80 px or more to the left or right is End or Home (finger left: End). They
    move through a long note well.
  - Any other tap goes to the core as a pointer event (`E200_KEY_POINTER`,
    x in the low 16 bits of `ch` and y in the high 16, in framebuffer pixels;
    on the console as `ESC [ 57420 ; x ; y u`, parsed in `keyseq.c`).
  - `host.c`: with no menu bar or dialog shown (the last frame's touch targets,
    `e200_menu_touch_targets`, `e200_dialog_touch_targets`), a pointer event
    above pixel row 40 becomes Menu and any other is dropped.
  - Menu bar (`menu.c`): `e200_menu_draw` records where each title and item
    went. A tap on a title drops its menu, on an item chooses it, below the
    menu closes the bar. The top 30 px count as the bar, so a tap low on it, or
    between titles, keeps the bar open.
  - Dialogs (`dialog.c`): `e200_dialog_draw` records each control's rectangle.
    A tap picks the control nearest it, in its columns and within a row: a
    button is pressed, a check box ticked, a radio button chosen, a field
    given the focus (no cursor placement in its text). A tap outside the
    controls does nothing, so a stray touch never cancels.
  - Not done: placing the editor's cursor by a tap, and selecting by drag; each
    app has to say what a tap on its own content means.

## Power states (2026-12-06)

- Found: after `STANDBY_MS` (15 min) `power.c` went to deep sleep even with USB
  connected, and nothing but the reset button brought the Tab5 back. The
  ESP32-P4 wakes from deep sleep only on its RTC pins (G0-G15,
  `SOC_RTCIO_PIN_COUNT` 16); the Tab5 Keyboard's interrupt line is G50, so the
  EXT1 wake-up was never armed (the call's error was not looked at). The
  board's supplies cannot be switched off from the P4 either (`port_rails_off`
  and `port_pmic_off` are not supported here).
- Now: `DEEP_STANDBY` in `power.c` is on only when the keyboard line is an RTC
  pin. On the Tab5 the standby timer, the settings' `E200_STANDBY` and the
  bench command `0x1D P s` do nothing (the last logs a warning). What stays is
  the short idle: after `E200_SCREEN_OFF` (60 s) the backlight and the panel go
  off, Wi-Fi after 5 minutes, and any key brings the screen back (a touch does
  not: see below).
- Measured with the PPK2 as the 5 V supply, no battery (2026-12-06):

  | State | Before | With light sleep |
  |---|---|---|
  | Screen on, Wi-Fi on | about 290 mA | about 310 mA |
  | Screen off, Wi-Fi on | 140-145 mA | 92-100 mA |
  | Screen off, Wi-Fi off (after 5 min) | 126 mA | 80 mA |
  | Deep sleep (timer wake every 30 s; not kept) | 58 mA | |

- Light sleep (done): `CONFIG_PM_ENABLE` is on, with the CPU fixed at 360 MHz
  (`min_freq_mhz` is the maximum on the P4; no scaling). ESP-IDF's DSI driver
  holds a CPU-frequency lock and a no-light-sleep lock for as long as the
  panel exists, so `hal_display.c` now deletes the DSI link and the panel when
  the screen goes off (`stop_panel`) and makes them again on the next key
  (`start_panel`, then a repaint of the editor's framebuffer, then the
  backlight): the screen is back about 1.2 s after the key. The keyboard's
  interrupt (G50) wakes the chip from light sleep through the GPIO wake-up
  `i2c_keyboard.c` arms. The touch task polls every 150 ms instead of 20 ms
  while the screen is off. `CONFIG_ESP200_CONSOLE_KEEPS_AWAKE` is off for the
  Tab5: with a USB host there (the data cable) the chip stays awake, as on the
  CoreS3-SE, so the idle current is read with the PPK2 and no data cable. The
  touch chip does not answer for about a second while the panel restarts (its
  log lines are off).
- A touch does not wake the dark screen (checked 2026-12-06, also with the
  display left switched on when the link is deleted): the touch controller is
  in the display chip and reports nothing while the DSI link is down, though
  its registers still read. Keeping touch awake would mean keeping the link up
  and so no light sleep (126-145 mA). Decided: no wake by touch; the keyboard
  (I2C or BLE) wakes it. A wake button could be wired later: a switch on G50
  (ExtPort1, where the keyboard's interrupt is) or on G2/G3 of the M5-Bus.
- BLE keyboard (checked 2026-12-06 with the XIAO stand-in): connected and idle
  with the screen off the board draws 93-95 mA, and a BLE key wakes it from
  light sleep (the current jumps to 310-325 mA while the screen comes back).
  `0x1D P f` forgets all bonds (a stale one gave "encryption failed (1288)").
- Not measured: how long a battery lasts; BLE reconnect after a long idle with
  Wi-Fi off.
- Survey: `survey.c` and `CONFIG_ESP200_POWER_SURVEY_AUTO` (append it to
  `port/tab5/sdkconfig`, remove it afterwards) start a power survey 30 s after
  power-up, for use with the PPK2 and no data cable: screen on, off, Wi-Fi off
  and a deep sleep. The gauge-chip numbers it keeps in RTC memory are lost in
  deep sleep on the P4; read the PPK2's log instead (`tools/ppk2.py hold --log`).
- Not done: the power button (a coprocessor, no GPIO: single click on,
  double click off, which cuts the power without the session being written);
  a real off from the P4 (the expander 0x44's P4 "power-off pulse" is inferred,
  not tried); wake from deep sleep, which would need the keyboard's interrupt
  on an RTC pin (G0-G15; G0 and G1 are the keyboard's own I2C) or the C6's
  host-wake option in ESP-Hosted.
