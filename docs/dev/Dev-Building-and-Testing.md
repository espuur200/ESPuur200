# Building and testing

Written for people working on ESPuur200's code or hardware.

## The desktop build

On Ubuntu 24.04:

```sh
sudo apt install build-essential cmake python3 libsdl2-dev libssl-dev libssh2-1-dev
cmake -S . -B build
cmake --build build -j
```

Japanese input needs a dictionary, whose sources are downloaded once
(about 95 MB) and are not part of this repository:

```sh
python3 tools/fetch_mozc.py     # into third_party/mozc
cmake -S . -B build && cmake --build build -j   # now also makes build/dict.bin (31 MB)
```

Without them everything still builds, and Japanese input gives kana only.

The smoothed fonts (16 dots and up, [ADR-0007](decisions/ADR-0007-Smoothed-Fonts.md))
are rendered from Noto Sans Mono CJK JP, also downloaded once (about 28 MB),
by a tool that needs Pillow:

```sh
sudo apt install python3-pil    # or pip install pillow
python3 tools/fetch_fonts.py    # into third_party/noto
cmake -S . -B build && cmake --build build -j   # now also makes build/fonts.bin (7.7 MB)
python3 tools/make_fonts.py --check build/fonts.bin   # what it holds
```

Without them, or without Pillow, everything still builds, with the bitmap
fonts only. The CMake build uses the first Python it finds that has
Pillow: its own, then `python3` on the PATH.

SDL2 is only needed for the simulator. Without it the core and its tests
still build. OpenSSL is only needed for text completion: without it the
simulator is built with no https and cannot reach OpenRouter. libssh2 is
only needed for the terminal: without it the terminal cannot connect.

## The web demo

The core also builds for a web page with Emscripten, in a build folder of
its own; [web/README.md](../../web/README.md) has the commands, what differs
from the device, and its check, which runs in Node.

## The firmware

People using a board download the firmware ([Installing the firmware](../user/User-Firmware.md)); this is how it is built.

Each board is an ESP-IDF v6.1.1 project in `port/`; [Port layer](hardware/Dev-Port-Layer.md) has how the projects are laid out. With ESP-IDF installed under `~/esp` (the setup is in the ESP-IDF documentation; install it for the `esp32s3` target, and `esp32p4` for the Tab5):

```sh
. ~/esp/esp-idf/export.sh                      # in each shell that builds firmware
idf.py -C port/cores3 build                    # build output in port/cores3/build
idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
idf.py -C port/tab5 build                      # the Tab5
idf.py -C port/crowpanel579 build              # the CrowPanel e-paper board
idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash
idf.py -C port/palmtop build                   # the Palmtop's Display Board
```

Each board's page has its port and what is particular to it: [CoreS3-Lite](../user/devices/Device-CoreS3-Lite.md#flashing), [Tab5](../user/devices/Device-Tab5.md#flashing), [CrowPanel](../user/devices/Device-CrowPanel-579.md#flashing). The bench build with its console on UART0, and the tools that measure the board, are in [Bench and measurement](hardware/Dev-Bench.md).

### The smoothed fonts on a board

`idf.py flash` does not write the smoothed fonts. They have a flash partition
of their own on the CoreS3-Lite, the Tab5 and the CrowPanel, filled once the
firmware is on the board, from a shell with ESP-IDF's environment:

```sh
python3 tools/device_fonts.py                        # build/fonts.bin, about 25 seconds
python3 tools/make_fonts.py --sizes 16,20,24,28 -o crowpanel-fonts.bin
python3 tools/device_fonts.py -p /dev/ttyUSB0 crowpanel-fonts.bin   # the CrowPanel's 3008 KB
```

The tool checks the file and that it fits, writes it and restarts the board.
A file made before 2026-12-10 carries no licence text for Help to show: make
it again.

### Releases

`.github/workflows/firmware.yml` builds the three target boards' firmware on
GitHub, in Espressif's ESP-IDF v6.1.1 container, at each push to `main` that
changes it, and keeps the files for two weeks with the run ("espuur200-firmware"
under Artifacts, for people signed in to GitHub). `tools/package_firmware.py`
makes the files from the builds and says what is in each.

A tag `vN.N.N` publishes them as a release, which the links in
[Installing the firmware](../user/User-Firmware.md) then lead to:

