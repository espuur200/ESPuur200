# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

ESP200 is a pocket writing device (HP 200LX style, ESP32-S3) for English and Japanese text. The working code is a portable C11 core plus an SDL2 desktop simulator; the hardware port is being brought up in `port/` (ESP-IDF v6.1.1, M5Stack CoreS3-SE first). The next milestone is dependable offline Japanese writing on the CoreS3-SE using ESP-IDF with its integrated FreeRTOS, followed by combined-load completion and MicroLink checks before additional apps. `README.md` is the user-facing reference (key bindings, simulator flags) and `docs/architecture.md` holds the design decisions, wrapping rules, known limits and roadmap. Read `docs/architecture.md` before changing behaviour, and update both documents when behaviour changes.

`docs/project_brief.md` is the plan for the whole project: decisions, the server and sync design, hardware candidates, the build order with the state of each step, open questions and risks. Read it before starting a new step, and update its decisions table, step states and open questions when one is settled. It is git-ignored until the personal details in it are removed, so it exists only on the dev machine: do not link to it from tracked files, and do not force-add it.

## Repository rules

- The repository is private now and will be made public. Put nothing personal (names, hostnames, addresses, keys) into files or commit messages.
- Do not put a Claude session link in commit messages.

## Commands

```sh
cmake -S . -B build                 # configure (RelWithDebInfo by default)
cmake -S . -B build -DE200_WERROR=ON   # same, with warnings as errors
cmake --build build -j
ctest --test-dir build --output-on-failure        # all tests
ctest --test-dir build --output-on-failure -R editor   # one suite: core, editor, term, ssh, ssh_live, vault, complete, ime, render, sim_smoke, sim_smoke_demo, sim_keys, sim_keys_bad
./build/test_editor                 # or run a test binary directly
./build/esp200-sim notes.md         # run the simulator (see README for flags)

. ~/esp/esp-idf/export.sh           # firmware: once per shell
idf.py -C port/cores3 build         # build output in port/cores3/build
idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
```

