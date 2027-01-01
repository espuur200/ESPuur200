# ESPuur200

**What would a machine made for writing look like today?**

ESPuur200 is a pocket device for getting words down: a real keyboard, a
screen that shows your text and little else, and on at once. AI helps where
it is useful. It can suggest the next words, choose the right kanji, turn
speech into text, read your notes aloud and answer questions about them. The
writing stays yours, in plain Markdown files, and the editor works without a
network.

It writes English and Japanese, is driven entirely from the keyboard, and is
built around an ESP32-S3.

It is deeply inspired by the HP 200LX, the 1990s palmtop that showed how much
a pocket computer with real keys could do: [what we learned from it, and what
is new](docs/Inspiration.md). The project is not affiliated with or endorsed
by HP.

<img src="docs/images/device-tab5.jpg" width="560" alt="The editor on a small tablet with a keyboard below its screen, showing a note called A day for writing: a heading, a word in bold, three task boxes, links to two other notes and a quotation">

The editor on a ready-made board, M5Stack's [Tab5](https://shop.m5stack.com/products/m5stack-tab5-iot-development-kit-esp32-p4)
with its [keyboard](https://shop.m5stack.com/products/keyboard-for-tab5). It also
runs on [two others](docs/user/User-Getting-Started.md#choosing-a-board); the
project's own device is still in design.

Notes are plain Markdown files, with headings, task lists and links between notes:

<img src="docs/images/readme-editor.png" width="794" alt="A note about a weekend trip on a wide 792 by 272 screen, with headings, bold text, a task list, a link to another note and the key bar">

Pause while writing, and an LLM suggests the next words in grey; Tab accepts them:

<img src="docs/images/readme-completion.png" width="794" alt="A page of a novel. After the words She opened her notebook and, the suggestion began to write is shown in grey">

| | |
|---|---|
| <img src="docs/images/readme-japanese.png" width="322" alt="A diary in Japanese, with a phrase being converted from kana to kanji and a list of candidates"><br>Japanese input, converted on the device | <img src="docs/images/readme-launcher.png" width="322" alt="The launcher, with icons for Notes, Terminal, Calc, Filer and Setup"><br>The apps |
| <img src="docs/images/readme-plot.png" width="322" alt="A curve drawn by the calculator, with its axes"><br>The calculator's Solver, plotting an equation | <img src="docs/images/readme-filer.png" width="322" alt="A list of files with their sizes and dates"><br>Filer, the file manager |

These are the simulator's screens: the wide ones at the size of the 5.79" e-paper (792×272), the small ones at the CoreS3-Lite's (320×240).

## Names

| Name | What it is |
|---|---|
| **ESPuur200** | The whole project; "an ESPuur200" is any device that runs its firmware |
| **ESPuur200 Firmware** | What runs on the ESP32, in this repository; it is the same on the ready-made boards, which keep their makers' names, and on the Palmtop |
| **ESPuur200 Keyboard Firmware** | What runs on the nRF52840 of the project's own keyboards: ZMK with this project's module, in `keyboard/` |
| **ESPuur200 Palmtop** | The project's own device, in design: e-paper display and keyboard in a clamshell, with a Display Board in the lid and a Keyboard Board in the base |
| **ESPuur200 Folio** | A Bluetooth keyboard, in design: the same Keyboard Board in a folding case that holds a phone |
| **LXM5x5** | A prototype keyboard from 2024, which the Keyboard Firmware also runs on; not a product |

## What it does

- A portable C core: a framebuffer of four shades of grey (full colour as an
  option), bitmap fonts with Japanese support,
  UTF-8 handling, a character-cell grid, display profiles and a first set of
  layout rules.
- A hardware layer interface that the core uses for the display, keyboard,
  clock, storage and network.
- A desktop simulator (SDL2) that implements that interface, so the software
  can be developed and tested on a PC.
- A text editor: soft wrapping for English and Japanese, selection,
  cut/copy/paste, undo and redo, and safe saving.
- Notes in a folder (a "vault"): Markdown shown as source with light styling,
  links between notes that can be followed (to a heading too), back and
  forward, backlinks, a search of every note's text, a list of the note's
  headings, task boxes ticked with a key, a file browser and a quick switcher
  that finds a note by name.
- Text completion: after a pause in typing, the next words are suggested by
  an LLM (through OpenRouter), with the notes linked nearby as background,
  and shown as ghost text that one key accepts.
- Japanese input: romaji becomes kana, Space converts it into phrases of
  kanji and kana with a dictionary on the device, and the candidates you
  choose are remembered. When online, an LLM's conversion of the whole
  sentence is offered beside the device's own, and Tab takes it.
- Reading aloud: a key sends the marked text or the paragraph to a speech
  model (through OpenRouter) and plays it on the device's speaker, English
  and Japanese mixed as they come. The CoreS3-Lite and the Tab5 have one.
- An SSH terminal: UTF-8 and double-width characters, the escape sequences
  full-screen programs use, host keys checked against the device's own
  known-hosts file, login by key file or password, scrollback, and the
  same Japanese input as the editor.
- An RPN calculator, its design the HP 200LX's, in decimal arithmetic to 12
  digits: a four-level stack, Last X and ten registers, Math
  functions (logarithms, powers, trigonometry, conversions, factorials),
  Business%, time value of money with amortization and interest rate
  conversion, date arithmetic, cash flows (IRR, NPV), list statistics with
  curve fitting and forecasts, unit and currency conversions, and the
  Solver: your own equations, solved for any of their variables and
  plotted.
- Filer, a file manager: two windows on the card,
  copy, move, delete, rename and new directories, with files never left
  half written; one window can show a server over SSH, with copying and
  moving both ways and Backup to it.
- A demo screen that shows English and Japanese text on any supported panel
  size.

It runs on three boards: the M5Stack CoreS3-Lite, the M5Stack Tab5 with its
keyboard, and Elecrow's CrowPanel 5.79" e-paper board, the test bed for the
project's own device, the ESPuur200 Palmtop. On a PC, a simulator runs the same software.
The project is in early development.

## Try it

[In your browser](https://espuur200.github.io/ESPuur200/demo/), on a computer, a tablet
or a phone, with nothing to install.

On one of the three boards: [download the firmware and write it to the
board](docs/user/User-Firmware.md) from a browser.

Or the simulator, on Ubuntu 24.04:

```sh
sudo apt install build-essential cmake python3 libsdl2-dev libssl-dev libssh2-1-dev
cmake -S . -B build && cmake --build build -j
./build/esp200-sim notes.md
```

## Documentation

The documentation is in [`docs/`](docs/Home.md), and on the web at
<https://espuur200.github.io/ESPuur200/>:

- **Using it:** [Getting started](docs/user/User-Getting-Started.md),
  [Keys](docs/user/User-Keys.md), the apps, and a page for each board.
- **Working on it:** [Building and testing](docs/dev/Dev-Building-and-Testing.md),
  the software's design and each board's port.
- **Where it is going:** [Roadmap](docs/future/Future-Roadmap.md).

## Licence

This project's own code is released under the MIT License; see
[LICENSE](LICENSE).

The Shinonome fonts in `third_party/shinonome` are in the public domain, and
the M+ font in `third_party/mplus` and the Misaki font in
`third_party/misaki` may be used, copied and distributed freely, changed or
not, commercially too; see the files in those directories.

libssh2 in `third_party/libssh2` is under the BSD 3-clause licence; see
its `COPYING`. A firmware binary contains it, so its notice goes with one
(`espuur200-licences.txt` in each release).
The same holds for miniz's inflater in `third_party/miniz`, under the MIT
licence (its `LICENSE`), Opus in `third_party/opus`, under the BSD 3-clause
licence (its `COPYING`), and, on the boards that join a tailnet, MicroLink in
`third_party/microlink`, under the MIT licence with parts under the BSD
3-clause licence (its README lists them). The web demo has a page of its own
with the licences of all it contains (`web/licences.html`).

The conversion dictionary is built from the open-source dictionary of Mozc
(BSD 3-clause; its data carries the IPAdic notices of NAIST and ICOT). It is
downloaded, not checked in. A `dict.bin` passed on to others, by itself or
on a device, must come with those notices; see
[third_party/mozc/README.md](third_party/mozc/README.md).

The smoothed fonts are rendered from Noto Sans Mono CJK JP, under the SIL
Open Font License 1.1. The font is downloaded, not checked in; a
`fonts.bin` made from it is a Modified Version under the same licence and
carries that licence's text and the font's copyright line, which the
device's Help shows (About, Fonts Licence); see
[third_party/noto/README.md](third_party/noto/README.md).
