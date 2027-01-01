# ESPuur200

**What would a machine made for writing look like today?**

ESPuur200 is a pocket device for getting words down: a real keyboard, a
screen that shows your text and little else, and on at once. AI helps where
it is useful. It can suggest the next words, choose the right kanji, turn
speech into text, read your notes aloud and answer questions about them. The
writing stays yours, in plain Markdown files, and the editor works without a
network.

It writes English and Japanese, is driven entirely from the keyboard, and
carries an RPN calculator, a file manager and an SSH terminal. It is built
around the ESP32-S3 (and the ESP32-P4 on the Tab5).

It is deeply inspired by the HP 200LX, the 1990s palmtop that showed how much
a pocket computer with real keys could do:
[what we learned from it](Inspiration.md), and what is new. The project is
not affiliated with or endorsed by HP.

## Using it

- [Getting started](user/User-Getting-Started.md): choosing a board, the first
  start, the settings.
- [Installing the firmware](user/User-Firmware.md): the files to download for
  each board, and writing them to it.
- The boards: [M5Stack CoreS3-Lite](user/devices/Device-CoreS3-Lite.md),
  [M5Stack Tab5 with its keyboard](user/devices/Device-Tab5.md),
  [CrowPanel 5.79-inch e-paper](user/devices/Device-CrowPanel-579.md).
- No board yet? Try it [in your browser](https://espuur200.github.io/ESPuur200/demo/), or run the
  [simulator](user/User-Simulator.md) on a PC.
- The apps: [Editor](user/User-Editor.md),
  [Notes and links](user/User-Notes-and-Links.md),
  [Japanese input](user/User-Japanese-Input.md),
  [Text completion](user/User-Text-Completion.md),
  [Calculator](user/User-Calculator.md), [Filer](user/User-Filer.md),
  [SSH terminal](user/User-Terminal.md), [Capture](user/User-Capture.md),
  [Asking Hermes](user/User-AI-Editor.md).
- [Keys](user/User-Keys.md), [Lock and security](user/User-Lock-and-Security.md),
  [Running the Hub](user/User-Hub-Setup.md).

## Working on it

- [Building and testing](dev/Dev-Building-and-Testing.md) and the
  [repository layout](dev/Dev-Repository-Layout.md).
- Software: start with the
  [architecture overview](dev/software/Dev-Architecture-Overview.md).
- Hardware: the [port layer](dev/hardware/Dev-Port-Layer.md), then each
  board's page: [CoreS3-Lite](dev/hardware/Port-CoreS3-Lite.md),
  [Tab5](dev/hardware/Port-Tab5.md),
  [CrowPanel 5.79](dev/hardware/Port-CrowPanel-579.md).
- [Decisions](dev/decisions/Decisions.md): why things are the way they are.
- [Doc conventions](Doc-Conventions.md): where a page goes and how to write it.

## Where it is going

- [Roadmap](future/Future-Roadmap.md),
  [the Palmtop](future/Future-Palmtop.md), the project's own device,
  [open questions and risks](future/Future-Open-Questions.md).
