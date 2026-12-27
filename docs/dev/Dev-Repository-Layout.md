# Repository layout

Written for people working on ESPuur200's code or hardware.

| Path | Contents |
|---|---|
| `core/` | Portable C code. Depends only on the hardware layer, the C library and POSIX files, folders, sockets and threads. |
| `core/include/e200/hal.h` | The hardware layer interface. |
| `sim/` | Desktop simulator: the hardware layer on SDL2, with TLS from OpenSSL and SSH from libssh2; PNG files of the framebuffer (`png.c`), which the render tests use too. |
| `port/components/e200core/` | The core as an ESP-IDF component, shared by the device ports. |
| `port/components/e200port/` | The port code every board shares: start-up, keys, keyboards, Wi-Fi and TLS, the console uploads, the SD card, power states, the storage checks; `port.h` lists what each board provides. |
| `port/cores3/` | ESP-IDF project for the M5Stack CoreS3-SE: its board, display and SD card files, configuration and partition table. |
| `port/waveshare5/` | ESP-IDF project for Waveshare's ESP32-S3-Touch-LCD-5, the same for that board (kept building, no longer developed). |
| `port/crowpanel579/` | ESP-IDF project for Elecrow's CrowPanel ESP32-S3 5.79" E-Paper, the same for that board: the test bed for the Palmtop. |
| `cmake/e200core.cmake` | The core's source list and font generation, used by both the desktop build and the ESP-IDF component. |
| `tools/bdf2c.py` | Converts BDF fonts to C sources at build time. |
| `tools/fetch_mozc.py` | Downloads the dictionary sources into `third_party/mozc`. |
| `tools/mkdict.py` | Builds the conversion dictionary (`build/dict.bin`) from them. |
| `tools/fetch_fonts.py` | Downloads Noto Sans Mono CJK JP into `third_party/noto`. |
| `tools/make_fonts.py` | Renders it into the smoothed fonts file (`build/fonts.bin`), makes the tests' font from text, and checks or previews a fonts file. |
| `tools/device_screenshot.py` | Captures the device's screen over its USB console, after pressing keys from a script. |
| `tools/device_settings.py` | Copies settings files to the device over its USB console. |
| `tools/storage_test.py` | Runs the device's storage bench checks and reads their results. |
| `tools/device_dict.py` | Copies the conversion dictionary to the device's SD card over its USB console. |
| `tools/device_fonts.py` | Copies the smoothed fonts to a board's `fonts` flash partition with esptool. |
| `tools/font_bench.py` | Times a page's redraw in each font on a board (with the latency trace). |
| `tools/ime_bench.py` | Measures conversion and key-to-screen times on the device. |
| `tools/device_power.py` | Puts the device into short idle, deep standby or off, wakes it and times the start. |
| `tools/ppk2.py` | Powers the board from a Power Profiler Kit II, logs its current and restarts it by a power cut. |
| `tools/test_sshd.sh` | Runs a private sshd on the dev machine's tailnet address, with a key made for it, for the board's Filer and terminal checks without a passphrase. |
| `tools/hpcalc_compare.py` | Types the same key scripts into HP Calc (the Connectivity Pack's, in DOSBox) and into Calc (`build/calc_oracle`), and compares the answers to 10 digits. |
| `tools/readme_images.py` | Makes the README's pictures (`docs/images/readme-*.png`) from the simulator, with sample notes of its own. |
| `tools/check_docs.py` | Checks the documentation's links, anchors, page names and sidebar. |
| `tools/publish_wiki.py` | Copies `docs/` to the GitHub wiki, folders flattened and links rewritten ([Doc conventions](../Doc-Conventions.md#copying-to-the-wiki)). |
| `tests/` | Unit tests and reference images. |
| `server/hub/` | The Hub: takes captures from the device, stores them and hands them to the agent (Python, standard library only). |
| `server/hermes/` | The Hermes skill that reads the Hub's folder, and the read-only plugin for conversations. |
| `third_party/shinonome/` | Shinonome bitmap fonts (public domain). |
| `third_party/misaki/` | Misaki 8-dot bitmap font (free to use, change and distribute). |
| `third_party/mozc/` | Where the Mozc open-source dictionary is downloaded to. Only its README is checked in. |
| `third_party/noto/` | Where Noto Sans Mono CJK JP (SIL Open Font License 1.1) is downloaded to, for the smoothed fonts. Only its README is checked in. |
| `third_party/libssh2/` | libssh2 at a pinned, unmerged revision with mbedTLS 4 support and three local fixes, for the device's terminal; its README says which and why. |
| `port/components/libssh2/` | Builds it as an ESP-IDF component. |
| `third_party/stb/` | stb's PNG writer and reader (public domain or MIT), for the simulator's screenshots and the render tests' golden images; the desktop build only. |
| `third_party/miniz/` | miniz 3.1.2's inflater (MIT), which unpacks the smoothed fonts' glyphs on the desktop and the boards; `core/src/tinfl.c` builds it under names of its own. |
| `third_party/opus/` | libopus 1.5.2 (BSD 3-clause), the encoder for long recordings, built in fixed point for both targets (`cmake/opus.cmake`); the parts of the release the build uses, unchanged. |
| `third_party/mplus/` | M+ 10-dot bitmap font (free to use, change and distribute). |
| `docs/` | The documentation ([Home](../Home.md)). |
| `hardware/case/` | Printed cases that join M5Stack's Tab5 Keyboard to the CoreS3-SE, or to Waveshare's ESP32-S3-Touch-LCD-5 with a battery, as build123d scripts (straight, tilting and clamshell for each). Its README has the wiring and the build. |
| `hardware/phone_keyboard/` | The Folio: the Keyboard Board in a folding case that holds a phone: the case's and the steel arms' scripts, their checks, and the printable mock-up ([README](../../hardware/phone_keyboard/README.md)) |
| `hardware/plate/` | A flat 1 mm aluminium plate that joins the Tab5 Keyboard to the CoreS3-SE on the bench: the 1:1 stencil to print (PDF, SVG) and the script that draws it. |
| `hardware/board_split.md` | Design notes for own boards with a 5 inch panel: which parts go in the lid, which in the base, and what crosses the hinge. |
