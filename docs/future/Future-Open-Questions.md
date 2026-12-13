# Open questions and risks

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

Questions not yet settled and risks being watched. When one is settled, the
answer goes in a [decision record](../dev/decisions/Decisions.md) or in the
page it concerns, and the question leaves this page.

## Open questions

- **Settings on a finished device.** Whether it also takes its settings
  over USB, as development boards do, and how the SSH key gets onto it. A
  proxy on a home server that keeps the API key off the device remains an
  option ([Settings and lock](../dev/software/Dev-Settings-and-Lock.md)).
- **Ties and the exponent range in the calculator.** How HP's 12-digit
  calculators break ties (R5), and whether to widen the exponent range to
  ±499 (R6), are for the maintainer to decide
  ([Calc's numbers](Future-Calculator-Numbers.md)).
- **Key switch and controller module** for the keyboard's own board: the
  Panasonic EVQQ2B03W and the Raytac MDBT50Q-1MV2 are under consideration,
  to be settled by a test board ([Keyboard hardware](../dev/hardware/Dev-Keyboard-Hardware.md)).
- **The keypad's stroke, printing and fixing**, and room under its frame
  for diodes and LEDs ([`hardware/keyboard_pcb`](../../hardware/keyboard_pcb/README.md)).
- **Sleep in I2C mode** for the keyboard: a wake from ZMK's system off
  loses the key that woke it, so interrupt-driven scanning may be the
  answer; to be measured first ([Keyboard firmware](../dev/hardware/Dev-Keyboard-Firmware.md)).
- **Splitting the own device into two boards**: which panel, whose keys,
  how the main chip is flashed, and what a reflective display changes
  ([`hardware/board_split.md`](../../hardware/board_split.md)).
- **USB keyboards**: whether to support them at all
  ([Keyboard sources](../dev/hardware/Dev-Keyboard-Sources.md)).

## Risks being watched

- **Internal RAM.** Bluetooth beside Wi-Fi, the tailnet and completion fits
  only with a panel that keeps its own image; the CoreS3-SE's worst case
  under combined load is near the agreed floor
  ([The project's own device](Future-Own-Device.md#choosing-the-panel)).
- **A board that once did not find ZMK** after a long flash, until both
  were restarted; not explained ([Keyboard firmware](../dev/hardware/Dev-Keyboard-Firmware.md)).
- **A recording stamped 18 s early** once, perhaps the clock in light sleep
  running on the internal RC oscillator; not reproduced
  ([Capture and audio](../dev/software/Dev-Capture-and-Audio.md)). The own
  device gives the ESP32-S3 its clock chip's 32.768 kHz instead
  ([`hardware/own_device`](../../hardware/own_device/README.md)).
- **A power cut during a write** leaves the card's clusters taken until a
  PC's disk check ([Filer, known limits](../dev/software/Dev-Filer.md#known-limits)).
- **Vendored code with local changes**: libssh2 from an unmerged pull
  request and MicroLink, each with fixes listed in its README, have to be
  carried forward by hand
  ([Terminal and SSH](../dev/software/Dev-Terminal-and-SSH.md),
  [Networking and tailnet](../dev/software/Dev-Networking-and-Tailnet.md)).
- **No flash encryption yet**: anyone with a board can read its keys
  ([Settings and lock](../dev/software/Dev-Settings-and-Lock.md)).