- To see a screen, capture it without a window and convert the PBM to PNG (Pillow reads PBM): `./build/esp200-sim --screenshot out.pbm --keys 'F4 Down "text" Ctrl+S' --root DIR FILE`. `--keys` presses keys before the capture; the script syntax is in `--help` and the README. The keys act for real (saving writes the file), so use a scratch copy of any file you care about.
- Each test binary is a single `main` that calls every `test_*` function; there is no per-case filter. To narrow down, run one suite and read the `FAIL file:line` output.
- The build compiles with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`. Keep new code free of warnings; there is no separate linter or formatter config.
- Without SDL2 the simulator and the `sim_smoke*` tests are skipped with a CMake warning; the core and other tests still build. Without OpenSSL (`libssl-dev`) the simulator builds with no https, so completion cannot reach OpenRouter; the tests do not need it. Without libssh2 (`libssh2-1-dev`) the terminal cannot connect and `ssh_live` is not built.
- To see real ghost text in a screenshot, add `Wait` to the key script (`--keys '"Dear Tom," Wait'`). That makes a real, paid request with the user's key, so use it sparingly and on scratch text.
- `python3 tools/fetch_mozc.py` downloads the dictionary sources into `third_party/mozc` (git-ignored); the build then makes `build/dict.bin`, which the simulator finds by itself. Without them CMake warns and Japanese input gives kana only. The tests never use that dictionary: they build `build/test_dict.bin` from `tests/data/dict`.
- To see Japanese input in a screenshot: `--keys 'Kana "kyouhaiitenki" Space Space'`. A screenshot run does not read or write the learned-conversions file unless `--learn FILE` is given.
- New core source files must be added to the list in `cmake/e200core.cmake`, which both the top `CMakeLists.txt` and the ESP-IDF component `port/components/e200core` use.
- The core must also build for the device: after changing `core/`, run `idf.py -C port/cores3 build` too. ESP-IDF builds with `-Werror` and the desktop warnings except `-Wpedantic`, and lacks some headers (use `<sys/poll.h>`, not `<poll.h>`). `monitor` needs a terminal; to read the board's log from a script, open `/dev/ttyACM0` with pyserial from ESP-IDF's Python and pulse RTS to reset it. Bytes written to the same port reach the editor as keys (as a terminal sends them, such as `\x1b[A` for Up and `\r` for Enter); the board logs nothing per key, and the display's per-flush timing is at debug level.
- Storage checks on the board: build with `CONFIG_ESP200_STORAGE_TEST` (and `CONFIG_ESP200_STORAGE_TEST_LOOP` for resets during saves), then `python3 tools/storage_test.py` (or `--loop N`, `--watch`). To set them without menuconfig, append `CONFIG_ESP200_STORAGE_TEST=y` to `port/cores3/sdkconfig` (git-ignored) and remove it afterwards. The SD card in the bench board is the owner's and holds other files: the checks write only in `e200test` folders, and anything else on the card must not be read, changed or filled.
- The board's settings (API key, `E200_WIFI_SSID`, `E200_WIFI_PASSWORD`) are copied over the console with `python3 tools/device_settings.py` (by default `~/.config/esp200/settings.env`; it prints only the names and restarts the board). With Wi-Fi up, the log has a `tls:` line per handshake and an `[e200-complete]` line per request with its timings. Each request is real and paid, so keep runs short.
- The dictionary goes on the board's card as `.esp200/dict.bin`: `python3 tools/device_dict.py` (about 90 s, then the board restarts). That one file and its folder are all it writes on the card. To measure conversion, build with `CONFIG_ESP200_LATENCY_TRACE=y` (append it to `port/cores3/sdkconfig` and remove it afterwards, as for the storage checks) and run `python3 tools/ime_bench.py`; it switches completion off with F1 first, so it makes no paid requests. The device build always logs `[e200-dict]` at open and one `[e200-kkc]` line per conversion (`E200_KKC_TRACE`).
- The board starts the keyboard sources named by `E200_KEYBOARD_SOURCE` in the settings (`any` by default: I2C and BLE both, one keyboard at a time; or `i2c`, `ble`, `none`); to try another, copy the settings with an extra file holding that line (`tools/device_settings.py` joins the files given, in order), and copy them again without it afterwards. With `any` or `ble`, the board pairs with a BLE keyboard in pairing mode by itself, within two minutes of starting or while it has no bond (`ble-kbd:` lines in the log). Its keys and the console's arrive together, so scripts that type over the console still work with a keyboard connected. Bonds are in NVS; `idf.py -C port/cores3 erase-flash` would also wipe the settings partition, so to forget a keyboard erase only the `nvs` partition (`python $IDF_PATH/components/partition_table/parttool.py -p /dev/ttyACM0 erase_partition --partition-name nvs`; NVS holds nothing else of the project's but Wi-Fi's calibration).
- A Seeed XIAO nRF52840 on the dev machine's USB serves as a scripted BLE keyboard: CircuitPython with `tools/ble_kbd/` on it (`python3 tools/ble_keyboard.py install`, then a reset). `tools/ble_keyboard.py keys SCRIPT` types a key script over BLE; `latency` (needs `CONFIG_ESP200_LATENCY_TRACE`) and `reconnect` restart the board and read its log too. If the XIAO is stuck advertising with nothing on the air, `reset` it (a soft reload with Ctrl+D is not enough).
- The same XIAO, wired to Port A (D4 to G2, D5 to G1, ground) and Port B (D2 to G8, the interrupt line), stands in for the I2C keyboard controller when it runs the Arduino sketch in `tools/i2c_kbd/` instead of CircuitPython. `python3 tools/i2c_keyboard.py flash` builds it (arduino-cli in `~/.local/bin` with the `Seeeduino:nrf52` core) and copies it over the UF2 bootloader without a button; `circuitpython IMAGE.uf2` goes back (CircuitPython's files on the XIAO are kept; the saved image is `~/.local/share/esp200/xiao-circuitpython-10.3.2.uf2`). Then `keys`, `latency` and `gone` work as for BLE. Only one of the two stand-ins runs at a time.
- ESP-IDF is pinned at v6.1.1: v6.1's NimBLE HID host skips the HID service's characteristics, so no BLE keyboard works on it. `ble_keyboard.c` wraps `ble_gap_connect` (`-Wl,--wrap` in `main/CMakeLists.txt`) so that the HID host reads the keyboard only over an encrypted link.
- To see the board's screen: `python3 tools/device_screenshot.py --reset --keys 'F9 "nihongo" Enter' --scale 2 out.png` (close `idf.py monitor` first). `--keys` takes the simulator's key script syntax and refuses keys a terminal cannot send; the byte 0x1D (Ctrl+]) is the dump request, not a key, while `CONFIG_ESP200_SCREEN_DUMP` is on. The keys act for real on the board, as they do in the simulator.

### Rendering tests and golden images

`test_render` draws the demo, editor, file browser, switcher and terminal screens for several panel and font combinations and compares them byte for byte with `tests/golden/*.pbm`. On a mismatch it writes `<name>.actual.pbm` in the current directory (git-ignored).

If a rendering change is intended, regenerate and look at the images before committing:

```sh
E200_UPDATE_GOLDEN=1 ./build/test_render
```

Any change to layout rules, fonts, attributes, status or key bar text, or Markdown styling will change these images.

## Architecture

```
apps            core/src/app_editor.c (editor app; F10 hands over to app_term.c), demo_*.c
editor engine   editor.c (wrapping, cursor, selection, undo), buf.c (gap buffer, load/save),
                safefile.c (replacing a file safely on POSIX and FAT, recovery of leftovers)
notes           markdown.c (line styling), vault.c (paths, links, folder listing, note index)
completion      complete.c (request, answer stream, worker thread), net.c (TCP, TLS hook), settings.c
Japanese input  ime.c (keys, text being composed), romaji.c, kkc.c (conversion, candidates,
                learning), dict.c (dictionary file), llmconv.c (LLM conversion request
                and answer), ime_ui.c (candidate row, shared by the apps)
terminal        term.c (emulator: control sequences, cells, keys out, drawing), ssh.c (client:
                worker thread, host keys, login, byte buffers), app_term.c (terminal app)
UI / text       layout.c (docked regions), grid.c (cell grid), font.c, utf8.c
keys            keys.c (names), keyseq.c (terminal bytes to key events, for the device's
                serial console), hidkbd.c (HID keyboard reports to key events: layouts,
                Caps Lock, repeat)
framebuffer     fb.c (1 bit per pixel, dirty rectangle)
hardware layer  core/include/e200/hal.h
target          sim/ (SDL2)  |  port/cores3 (ESP-IDF, CoreS3-SE: display, keys from the serial
                console, a BLE keyboard and a keyboard controller on I2C, SD card and flash FAT storage, Wi-Fi station
                and mbedTLS)
```

Rules that hold across the code:

- **The core reaches the outside world only through `hal.h`, the C standard library and POSIX file/folder, socket and thread calls.** No SDL or platform headers in `core/`. Storage and network deliberately have almost no HAL surface: the target names a root directory, a settings file, the dictionary file and the learned-conversions file, and reports link state, and the core uses `fopen` and BSD sockets, because ESP-IDF provides both. TLS and SSH are the exceptions: the target supplies them as tables of functions (`e200_tls_ops`, `e200_ssh_ops`), OpenSSL in `sim/sim_tls.c` and libssh2 in `sim/sim_ssh.c`. The core still makes the TCP connection itself.
- **Render and key handling are separate from the main loop.** `e200_app_handle_key`, `e200_app_render` and `e200_app_tick` (`app_editor.c`) need no HAL, and the caller passes the time to the tick; only `app_run.c` / `demo_run.c` call `e200_hal_*`. This is what lets tests drive the app with synthetic key events and render into a memory framebuffer. Keep new apps split the same way.
- **Layout is in character cells, never pixels.** A half-width character is one cell, a full-width one is two and is never split. Nothing above the display driver may assume a resolution; the grid follows from the display profile and font (8, 10, 12, 14 or 16 dot; the 8-dot cell is only 4 pixels wide), and the smallest supported grid is 40 × 10. Layout changes must hold on every profile exercised in `test_render`.
- **Allocation is restricted.** The framebuffer, grid, fonts and layout do not allocate; callers own the memory (the main loops take the framebuffer's storage once, sized to the panel). Only the text buffer, undo history, clipboard, the vault's folder lists and note index, the completion and SSH clients, the terminal emulator, and the dictionary reader and converter use `malloc`; the reader and converter take their memory once, when they are created, and the emulator when it is created or resized. The note index is built on demand and freed afterwards.
- **Text positions are byte offsets on UTF-8 character boundaries.** The buffer keeps malformed bytes as they are (each acts as one character, drawn as a box), so files round-trip unchanged. CR LF is edited as LF and written back as CR LF.
- **Files are replaced only through `safefile.c`.** It writes and syncs `NAME.e200new`, then renames it over the target, by way of `NAME.e200old` on FAT, whose rename will not overwrite. Opening a file and listing a folder recover leftovers first; a recovery that fails is an I/O error, never "not found". Anything new that rewrites a file must use `e200_safe_begin`/`e200_safe_finish`.
- **Markdown is shown as source.** Styling only changes draw attributes (bold, underline, dim); it never hides or moves characters, so the cursor always sits on real text. Styling works one line at a time, with fenced-block state as the only carry-over.
- **Vault containment.** Links are resolved relative to the vault root and must not be followed outside it; web links are recognised and not followed.
- **Nothing on the main loop blocks on the network.** Connecting, TLS, SSH and reading happen on the completion and SSH clients' worker threads; the apps start, poll and cancel. Ghost text is never part of the document: it is inserted into the buffer only for the length of a draw.
- **Text being composed is never part of the document.** Like ghost text, the input method's kana and phrases are inserted into the buffer only for the length of a draw; they reach the document through `e200_editor_insert` when accepted, as one undo step. `ime.c` needs no HAL and does no drawing.
- **The dictionary stays on storage.** `dict.c` reads blocks and connection-table rows through caches whose size the target gives (`e200_hal_dict_cache`; 3.2 MB on the simulator and the CoreS3-SE), with `fseek`/`fread`; nothing may assume the file fits in memory. A failed read opens the file again (an SD card taken out and put back). `kkc.c` works in fixed pools sized at creation.
- **App status messages are short.** `app->msg` must fit the 14 usable cells of the key bar's info field (`E200_APP_MSG_MAX`).

Fonts are not checked in as C: `tools/bdf2c.py` turns the Shinonome BDF files in `third_party/shinonome/bdf` into `build/gen/font_shinonome{12,14,16}.c` the Naga10 files in `third_party/naga10/knj10-1.1` into `build/gen/font_naga10.c` and the Misaki BDF file in `third_party/misaki` into `build/gen/font_misaki8.c` at build time. Naga10 is under its own terms (see `third_party/naga10/README.md`): keep `knj10-1.1/` complete and unmodified. Only the Basic Multilingual Plane is covered (ISO 8859-1, half-width katakana, JIS X 0208).

Public identifiers use the `e200_` / `E200_` prefix; headers live in `core/include/e200/` and are included as `"e200/name.h"`.

## Tests

- `tests/check.h` provides `CHECK` and `CHECK_EQ`; a failure is counted and reported, and the run continues.
- `test_editor` includes randomized editing sessions checked against invariants. `test_vault` creates a small vault on disk and drives the app with key presses.
- `test_complete` starts a stub server on 127.0.0.1 in a thread and runs the real client and the app against it. The stub always gives the same answer, and a suggestion that only repeats the end of the note is dropped, so pick stub text that the note does not already end with. It also uses the test dictionary for LLM conversion: a stub conversion answer must have readings that give back the typed kana exactly, and must differ from the offline result to be offered.
- `test_term` feeds the terminal emulator byte strings and checks the cells (`row_text`), the cursor and the bytes keys send; it ends with a random run checked against invariants.
- `test_ssh` runs `ssh.c` and the terminal app over a real local TCP connection with a stand-in `e200_ssh_ops` that echoes like a tty; read its counters through `remote_int` (it runs on the worker thread). Run it under ThreadSanitizer after changing `ssh.c` (`setarch $(uname -m) -R` is needed on this kernel).
- `ssh_live` (`tests/ssh_live.sh`) starts a private sshd as the current user on a local port with keys made in a temporary folder, and runs `test_ssh_live` over the real libssh2 code. It never touches `~/.ssh` or the system sshd, and exits 77 (skipped) when sshd will not start.
- `test_ime` covers Japanese input against the small dictionary in `tests/data/dict` (Mozc file format, made-up costs; `connection.py` there regenerates the connection file). Expected conversions in the tests follow from those costs, so changing the data changes them.
- New behaviour in the app is tested by sending `e200_key_event`s to `e200_app_handle_key` and checking the open note, buffer contents and saved files; new screens get a golden image in `test_render`.

## Notes

- `reference/` is git-ignored and holds reference material that is not redistributed, such as `HP200LX_User_Guide.pdf` (the HP 200LX User's Guide, the primary source for how the original apps behave).
- Text completion calls OpenRouter directly from the device with an API key and a model name held as settings; the first model for all LLM work is `openai/gpt-6-luna`. The design is under "Text completion" and "Settings and the API key" in `docs/architecture.md`. On this machine the real key is in `~/.config/esp200/settings.env`: do not print that file or the `OPENROUTER_API_KEY` variable, and never write a real key into a tracked file, a test or a commit. Tests use a fake key and a local stub server.
- The prompt and its worked examples are in `complete.c`. The model's spacing is unreliable, which is why it is asked to repeat the note's last word and `e200_complete_clean` takes the repeat off; check changes to either against real requests, several times each.
- The conversion prompt and its examples are in `llmconv.c`; check changes there against real requests too (`Kana "..." Space Wait` in a key script).
- `notes.md` in the repository root is an untracked scratch file used when trying the simulator; it is not part of the project.
- Leave the host's input method off when typing into the simulator; Japanese input is the core's own (F9 or Ctrl+\; Ctrl+Space is usually taken by the host).
- The dictionary file format is documented at the top of `tools/mkdict.py`; `dict.c` and that script must change together, with the version number.
- `hardware/case/` holds the printed cases for the Tab5 Keyboard with the CoreS3-SE, and with Waveshare's ESP32-S3-Touch-LCD-5 and a battery (`waveshare.py`; no firmware port for that board exists yet), as build123d scripts with their own venv (`uv venv --python 3.12 .venv`, then `uv pip install --python .venv/bin/python build123d numpy pillow`). `.venv/bin/python build.py` there exports STEP and STL to `out/` (git-ignored), fails on any interference between a printed part and the keyboard, core, display, battery or adapter over the hinge angles, and writes `out/overview.png`: look at it after a change. Every dimension is in `params.py`; the keyboard's come from M5Stack's drawing until a real one is measured (M5Stack's keyboard STL is distorted and must not be used).
