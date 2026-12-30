# The web demo

ESPuur200's editor, calculator, file manager and Japanese input in a web
page, for trying them without a device or a build. It is the same core as on
the device, compiled to WebAssembly, with a hardware layer for the browser.

| File | What it is |
|---|---|
| `web_hal.c` | The hardware layer (`core/include/e200/hal.h`) and the calls the page makes: start, a key, a step |
| `app.js` | The page's side: the canvas, the key events, the timer, and loading the dictionary |
| `keyboard.js` | The keys under the screen, and the keyboard to tap |
| `index.html`, `style.css` | The page |
| `notes/` | The sample notes, built into the program. File names in ASCII only, which Emscripten's embedder needs |
| `page.cmake` | Copies the page to the site, with a version in its files' addresses |
| `licences.html`, `licences.py` | The licences of all that is in the site, linked from the page; the build puts their texts in |
| `serve.py` | A small web server for trying the built page |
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
python3 web/serve.py                # on 127.0.0.1:8123; tells the browser to look for new files
```

Then open <http://127.0.0.1:8123>. `?display=640x200` in the address chooses
another panel, by the simulator's names or any WIDTHxHEIGHT. The default is the
Palmtop's 792x272, the CoreS3-Lite's 320x240 in a window under 600 pixels wide,
and the HP 200LX's 640x200 on a phone on its side, where the screen takes the
upper half of the window and the keyboard the lower. With the browser's toolbar
hidden, a phone on its side has the height for the Palmtop's panel, and gets it
if the text stays readable. When a phone is turned, or its toolbar goes or comes
back, the program changes panel (`web_resize`): it writes down its session as
before deep standby and starts again from it, unsaved text included, without the
undo history.

`build-web/site` is the whole site, static files that any web server can
give: the program (1.9 MB, 1 MB compressed) and the dictionary (13 MB
compressed), which loads after the start. Until it has come, Japanese input
gives kana only.

The site passes on other people's work (Mozc's dictionary, the fonts, Opus,
miniz, Emscripten's runtime), so `licences.html` goes with it wherever it is
put. The project's website carries the demo in `demo/`
(`docs/Doc-Conventions.md`, "The website"). When something new is built in, add it there: `licences.py` takes the
text from the file named, and stops the build if it is missing.

## How it differs from the device

- **Nothing is kept.** Files are in memory, and reloading the page starts
  afresh.
- **No network, sound or settings.** Terminal, the conversation with Hermes and
  recordings (memos, long ones and dictation) say that they need the device
  (`e200_tryout`, `host.h`). Completion, the Hub and Setup are there but have
  nothing to work with.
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
Ctrl+Space on a Mac); the keys under the screen have Esc, Menu, Apps, かな
and F1 to F10.

Without a keyboard, the one under those keys types. Where the window is 600
pixels wide or more (a tablet, a computer, a phone on its side) it has the
ESPuur200's own layout, after the LXM5x5's keymap: Hide has the place of ON,
Caps, Menu and Apps those of the keys that send Cmd, and the second F10 is a
gap. 英数 does nothing, as on the device. In a narrower window it has ten
columns, with the symbols behind `#+=`.

Shift, Ctrl and Fn hold for the next key, and stay on through arrows, to
select. Alt alone opens the menus, as on a real keyboard; with a key pressed
while it is held it is Alt and that key; and after Ctrl, Shift or Fn, or
pressed for a moment, it holds for the next key as they do. Fn is as on the
ESPuur200 keyboards, and the keys show what they do with it: the digits open
the apps, Capture and a memo, the arrows are Home, PgDn, PgUp and End, and ⌫
is Delete. The colours are those of the Palmtop's keys: the number keys dark,
Fn and those labels green, Shift and its characters orange, and a panel each
under F1 to F4, F5 to F8, and F9 and F10. The keyboard is shown at first where
the main pointer is a finger, and the `Keyboard` key shows it and hides it.
The phone's own on-screen keyboard does not open, as the page has no text
field.

With a Bluetooth keyboard on an iPhone, Safari passes on F1 to F10, the app
keys (sent as F13 to F24; F13, F15 and F20 tried), Alt and Ctrl+Space. かな
and 英数 (LANG1 and LANG2) never reach the page: iOS uses them to go straight
to Japanese and to English in its own text input. Switch with Ctrl+Space
here. That works because the page has no text field with the focus; in one,
iOS takes Ctrl+Space too, to change its input language.
