# CrowPanel ESP32 E-Paper HMI 5.79-inch

Written for people using an ESPuur200.

The firmware for Elecrow's CrowPanel ESP32-S3 5.79" E-Paper (792×272) is the
ESP-IDF project in `port/crowpanel579`: the editor runs on its e-paper panel in
four shades (black, two greys and white), with a waveform of its own, about
110 ms from a key to the glass
([Port: CrowPanel 5.79](../../dev/hardware/Port-CrowPanel-579.md)), the notes and the dictionary on its
SD card; its USB-C socket goes to a CH340 serial chip, so its console is
`/dev/ttyUSB0` at 115200 baud (the tools take `-p /dev/ttyUSB0`).

```sh
. ~/esp/esp-idf/export.sh
idf.py -C port/crowpanel579 build
idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash
```

Each character goes up black at once (Crisp). Setup's Display, E-paper,
offers Soft instead: a character shows sooner (about 75 ms) and darkens a
moment later. Typed text settles a second or so after typing stops; a new
screen (another app) comes up with a full refresh, which flashes the panel
for about two seconds; so does the screen going off after a good deal of
typing, which clears what the changes left.

The rest (settings, the dictionary) is as in [Getting started](../User-Getting-Started.md). How its e-paper is driven is in [Port: CrowPanel 5.79](../../dev/hardware/Port-CrowPanel-579.md).
