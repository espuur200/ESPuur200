# Port: Waveshare ESP32-S3-Touch-LCD-5

Written for people working on ESPuur200's code or hardware.

Kept building, no longer developed (since the three targets were chosen on 2026-12-05).

`port/waveshare5` is the project for Waveshare's
ESP32-S3-Touch-LCD-5 (800×480, Rev 1.2): the
editor runs on its panel, typed on the Tab5 Keyboard (on the terminal
block's I2C, wired as in `hardware/case/README.md`) or from the USB
console, with the notes and the dictionary on its SD card, so Japanese
input works offline as on the CoreS3-SE. Wi-Fi, completion and the tailnet
work as there; it has no Bluetooth, as BLE does not fit in its internal
RAM beside Wi-Fi and the panel, so its keyboard is the I2C one. Its one USB-C socket is the
console, as on the CoreS3-SE. Waveshare says the screen alone draws about
550 mA; on a PC port that gives less than 500 mA, keep the battery switch
off.

```sh
idf.py -C port/waveshare5 build
```

> The rest of this page comes from `docs/architecture.md` in phase 4.
