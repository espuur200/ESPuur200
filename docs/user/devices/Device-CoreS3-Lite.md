# M5Stack CoreS3-Lite

Written for people using an ESPuur200.

M5Stack's [CoreS3-Lite](https://shop.m5stack.com/products/m5stack-cores3-lite-esp32s3-iot-dev-kit-v1b): an ESP32-S3 with 16 MB of flash and 8 MB of PSRAM, a 320×240 LCD, an SD card slot, two microphones, a speaker (it [reads notes aloud](../User-Editor.md#reading-aloud)) and a 200 mAh battery. The editor shows 40 × 15 cells with the 16-dot font. The port's internals are in [Port: CoreS3-Lite](../../dev/hardware/Port-CoreS3-Lite.md).

![The CoreS3-Lite on a stand behind a small black keyboard, with a short note open on its screen](../../images/device-cores3-lite.jpg)

The board with the LXM5x5, a prototype keyboard of this project's from 2024
that is not for sale; any Bluetooth LE keyboard can take its place
([below](#keyboards)).

![The back of the CoreS3-Lite: a yellow frame with a label that says CoreS3/SE and M5Stack](../../images/device-cores3-lite-back.jpg)

The label on the back says CoreS3/SE on this CoreS3-Lite too, so it does not
tell the models apart. The Lite has a camera below the screen, which the
CoreS3-SE has not.

The firmware uses neither the camera nor the motion and light sensors, so it
should run on a CoreS3-SE as well, which has none of them and comes without
a battery. That has not been tried. These pages called the board a CoreS3-SE
until 2026-12-30, by mistake.

## Flashing

[Installing the firmware](../User-Firmware.md) has the files to download and how to write
them. To build it instead, it is the ESP-IDF v6.1.1 project in `port/cores3`:

```sh
. ~/esp/esp-idf/export.sh
idf.py -C port/cores3 build
idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
```

The rest (settings, the dictionary) is as in [Getting started](../User-Getting-Started.md).

If flashing fails because the running firmware has taken the USB
port, hold the reset button for about two seconds until the green LED
lights (download mode) and try again.

## Keyboards

The board takes a Bluetooth LE keyboard, an I2C keyboard controller, M5Stack's Tab5 Keyboard, and keys from its USB console ([Keyboards](../User-Getting-Started.md#keyboards)).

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
unset or `us`). Wire its 2×5 header to the CoreS3-Lite's M-Bus with five
wires: 3V3 (header pin 5) to M-Bus pin 12, GND (pin 2) to pin 1, SDA (pin 8)
to pin 19 (G2), SCL (pin 7) to pin 20 (G1) and INT (pin 9) to pin 4 (G8);
not from a Grove port, which carries 5 V.

The Tab5 Keyboard's keys are in [Keys](../User-Keys.md#the-tab5-keyboard). Printed cases that join the two will come with the project's hardware repository, which is not published yet.

## Power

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
BLE keyboard cannot wake the board from deep standby or off. The ON key
of an ESPuur200 keyboard sends the board into deep standby at once; over
Bluetooth only the reset button starts it again. On this board
the power button cannot wake the chip from deep standby, only switch it on
from off. If the session cannot be written, the board stays on and shows
"Backup failed". Holding the power button for 4 seconds still cuts the
power at once, losing what was typed in the last 2 seconds.

## Microphones

Voice memos, dictation and long recordings record from the board's two microphones (the ES7210); see [Capture](../User-Capture.md).
