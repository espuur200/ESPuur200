# ESPuur200

A pocket writing device with a real keyboard, in the spirit of the HP 200LX
palmtop, built around the ESP32-S3 (and the ESP32-P4 on the Tab5). It turns
on at once, is driven entirely from the keyboard, and writes English and
Japanese, with language-model completion when a network is there. It also
captures thoughts by keyboard and voice for a server-side agent, and carries
an RPN calculator, a file manager and an SSH terminal.

This project is not affiliated with or endorsed by HP.

## Using it

- [Getting started](user/User-Getting-Started.md): choosing a board, putting
  the firmware on it, the first start.
- The boards: [M5Stack CoreS3-SE](user/devices/Device-CoreS3-SE.md),
  [M5Stack Tab5 with its keyboard](user/devices/Device-Tab5.md),
  [CrowPanel 5.79-inch e-paper](user/devices/Device-CrowPanel-579.md).
- No board yet? Try the [simulator](user/User-Simulator.md).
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
  board's page: [CoreS3-SE](dev/hardware/Port-CoreS3-SE.md),
  [Tab5](dev/hardware/Port-Tab5.md),
  [CrowPanel 5.79](dev/hardware/Port-CrowPanel-579.md).
- [Decisions](dev/decisions/Decisions.md): why things are the way they are.
- [Doc conventions](Doc-Conventions.md): where a page goes and how to write it.

## Where it is going

- [Roadmap](future/Future-Roadmap.md),
  [the Palmtop](future/Future-Palmtop.md), the project's own device,
  [open questions and risks](future/Future-Open-Questions.md).
