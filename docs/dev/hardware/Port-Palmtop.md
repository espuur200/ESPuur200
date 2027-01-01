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
| Headset's plug (high with one in), and USB D− on a test pad | G19 |

The I2C bus has the keyboard (0x6D), the clock (0x32), the codec (0x1A) and the front light's driver (0x38), with pull-ups on the board.

## What it does

- **The clock** is an Epson RX8130CE, as on the Tab5; both use e200port's `rx8130.c`. Here it runs from the cell while the board is off, so each start makes sure that its switch-over is on (INIEN) and its charging off (CHGEN): it must never charge the cell.
- **The slow clock** is the RX8130CE's 32.768 kHz output (`CONFIG_RTC_CLK_SRC_EXT_OSC`), for a more accurate clock asleep than the chip's RC oscillator. When it is missing at start-up, ESP-IDF logs `32 kHz XTAL not found, switching to internal 150 kHz oscillator` and the board carries on with that.
- **The microphones**, two ICS-43434 on one I2S line, are read together and mixed to the core's 16 kHz mono, with 24 dB of gain (`MIC_SHIFT` in `audio.c`).
- **The codec**, a NAU88C22 (`codec.c`), plays to the speaker or to the headset's phones, so [reading aloud](../software/Dev-Read-Aloud.md), its volume keys and Setup's Sound rows are there. It is the slave on I2S lines of its own, with a master clock of 256 times the rate and its PLL off. The speaker hangs between its two speaker outputs, the right one inverted (register 43). The boost for 5 V stays off, as the supply is 3.3 V.
  - **The loudness** is set at the codec's outputs, after the DAC, with the phones 10 dB below the speaker.
  - **Speaker or headset** follows the plug, which the firmware looks at four times a second while something plays. The codec could change over by itself (registers 9 and 13), but later, and without telling which it chose.
  - **Its reference stays on** from start-up to deep standby. The phones are behind 100 µF capacitors, and charging those at each sound would thump in the ears. A sound starts 250 ms after the codec's outputs come on, as its datasheet asks.
  - **It is reset first at each start**, as it keeps playing over a crash of the ESP32-S3.
- **The headset's microphone** takes over from the board's two while a headset is in, also when the plug goes in or out during a recording. Headphones without a microphone look the same to the plug's switch, so the firmware gives the microphone its supply and watches for the step that only a microphone lets through. That takes about a second, in which the board's own microphones are heard.
- **The plug's sense shares USB D−** with the test pads. The USB there is a second console for bring-up until the first sound or recording, which takes the pin; the next start gives it back.
- **The recording LED** is lit whenever any microphone runs, for memos and dictation as for long recordings.
- **The memo button and the recording switch** send the memo and recording keys (`controls.c`, through `port_keys_post_key`), beside whatever keyboard is in use. The switch is read at start-up too: on, it starts a recording.
- **The battery's charge** comes from the gauge on the Keyboard Board, through the link's register 0x71 ([Keyboard sources](Dev-Keyboard-Sources.md#keyboard-plan-a-keyboard-controller-on-i2c-decided-the-i2c-source-built)). "Charging" means that USB power is there.
- **Deep standby** ends at a key, the memo button, the clock's alarm (all low when active, on EXT1) or a move of the recording switch (EXT0, set for the position it is not in). Nothing sets an alarm yet.
- **The console** is UART0 at 460800 baud, which the Keyboard Board carries to its USB-C socket while `tools/i2c_keyboard.py bridge` runs, as the XIAO does on [the bench](Dev-Bench.md). Flashing goes the same way: `python3 tools/i2c_keyboard.py flash-board --build port/palmtop/build`. If that fails, the board has USB test pads and BOOT and RESET buttons.

Not written yet: the front light, whose driver is put to sleep at start-up; and alarms. The Palmtop is not among the boards of the firmware releases.

## To check at bring-up

- The panel's first refresh, and that nothing is warm with both supplies off in deep standby.
- The slow clock: whether the log has the RC oscillator's line above.
- The time after a power cut with the cell in.
- The card's removal checks (`CONFIG_ESP200_STORAGE_TEST`), which switch its supply.
- The microphones' gain, by ear, and whether both are heard.
- The codec, at volume 1 first, with nobody wearing headphones: `0x1D P t` plays a tone, and `0x1D P r` shows what the microphones get.
  - The speaker, then each side of the headset, and the change between them as the plug moves.
  - How loud volume 10 is in the headset and in the speaker, where it may clip.
  - Any thump in the headset at a start, at a sound's beginning and at its end. If there is one at each sound, the tie-off buffer needs the amplifiers' bias too (`P1_IDLE` in `codec.c`).
  - The headset's microphone: the step in the log (`headset: a step of …`) with a headset and with plain headphones, against `HS_STEP` in `audio.c`; then its gain, by ear.
  - That G19 reads the plug once USB has let go of it.
- The codec's current while the board is awake and silent: its reference and tie-off buffer should take about 0.1 mA.
- Each of the four ways out of deep standby, and its current.
- The current of the front light's driver, asleep from start-up, and of the codec in deep standby, when all of it is off. By their datasheets (TI SNVS974B, Nuvoton rev. 2.2) the LM3630A asleep draws 1 µA, 4 at most, and the NAU88C22 with all of it off about 7 µA with a 1.8 V core; here the core has 3.3 V.
