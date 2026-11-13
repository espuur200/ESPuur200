# ESP200

A pocket writing tool with a real keyboard, in the spirit of the HP 200LX
palmtop, built around an ESP32-S3.

The goal is a device that turns on instantly, lasts a long time on a charge,
and is driven entirely from the keyboard. Its main job is writing, in English
and Japanese, with optional LLM text completion when a network is available.

This project is not affiliated with or endorsed by HP.

## Status

Early development. There is no hardware yet. What exists today:

- A portable C core: 1-bit framebuffer, bitmap fonts with Japanese support,
  UTF-8 handling, a character-cell grid, display profiles and a first set of
  layout rules.
- A hardware layer interface that the core uses for the display, keyboard,
  clock, storage and network.
- A desktop simulator (SDL2) that implements that interface, so the software
  can be developed and tested on a PC.
- A plain-text editor: soft wrapping for English and Japanese, selection,
  cut/copy/paste, undo and redo, and safe saving.
- A demo screen that shows English and Japanese text on any supported panel
  size.

Planned next: Markdown styling and note links in the editor, a file browser,
LLM text completion, Japanese input, an SSH terminal and an RPN calculator.
See [docs/architecture.md](docs/architecture.md).

## Building

On Ubuntu 24.04:

```sh
sudo apt install build-essential cmake python3 libsdl2-dev
cmake -S . -B build
cmake --build build -j
```

SDL2 is only needed for the simulator. Without it the core and its tests
still build.

## Running the simulator

```sh
./build/esp200-sim notes.md                     # edit a file on a 640x200 panel
./build/esp200-sim --display 640x480 notes.md   # another built-in panel
./build/esp200-sim --display 800x480 --font 12 notes.md
./build/esp200-sim                              # edit untitled.md
./build/esp200-sim --demo                       # display demo instead of the editor
./build/esp200-sim --list                       # list the built-in panels
./build/esp200-sim --help
```

A file that does not exist yet is created when you first save.

| Keys | Action |
|---|---|
| Arrows, PgUp, PgDn | Move. Hold Shift to select. |
| Home, End | Start and end of the paragraph |
| Ctrl+Home, Ctrl+End | Start and end of the document |
| Ctrl+S or F2 | Save |
| Ctrl+Z, Ctrl+Y | Undo, redo |
| Ctrl+X, Ctrl+C, Ctrl+V | Cut, copy, paste |
| Ctrl+A | Select all |
| F3 | Change the font size |
| Ctrl+Q or F8 | Quit. Asks first if there are unsaved changes. |

The clipboard is the editor's own and is not shared with the desktop.

Leave the host's input method off while typing into the simulator. The
device will have its own Japanese input.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

- `core` checks UTF-8 decoding, framebuffer drawing, font lookup, the cell
  grid, layout rules and display profiles.
- `editor` checks the text buffer, file loading and saving, wrapping, cursor
  movement, editing, undo and the editor's key handling. Parts of it run
  random editing sessions and check them against simple invariants.
- `render` draws the demo and editor screens for several panels and compares
  each result with a reference image in `tests/golden`.
- `sim_smoke` and `sim_smoke_demo` start the simulator on SDL's dummy video
  driver.

If a rendering change is intended, regenerate the reference images and review
them before committing:

```sh
E200_UPDATE_GOLDEN=1 ./build/test_render
```

The images are binary PBM files, which most image viewers open.

## Layout of this repository

| Path | Contents |
|---|---|
| `core/` | Portable C code. No operating system or hardware dependencies beyond the hardware layer. |
| `core/include/e200/hal.h` | The hardware layer interface. |
| `sim/` | Desktop simulator: the hardware layer on SDL2. |
| `tools/bdf2c.py` | Converts BDF fonts to C sources at build time. |
| `tests/` | Unit tests and reference images. |
| `third_party/shinonome/` | Shinonome bitmap fonts (public domain). |
| `docs/` | Design notes. |

## Licence

This project's own code is released under the MIT License; see
[LICENSE](LICENSE).

The Shinonome fonts in `third_party/shinonome` are in the public domain; see
the files in that directory.