```sh
git tag -a v0.1.0 -m "ESPuur200 Firmware v0.1.0"
git push origin v0.1.0
```

- The firmware's version is `git describe`'s, so it is the tag's; the release
  stops if a board's says another. Setup shows it with the day of the build
  (`e200_hal_firmware`), the board logs it at start-up, and
  `esptool image-info` shows it for a file.
- In a build folder used again, the version and the day are those of the
  last time CMake ran for a new commit: edits built after that do not add
  `-dirty` or move the day. For a build that must say what it is, commit
  and use a fresh folder, as the releases do.
- A tag with a hyphen (`v0.2.0-rc1`) becomes a pre-release, which the user
  page's links pass over.
- The repair file is the full file up to the end of the firmware. It mends a
  board whose update was written at a wrong address (esptool-js suggests
  `0x1000`) and leaves the settings; the tool stops if it would reach them.
- Try the full and the update file on a board before the tag. When a partition
  moves or the bootloader must change, the update file is not enough: say in
  the release's notes that the full file is needed.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The same tests can also check memory and threads, in builds of their own:
AddressSanitizer with UndefinedBehaviorSanitizer finds reads and writes out
of bounds, use after free, leaks and undefined arithmetic;
ThreadSanitizer finds data races in the workers (completion, SSH,
currency rates). Every suite should pass under both; run them after
changing code that allocates or that a worker shares.

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DE200_SANITIZE=address
cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DE200_SANITIZE=thread
cmake --build build-tsan -j && setarch -R ctest --test-dir build-tsan --output-on-failure
```

`setarch -R` turns off address randomisation for the run: on recent
kernels ThreadSanitizer otherwise sometimes stops at start-up with
"unexpected memory mapping", which is not a finding.

- `capture` checks capture IDs and files, the pending, sent and rejected
  folders, sending to a stand-in Hub (each of its answers), the capture
  key on the app host, the capture box (saving, the draft after a restart,
  sending from its tick, backing off), the recorder with a stand-in
  microphone (its length, stopping, a failing input, WAV repair), and
  voice memos (the memo key, deep standby while recording, recovery after
  a power cut, the audio sent before its capture).
- `capture` also checks dictation: reading the transcript from the
  stand-in Hub, the capture app's dictation, and Ctrl+D in the editor.
- `capture` also checks Ogg Opus writing (pages, CRCs, the end, decoding
  back, repair after a cut), the recorder's segments, and long recordings
  (the record keys, bookmarks, the capture, recovery, the upload order).
- `hub` runs the Hub's own tests (`server/hub/test_hub.py`) against a Hub it
  starts on this machine; `hermes_read` the read-only Hermes tools'.
- `make_fonts` checks `tools/make_fonts.py` without Pillow: the 2-bit
  packing, the test font's file read back glyph for glyph, and broken
  files refused.
- `font2` checks the core's side of the smoothed fonts with the test font
  (`build/test_fonts.bin`): every glyph unpacked against its text source,
  the glyph cache when it is too small for the face, files the loader
  refuses (each of the header's and the faces' checks), broken glyph data
  and thousands of randomly changed files drawn without a read outside
  them, the 2-bit blit's shades, bold and clipping in both formats, and
  the grid's attributes against reference images in `tests/golden`
  (`font2_*.png`).
- `chat` checks the conversation with Hermes: the request, the stream's
  events, the client against a stand-in Hub (tools, errors, timeouts,
  cancel), the conversation saved as a note and taken up again, and the
  pane in Notes (asking, stopping, marking and copying an answer into the
  note, Continue, Fn+5).
- `speech` checks reading aloud: what is left of Markdown, where a text is
  cut, the volume's steps, and whole readings against a stand-in server and
  speaker (several pieces joined without a seam, a sound that runs dry,
  each refusal, one retry, stopping, the microphone taking the speaker),
  then the editor's keys for it.
- `settings` checks the Setup app and the settings file it writes:
  changed lines replaced and others kept, quoting, a file made with mode
  600, a line break refused; editing, saving, Clear, Forget, Revert,
  closing with changes, the restart offered; that no stored key or
  password is ever in the app's memory; that Setup takes no Fn key on the
  app host; the date and time formats (showing, reading back, the order
  Calc takes); the new settings' limits; setting the clock; and the lock
  (wrong tries and their waits, the time without a key, Ctrl+Alt+Enter,
  keys that pass through, the password wiped).
- `core` checks UTF-8 decoding, framebuffer drawing, font lookup, the cell
  grid, layout rules and display profiles.
- `editor` checks the text buffer, file loading and saving, wrapping, cursor
  movement, editing, undo and the editor's key handling. Parts of it run
  random editing sessions and check them against simple invariants.
- `vault` checks Markdown styling, link parsing, headings and list
  markers, path handling, folder listing, the note index, the search of
  notes' text and backlinks, hanging list items, and the app's link,
  heading, history, browser, switcher, search and task behaviour on small
  vaults it creates on disk.
- `complete` checks the settings file, the completion request (linked
  notes included), the decoding of the streamed answer, the client against
  a stub server it starts on this machine, and the editor's ghost text. It uses a made-up key and never
  contacts OpenRouter.
- `calc` checks the decimal arithmetic (results from Python's `decimal`
  module), the math functions (values from mpmath; `tools/dec_check.py`
  compares many more), number formats and parsing, and the calculator's
  stack lift, typing, registers, its applications, menus and its file.
- `solve` checks the Solver: its language and functions, direct solving and
  the search's outcomes on the User's Guide's examples (values from
  mpmath), the catalog file, shared values with guesses and stopping, its
  screens' keys, and plotting (Auto, zoom, ticks, the Guide's roots found
  on the graph).
- `lists` checks Cash Flows and List Stat: IRR, NPV, NUS and NFV and the
  statistics and curves on the User's Guide's examples and HP Calc's
  results in DOSBox, the list files, and both applications' keys and
  plots.
- `fx` checks currency rates from the net: reading the ECB's file (a copy
  in `tests/data/fx`), the euro area's former currencies, applying rates
  with typed ones kept, fetching from a stub server on this machine
  (plain, chunked, redirected, missing, garbled, nobody there), and the
  calculator's Update and fetch by itself. It never reaches the net.
- `ime` checks romaji to kana, the dictionary file, conversion, candidates,
  phrase lengths, learning and its file, the input method's keys, and the
  editor with Japanese input on. It uses a small dictionary built from
  `tests/data/dict`, not the downloaded one.
- `term` feeds the terminal emulator byte strings and checks the cells,
  the cursor, its answers and the bytes keys send, ending with a random run
  checked against invariants.
- `ssh` runs the SSH client and the terminal app over a real local TCP
  connection against a stand-in for the SSH library: host-key questions,
  passwords and passphrases, the session's bytes, resizing, Japanese input,
  switching between the editor and the terminal, SFTP file requests on a
  connection shared with the shell, and Filer's window on the server.
- `ssh_live` runs the terminal, SFTP, Filer's window on the server and
  a note there edited in Notes (sent, sent after a reconnect, a conflict
  copy, the session reopening the copy) over the simulator's real SSH (libssh2) against a private sshd that it
  starts as the current user on a local port, with keys made for the run
  and its SFTP in the run's temporary folder. It is skipped when sshd is missing or will not start.
- `filer` checks the local file system layer, Filer's windows (sorting,
  the filter, tags, hidden names and leftovers of interrupted saves and
  copies), its copy, move and delete jobs (trees, the question about a
  file there, a cancel, a full card and too little room, with no file
  left half written), the app's keys on a temporary tree, and notes on a
  server through their copies (fetching, sending, unsent across a
  restart, conflicts), with a folder answering as the server does.
- `render` draws the demo, editor, ghost text, Japanese input, file browser, switcher, terminal, launcher, calculator and Filer screens for several panels and compares
  each result with a reference image in `tests/golden`, and also draws each
  into an RGB565 framebuffer, whose every pixel must read as the same shade.
- `sim_smoke` and `sim_smoke_demo` start the simulator on SDL's dummy video
  driver.
- `sim_keys` and `sim_keys_bad` check that a key script is accepted or
  refused.

If a rendering change is intended, regenerate the reference images and review
them before committing:

```sh
E200_UPDATE_GOLDEN=1 ./build/test_render
E200_UPDATE_GOLDEN=1 ./build/test_font2    # the smoothed fonts' images
```

The images are PNG, 2 bits a pixel with the four shades as their palette,
which any image viewer opens; the test compares their decoded pixels. The
PNG code is stb (`third_party/stb`), in the desktop build only
(`sim/png.c`).

## How the tests are designed

- Every suite also runs clean under AddressSanitizer with
  UndefinedBehaviorSanitizer and under ThreadSanitizer, in builds of their
  own (`E200_SANITIZE=address` or `thread`; docs/dev/Dev-Building-and-Testing.md). A test frees
  what it makes, so that a leak report always means something; the
  calculator's app has `e200_calc_app_free` for that, though the board
  never closes it.
- Unit tests cover the core's building blocks.
- App tests drive the editor with key presses on a small vault created on
  disk, and check which note is open and what was saved.
- Rendering tests draw a fixed screen for each profile and compare it byte
  for byte with a reference image. A layout that breaks at one size fails
  the build.
- Japanese input tests use a small dictionary in Mozc's file format with
  made-up costs, built with small blocks so that it has several. They cover
  romaji, lookups, conversions, candidates, phrase lengths, learning and
  its file, the input method's keys, random readings checked against
  invariants, and the editor with the mode on. The dictionary is also read
  with a one-block, one-row cache, and through a file that goes bad under
  it (opened again at once, nothing found while it is empty, used again a
  second after it comes back, and never when another dictionary takes its
  place).
- Completion tests run the real client against a stub server started on
  the local machine, with a made-up key. They cover the request, the
  streamed answer cut at awkward places, connection reuse, cancelling and
  failures, and drive the editor's ghost text with key presses. The same
  stub answers a conversion request, with the test dictionary, for the
  offer, Tab, cancelling and the switch.
- Terminal tests feed the emulator byte strings, split at awkward places,
  and check the cells, the cursor, the answers and the bytes keys send. A
  random run of sequence pieces with resizes checks that the cursor stays
  on screen and wide characters stay in whole pairs.
- SSH tests run the client and the terminal app over a real TCP connection
  to a local listener, with a stand-in for the target's SSH that echoes
  like a tty, and whose SFTP is a folder on the local disk refusing as
  OpenSSH does; they cover a shared connection (joining, questions
  answered from either handle, each side leaving and coming back), the
  file requests, a full queue, a broken SFTP channel and a broken
  session. A live test runs the simulator's libssh2 code against a
  private sshd started as the current user, with keys made for the run
  and `internal-sftp`: host-key trust, key login, a wrong and a right
  passphrase, output with wide characters and a window title, a resize
  seen by `stty size`, and SFTP joining the terminal's connection without
  a question to list, upload (under a temporary name, then replacing),
  download, rename and remove, with Japanese names, a link, and 5 MB both
  ways beside the open shell. Filer's window on the server is tested
  both ways too: over the stand-in (Connect from the alias file, the
  host-key and password boxes, a wrong password asked again, links,
  moving about, F6 both ways, the commands refused, joining the
  terminal's connection with nothing asked, a connection lost under a
  reading, a host typed badly), and live, with the sshd's SFTP started in
  the run's folder (`internal-sftp -d`) so that the home directory Filer
  opens on is that folder and nothing else is read; with
  `E200_SCREEN_DIR` set it writes its screens there as PNG. Jobs with
  the server (19e): over the stand-in, a tree with Japanese names up and
  back down with the same bytes and times, Backup twice (the second
  copies nothing), Create Dir, Rename and Delete there, a cancel half
  way, and the connection dropped during a copy each way; live, the same
  round trip, Backup and Delete against the private sshd. `test_filer`
  runs the jobs through a file system that answers AGAIN to every call
  once, stopping a copy after each step in turn and checking that no
  temporary file is left and the old file stays or is replaced whole.
- `editor`, `vault` and `complete` run in folders of their own in the
  build directory (`run-*`), and `test_ssh` in a temporary folder, so
  that a test listing its notes never meets another's save in progress
  when ctest runs them side by side.
- The simulator has a smoke test that runs without a display.
- Save tests replace a file with a rename that refuses to overwrite, as
  FAT's does, stop a save at each rename, and recover each state a stopped
  save can leave, on open and in a folder listing. The same checks run on
  the board's real FAT stack (see the CoreS3-Lite storage notes).
