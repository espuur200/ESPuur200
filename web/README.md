# The web demo

ESPuur200's editor, calculator, file manager and Japanese input in a web
page, for trying them without a device or a build. It is the same core as on
the device, compiled to WebAssembly, with a hardware layer for the browser.

| File | What it is |
|---|---|
| `web_hal.c` | The hardware layer (`core/include/e200/hal.h`) and the calls the page makes: start, a key, a step |
| `app.js` | The page's side: the canvas, the keyboard, the buttons, the timer, and loading the dictionary |
| `index.html`, `style.css` | The page |
| `notes/` | The sample notes, built into the program. File names in ASCII only, which Emscripten's embedder needs |
| `check.mjs` | Checks the built program with Node, without a browser |

## Build

It needs the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)
(built with 7.0.5), and the desktop build's `build/dict.bin` for Japanese
conversion ([Building and testing](../docs/dev/Dev-Building-and-Testing.md));
without that file Japanese input gives kana only.

```sh
. EMSDK/emsdk_env.sh                # once per shell
emcmake cmake -S web -B build-web
cmake --build build-web -j          # the site is in build-web/site
node web/check.mjs
python3 -m http.server 8123 --bind 127.0.0.1 --directory build-web/site
```

Then open <http://127.0.0.1:8123>. `?display=640x200` in the address chooses
another panel, by the simulator's names or any WIDTHxHEIGHT; the default is the
Palmtop's 792x272, or the CoreS3-SE's 320x240 in a window under 600 pixels wide.

`build-web/site` is the whole site, static files that any web server can
give: the program (1.9 MB, 1 MB compressed) and the dictionary (13 MB
compressed), which loads after the start. Until it has come, Japanese input
gives kana only.

## How it differs from the device

- **Nothing is kept.** Files are in memory, and reloading the page starts
  afresh.
- **No network, sound or settings.** The terminal, completion, the Hub, voice
  memos and Setup are there but have nothing to work with.
- **No threads.** In a page they need response headers that static hosts such
  as GitHub Pages cannot send. The core uses threads only for the network and
  audio, and takes a thread that cannot start as "cannot connect".
- **The page's loop drives the program.** A page must never wait, so `app.js`
  calls `web_step` at each key and every 50 ms, and that runs one turn of the
  main loop (`e200_app_step`, `core/src/app_run.c`).
- **Bitmap fonts only.** The smoothed fonts are not loaded.

## Keys

As in the simulator ([Keys](../docs/user/User-Keys.md)): Ctrl+Alt and the
digit row stand in for Fn and the digit row. The browser and the system keep
some chords for themselves (Ctrl+W, Ctrl+N and Ctrl+T in most browsers,
Ctrl+Space on a Mac); the buttons under the screen press Esc, Menu, Apps, かな
and F1 to F10. A phone without a keyboard has only the buttons: its on-screen
keyboard does not open.

With a Bluetooth keyboard on an iPhone, Safari passes on F1 to F10, the app
keys (sent as F13 to F24; F13, F15 and F20 tried), Alt and Ctrl+Space. かな
and 英数 (LANG1 and LANG2) never reach the page: iOS uses them to go straight
to Japanese and to English in its own text input. Switch with Ctrl+Space
here. That works because the page has no text field with the focus; in one,
iOS takes Ctrl+Space too, to change its input language.
