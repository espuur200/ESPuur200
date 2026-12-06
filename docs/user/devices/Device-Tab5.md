# M5Stack Tab5 with its keyboard

Written for people using an ESPuur200.

The Tab5's port (`port/tab5`,
ESP32-P4) runs the editor on its 1280×720 panel with the Tab5 Keyboard, the SD card,
Wi-Fi, the tailnet and BLE through its C6, and the microphone; its touch screen
works: a tap on the key row at the bottom presses that function key, a tap near
the top opens the menu bar (then a tap chooses a title or an item), a tap on a
dialog's buttons, check boxes and radio buttons presses or ticks them, and a swipe
up or down is Page Down or Up, left or right End or Home. A tap in the text does
not move the cursor yet.

```sh
. ~/esp/esp-idf/export.sh
idf.py -C port/tab5 build
```

> More (flashing, the keyboard, power and limits) comes from `docs/tab5_port.md` in phase 5 of the documentation's reorganization ([Doc conventions](../../Doc-Conventions.md)).
