# M5Stack Tab5 with its keyboard

Written for people using an ESPuur200.

M5Stack's [Tab5](https://shop.m5stack.com/products/m5stack-tab5-iot-development-kit-esp32-p4)
with M5Stack's [Tab5 Keyboard](https://shop.m5stack.com/products/keyboard-for-tab5): an ESP32-P4 with a 5" 1280×720
touch screen, an SD card slot, microphones, a speaker, a headphone jack and a battery, with Wi-Fi and
Bluetooth through a second chip. The editor shows 80 × 22 cells (the
screen drawn with doubled pixels). The port's internals are in
[Port: Tab5](../../dev/hardware/Port-Tab5.md).

![The Tab5 with its keyboard below the screen, and a note open: a heading, a word in bold, task boxes, links to other notes and a quotation](../../images/device-tab5.jpg)

A note in the 28-dot font (View, Character Size), larger than the usual 16-dot one.

## What works

The editor and every app, notes and the dictionary on the SD card,
Japanese input offline, Wi-Fi with completion, the tailnet, a Bluetooth LE
keyboard, the clock, the microphone (voice memos and dictation),
[reading aloud](../User-Editor.md#reading-aloud) through the speaker or
headphones, and the touch screen. Not yet: SSH from the terminal and Filer has not been tried
on this board, the power button does not save the session, and there is
no deep standby.

Units with the ILI9881C display (the first production run, with touch at
I2C address 0x14) are not supported yet: the screen stays dark. Nor are units
whose ESP32-P4 is chip revision 3 or newer: the firmware is built for the
earlier ones and does not start on them.

## Flashing

[Installing the firmware](../User-Firmware.md) has the files to download and how to write
them. To build it instead:

```sh
. ~/esp/esp-idf/export.sh            # ESP-IDF installed for the esp32p4 target
idf.py -C port/tab5 build
idf.py -C port/tab5 -p /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_* flash monitor
```

The Type-C port is the board's USB console. It comes back as a new
`/dev/ttyACM*` after each flash, so use its name in `/dev/serial/by-id`. If
a flash fails because the board is busy, hold the power button until the
green LED blinks fast (download mode) and try again.

A new board flashed this way needs its settings partition erased once, as the
factory firmware's data fills it (the full file to download does that by itself):

```sh
esptool erase-region 0x610000 0x100000
```

Then copy the settings and the dictionary as in
[Getting started](../User-Getting-Started.md).

## The keyboard

The Tab5 Keyboard connects to Ext Port1 and runs on 3.3 V. Its keys are in
[Keys](../User-Keys.md#the-tab5-keyboard). A Bluetooth LE keyboard pairs
as on the other boards ([Keyboards](../User-Getting-Started.md#keyboards)).

## Touch

- A tap on the key row at the bottom presses that function key.
- A tap near the top opens the menu bar; then a tap chooses a title or an
  item.
- A tap on a dialog's buttons, check boxes and radio buttons presses or
  ticks them.
- A swipe up or down is Page Down or Page Up; left or right is End or Home.
- A tap in the text does not move the cursor yet.

## Power

After a minute without a key (Setup's Screen off) the screen goes dark, and
after 5 minutes Wi-Fi goes off. Sym+Del on the Tab5 Keyboard turns the
screen off at once, without the wait, and so does the ON key of an
ESPuur200 keyboard (deep standby on the other boards). A key on the keyboard, Tab5 or Bluetooth,
brings the screen back in about a second. Touches are ignored while the
screen is off, so holding the device by its screen does not wake it. There is no
deep standby on this board, so Setup's Standby does nothing.

The power button turns the board on with a single click and off with a
double click. Turning it off this way does not write the session: save
first. With the USB cable in, a single click while the board is on
restarts it with the screen dark, and a touch then restarts it again with
the screen on; use Sym+Del to turn the screen off instead. After pulling the power or the battery, wait 5 seconds before
turning it on again, or the motion sensor may not start.

With the screen off and Wi-Fi off the board draws about 80 mA; with the
screen on, about 300 mA.
