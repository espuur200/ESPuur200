# ADR-0008: Names

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-12-28).

## Decision

ESPuur200 is the name of the whole project. Only what someone holds in
their hands and could buy gets a name of its own: the **ESPuur200 Palmtop**,
the project's own device with display and keyboard, and the **ESPuur200
Folio**, the keyboard in a folding case that holds a phone. Everything else
is called what it is: ESPuur200 Firmware, ESPuur200 Keyboard Firmware,
Display Board, Keyboard Board. The table is in the
[README](../../../README.md#names).

- The ESP32's firmware is not "the display's firmware", as it also runs on
  ready-made boards. Those have no product name: it is "ESPuur200 Firmware
  on the CoreS3-Lite".
- "ESPuur200 Keyboard" is not a product's name. The same Keyboard Board, with
  the same firmware, is in the Palmtop and in the Folio, so the name would not
  say whether the board, its firmware or a product is meant.
- The LXM5x5 keeps its name. It is a prototype the Keyboard Firmware
  supports, not a product.
- Boards have revisions (rev A, B); the products are not numbered yet.

## Consequences

- Identifiers do not change: `e200` in code, `esp200` in file and program
  names, settings, paths and protocols, so that existing settings and data
  keep working.
- Earlier records say "the own device" for the Palmtop, and the rev A boards'
  schematics do too; neither is rewritten.

## Considered

- *Easel* for the Folio, after its lid, which stands like one: it suggests a
  drawing tool.
- A name for the project apart from the devices' names: the devices carry
  the project's name in front, so one is enough.

When to revisit: before anything is sold under these names, as they have not
been searched as trademarks.
