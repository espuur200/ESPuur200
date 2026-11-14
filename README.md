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
- A text editor: soft wrapping for English and Japanese, selection,
  cut/copy/paste, undo and redo, and safe saving.
- Notes in a folder (a "vault"): Markdown shown as source with light styling,
  links between notes that can be followed, back and forward, a file browser
  and a quick switcher that finds a note by name.
- Text completion: after a pause in typing, the next words are suggested by
  an LLM (through OpenRouter) and shown as ghost text that one key accepts.
- A demo screen that shows English and Japanese text on any supported panel
  size.

Planned next: Japanese input, an SSH terminal and an RPN calculator.
See [docs/architecture.md](docs/architecture.md).

## Building

On Ubuntu 24.04:

```sh
sudo apt install build-essential cmake python3 libsdl2-dev libssl-dev
cmake -S . -B build
cmake --build build -j
```

SDL2 is only needed for the simulator. Without it the core and its tests
still build. OpenSSL is only needed for text completion: without it the
simulator is built with no https and cannot reach OpenRouter.

## Running the simulator

```sh
./build/esp200-sim notes.md                     # edit a file on a 640x200 panel
./build/esp200-sim --display 640x480 notes.md   # another built-in panel
./build/esp200-sim --display 800x480 notes.md   # the 5 inch test board: 100 x 30 cells
./build/esp200-sim --display 800x480 --font 12 notes.md   # 133 x 40 cells
./build/esp200-sim --display 1024x600 notes.md  # any WIDTHxHEIGHT works
./build/esp200-sim --font 10 notes.md            # 10-dot font: 128 x 20 cells on 640x200
./build/esp200-sim --font 8 notes.md             # 8-dot font: 160 x 25 cells
./build/esp200-sim --root vault vault/Home.md    # a note inside a vault folder
./build/esp200-sim                              # edit untitled.md
./build/esp200-sim --demo                       # display demo instead of the editor
./build/esp200-sim --list                       # list the built-in panels
./build/esp200-sim --help
```

To capture a screen without opening a window, use `--screenshot`. Add
`--keys` to press keys first and capture the screen that results:

```sh
./build/esp200-sim --screenshot shot.pbm notes.md
./build/esp200-sim --screenshot shot.pbm --keys 'F4 Down Enter' --root vault vault/Home.md
./build/esp200-sim --screenshot shot.pbm --keys 'Ctrl+End "some text" Enter Shift+Left*4' notes.md
```

A key script is words separated by spaces: a key name (`F4`, `Enter`,
`PgDn`), a key with modifiers (`Ctrl+S`, `Shift+Down`), one character (`a`,
`Space`), text in double quotes, or any of these followed by `*N` to repeat
it. The keys act for real, so a script that saves, or that moves to another
note after editing, writes to the file.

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
| F1 | Text completion on or off |
| Tab | Accept the suggestion shown after the cursor (otherwise a tab) |
| Ctrl+Right | Accept the next word of the suggestion |
| Esc | Dismiss the suggestion. Any other key does too. |
| F3 | Change the font size (16, 14, 12, 10, 8 dot) |
| F4 | File browser. Enter opens, Backspace goes up a folder, N makes a new note; a name like `trip/Day 1` puts it in a folder, created after a Y/N question if it is missing. |
| Ctrl+O or F5 | Quick switcher: type part of a note's name, Enter opens it |
| Ctrl+Enter or F6 | Follow the link under the cursor |
| Alt+Left or F7, Alt+Right | Back and forward through the notes you visited |
| Ctrl+Q or F8 | Quit. Asks first if there are unsaved changes. |

Links are `[[Note]]`, `[[folder/Note|shown text]]` and `[text](path.md)`.
A `[[Note]]` link finds the note by name anywhere in the vault; following a
link to a note that does not exist offers to create it, together with any
folders in the link that are missing (the question then reads `+Folder? Y/N`). Moving to another
note saves the current one first. Links that lead outside the vault, and web
links, are not followed.

The clipboard is the editor's own and is not shared with the desktop.

### Text completion

