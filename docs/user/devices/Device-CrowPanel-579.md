# CrowPanel ESP32 E-Paper HMI 5.79-inch

Written for people using an ESPuur200.

The firmware for Elecrow's [CrowPanel ESP32-S3 5.79" E-Paper](https://www.elecrow.com/crowpanel-esp32-5-79-e-paper-hmi-display-with-272-792-resolution-black-white-color-driven-by-spi-interface.html) (792×272) is the
ESP-IDF project in `port/crowpanel579`: the editor runs on its e-paper panel in
four shades (black, two greys and white), with a waveform of its own, about
110 ms from a key to the glass
([Port: CrowPanel 5.79](../../dev/hardware/Port-CrowPanel-579.md)), the notes and the dictionary on its
SD card; its USB-C socket goes to a CH340 serial chip, so its console is
`/dev/ttyUSB0` at 115200 baud (the tools take `-p /dev/ttyUSB0`).

![The CrowPanel's wide e-paper screen on a stand behind a small black keyboard, showing a short essay called In defence of the small screen](../../images/device-crowpanel-579.jpg)

The board with the LXM5x5, a prototype keyboard of this project's from 2024
that is not for sale; any Bluetooth LE keyboard can take its place
([Keyboards](../User-Getting-Started.md#keyboards)). The font here is the
28-dot one (View, Character Size), which gives nine lines.

## Flashing

[Installing the firmware](../User-Firmware.md) has the files to download and how to write
them. To build it instead:

```sh
. ~/esp/esp-idf/export.sh
idf.py -C port/crowpanel579 build
idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash
```

## The screen

Each character goes up black at once (Crisp). Setup's Display, E-paper,
offers Soft instead: a character shows sooner (about 75 ms) and darkens a
moment later. Typed text settles a second or so after typing stops; a new
screen (another app) comes up with a full refresh, which flashes the panel
for about two seconds; so does the screen going off after a good deal of
typing, which clears what the changes left. Fn+Space on the LXM5x5 keyboard,
or Ctrl+Alt+R on any keyboard, asks for one at any time.

## Power

When it sleeps, the glass keeps the last screen, with a crescent moon at
the right of the top row: the moon alone after a minute without a key
(`E200_SCREEN_OFF`), when any key brings it back at once; the moon with a
"z" after 15 minutes (`E200_STANDBY`), or at once by the ON key of an
ESPuur200 keyboard, in deep standby. From deep standby
the MENU button starts
it again, as does the reset button, with the note and the cursor where they
were. Its keyboard's interrupt line, which would let a key do the same, is
not wired yet. It goes to deep standby with the USB cable in too (the
board cannot tell a computer from a charger there); `E200_STANDBY=0` keeps
it from that, so the screen-off idle is as far as it goes. In deep standby
the console is silent until the board is woken or reset (the tools that
reset it, such as `device_screenshot.py --reset`, do).

The rest (settings, the dictionary) is as in [Getting started](../User-Getting-Started.md). How its e-paper is driven is in [Port: CrowPanel 5.79](../../dev/hardware/Port-CrowPanel-579.md).
