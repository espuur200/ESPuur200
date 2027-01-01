# Port: the Palmtop's Display Board

Written for people working on ESPuur200's code or hardware.

The [ESPuur200 Palmtop](../../future/Future-Palmtop.md) has two boards. This page is about the firmware of the Display Board in the lid (rev A: an ESP32-S3-WROOM-1-N16R8 behind the 5.79-inch e-paper panel), `port/palmtop`. The Keyboard Board's is in [Keyboard firmware](Dev-Keyboard-Firmware.md#the-keyboard-board), and what all boards share is in [Port layer](Dev-Port-Layer.md).

**State (2027-01-01): written and building, not yet run.** No rev A board was on hand when it was written. What needs checking first is [below](#to-check-at-bring-up).

```sh
idf.py -C port/palmtop build
```

## What it takes from the CrowPanel

The panel, the card and the keyboard link are on the [CrowPanel's](Port-CrowPanel-579.md) pins, and the panel's drive circuit is the same. `port/palmtop/main/CMakeLists.txt` therefore compiles the CrowPanel's `hal_display.c` as it is, so the waveforms, the scan engine and the bench commands are one piece of code, which `tools/check_epd_safety.py` checks for both. That driver asks two things of a board (`port/crowpanel579/main/board.h`): the panel's supply switched, and its lines taken low before the supply goes.

The supplies differ. The CrowPanel switches the panel's and the card's ground, on while the pin is high. The Display Board switches their 3.3 V through P-MOSFETs, on while the pin is **low**, and a line left high would feed a part whose supply is off. So:

- the panel's supply comes on in `port_board_init`, before the driver raises any of its lines;
- before deep standby the lines go low and are held, then the supply goes off and is held;
- the card's lines are taken from the SPI driver and held low whenever its supply is off, in the storage checks as well (`storage.c`).

## Pins

`port/palmtop/main/palmtop.h` names them.

| Use | ESP32-S3 |
|---|---|
| Panel: SCK, MOSI, CS, D/C, RES, BUSY; supply (low for on) | G12, G11, G45, G46, G47, G48; G7 |
| SD card: CS, MISO, MOSI, SCK; supply (low for on) | G10, G13, G40, G39; G42 |
| I2C: SDA, SCL; the keyboard's interrupt line | G17, G18; G14 |
| Console UART0 through the Keyboard Board: TX, RX | G43, G44 |
| Microphones: BCLK, WS, data | G4, G5, G6 |
| Codec: BCLK, FS, data to it, data from it, MCLK | G9, G21, G38, G16, G41 |
| Memo button (low while pressed), recording switch (high for on), recording LED (high for lit) | G1, G2, G3 |
| Clock: 32.768 kHz, alarm (low) | G15, G8 |
| Headset's plug | G19 |

The I2C bus has the keyboard (0x6D), the clock (0x32), the codec (0x1A) and the front light's driver (0x38), with pull-ups on the board.

## What it does

- **The clock** is an Epson RX8130CE, as on the Tab5; both use e200port's `rx8130.c`. Here it runs from the cell while the board is off, so each start makes sure that its switch-over is on (INIEN) and its charging off (CHGEN): it must never charge the cell.
- **The slow clock** is the RX8130CE's 32.768 kHz output (`CONFIG_RTC_CLK_SRC_EXT_OSC`), for a more accurate clock asleep than the chip's RC oscillator. When it is missing at start-up, ESP-IDF logs `32 kHz XTAL not found, switching to internal 150 kHz oscillator` and the board carries on with that.
- **The microphones**, two ICS-43434 on one I2S line, are read together and mixed to the core's 16 kHz mono, with 24 dB of gain (`MIC_SHIFT` in `audio.c`).
- **The recording LED** is lit whenever the microphones run, for memos and dictation as for long recordings.
- **The memo button and the recording switch** send the memo and recording keys (`controls.c`, through `port_keys_post_key`), beside whatever keyboard is in use. The switch is read at start-up too: on, it starts a recording.
- **The battery's charge** comes from the gauge on the Keyboard Board, through the link's register 0x71 ([Keyboard sources](Dev-Keyboard-Sources.md#keyboard-plan-a-keyboard-controller-on-i2c-decided-the-i2c-source-built)). "Charging" means that USB power is there.
- **Deep standby** ends at a key, the memo button, the clock's alarm (all low when active, on EXT1) or a move of the recording switch (EXT0, set for the position it is not in). Nothing sets an alarm yet.
- **The console** is UART0 at 460800 baud, which the Keyboard Board carries to its USB-C socket while `tools/i2c_keyboard.py bridge` runs, as the XIAO does on [the bench](Dev-Bench.md). Flashing goes the same way: `python3 tools/i2c_keyboard.py flash-board --build port/palmtop/build`. If that fails, the board has USB test pads and BOOT and RESET buttons.

Not written yet: the codec (the speaker, the headset and its microphone), which is reset at start-up and so stays powered down; the front light, whose driver is put to sleep at start-up; and alarms. The Palmtop is not among the boards of the firmware releases.

## To check at bring-up

- The panel's first refresh, and that nothing is warm with both supplies off in deep standby.
- The slow clock: whether the log has the RC oscillator's line above.
- The time after a power cut with the cell in.
- The card's removal checks (`CONFIG_ESP200_STORAGE_TEST`), which switch its supply.
- The microphones' gain, by ear, and whether both are heard.
- Each of the four ways out of deep standby, and its current.
- The current of the front light's driver and the codec, both switched off at start-up. By their datasheets (TI SNVS974B, Nuvoton rev. 2.2) the LM3630A asleep draws 1 µA, 4 at most, and the NAU88C22 with all of it off about 7 µA with a 1.8 V core; here the core has 3.3 V.