Completion is on when an OpenRouter API key is set. Put it in
`~/.config/esp200/settings.env`, and make the file readable by you only
(`chmod 600`):

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

`OPENROUTER_API_KEY` in the environment takes precedence over the file.
`--config FILE` reads another file and `--no-config` reads none. Use a key
made for this purpose, with a spending limit.

When you stop typing for a moment with the cursor at the end of a line, the
text before the cursor (the last 3,000 bytes at most) is sent to OpenRouter
and the suggested continuation appears after the cursor, dimmed (underlined
with the 12-dot font). It is not part of the note until you accept it. Tab
accepts all of it, Ctrl+Right the next word, and typing the same characters
keeps the rest; Esc or any other key dismisses it. F1 turns completion off
and on. Nothing is sent while it is off, while there is no key, or for
keys that only move the cursor.

| Setting | Meaning | Default |
|---|---|---|
| `OPENROUTER_API_KEY` | The API key. Without it completion is off. | none |
| `E200_MODEL` | Model name, as OpenRouter lists it | `openai/gpt-6-luna` |
| `E200_COMPLETE` | `on` or `off` | `on` |
| `E200_COMPLETE_DELAY_MS` | Pause in typing before a suggestion is asked for | `400` |
| `E200_REASONING` | Reasoning effort asked of the model; `off` leaves the field out of the request | `none` |
| `E200_API_URL` | Chat completions endpoint. An `http://` URL sends the key unencrypted, so use one only on a network you trust. | OpenRouter |

In a key script for `--screenshot`, the word `Wait` waits for a suggestion
to arrive, so `--keys '"Dear Tom," Wait'` captures the ghost text. This
makes a real request with your key.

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
- `vault` checks Markdown styling, link parsing, path handling, folder
  listing, the note index, and the app's link, history, browser and switcher
  behaviour on a small vault it creates on disk.
- `complete` checks the settings file, the completion request, the decoding
  of the streamed answer, the client against a stub server it starts on
  this machine, and the editor's ghost text. It uses a made-up key and never
  contacts OpenRouter.
- `render` draws the demo, editor, ghost text, file browser and switcher screens for several panels and compares
  each result with a reference image in `tests/golden`.
- `sim_smoke` and `sim_smoke_demo` start the simulator on SDL's dummy video
  driver.
- `sim_keys` and `sim_keys_bad` check that a key script is accepted or
  refused.

If a rendering change is intended, regenerate the reference images and review
them before committing:

```sh
E200_UPDATE_GOLDEN=1 ./build/test_render
```

The images are binary PBM files, which most image viewers open.

## Layout of this repository

| Path | Contents |
|---|---|
| `core/` | Portable C code. Depends only on the hardware layer, the C library and POSIX files, folders, sockets and threads. |
| `core/include/e200/hal.h` | The hardware layer interface. |
| `sim/` | Desktop simulator: the hardware layer on SDL2, with TLS from OpenSSL. |
| `tools/bdf2c.py` | Converts BDF fonts to C sources at build time. |
| `tests/` | Unit tests and reference images. |
| `third_party/shinonome/` | Shinonome bitmap fonts (public domain). |
| `third_party/misaki/` | Misaki 8-dot bitmap font (free to use, change and distribute). |
| `third_party/naga10/` | Naga10 10-dot bitmap font, the complete upstream archive (its own terms; see below). |
| `docs/` | Design notes. |

## Licence

This project's own code is released under the MIT License; see
[LICENSE](LICENSE).

The Shinonome fonts in `third_party/shinonome` are in the public domain, and
the Misaki font in `third_party/misaki` may be used, copied and distributed
freely, changed or not; see the files in those directories.

The Naga10 font in `third_party/naga10` (ESP200 uses Naga10, ナガ10を使用しました)
is under its own terms, which are not the MIT terms: non-commercial use is
unrestricted, commercial use requires consulting its author first, and it may
only be redistributed as the complete archive, or in converted form together
with its README and the same conditions. A binary built from this project
contains the font in converted form, so those conditions apply to anyone
distributing one. See [third_party/naga10/README.md](third_party/naga10/README.md).
