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

SDL2 is only needed for the simulator. Without it the core and its tests
still build. OpenSSL is only needed for text completion: without it the
simulator is built with no https and cannot reach OpenRouter. libssh2 is
only needed for the terminal: without it the terminal cannot connect.

## The firmware

Each board is an ESP-IDF v6.1.1 project in `port/`; see [Getting started](../user/User-Getting-Started.md#putting-the-firmware-on-it) for the commands and [Port layer](hardware/Dev-Port-Layer.md) for how the projects are laid out. The bench build with its console on UART0, and the tools that measure the board, are in [Bench and measurement](hardware/Dev-Bench.md).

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
- `chat` checks the conversation with Hermes: the request, the stream's
  events, the client against a stand-in Hub (tools, errors, timeouts,
  cancel), the conversation saved as a note and taken up again, and the
  pane in Notes (asking, stopping, marking and copying an answer into the
  note, Continue, Fn+5).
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
