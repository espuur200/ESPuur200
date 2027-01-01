# Roadmap

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

What is built is described in the [user pages](../Home.md); this page lists
the work still open, grouped by subject, each with the page that holds the
details. Within a group the first item is the nearest. The three boards the
work is aimed at are in [ADR-0003](../dev/decisions/ADR-0003-Three-Target-Boards.md).

## Writing and notes

- **File sync** between the card and a server, through a server-side file
  interface, after its conflict and recovery rules are specified and
  tested: [Sync](Future-Sync.md).
- **Completion in the middle of a line.** Today the text after the cursor
  is not sent ([Completion, known limits](../dev/software/Dev-Completion.md#known-limits)).
- **Reconversion** of Japanese text already in the note, and the
  conversion limits listed in [Japanese input, known limits](../dev/software/Dev-Japanese-Input.md#known-limits).
- **Vault on a large card.** The switcher, Search Notes and Backlinks have
  not been measured on an SD card with a large vault; renames do not yet
  change the links to a note ([Vault, known limits](../dev/software/Dev-Vault.md#known-limits)).
- **Filer:** telling the editor when its open note is renamed, moved or
  deleted; Japanese input in Filer's boxes ([Filer, known limits](../dev/software/Dev-Filer.md#known-limits)).
- **Images in Filer's File View**, once the core draws grey
  ([ADR-0006](../dev/decisions/ADR-0006-Grey-in-the-Core.md)): PNG and
  JPEG files on the card shown on F8 or Enter, decoded on the board,
  scaled to the screen and diffused to the four shades; then files on the
  server, where File View does not reach yet
  ([Filer, known limits](../dev/software/Dev-Filer.md#known-limits)), and
  later pictures linked from Markdown notes.
- **Menus for the remaining apps**: the calculator's Edit (the clipboard),
  and a launcher whose list can be changed ([Menus](../dev/software/Dev-UI-Toolkit.md#menus)).

## Capture and audio

- Sending a long recording's segments while it runs, not only after it
  ends.
- The memo button, the recording switch and the recording LED on the
  Palmtop's Display Board (G1, G2, G3, drawn 2026-12-13), its two
  microphones, its speaker and its headset jack: written, to be tried when
  the boards are here ([Port: the Palmtop](../dev/hardware/Port-Palmtop.md#to-check-at-bring-up)).
- A choice of voices for reading aloud in Setup rather than a name to type ([Reading aloud](../dev/software/Dev-Read-Aloud.md)).
- The front light's driver (an LM3630A on the link's I2C bus) and a key or Setup row for its
  brightness and warmth, once a light guide is on hand.
- Holding full speed only while a frame is encoded, for battery life
  while recording.
- The other known limits in [Capture and audio](../dev/software/Dev-Capture-and-Audio.md).

## Keyboards

- **ZMK firmware, K7 and K8**: sleep in I2C mode (measured before
  deciding) and a longer report queue (K7); the Keyboard Board (K8) is
  written and waits for the boards ([Keyboard firmware](../dev/hardware/Dev-Keyboard-Firmware.md)).
- **The Palmtop's boards**, designed in the project's hardware repository, which is not published yet
  ([The Palmtop](Future-Palmtop.md)): bringing up
  their firmware, which is written but has not run
  ([Port: the Palmtop](../dev/hardware/Port-Palmtop.md)), and USB
  numbers of their own before any is given away.
- **USB keyboards**, last, and possibly dropped
  ([Keyboard sources](../dev/hardware/Dev-Keyboard-Sources.md)).

## Boards

- **CoreS3-Lite**: waking from deep standby by the power button (the
  ULP reading the power chip), and the few keys that are still slow for no
  known reason ([Port: CoreS3-Lite](../dev/hardware/Port-CoreS3-Lite.md),
  [Port layer](../dev/hardware/Dev-Port-Layer.md)).
- **Tab5**: the power button writing the session, a real power-off, wake
  from deep sleep, battery life, SSH and Filer on the board, and the
  cursor placed by a tap ([Port: Tab5](../dev/hardware/Port-Tab5.md#power)).
- **CrowPanel 5.79**: the keyboard's line wired, so that a key wakes it
  from deep standby (the Menu button does now), its other buttons read, a
  build without `CONFIG_ESP200_CONSOLE_KEEPS_AWAKE` for light sleep in
  short idle when no console is attached, and a connected BLE keyboard
  tried under load
  ([Port: CrowPanel 5.79](../dev/hardware/Port-CrowPanel-579.md)).
- **Grey in the product** ([ADR-0006](../dev/decisions/ADR-0006-Grey-in-the-Core.md)):
  the core draws four shades into a 2-bit framebuffer, with colours in its
  drawing calls and an RGB565 format beside it, and its golden images are
  PNG, and the simulator shows them, or full colour with `--colour`; the
  CoreS3-Lite and the Tab5 show the greys or, built as an option, full
  colour, and their screen dumps and the tools follow (done, still to be
  looked at on the boards: the CoreS3-Lite's greys on its reset gamma, the
  colour build's redraw time); the CrowPanel shows the four shades
  through the scan engine the bench experiment chose, its scan size
  (crisp 8 frames by default, or a softer 4) a setting in Setup (done,
  still to be measured with the camera for ghost and retention, and looked
  at); the greys put to use: the editor's selection light grey behind
  black text, the suggestion dark grey from 12 dots, the graph's lines at
  0 light grey (done, for the owner to judge)
  ([Port: CrowPanel 5.79](../dev/hardware/Port-CrowPanel-579.md#in-the-product-step-e10e)).
- **The Palmtop**, the project's own device around the 5.79-inch e-paper
  panel: [The Palmtop](Future-Palmtop.md).

## Calculator

The numbers' test plan, R1 to R12, with what is still open:
[Calc's numbers: roadmap and test plan](Future-Calculator-Numbers.md).

## Security and settings

- Flash encryption, so that the API key and Wi-Fi password cannot be read
  out of a board's flash.
- How a finished device takes its settings and SSH key
  ([Open questions](Future-Open-Questions.md)).
