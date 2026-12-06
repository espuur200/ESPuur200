# Architecture

This document describes the parts that exist and the direction for the parts
that do not. It is updated as decisions are made.

## Goals

- **Instant and offline first.** Editing, Japanese input and the calculator
  work with no network. Network features add to them and never block them.
- **Keyboard driven.** Every function is reachable from the keyboard.
- **Portable core.** The apps are plain C and run unchanged on the desktop
  simulator and on the device.
- **Swappable display.** The final panel is not chosen. Nothing above the
  display driver depends on a resolution.

## Layers

```
apps            editor | terminal | calculator | Filer | capture box
capture         the store on the card, the sender (worker thread), the
                recorder (reader and writer threads)
terminal        emulator, SSH client (worker thread), terminal app
completion      request, answer stream, worker thread
Japanese input  romaji to kana, conversion, candidates, learning, dictionary file
UI toolkit      layout regions, status bar, key bar (first version)
text            cell grid, fonts, UTF-8
framebuffer     1 bit per pixel
hardware layer  display, keyboard, clock, storage, network
target          desktop simulator (SDL2) | device (ESP-IDF; CoreS3-SE being brought up)
```

Everything above the hardware layer lives in `core/`. A target provides one
implementation of `core/include/e200/hal.h`.

## Hardware layer

| Area | Interface |
|---|---|
| Display | The target reports a display profile and shows the framebuffer on request. It receives the changed rectangle with each flush. |
| Keyboard | The core waits for key events. An event is a logical key, an optional Unicode character and modifier flags. A wait of 0 returns only a key already waiting; the main loop uses it to take every waiting key before it draws. |
| Clock | Milliseconds since start, and wall-clock time when known. On the device the wall clock comes from the RTC at start-up and from SNTP once Wi-Fi is up, which also sets the RTC. |
| Audio in | The microphone: start at a rate, read mono 16-bit samples with a timeout, stop. On the CoreS3-SE the ES7210 and I2S (both microphones summed), with full speed held and deep standby put off while it runs; SDL's capture on the simulator. |
| Random | Bytes for identifiers that must not collide between devices (capture IDs); the device's hardware generator, `/dev/urandom` on the simulator. |
| Storage | The target names a root directory. The core uses the C standard library for files beneath it. |
| Settings | The target names the settings file, which is kept apart from the storage root. |
| Japanese input | The target names the dictionary file, how much of it to keep in memory, and the file for learned conversions. A key event can be the Kana key. |
| Network | The target reports link state. The core uses BSD sockets. |
| TLS | The target supplies a handshake, read, write and close over a socket that the core has connected. |
| SSH | The same for SSH: key exchange, host key fingerprint, login by key file or password, a shell channel with a terminal, read, write and resize. The target also names the known-hosts file. |

Storage and network deliberately reuse standard interfaces. ESP-IDF provides
the C file functions through its virtual file system and BSD sockets through
lwIP, so the same core code runs on the desktop and on the device. TLS is
the exception, because no standard interface offers it: the simulator
implements it with OpenSSL and the device with mbedTLS. The core makes
the TCP connection itself, so a target's TLS code is small. SSH follows the
same pattern: libssh2 on OpenSSL in the simulator, and on the device
libssh2 on mbedTLS (`hal_ssh.c`; see "SSH on the device").

## Framebuffer

- One bit per pixel. A set bit is ink.
- Rows run top to bottom with the most significant bit on the left. This is
  also the layout of a binary PBM image, which keeps test images trivial.
- The caller owns the memory; the framebuffer code does not allocate. The
  main loops (`app_run.c`, `demo_run.c`) take storage of exactly the
  panel's size once, at start, with `malloc`, so a 320×240 panel costs
  9,600 bytes rather than the largest panel's worth.
- Drawing calls record a dirty rectangle. A driver for a slow panel can use
  it to refresh only what changed.
- Each frame is drawn whole: the app clears the framebuffer and draws
  everything on it, and the driver works out what changed. On an 800×480
  panel that made drawing most of a key's time (W5, below), so the hot
  paths work in bytes and words rather than pixels: fills set whole bytes,
  a glyph on byte boundaries (the 16-dot font's 8-pixel cells) is copied a
  byte per row, any other glyph up to 24 pixels wide is shifted into place
  a 32-bit word per row, and the font tables are indexed directly for a
  run of code points from their first (ASCII). `tests/test_core.c` checks
  the blit against the pixel-at-a-time original on random cases.
- The note's rows are kept as drawn (`e200_rowcache` in `editor.h`, owned
  by the app and given to the editor for its draw). Each row is found by a
  64-bit hash of what decides its pixels: its characters with their widths
  and attributes (Markdown styling, selection, text being composed, a
  suggestion), its hanging indent, a selected line end or pilcrow, the
  font, and the row's place in the (x + y) mod 3 pattern of dimmed text. A
  row found is copied back in place of drawing its glyphs; one not found is
  drawn and kept, in the slot used longest ago (twice the window's rows).
  The cursor, the candidates and anything over the text are drawn after it
  as before, so the frame is the same as drawing it all; `test_editor`
  draws random edits both ways and compares the frames. The pixels go to
  PSRAM on the boards (about 94 KB at 800×480).

A colour or greyscale development board is driven the same way: its driver
maps ink and paper to two colours.

## Text

### Cell grid

Layout is done in character cells, never in pixels. One cell holds one
half-width character. A full-width character, such as a kanji, takes two
cells. The grid size follows from the panel and the font:

| Panel | Font | Grid |
|---|---|---|
| 640×200 | 16-dot | 80 × 12 |
| 640×200 | 12-dot | 106 × 16 |
| 640×200 | 10-dot | 128 × 20 |
| 640×200 | 8-dot | 160 × 25 |
| 640×480 | 16-dot | 80 × 30 |
| 792×272 | 16-dot | 99 × 17 |
| 640×172 | 14-dot | 91 × 12 |
| 400×300 | 16-dot | 50 × 18 |

Pixels left over after fitting whole cells are split evenly as a margin.

A full-width character is never split at the edge of a field. If one cell
remains, it is left blank.

### Fonts

The built-in fonts are Shinonome 12, 14 and 16-dot, which are in the public
domain, Naga10 10-dot, and Misaki Gothic 2nd 8-dot, which may be used, changed
and distributed freely. `tools/bdf2c.py` converts them to C arrays at build
time.

Naga10 has its own licence terms (non-commercial use unrestricted, the author
to be consulted before commercial use, redistribution only as the whole
archive or converted with its README and terms), so its complete archive is
checked in unmodified and a distributed binary must carry those terms; see
`third_party/naga10/README.md`. It comes as three files like Shinonome, with
5 × 10 half-width cells, and its glyphs stay inside 9 × 9.

Misaki is one Unicode BDF file holding both widths; a glyph's advance says
which it is. Its half-width cell is 4 × 8 pixels and its full-width glyphs are
8 × 8, so 640×200 holds 160 × 25 cells (80 full-width characters a line).
Nearly all glyphs stay inside 7 × 7, so lines do not touch and the last row
is free for an underline. It has only a few Latin-1 characters half-width;
the others JIS has (such as `×`) are full-width.

Shinonome and Naga10 come as three files per size:

- Half-width: ISO 8859-1 (U+0020 to U+00FF) and half-width katakana
  (U+FF61 to U+FF9F).
- Full-width: JIS X 0208, mapped to Unicode.
- Code points are stored sorted and found by binary search.

Characters present in both sets, such as `×` and `°`, are drawn half-width at
their shared code point. A few common alternative code points (for example
U+FF5E for the wave dash) are added as aliases.

Only the Basic Multilingual Plane is covered. A character the font lacks is
drawn as a hollow box of the right width.


### Attributes

Text can be normal, inverse, bold, underlined or dimmed, in any combination.

Two attributes change with the font, because small glyphs do not survive
them: in a font under 12 dots high dimmed text is drawn plain, and in a font
whose cells are under 6 pixels wide bold text is underlined instead (bold
inks each pixel's right neighbour, which fills a 3-pixel glyph in).

Dimming removes every third pixel along diagonals. On a 1-bit display this is
lossy: at small sizes, single-pixel details such as the dots of a colon can
disappear. In the editor it turned out to work for Markdown punctuation
(`#`, `**`, brackets), but it made link targets and code fences unreadable
with the 12-dot font, so those are drawn plain.

## Layout

The screen is divided into docked regions measured in cells: a status row at
the top, a function-key bar at the bottom and a content area between them.
Current rules:

- With 14 rows or more, the screen has a status row and a key bar.
- With fewer rows, the status row is dropped to give the content more room.
  On a grid of at least 80 columns the key bar gives its right-hand 16 cells
  to an info field.
- The key bar always shows F1-F10, as inverse boxes without key numbers,
  grouped as on the HP 200LX so that a key is known by its place (decided
  2026-11-20). The boxes are placed in pixels, not cells, after HP Calc's
  in the Connectivity Pack (measured in DOSBox 2026-11-29: boxes of 61
  pixels, 2 apart inside a group, 8 between groups, on its 640-wide
  screen): 2 pixels between the keys of a group (`E200_KEYBAR_KEY_GAP`),
  at least 6 between groups and before the info field, the pixels left
  over going to the two group gaps. A label is centred in its box to the
  pixel, and one wider than the box loses its last characters; a key
  with no label is an empty box, so the groups keep their shape. Until
  2026-11-29 the gaps were whole cells (one inside a group, three or more
  between), which cut six-letter labels such as Cancel on 640×200.
- With fewer than 64 columns the bar takes two rows: F1-F4 then F9 at the
  right edge, and under them F5-F8 then F10. A blank pixel line keeps each
  box apart from the one below it. On 320×240 with the 16-dot font
  (40 × 15) the boxes are 61 pixels wide and the gap before F9 and F10 9.
- Otherwise it takes one row in groups of F1-F4, F5-F8 and F9-F10; the boxes
  are as wide as fits, the leftover going to the two gaps.
- A screen whose function keys go elsewhere (the terminal while a session
  shows) has no key bar (`e200_layout_compute_no_keys`); it keeps the
  status row on every grid, as nothing else would show the info.
- The smallest supported grid is 40 × 10.

### Network icons

The status row ends with the network's state as icons (`indicator.c`,
decided 2026-11-25), so that every app shows it, the terminal included:
Wi-Fi as a fan of a dot and three arcs, 3 cells wide, and the tailnet as a
padlock, 2 cells, with a blank cell between. The fan is drawn by hand for
each font size (8 to 16 dots), as arcs worked out from circles came out
ragged at these sizes; the padlock is drawn from rectangles.

- **Wi-Fi.** Up: one to three solid arcs for the signal, the rest dotted
  (thresholds -70 and -60 dBm, with 3 dB of margin against the last
  level, so that it does not flicker). Joining: the arcs fill in turn, a
  step every 400 ms. Off on purpose (short idle, `port_net_pause`): all
  dotted, with no cross, as this is not a fault. Lost (a link that dropped
  or a join that failed, until the link is up again): dotted and crossed
  out. No icon when the settings name no network.
- **The tailnet** (only with `E200_TAILNET=on`): a solid padlock when up, a
  hollow one while waiting for Wi-Fi or joining, crossed out when
  MicroLink failed to start or needs a login.
- **The cross** is two pixels wide from 10 dots up, with paper either side:
  a one-pixel line at 45° falls on the dotted arcs' own diagonals and is
  lost in them.
- **Room.** The icons take their cells first, then the info, then the
  title in what is left: a title too long for both is cut, down to 8
  cells, before the info is left out (before 2026-11-25 the info went
  first, so a long note name hid `Ln Col`). A cut title keeps a trailing
  ` *`, the editor's mark for unsaved changes. On a short screen (no
  status row) the icons go to the right end of the key bar's info field
  when the info leaves room.
- **State.** `e200_hal_net_status` gives the Wi-Fi state, the RSSI and the
  tailnet's state; the run loop (`app_run.c`) passes it to
  `e200_indicator_update` before each wait and draws the screen again when
  the icons change, so the apps need not know about it. The state is one
  for the program, which the render tests set for their cases with icons
  (`_net1` to `_net5`). On the device `hal_net.c` keeps the state in
  atomics and reads the RSSI from the driver at most every 5 s;
  `tailnet.c` maps MicroLink's state (`port_tailnet_state`). The
  simulator takes it from `--net`.

On 640×200 with the 16-dot font (80 × 12) this leaves 11 text rows and boxes
48 pixels (6 cells) wide beside the info field, so that a six-letter label
fits; with the 12-dot font the boxes are HP Calc's 61. The editor's messages are kept to the 14
usable cells of that field so that they fit on this panel.

### Function keys

The function keys follow the HP 200LX where that makes sense (its User's
Guide, chapters 1, 7 and 24; decided 2026-11-20):

- **F1 is Help** in every app, as on the 200LX: the help pages ("Help
  pages" below); the terminal takes Ctrl+F1 while a session runs.
- **F10 is OK and F9 Cancel** in every list and question, beside Enter and
  Esc (and Y and N where the question has them). The key bar labels them
  while a question waits (`Yes`, `No`, `Cancel` and `OK` on F3, F6, F9
  and F10 for Memo's exit box with unsaved changes, `No`/`Yes` for
  creating a note or folder).
- **The editor's keys are Memo's** (since 2026-11-26, step 18): F2 Bold,
  F3 Underline, F4 Find (Shift+F4 Repeat Last Find) and F5 Find and
  Replace (since 18b), F7 Promote, F8 Demote, F9 Open (the quick switcher) and
  F10 Save. F6 is Memo's print field, which a Markdown note has no use
  for, so it follows the link under the cursor. The commands that had
  function keys before (completion on F2, the font size on F3, the file
  browser on F4, back on F7, close on F8) are in the menus ("Menus"
  below); close is also Ctrl+Q, as before.
- **Japanese input is off the function keys:** Ctrl+Space, Ctrl+\\ and the
  Kana key in the editor, Ctrl+Space and Kana in the terminal (where
  Ctrl+\\ is the remote program's). F6 and F7 stay hiragana and katakana
  while composing, as in MS-IME.
- **The terminal** shows no key bar once a session starts, since every
  function key goes to the remote program; its own commands are Ctrl+F3
  and Ctrl+F8, beside the host's Ctrl+F10.
- **The launcher key and the app keys** stand for the 200LX's `&...` key
  and its blue app keys: Fn+8 and Fn+1 to Fn+7 on the ZMK keymap's Fn layer
  (Sym+& for the launcher on the Tab5 Keyboard), sent as F20 and F13 to
  F19 so that they reach the device over I2C, BLE or a terminal's escape
  sequences alike (`E200_KEY_APPS`, `E200_KEY_APP1`...; decided
  2026-11-20). **Ctrl+F10 is the app used last**, the launcher apart. The
  app host keeps these keys (below).

### Menus

The editor has the menu bar of the 200LX's Memo (step 18a, built and
checked on the CoreS3-SE 2026-11-26, a lone Alt arriving as I2C keyboard
reports; Memo of the Connectivity Pack in DOSBox was the reference).
`menu.c` is the toolkit, for every app: the app keeps its menus as static
tables (a title and items, each with `&` before the letter that chooses
it, the shortcut shown at the right, a command number) and a small state,
and a callback says which commands cannot be chosen now (dimmed) and
which settings are on (a check mark, √, as the fonts have no ✓).

- **Opening.** `E200_KEY_MENU` opens the bar with the first title chosen.
  Every keyboard gives it two ways: the Menu (Application) key, and Alt
  pressed and let go with no other key or modifier in between, as on a PC
  and in the Connectivity Pack, where `Menu=<Alt>`. `hidkbd.c` finds the
  lone Alt in the boot reports, so BLE, the I2C keyboard, ZMK and the Tab5
  Keyboard all have it; the simulator finds it in SDL's key events; the
  console has no lone Alt, so it takes kitty's code for Menu,
  `ESC [ 57363 u`. Alt and a menu's letter open that menu, dropped down.
- **Keys.** Left and Right move along the bar (keeping a menu down if one
  is), Down or Enter drops a menu, Up and Down move in it past separators
  and dimmed items, Home and End go to its ends, Enter or F10 chooses, a
  letter chooses the title or item that has it, Esc or F9 closes the menu
  and then the bar, Menu closes both. Every key is used while the bar is
  open, so nothing is typed into the note. A title with no menu is a
  command (Memo's Quit).
- **Drawing.** The bar takes the top row (the status row, or the first
  text row where there is none) with a rule under it; the chosen title is
  inverse. Titles are padded with a cell each side when they fit, else set
  one cell apart, and on 40 columns, where they do not fit at all, the bar
  starts at a later title so that the chosen one shows. A menu drops in a
  framed box with the shadow of the calculator's message boxes, under its
  title, kept above the key bar: separators take a row while there is
  room, become a line between items when there is not (the Edit menu on
  640×200), and past that the menu scrolls. The key bar shows Cancel and
  OK while the bar is open.

The editor's menus, with the vault's commands put where they fit Memo's:

| Menu | Items |
|---|---|
| File | New... (the new note's name, as in the file browser), Open... F9 (the quick switcher), Insert... Shift+F9, Files... (the file browser), Save F10, Save As... Shift+F10, Exit Ctrl+Q, then the last two notes visited (`1`, `2`) |
| Edit | Undo, Redo, Cut, Copy, Paste, Delete, Select All, Promote F7, Demote F8 |
| View | Character Size... (a dialog), Ctrl Characters, Ruler, Status (checked while on) |
| Format | Bold F2, Underline F3, Toggle Checkbox Ctrl+L, Margins... |
| Search | Goto Line Number..., Goto Heading... Ctrl+Shift+O, Find... F4, Find/Replace... F5, Repeat Last Find Shift+F4, Search Notes... Ctrl+Shift+F, Search Results (dimmed until a search) |
| Links | Follow link F6, Backlinks... Shift+F6, Back Alt+Left, Forward Alt+Right (in Search until step 11) |
| Options | Text completion (checked when on; dimmed without a client), Japanese input Ctrl+Space (dimmed without a converter) |
| Quit | Closes the editor, as Ctrl+Q |
| Help | Keys... F1 |

A menu has at most nine rows besides its separators, so that it fits
under the bar on the smallest grid without scrolling.

**Bold and Underline** are Memo's text styles written as Markdown, `**`
and `_` (`_` rather than `*`, so that the two never share a character):
around a selection the markers are added, or taken away when the
selection is already between them, and the selection stays on the same
text; with nothing selected a pair is put in and the cursor between, and
pressing the key again with the cursor at the closing marker steps over
it, which is how Memo starts and stops a style while typing. Each is one
undo step.

**Promote and Demote** are Memo's outline levels on Markdown's own
outline: a heading loses or gains one `#` (levels 1-6), a list item (`-`,
`*`, `+` or `1.` after any indent) loses or gains one level of indent, a
tab (Promote also takes up to four spaces). Other lines are left alone;
when nothing changed the info field says `Not an outline`, `Top level` or
`Lowest level`. Every line the selection touches is done, as one undo
step, through `e200_editor_begin_step` and the editor's insert and delete
at a position, which record the edits under one group.

### Dialogs, Find and Replace

`dialog.c` is the dialog toolkit (step 18b, built and checked on the
CoreS3-SE 2026-11-26), after
Memo's boxes: a frame with a title bar and the calculator's shadow,
holding text fields (a label, the text over a line), check boxes
(`[x]`), centred lines of text and buttons, which wrap onto more
rows on a narrow screen. A button is drawn as HP Calc's
(`e200_button_draw`, since 2026-11-29): a frame of one pixel above and on
the left and `E200_BUTTON_EDGE` (2) on the right and below the label's
row, as its shadow, with the corners cut; the one in focus is inverse.
The edge below goes past the row, so the box is that many pixels taller
(and a blank line more) for each row of buttons, and the rows those
pixels and the box's shadow reach into are kept free of the content (a
box at the foot of the screen takes them whole, so it starts a row
higher). Calc's Error Message box draws its OK the same way. The box
itself, its shadow and title bar are `e200_box_draw` (`menu.h`), shared
by the menus, the dialogs, Calc's message and pick boxes (Set Custom
Keys and Set Startup Application, which had no shadow before) and
Filer's boxes. A box sits in the middle of the content, or at
its foot across its width (Memo's Find and Replace, so that the matches
above stay in sight). The app gives static tables and keeps an
`e200_dialog`; the toolkit gives back the command of the button pressed.
Tab, Shift+Tab, Up and Down move the focus; Alt and a letter (the letter
alone outside a field) goes to a control, ticks a check box or presses a
button; Space does the same for the control in focus; a button's
function key presses it, a dimmed one never; Enter presses the button in
focus or else the default, F10 the default; Esc and F9 cancel. A field
edits with Left, Right, Home, End, Backspace and Delete, scrolls to keep
its cursor in sight, and starts with its text selected whole, so that
typing replaces it. Japanese input works in fields as in the note: the
text being composed shows underlined in the field, its candidates on a
row the box leaves free.

The editor's dialogs, compared with Memo in the Connectivity Pack:

- **Find (F4):** Search for, Case sensitive, Prev (F3), Next (F4), OK,
  Cancel; the last text comes back selected. Next and OK look forward from
  after the cursor (after the selection), Prev back from before it, and
  the dialog closes. **Shift+F4** repeats the last search in its
  direction, without the dialog (the dialog when there has been none).
- **Find and Replace (F5):** Search for, Replace with, Case sensitive,
  Find Next (F4, also Enter), Replace (F5), Replace All (F6), Cancel. It
  stays open while finding and replacing. Replace is dimmed until a match
  is found; it replaces the selected match and finds the next. Replace
  All replaces every match from the cursor to the end, closes the dialog,
  says `Replaced N` and is one undo step.
- **Goto Line Number** (Search in the menus): the logical line, as the
  status row counts it; one past the end goes to the last line. The
  number is remembered.
- Not found: Memo's Error box, `Text not found`, with OK. Searches do
  not wrap round, as Memo's do not.
- Search is byte for byte, ASCII letters folded unless Case sensitive is
  ticked (`e200_editor_find`), so Japanese is found as typed. As in Memo
  the line of a match, or of the line gone to, goes to the top of the
  window.
- Departure: Memo puts the cursor on the first character of a match; here
  the match is selected, which shows it whole on a small screen and lets
  the next search start after it.

### Typeover, words and the exit box

Step 18c (built and checked on the CoreS3-SE 2026-11-26), each checked
against Memo in DOSBox first:

- **Typeover.** Ins switches it; the status row says `REPLACE` before
  `Ln` (an `R` before `L` in the key bar's info field on a short screen),
  Memo's name for it, and nothing in insert mode, the usual one. A typed
  character takes the place of the one at the cursor (a full-width one
  whole) and is added at the end of a line; Enter goes to the start of
  the next line without breaking this one (a new line at the end of the
  note), Backspace only steps back, Ctrl+Enter breaks the line (in
  insert mode Ctrl+Enter still follows a link). A selection is replaced
  as in insert mode. `e200_editor_overwrite` records the old character
  and the new one under one undo group, and a run of typeover shares a
  group while the cursor stays where the last one left it, so it undoes
  as typing does; a space after a word starts a new step. Text settled
  by Japanese input is inserted, not typed over.
- **Words.** Ctrl+Left and Ctrl+Right go to the start of this or the
  previous word and of the next one (`E200_MOVE_WORD_LEFT`, `_RIGHT`),
  with Shift to select. As in Memo, a word is letters and digits, so
  `foo-bar` is two and punctuation and spaces are passed over; a line end
  is a stop of its own (from the last word of a line Ctrl+Right goes to
  the start of the next). For Japanese a run of kanji, of hiragana or of
  katakana is a word. While a suggestion shows, Ctrl+Right still takes its
  next word instead.
- **Exit box.** Closing with unsaved changes asks in Memo's box, `Exit
  Notes` / `Save changes?`, with Yes (F3, the focus, Y), No (F6, N) and
  Cancel (F9, Esc); F10 is OK, which is Yes. Other keys keep it open.
- **Modified** stays the ` *` after the title (`*` in the info field on a
  short screen): Memo's `MODIFIED` box would take the room the title
  needs on 40 columns.

### View, Margins, Save As and Insert

Step 18d (built 2026-11-26 and checked on the CoreS3-SE, but for Save As
and Insert, which would write or read notes on the owner's card), after
Memo's View, Format and File menus:

- **Character Size** is Memo's dialog: one choice for each font, 16 to 8
  dot, each with the columns and rows it gives on this panel (`16 dot,
  40 x 15` on the CoreS3-SE), the one in use chosen. The toolkit has radio
  buttons for it (`E200_DLG_RADIO`: a run of them next to each other is
  one choice).
- **Ctrl Characters** draws a pilcrow at each line end, as Memo does. The
  fonts' own ¶ is two cells wide and the cell after a line's end is one,
  so it is drawn by hand into that cell (`draw_pilcrow`, flipping pixels
  so that it shows on a selection too).
- **Ruler** puts Memo's ruler over the text: a dot a cell, `:` every five,
  the tens digit every ten, and `]` after the right margin. It takes a
  row of text, so it starts off.
- **Status** off gives the status row to the text; the info then goes to
  the key bar's field where there is one (80 columns), as on short
  screens.
- **Margins** (Format) sets the right margin: lines wrap at that many
  cells, or at the window's width if that is less; 0 is the window's
  width, and less than 20 is taken as 20. It starts from the setting
  `E200_WRAP_COLUMN` (0 by default), which matters on wide panels: 133
  columns at 12 dot on 800×480 are too wide to read. Memo's left margin
  is not taken: a Markdown note has no use for one.
- **Save As** (Shift+F10) asks for a name in the vault, as the new-note
  field takes it (`.md` added, folders counted from the vault root), and
  the editor goes on with the note under the new name; the old file is
  left as it was saved. A name already taken asks `Replace it?`, with No
  in focus so that Enter never writes over a note. A folder that is not
  there is refused (`No such folder`), and so is a name outside the vault.
- **Insert** (Shift+F9) picks a note with the quick switcher, titled
  `Insert note`, and puts its text at the cursor (in place of a
  selection) as one undo step, CR LF made LF, up to 4 MB.
- **The last notes** visited, two of them as in Memo, stand at the foot of
  the File menu as `1` and `2`, from the history of Back; they are not
  kept across a restart.
- **Not kept:** Character Size, Ctrl Characters, Ruler and Status last
  until the editor restarts, as the font size always did; the margin
  comes back from the setting. New stays the new note's name rather than
  Memo's empty untitled memo, which a vault has no place for.

### Help pages

Help is after Memo's and HP Calc's in the Connectivity Pack (step 18e,
built and checked on the CoreS3-SE 2026-11-27): a topic fills the content under its title, words in it
are cross-references to other topics, and the keys are Memo's: Tab or
Right chooses the next cross-reference (underlined; the chosen one
inverse) and Shift+Tab or Left the one before, Enter follows it, F8 or
Backspace goes back (16 deep), F1 is the index, F3 how to use help, F6
and F7 page as PgUp and PgDn do, Esc or F9 closes. `help.c` is the
viewer, for every app; `help_text.c` holds the books for Notes, Calc, the
terminal and the launcher, each a static table of pages with `{label|id}`
cross-references in their text. Text is wrapped to the screen at spaces;
a line with a gap of two spaces after its first words (a key and what it
does) goes on under its text when it wraps, so lists of keys keep their
columns on 40 columns, and a run with no space in it, such as `(more)`
around a reference, is never broken. Every app's Help menu has Index,
How to Use Help, and in Notes and Calc Keys and About; a test checks that
every cross-reference has its page.

### Menus in the other apps

The other apps have menu bars from the same toolkit (step 18e):

- **Calc**, after HP Calc's: File (Exit), Clear (Stack, Registers, Calc
  Line), Applications (since 9b, "The applications" under "Calculator"),
  Options (Number Format..., Calculator Modes...), Quit, Help. Number
  Format is HP Calc's dialog, Fixed Point, Scientific, Engineering or All
  as a choice and the digits (0-11) in a field, beside the quicker F2 and
  its letters, which stay. HP Calc's Edit (the clipboard) waits for a
  later step.
- **The launcher**, after the Application Manager's: Application (Open
  F5, Close F6, Exit), Quit (back to the app used last), Help. Add, Edit,
  Delete and Order wait for a launcher that can change its list.
- **The terminal**: Session (End Session Ctrl+F8), View (Font Size
  Ctrl+F3), Quit (as closing the window: a session is asked about first),
  Help. The menu opens over a session too: no terminal program receives
  Alt alone or the Menu key, so nothing is taken from it, while Alt with
  a key still goes to the remote side as Meta.

Each app keeps its own help pages and menu state, so that leaving one with
its menu open and coming back finds it as it was.

## Editor

### Text buffer

The document is UTF-8 bytes in a gap buffer. Positions are byte offsets kept
on character boundaries. The buffer stores whatever bytes a file contains, so
a file that is not valid UTF-8 loads and saves unchanged; each malformed byte
acts as one character and is shown as a box.

Files up to 4 MB load. CR LF line ends are edited as LF and written back as
CR LF.

Saving goes through `safefile.c`, so that an interruption at any point
leaves either the previous or the new complete file. The new contents go to
`NAME.e200new` beside the target, which is flushed and synced (`fsync`)
before any name points at it, and then renamed over the target. POSIX
rename replaces the target in one step. FAT does not: ESP-IDF's `vfs_fat`
(FatFs `f_rename`) refuses to rename onto an existing file. When the rename
fails and the target exists, the target is first renamed to
`NAME.e200old`, the new file is renamed into place, and the old one is
removed. `.e200old` exists only while `.e200new` is complete, so the
leftovers say how far a save got, and recovery puts things right:

| Found | Meaning | Recovery |
|---|---|---|
| `NAME` (with any leftovers) | `NAME` is complete | remove the leftovers |
| `.e200old` and `.e200new`, no `NAME` | stopped between the two renames | `.e200new` becomes `NAME`, `.e200old` is removed |
| `.e200old` only | not left by the sequence above; handled in case a file system loses a rename | `.e200old` becomes `NAME` |
| `.e200new` only | a first save of a new note stopped | `.e200new` becomes `NAME`, so that whatever reached storage is visible (it may be short) |

Recovery runs before a file is opened (`e200_buf_load`, the learned
conversions) and for each leftover found when a folder is listed; listings
never show leftover names. If a leftover cannot be moved into place (a
storage error), loading reports an I/O error rather than "not found", so a
note that is there but unreadable is never taken for a new one and saved
over. A failed save removes `.e200new`; the editor keeps the text and the
note stays modified. Learned conversions are saved the same way.

One case is not covered. FatFs renames by writing the new directory entry
and then deleting the old one; when the two lie in different directory
sectors, a power cut between the two writes leaves two entries sharing
one cluster chain. Recovery would then remove the leftover and free
clusters the note still uses. The window is the time between two sector
writes, and only directories whose entries cross a sector boundary are
exposed; a PC's disk check repairs such a card.

Unlike the rest of the core, the buffer, the undo history and the clipboard
allocate memory. So do the vault's lists, the completion client, and the
dictionary reader and converter of Japanese input (once, when created).

### Wrapping

Text is soft-wrapped to the width of the window:

- A row may break after a space or tab, and before or after any full-width
  character. Japanese line-breaking rules (kinsoku) are not applied yet.
- A word longer than the row is cut where it runs out.
- A full-width character is never split.
- When a row is exactly full, the end of the line goes on a row of its own.
  This guarantees every cursor position has a cell to be drawn in.
- A tab advances to the next multiple of four cells.
- In a note, a list item or a quote hangs (step 11): its later rows start
  where its text does, past the indent, the quote marks, the list marker
  and a task box (`e200_md_block_start`), so the marks stand alone at the
  left. The row records its blank cells (`e200_row.indent`), and moving up
  and down counts columns from the window's edge, so Down from the start of
  an item lands on the first character of its next row. No hang when the
  marks would take more than half the row. Fenced code is not told apart:
  a line in a fence that starts like an item hangs too.

Rows are computed from the start of the logical line each time they are
needed. Nothing is cached. A row knows where its logical line starts
(`e200_row.line_start`), so walking down the rows does not look back for
it; only a row asked for by its start alone (`e200_editor_row_from`) in a
note looks back to its line's start, for the hang.

### Cursor and selection

- Up and down move by visual row and remember the column.
- Home and End go to the ends of the logical line, which is the whole
  paragraph when it wraps. Whether they should go to the ends of the visual
  row instead is open.
- The cursor is a block. While a selection exists it becomes a thin bar,
  because a block would be indistinguishable from the end of the selection.

### Undo

Every edit is recorded as an insert or a delete. Edits that belong together,
such as typing over a selection, share a group and undo as one step. A run of
typing merges into one step per word. The history is capped at 256 KB and
2,000 records, dropping the oldest steps first.

### Session and recovery copy

The editor's session is kept in a file the target names
(`e200_hal_session_file`), apart from the vault like the settings:
`session.c` writes and reads it, and its format is at the top of
`session.h`. It holds the open note (relative to the vault root), the
cursor, whether Japanese input is on (since 2026-11-25; an older file
reads as off) and, while the note has unsaved changes, the whole text as the
buffer holds it, with its length and an FNV-1a hash. It is replaced
through `safefile.c`, so a write cut short leaves the previous one.

The note itself changes only when the user saves; the session's text is a
recovery copy beside it. The app decides when to write by a mark of the
open note and its text (`e200_session_mark`: which note, the edit count,
the undo depth, modified or not, and the input mode, so that switching
Japanese input alone is written after the pause). `e200_app_tick` writes once the mark has
stood still for 2 s and differs from what the file holds, or at the latest
30 s after it first differed while typing goes on; moving the cursor alone
writes nothing. Saving and changing notes change the mark, so the file
then follows without text. Quitting writes it at once, without text, also
when the changes are thrown away. `e200_app_checkpoint` writes it now, with
the cursor, before the power goes (deep standby, step 13j); it fails, with
`Backup failed`, also when there is no session file and the note has
unsaved changes. The run loop asks the hardware layer after every wait
whether it is about to power down (`e200_hal_power_down_due`), writes the
checkpoint and hands the result to `e200_hal_power_down`, which powers
down only when it was written; otherwise the editor goes on and the target
asks again later. The simulator never powers down. A failed write in
`e200_app_tick` shows `Backup failed` once and is tried again after 10 s.

At start-up (`e200_app_run`) `e200_app_resume` reads it. Unsaved text wins
over the note asked for: its note is opened, and the text replaces the
note's as one undo step, so Ctrl+Z goes back to the note as saved; it stays
unsaved and `Recovered` shows. Without text the session's note opens at its
cursor, unless the caller named a note of its own. Japanese input comes
back on or off as it was, whichever note opens, when a converter is set
(`e200_app_set_japanese` comes first). A note outside the vault
is refused, as a link would be, and a damaged file shows `Recovery bad`
and is left alone until the next write.

Known limits: the text being composed by the input method is not part of
the document and is not kept. A write blocks the main loop for as long as a
save of the same size (on the CoreS3-SE's flash partition about 0.3 s for
a small note); keys pressed meanwhile wait in the queue. The session does
not notice if the note was changed elsewhere since it was written: the
recovered text simply replaces it, unsaved.

### Known limits

- The whole screen is redrawn after each key, or after each run of keys
  that came in while the last screen was drawn (`app_run.c` takes them all
  first, for up to 100 ms). That is fine for an LCD and wasteful for
  e-paper.
- "Modified" stays set after undoing back to the saved text.
- The line number is found by counting from the start of the document on
  each key press.

## Notes and links

### Markdown

Markdown is edited as source. Nothing is hidden: the editor only changes how
characters are drawn, so the cursor always sits on real text. Headings and
`**bold**` are drawn bold, emphasis and link text are underlined, and the
markers around them are dimmed. Code spans and fenced code blocks are left
as typed. Styling works a line at a time; the only state carried between
lines is whether a fenced block is open, found by counting fence lines from
the start of the document. Wrapped list items and quotes hang under their
text ("Wrapping" above).

**Tasks** (step 11): Ctrl+L (Format, Toggle Checkbox; Obsidian's key)
turns `- [ ]` into `- [x]` (or `[X]`) and back by changing the one
character, gives a list item without a box `[ ] ` after its marker, and
makes any other line a task, `- [ ] ` after its indent and quote marks.
Headings are left alone, and so are empty lines inside a selection; every
line the selection touches is done, as one undo step, from the last line
up as Promote does. Nothing changed says `Not a list`.

### Vault

A vault is a folder of notes. Paths shown to the user are relative to it, and
the editor will not follow a link that leads outside it.

- `[[Note]]` is looked up by name: first as a path from the vault root, then
  as a file name anywhere in the vault, ignoring letter case. The shortest
  matching path wins. `[[Note|shown]]` opens `Note`.
- A link's `#fragment` (step 11) goes on to a place in the note once it is
  open: `[[Note#Heading]]`, `[text](note.md#heading)`, and in the note
  itself `[[#Heading]]` or `[text](#heading)`. A heading matches when its
  text is the fragment, ASCII letter case and the spaces around aside, or
  when its GitHub-style anchor is (lower case, spaces made `-`, ASCII
  punctuation but `-` and `_` dropped, anything not ASCII kept), after
  `%XX` escapes are decoded (`e200_md_heading_matches`). Of `A#B`, as
  Obsidian nests headings, the last part is looked for. `#^id` is
  Obsidian's block reference: the line that ends in ` ^id`. Fenced code is
  passed over. The cursor goes to the start of the line and the line to the
  top of the window, as Goto does. A jump within the note is kept in the
  history, so Back returns to the link; one into another note is part of
  following the link. A fragment not found says `No heading` and leaves
  the note at its top.
- `[text](path)` is a path relative to the note that contains it.
  Percent-escapes are decoded. Web links are recognised and not followed.
- A link to a note that does not exist offers to create it. If the link
  names folders that do not exist either (`[[folder/Note]]`), the question
  reads `+Folder? Y/N` and answering Y creates them along with the note.
  The file browser's new-note field does the same for a name with folders
  in it (`trip/Day 1`), counted from the folder being shown; answering N
  returns to the field. Folders are only ever created inside the vault.

The note index is built by walking the folder when it is needed (for a
`[[link]]` or the quick switcher) and released afterwards, so it is never
stale and costs no memory while writing. It stops at 5,000 notes or eight
folders deep. Names that start with a dot are skipped.

Moving to another note saves the current one first. A history of visited
notes, with the cursor position in each, gives back and forward.

### Search, backlinks and headings

Step 11, built 2026-11-29 and checked on the CoreS3-SE the same day on a
few test notes (a search of the card's notes came back before the next
screenshot; not timed on a large vault).
`notesearch.c` searches the vault; the editor shows what it finds, and its
own list of headings, as one kind of list (`E200_APP_RESULTS`).

- **Search Notes** (Ctrl+Shift+F, Search in the menus; Obsidian's and VS
  Code's key) asks in Find's dialog: Search for, Case sensitive, OK,
  Cancel. The field starts with the selection when it is a piece of one
  line, else the last text searched for in the notes, else Find's. The
  text is matched as Find matches it, byte for byte with ASCII letter case
  folded unless Case sensitive, within one line (a phrase, not words
  anywhere in the note); the first match of each line counts.
- **Backlinks** (Shift+F6, the other way from F6; Links in the menus) are
  the lines of other notes with a link that leads to the note open: a
  `[[wiki link]]` that resolves to it as F6 resolves one (the vault's
  index, `e200_vault_find`), or an inline link whose path, from the
  linking note's folder or from the root for a leading `/`, decoded and
  normalised, is the note's path (ASCII case aside). Web links, links in
  code spans and fenced code, and the note's own links are left out. A
  note not yet saved for the first time has no backlinks by wiki link (it
  is not in the index).
- **How it reads.** A search walks the vault into an index (as the quick
  switcher does), then reads one note whole at a time, up to 4 MB (larger
  ones are passed over), lines split at LF with a CR before it dropped, so
  line numbers are the editor's. It runs from the app's tick, about 32 KB
  of notes a tick (a note counting 1 KB more for opening it), as Filer's
  Text Search does, so keys are read about ten times a second on the card;
  the app asks for ticks while it runs. The note open, when it has unsaved
  changes, is searched as it is on screen instead of its file
  (`e200_ns_give`).
- **The list.** A row for each note found (its path, bold), then a row for
  each of its lines found: the line from up to 24 bytes before the match
  (`...` before it when cut), its leading blanks left out and tabs made
  spaces, cut at 120 bytes, the match (or the link) underlined. Up to
  1,000 rows; then the search stops and the info field shows `N+ found`.
  The status row says `Search notes` or `Backlinks` and the first content
  row what was searched for (`Notes with: trip`, `Links to: Trip.md`).
  `Searching` shows in the info field while it runs, then `N found` (lines,
  not notes). Up, Down, PgUp, PgDn, Home and End move; Enter or F10 goes to
  the place, the match selected and its line at the top, saving the note
  left as following a link does, and kept in the history; on a note's own
  row Enter goes to its first place. Esc or F9 stops a search that is
  still running (`Stopped`), and closes the list when it is not. The key
  bar has Stop or Close on F9 and Go on F10.
- **Search Results** (Search) comes back to the last search or backlinks
  as left, the selection where it was; a search left unfinished by going to
  a place stays stopped. The places are line and byte offset, so after
  edits a place may be off (it is kept inside the line).
- **Goto Heading** (Ctrl+Shift+O, VS Code's "go to symbol"; Search in the
  menus) lists the note's ATX headings outside fenced code
  (`e200_md_heading`: up to three spaces, one to six `#`, a space or the
  end; a closing run of `#` dropped), each indented two cells a level, with
  the last heading at or before the cursor chosen. Enter goes to it as Goto
  Line does; Esc or F9 closes. `No headings` when there are none. Setext
  headings (a line under `===`) are not headings here.

### Known limits

- The switcher matches words anywhere in the path. It does not rank results.
- A paragraph longer than 16 KB is drawn without styling.
- Walking the folder for each `[[link]]` and each switcher open is fast on a
  PC. It has not been measured on an SD card with a large vault, and
  neither have Search Notes and Backlinks, which read every note.
- Search Notes looks for one phrase within a line; there are no operators
  (words anywhere in the note, `path:`, regular expressions). Backlinks do
  not include unlinked mentions, and the note's name is not searched.
- Rename, move and delete of notes are Filer's (step 19) rather than the
  editor's file browser's; a rename does not change the links to the note.

## Text completion

After a pause in typing, the editor asks a chat model for the words that
come next and shows them after the cursor as ghost text.

### When a suggestion is asked for

- Only after a key that changed the text, once 400 ms
  (`E200_COMPLETE_DELAY_MS`, 0 to 60000) have passed without another key.
  Moving the cursor, undo and redo ask for nothing.
- Only with the cursor at the end of a line and nothing selected. The model
  is shown the text before the cursor, not what follows it.
- Not while completion is switched off (Options in the menus; `E200_COMPLETE=off` starts
  with it off), there is no API key, the network is down, or for
  30 seconds after a request failed. A failure shows once in the info
  field (`AI offline`, `AI key refused`, `AI no credit` and so on).
- Any key cancels a request in flight.

### Ghost text

The suggestion is not part of the document. To draw it, the app inserts it
into the text buffer at the cursor, draws, and takes it out again; the undo
history and the modified flag never see it. This makes it wrap, and push
later lines down, exactly as it will once accepted. It is drawn dimmed and
without Markdown styling. The 12-dot font is unreadable when dimmed, so
there the suggestion is underlined instead (as it is with every font below
14 dots). The character under the cursor
block is drawn plain.

- Tab accepts the whole suggestion as one undo step, and the next one is
  asked for after the usual pause.
- Ctrl+Right accepts the next word. Japanese has no spaces, so there a word
  is a run of kanji or katakana with the hiragana that follow it, up to a
  closing sign.
- Typing the characters of the suggestion keeps the rest of it.
- Esc dismisses it, and so does any other key. Tab and Esc go back to their
  usual meaning when no suggestion is showing.
- A suggestion that is still arriving can be accepted as far as it has
  come; the rest keeps coming.

### Request

The request goes to OpenRouter's chat completions endpoint (any OpenAI-style
endpoint works; the URL is `E200_API_URL`) for the model `E200_MODEL`
(`openai/gpt-6-luna`), with `stream` set, 80 tokens at most, and the last
3,000 bytes before the cursor as the user message.

**Linked notes** (step 11, `E200_COMPLETE_LINKS`, on by default): the
start of the notes that the text sent links to goes after the system
prompt, as background the model is told not to continue: up to three
notes, the links nearest the cursor first (a line's links from its last),
each as `### path` and its first 800 bytes with trailing blanks taken off,
2,400 bytes in all (`E200_COMPLETE_LINKED_MAX`). Wiki links resolve as F6
resolves them; inline links by their path; web links, missing notes and
the note itself add nothing. The text is worked out when a request is
made and kept with a hash of the note's path and the links; while those
stay the same nothing is read again, so a pause does not walk the vault
each time. A linked note changed since then is sent as it was until the
links before the cursor change. The text goes in the system prompt rather
than the user message, which stays the note itself, so the repeated last
word and the clean-up below are unchanged. Reasoning effort
(`E200_REASONING`) is `none` unless set: a reasoning model otherwise spends
the token limit on thinking, and the suggestion arrives late and cut
short. `E200_REASONING=off` leaves the field out, for an endpoint that
refuses it. The key is `OPENROUTER_API_KEY`, whatever the endpoint.

A chat model does not reliably say whether a space belongs between the note
and its reply. So the prompt, and four worked examples sent as earlier
turns, ask it to begin by repeating the last word of the note. The device
takes the repeat off, and what remains is spaced as the model wrote it:
after `is`, the reply `is that...` gives ` that...`; after `resched`, the
reply `rescheduled` gives `uled`. If the model repeats nothing, a space is
put between two words that would otherwise run together. A reply that only
repeats the end of the note is not shown. Only the first line of the reply
is used; a reply that starts on a new line, or starts a new list item while
the cursor is on one, means the line is complete and nothing is offered.

### Client

All network work happens on one worker thread (POSIX threads, which ESP-IDF
provides), because connecting, the TLS handshake and name lookup block. The
app only starts a request, polls for the text so far and cancels; a tick
function called from the main loop does the timing, so key handling and
drawing still need no hardware layer and no clock of their own.

- One connection is kept open and reused. A TLS handshake takes about a
  second on an ESP32, so it must not happen for every suggestion. If the
  server has closed an idle connection, the request is retried once on a
  new one.
- A cancelled answer is read to its end, so that the connection stays
  usable. If a newer request has waited a second for that, the connection
  is dropped instead.
- The response is decoded as it arrives: HTTP/1.1 with chunked transfer
  encoding, then server-sent events, then the `choices[0].delta.content`
  string of each event. Lines over 64 KB (reasoning data) are skipped.
- An answer has 20 seconds to arrive.

Measured on the simulator with `openai/gpt-6-luna`: a suggestion is complete
about 1 to 1.5 seconds after the pause ends, including a new connection.
On the CoreS3-SE (step 13f, home Wi-Fi): a new connection takes about 1.9 s
(1.57 s of it the TLS handshake), so the first suggestion is complete about
3.1 s after the pause; on the kept connection 1.0 to 1.5 s, and an LLM
conversion is offered 1.15 to 1.8 s after Space (1.45 s at most in four of
five). The worker's stack peaks
at about 4.3 KB, in the handshake.

With `E200_COMPLETE_TRACE` defined (the device build defines it), the worker
writes one line per request to stderr: the time the request waited for the
worker, the time to open a connection or "kept", and the times to the first
text and the whole text, counted from when the request was queued (the end
of the pause, or Space for a conversion). Never the text or the key.

### Known limits

- The text after the cursor is not sent, so nothing is suggested in the
  middle of a line.
- Whether the linked notes make suggestions better has not been measured;
  they make each request up to 2.4 KB larger.
- A suggestion that runs past the bottom of the window is cut off there.
- The model may still answer the note instead of continuing it. What it
  sends is shown as it is, apart from the clean-up above.
- A model that does not repeat the last word and stops inside a word gets a
  space it should not have.
- On the device the first request after start-up, or after the server
  has closed the connection, waits for a full TLS handshake (about 1.6 s).

## Japanese input

Typed romaji becomes kana; Space converts the kana into phrases of kanji
and kana; the user steps through candidates for each phrase and can change
where a phrase ends. Everything runs on the device, with no network.

```
ime.c      keys, the text being composed, what to hand to the document
romaji.c   romaji to kana
kkc.c      conversion: phrases, candidates, learning
dict.c     the dictionary file
llmconv.c  conversion by the language model: the request, reading the answer
```

### Input method

`e200_ime_key` takes a key event and says whether it used it; text that is
settled is handed back for the caller to insert. It has three states: idle,
composing (kana) and converting (phrases). It does no drawing and needs no
hardware layer; the app asks it for the text being composed, the range in
focus and the candidate list.

- The text being composed is not part of the document. As with ghost text,
  the app inserts it into the buffer for the length of a draw (underlined,
  the phrase in focus inverse, the cursor after it) and takes it out again.
  Accepting it is one insert and one undo step.
- The candidate list is one row below the cursor line (above it on the last
  row), as many candidates as fit, nine at most. Because the row depends on
  the screen width, the app, not the input method, maps the digits and
  PgUp/PgDn to candidates.
- While idle, only lower-case letters and the signs that have a Japanese
  form start a composition. Space, digits, capitals and other signs go to
  the document as typed, so Markdown can be written with the mode on,
  except for `-`, `[`, `]`, `.`, `,`, `/`, `~`, `!` and `?`.
- While composing or converting, keys the input method does not use are
  swallowed. Ctrl and Alt chords, and closing the window, accept the text
  first and are then handled as usual.
- The same input method serves the note, the new-note field and the quick
  switcher. Questions (Y/N) and the file browser's own keys bypass it.
- No completion is requested while a composition is open.

### Dictionary

The data is the open-source dictionary of Mozc: 1.29 million entries
(reading, word, cost, and a left and a right part-of-speech id), and a
table with the cost of each pair of ids (2,672 × 2,672). Its licences (BSD
3-clause, with the IPAdic notices) allow use and redistribution with the
notices attached. The sources are downloaded by `tools/fetch_mozc.py` from
a fixed commit and checked by SHA-256; they are not in the repository.

`tools/mkdict.py` turns them into one file, 31 MB, laid out so that it can
stay on an SD card or in flash and be read a little at a time:

- Entries are sorted by reading and packed into blocks of about 4 KB.
  Readings are stored as the difference from the one before; a word that is
  its own reading, or the reading in katakana, is stored as a flag. An
  index of each block's first reading is loaded into memory (140 KB).
- The cost table is one byte per pair (the cost divided by 60), stored so
  that one row holds the cost of following every possible earlier word.
  Rows are read as needed.
- One flag byte per id says how a word joins its neighbours: particles,
  endings and closing signs attach to the word before, prefixes to the word
  after, a "suru" verb to its noun, a number to a number.

A lookup finds every word whose reading begins at one place in the kana:
for each longer beginning it searches the index, reads one block and stops
once no reading continues that way.

Blocks and rows that have been read are kept in memory, the least recently
used dropped first; the target says how many of each
(`e200_hal_dict_cache`), and the memory is taken in one allocation when the
dictionary is opened, so that on the ESP32-S3 all of it goes to PSRAM. The
simulator and the CoreS3-SE keep 384 blocks and 640 rows (3.2 MB);
`e200_dict_open` alone keeps 8 and 48. One conversion of a sentence reads
around 100 rows and 30 blocks, and later sentences share many of them, so
on an SD card the cache is what makes conversion fast (see the CoreS3-SE
measurements below). The file is read without a stream buffer, as every
read is a seek and a whole block or row.

The file stays open. When a read fails, as it does after an SD card is
taken out and put back (FatFs mounts the volume afresh and the old handle
is dead), the file is opened again by its path and used if its header is
byte for byte the same; the caches stay valid. While it cannot be opened,
lookups find nothing and joins cost nothing, so conversion gives kana, and
it is tried again at most about once a second, since looking for a missing
card can itself take seconds. A different dictionary put at the path is
never mixed in: the ids and the index in memory are the old one's, so it
is used from the next start.

### Conversion

- All words that fit anywhere in the reading are collected (at most 48 per
  reading and place, 6,000 in all), plus stand-ins so that any text can be
  converted: each character by itself at a high cost, and a run of letters
  and digits as one word.
- The cheapest sequence is found by working backwards from the end, adding
  each word's cost and the cost of each join. This is the usual
  lowest-cost-path method.
- The sequence is cut into phrases with the id flags above.
- The candidates for a phrase are: what shows now; earlier choices for that
  reading; each word that can begin the phrase followed by the cheapest way
  to finish it, ordered by cost with the neighbouring phrases taken into
  account; every dictionary word with exactly that reading; hiragana;
  katakana. At most 100.
- Changing a phrase's length converts again from that phrase on, with no
  word allowed across the new boundary. Earlier phrases keep their text.

On a PC a sentence converts in about 1 ms. The converter takes about
250 KB when created and nothing afterwards.

### Learning

When a conversion is accepted, each phrase whose candidate or length the
user chose is remembered: the phrase as a whole, and the words in it apart
from particles, endings and single kana. Phrases accepted as they came
teach nothing.

- A remembered entry takes part in later conversions as a word with 2,500
  taken off its cost, so the choice carries over to other sentences. Only
  the newest entry for a reading gets this.
- A phrase whose reading matches a remembered entry exactly shows that
  entry first, whatever the costs say.
- Kana accepted as katakana with F7 is remembered the same way.
- At most 1,000 entries are kept, oldest dropped first. They are saved as
  text (`reading`, `word`, ids, cost per line) when a note is saved and
  when the app closes, the way notes are saved (see Text buffer). The file
  records which dictionary its ids belong to; with another dictionary the
  entries are kept and their ids replaced by a plain noun's.

### Conversion by the language model

The device's conversion shows at once. When completion is set up, switched
on and the network is up, the same conversion is also sent to the
completion model, and its version of the whole sentence is offered next to
the device's own. It does not replace what is showing by itself: text that
changed under the user's eyes a second after Space could be accepted by an
Enter meant for the other.

- The request is made once, in the tick after Space starts a conversion in
  the note, through the completion client, so it shares the worker thread
  and the kept connection. It carries the kana and the last 1,000 bytes of
  the note before the cursor, which lets the model choose between words
  that sound alike. 400 tokens at most, reasoning effort as for completion.
  It is not made for the name fields, while completion is off,
  offline, or in the 30 seconds after a failure; a conversion that could
  not be asked about when it started is not asked about later.
- Candidate keys and phrase resizing send nothing more. Going back to the
  kana and converting the same kana again reuses the answer. A request
  whose kana changes, or whose text is settled or dropped, is cancelled.
- The model answers with one phrase per line, `written|reading`, taught by
  a system prompt and four worked examples. The answer is used only if the
  readings, joined, give back exactly the kana that was typed (katakana and
  full-width forms compared as hiragana and ASCII), so an offer always has
  the user's sounds. More than 24 phrases join the last one.
- The offer is drawn on the candidates' row, after `Tab`, while the list is
  closed and the offer differs from what is showing. Tab replaces the
  phrases with the model's (`e200_kkc_use_sentence`). Each phrase is then
  matched to words of the conversion's lattice where its text can be
  spelled with them, so it keeps its candidates (its own text first) and
  its part-of-speech ids, and can be resized as usual.
- A phrase that differs from what the converter had for the same stretch
  counts as chosen, so accepting it teaches the converter: the next offline
  conversion of that reading writes it the model's way.

Measured on the simulator with `openai/gpt-6-luna`: an answer arrives
1 to 1.5 seconds after Space. Of seven test sentences, six came back in
form and read well (including 貴社の記者が汽車で帰社した); one carried
stray characters in a reading and was rightly not offered.

### Known limits

- Quality is that of the dictionary and costs alone. Mozc's own rewriting
  steps (numbers, dates, symbols, emoticons) and its phrase-boundary rules
  are not reproduced; the boundary rules here are a short list.
- A changed phrase length is remembered only as a word. The same sentence
  may be cut the old way next time.
- Candidates vary the first word of a phrase and take the cheapest ending
  for it; they are not every possible combination.
- A composition holds 64 kana. The cursor cannot move inside the kana;
  Backspace deletes from the end.
- No half-width katakana and no full-width letters. No conversion of
  English words or of text already in the note (reconversion).
- Japanese line-breaking rules are still not applied by the editor.
- Lookup and cost-table reads have not been measured on an SD card. A
  30-kana sentence needs a few hundred block and row reads when nothing is
  cached.
- The Kana key mapping for a Japanese keyboard in the simulator is
  untested; Ctrl+Space is the tested switch.
- The model's sentence is offered whole. Its text for one phrase is not
  added to that phrase's candidate list when the two cut the sentence
  differently, and an answer with a wrong reading is dropped, not repaired.
- The model and its settings are those of completion; conversion cannot be
  switched off on its own.

## Terminal

Step 7 was built in the simulator ahead of the hardware milestone, like
step 6, because it needs no hardware: the emulator (`term.c`), the SSH
client (`ssh.c`) and the terminal app (`app_term.c`), reached from the
editor with Ctrl+F10.

## App host

The editor, the terminal and the launcher are apps on a small host
(`host.c`): each is a table of functions (key, draw, tick, wants-tick,
checkpoint, asking, reopen, and since step 19a open-file and shown) with
a name and an icon, and a pointer to its
state, and none knows the others. The host sends keys and drawing to the
app in front and ticks every app, so a session behind the editor keeps
running. It keeps the launcher key (Apps), the app keys (App1-App7, the
apps in the launcher's order, past any with `no_app_key`: Setup), Ctrl+F10 (the app used last, from a list it
keeps in the order used) and closing the window. An app's Leave (Esc or F9
on the terminal's connect screen) goes back to the app before it, or to
the one used last if that was closed since.

- **Open and closed apps,** as on the 200LX: every app starts open and
  stays open while another is in front. An app's Exit (the editor's F8
  after its question, or F6 in the launcher, which gives the app the Quit
  key) closes it and shows the launcher; opening it again calls its
  `reopen`: the editor drops the changes the user chose not to save and
  reads the note again at the same place, the terminal goes back to its
  connect screen. Without a launcher (the tests), Exit closes the program.
- **Closing the program asks every open app.** When the window is closed,
  the host gives the Quit key to each open app that has not agreed yet,
  first to last, bringing each to the front. An app with
  nothing to lose agrees at once; the editor asks about unsaved changes and
  the terminal, while a session is there, `End session?`. An answer of no
  stops the closing with that app in front, and the next close asks them
  all again. The host tells a question from an answer by the app's
  `asking` function, and keeps Ctrl+F10 from leaving an app that asks; the
  questions take F9 and F10 only without Ctrl, so that Ctrl+F10 is not
  read as an answer.
- **The app in front comes back** after a restart or deep standby: the
  host writes its name to a small file beside the session (`front.txt`,
  `e200_hal_front_file`) when another app comes to the front, but not while
  closing, and the main loop brings it back at start unless a note was
  asked for. The terminal comes back on its connect screen, since a session
  does not outlive a restart.
- Deep standby checkpoints every app that has something to keep (the
  editor's session). The main loop (`app_run.c`) and the simulator's
  screenshots drive the host; the editor's own tests still drive the
  editor alone.

## Calculator

Step 8, built 2026-11-26: the RPN calculator core and an app for it,
after the HP 200LX's Calculator (User's Guide, chapters 12 and 20). Step
9 adds HP Calc's other applications and the Solver; 9a, the math
functions in the core, was built 2026-11-28 ("Math functions" below).

### Decimal numbers

`dec.c` keeps a number as a 12-digit coefficient, an exponent from -99
to 99 (the power of ten of the first digit) and a sign. The 12 digits are
those of HP's financial calculators of the 200LX's time (the HP-17BII);
the range is the 200LX's own. Nothing is binary floating point, so
0.1 + 0.2 is 0.3; 1/3 × 3 is 0.999999999999 (1.00 in Fix 2), as on
HP's 12-digit calculators. Twelve digits is a decision, not a stopgap
(2026-11-29, after a study of decimal libraries):
[adr/ADR-Decimal-Math-Engine.md](adr/ADR-Decimal-Math-Engine.md) has
the reasons, [Decimal_Math_Specification.md](Decimal_Math_Specification.md)
what the numbers do, and [Decimal_Math_Roadmap.md](Decimal_Math_Roadmap.md)
the work left. Every operation forms at least 13 digits of the exact
result in 64-bit integers (addition with six guard digits, multiplication
in two halves of 12 digits, division by 18 steps of long division, the
square root digit by digit, two at a time) and rounds once, half away
from zero. That rounding needs only the digits dropped, never a sticky
bit, with one exception: a subtraction whose smaller operand lost digits
takes one unit off first. A result above the range is the largest number
of its sign (overflow), one below it zero (underflow); division by
zero and the root of a negative number give no result. Checked against
Python's `decimal` (12 digits, half up) on 200,000 random operations with
no difference, besides the cases in `test_calc`.

Formats are the 200LX's (chapter 20): Fixed with 0-11 places (two to
start), Scientific and Engineering with the places after the first digit,
and All. Fixed follows HP Calc's rule with our precision in place of its
16 digits: no more than 12 digits, so a long whole part takes places away
(`123,456,789,012.`, the point kept as with no places) and one of more
than 12 digits is Scientific with the places asked for (`1.00e12`); a
number that is not zero but would show as zero gets the places its first
digit needs (`0.001`, `-0.004` in Fix 2), or Scientific past 11 places
(`1.00e-20`). Commas group the thousands in Fixed and All and in the
number being typed. Exponents are written `1.325e4`, as the 200LX shows
them.

#### HP Calc compared

Checked 2026-11-26 against HP Calc of the HP 200LX Connectivity Pack
(the 200LX's own applications for DOS) in DOSBox. It computes in 16-digit
decimal, rounding ties half to even (found 2026-11-29; until then this
section said binary doubles, which its results do not fit): in All,
1/3 × 3 is 9.999999999999999e-1 (Eng 5 rounds that to 1.00000e0),
0.1 + 0.2 − 0.3 is 0, and the calculator forensics test gives
9.000000000029361, the value published for the 200LX. We keep 12 digits
and ties away from zero on purpose (the decision record above), so its
results differ from ours from the 13th digit on. Its exponents end at ±99, typed with two
digits; a larger result is 9.999999999999999e99 with an Information
Message box saying `Overflow` (any key closes it and acts), a smaller one
is zero without a message, and division by zero and the root of a
negative number bring up an Error Message box (`Can't divide by 0`,
`Can't take square root of a negative number`; 1/0 says the former) with
OK, which only Enter, Esc or F10 closes and which leaves the stack as it
was. Fixed shows 1e15 in Fix 2 as `1,000,000,000,000,000.` and 1e16 as
`1.00e16`; 0.0012345 as `0.001`; Fix 0 keeps the point (`5.`). A STO to a
register not on its screen shows `Reg9 = -4` on the calc line. The
layout (registers, then `Stack:` with T, Z, Y, the rule with `RPN` and
`STO`, X at the bottom, all right-aligned), the letter keys and the stack
lift are as here. We took the range, the formats, the boxes and the
register note from it, and kept the 12 decimal digits.

`tools/hpcalc_compare.py` (step 9k, 2026-11-28) types the same key
scripts into HP Calc in DOSBox and into Calc's applications
(`build/calc_oracle`, a fresh calculator a script), reads HP Calc's calc
line in Scientific 11 from the window (its large font matched against
glyphs learned from known numbers), and compares X to 10 digits. Its
cases cover arithmetic, the Math pages, Business%, TVM, Date Arithmetic,
Cash Flows, List Stat with forecasts, Conversions and the Solver (direct,
searched, IF, SIGMA, the TVM and series functions, DDAYS and FLOW over
the cash flow list): 75 cases, all agreeing to 10 digits, in about 15
minutes. The first run found one real difference: HP Calc's
365/YR counts February 29th as March 1st (from the 28th to the 29th is a
day, from the 29th to March 1st none), where ours had left the 29th out
of the count; ours now does as HP Calc. Typed decimals such as
1.00000000001 are read exactly by HP Calc too (1.00000000001 − 1 and its
logarithm agree), as a decimal calculator reads them, and the
differences of 16 digits against 12 show only past the 10th digit (the
Guide's leasing payment: 64.4541534499 there, 64.4541534501 here). The script needs HP Calc's own keys where they differ: its dates
are D.MMYYYY (the Setup's format in the Connectivity Pack), its lists
CASH and STAT. HP Calc is slow to open an application (it reads the
catalog or the list) and to redraw, and drops keys typed meanwhile, so
the script waits after those keys.

### Stack and registers

`calc.c` is the engine, without a screen: X, Y, Z, T, Last X, ten
registers, the number being typed, and the stack-lift flag of HP's RPN
calculators. Typing or recalling a number pushes the stack unless the
last operation was Enter or Clear X; Enter pushes and turns that off; a
two-number operation drops Y into the result and keeps T; Percent keeps
Y. An operation that fails ends the typing and changes nothing else.
Typing is limited to 12 digits and a 2-digit exponent; the exponent's
sign is changed with CHS while it is typed, as on HP calculators. STO
with `+ - * /` does arithmetic in a register (the 200LX's page 12-10).

### Math functions

Step 9a, built 2026-11-28: HP Calc's Math functions and y^x in the core,
without keys yet (9b puts them in the app). `decmath.c` has y^x, ln, e^x,
log, 10^x, ln(1+x) and e^x - 1; sin, cos, tan and their inverses in
degrees, radians or grads; π; to degrees and radians; H.MMSS to hours and
back; rectangular to polar and back; the whole part and the fraction; n!,
combinations and permutations. `calc.c` gives the ones that work on the
stack as operations (Y^X takes two numbers as + does; π and RAND bring a
number as RCL does; the rest work on X, with Last X the old X), keeps the
angle mode (degrees to start, as the 200LX) and RAND's state, and saves
both in `calc.txt`. RND rounds X to what the format shows. RAND is
SplitMix64, 12 digits in [0, 1); a seed from X starts it anew, and 0 the
numbers the calculator starts with (HP's own generator is not known).

Each function works in an 18-digit decimal with an exponent that cannot
overflow, in 64-bit integers only (the ESP32-S3's compiler has no 128-bit
type), and rounds once to 12 digits. The ways in are in `decmath.c`'s
first comment: logarithms by the atanh series after taking out powers of
10 and 2 (nothing near 1, so a result near 0 keeps its digits), e^x after
taking out multiples of ln 10 and ln 2 split so that the products are
exact, trigonometry in quarter turns with g and 1 - g both kept whole so
that the series is only summed below π/4. Degrees and grads are reduced
exactly in decimal, so sin 180° and cos 90° are 0 and tan 90° has no
result. Radians are reduced by 2/π to 210 digits (Payne and Hanek's way),
enough for any argument up to 10^99: sin(10^22) is -0.852200849767.

Checked with `tools/dec_check.py` against mpmath (60 digits, 260 for
large radians) on 20,000 random arguments a function, 32 functions and
angle modes: every result within one unit of the 12th digit, all but 7 of
634,488 correctly rounded (those 7 lie within about 10^-4 of a unit
from half a unit), and the errors exactly where due. `tests/dec_oracle.c`
(built as `dec_oracle`) runs the functions for it.

Errors take HP Calc's words, checked in DOSBox 2026-11-28 (an Error
Message box each, the stack unchanged): `Can't take logarithm of 0`,
`Can't take logarithm of negative number`, `Can't raise 0 to 0 power`,
`Can't raise 0 to a negative power`, `Can't raise negative number to a
noninteger power`, `Can't take factorial of negative number or
noninteger`, and `Invalid Input` for tan 90° and an inverse sine or
cosine beyond 1. The words are in `e200_dec_message`, so the app shows
whichever comes. Overflow differs: HP Calc's Math functions give the
largest number without the Overflow box its arithmetic shows (e^231, 70!);
here every overflow shows it, as for arithmetic. Underflow is zero, without
a message, in both.

`CONFIG_ESP200_CALC_BENCH` times a set of the slow cases on the board at
start-up (`calc_bench.c`), and `tools/calc_bench.py` checks that the
board's digits are the desktop's. On the CoreS3-SE (2026-11-28) all 34
cases gave the desktop's digits; the slowest is C(400,200) at 3.5 ms, and
every other case is under 1 ms (sin 1 0.72 ms, y^x 0.78 ms, 69! 0.72 ms).

### The applications

Step 9b, built 2026-11-28 after HP Calc's Math application was tried in
DOSBox the same day. HP Calc is one program with ten applications, chosen
from its Applications menu, each with a Ctrl shortcut (TVM Ctrl+T, Cash
Flows Ctrl+F, Business% Ctrl+B, Solver Ctrl+S, List Stat Ctrl+L,
Conversions Ctrl+O, Math Ctrl+M, Custom Ctrl+U, Date Calcs Ctrl+D,
Arithmetic Ctrl+A). Each keeps the stack, the calc line and the letter
keys and has its own upper screen and F2-F10. Here the menu lists all ten;
those built can be chosen (Arithmetic and Math since 9b, Business%, TVM and
Date Calcs since 9c, the Solver since 9d, Cash Flows and List Stat since
9e, Conversions since 9f, Custom since 9h): all ten. The status row names the one in front ("Calculator: Math
Functions", HP Calc's title-row words), and `calc.txt` keeps it.

Math has four pages of keys, F10 More going round them, and remembers the
page across a switch to Arithmetic and back, as HP Calc does: RND IP FP
ABS LN E^X LOG 10^X; PI SIN COS TAN ASIN ACOS ATAN; →DEG →RAD →HR →HMS
XCOORD YCOORD RADIUS ANGLE; X Y Cx,y Px,y N! Seed RAN#. The named values of
the third and fourth pages show above the stack, with the calc line saying
`RADIUS = 5.00` after their key until the next. How their keys work, seen
in DOSBox (`e200_calc_var_key`): XCOORD to ANGLE store X when it was just
typed or worked out by an operation, and otherwise work out their pair
from the other pair (RADIUS works out ANGLE with it), bringing the value
into X as RCL does; X and Y only store; Cx,y and Px,y only work out. A
store leaves the stack as it is, and either way the next such key works
out. `^` is y^x in every application. RAD or GRAD shows on the rule after
RPN in Math when the angle mode is not degrees; HP Calc shows it in Math
and not in Arithmetic, and so does this.

Options, Calculator Modes is HP Calc's dialog: Angle Mode (Degrees,
Radians, Grads), Show Stack, Show Registers. Its Operation Mode is a line
of text (RPN), as there is no algebraic mode. With Show Stack off,
Arithmetic shows the ten registers in the stack's place, as HP Calc does;
on a screen too narrow for both (the CoreS3-SE's), that is the way to see
them. Until 9d F5 was a switch for it; it opens the Solver now.

Arithmetic's key bar in HP Calc is F2 TVM, F3 CFlows, F4 Bus%, F5 Solver,
F6 %, then the M-register keys. F6 is % here, F2 and F4 open TVM and
Business% since 9c, F5 the Solver since 9d, F3 Cash Flows since 9e, so all
are HP Calc's. Step 8's F2 Format with its letters
went with 9c; Number Format is in the Options menu, as in HP Calc.

### Business%, TVM and dates

Step 9c, built 2026-11-28 after the three were tried in DOSBox and read in
the User's Guide (chapters 13, 14 and 18). Each is a screen of values
with a key apiece, kept on the rule of Math's values: a fresh X (just typed
or worked out by an operation) is stored, the key alone works the value
out from the others and brings it into X. The engine is `calcapps.c`; the
arithmetic of money and dates is in `decmath.c` at 18 digits.

- **Business%** (two pages): OLD, NEW, %CHG; TOTAL, PART, %TOTAL; COST,
  PRICE, MARKUP, MARGIN. MARKUP (a percent of cost) and MARGIN (of price)
  are one ratio, as HP Calc keeps them: storing either sets the other.
- **TVM**: N, I%YR, PV, PMT, FV, P/YR (a whole number from 1 to 999, else
  `Invalid P/YR`) and Begin/End, in two cases (Right and Left), with HP's
  equation and signs (dec.h, "Money"). N, PV, PMT and FV are closed forms
  through ln(1 + i) and e^x - 1, so small rates and periods keep their
  digits; I%YR is searched for by secant steps from the rate held (the
  root HP's calculators find when there are two), then on a grid of rates
  from -99% to 10,000% a period with false position; `No solution` when
  none balances. Shift+N stores X years. Clear, Data clears the case.
- **Amortization** (F2): GO amortizes a group (P/YR payments, or X typed;
  Shift+GO X groups) with PMT and each payment's interest rounded to what
  the format shows, as the 200LX does; BAL starts as PV so rounded. The
  screen shows the group, its payments, INT, PRIN, BAL and ACCUM. I%YR' and
  PMT' change the rate and payment; PMT' alone pays off BAL over the
  periods left (N - payments done). Adjust (F3) has N', I%YR', BAL, PMT',
  FV' as a TVM problem of their own. HP Calc keeps a number typed before
  Shift+GO fresh (seen in DOSBox: PMT' then stored it); here GO uses it
  up, as the Guide's own example needs (24 GO, then PMT' works it out).
  The 1-2-3 key is out, as there is no 1-2-3.
- **Interest Rate Conversion** (F3): P/YR, I%YR, EFF%, I%PER, CONT,
  360/5, all from I%YR and P/YR through the continuous rate. Storing any
  sets I%YR; storing P/YR here keeps the effective rate (in one step at
  18 digits).
- **Date Arithmetic**: DATE1, DATE2, DDAYS, 360/YR (30-day months: a 31st
  is the 30th, and so is a closing 31st after an opening 30th or 31st, as
  HP's), 365/YR (every year 365 days, February 29th counted as March
  1st: from the 28th to the 29th is a day, from the 29th to March 1st
  none, as HP Calc counts in DOSBox), TODAY. Dates run from 1582-10-15 to
  9999-12-31 (`Invalid date` otherwise). HP Calc takes its date format
  from the 200LX's Setup, and so does this one from Setup's
  (`E200_DATE_FORMAT`, "Date and time formats"): YYYY.MMDD with the
  year first (the default), DD.MMYYYY with the day first, MM.DDYYYY with
  the month first. The calc line names the day in the date format
  (`DATE1 = Thu 1996-07-04`), and X shows with four places for YYYY.MMDD,
  six for the others, as HP Calc does. The dates start at today's.

The screens follow HP Calc's: its long labels with dotted leaders and the
short names where 26 cells are spare, the short names alone on the
CoreS3-SE; the titles (`Time Value of Money - case 1`) shortened to fit
beside the format there (`TVM - case 1`).

Checked with `tools/dec_check.py` on 20,000 cases each: N, PV, PMT, FV,
the rate conversions and all date sums exact or within one unit; I%YR
within one unit but for 8 cases with two roots almost touching, where 12
digits of input decide whether there is a root at all (4 gave `No
solution`, 4 were off by up to 22 units). The Guide's examples (car loan,
balloon mortgage, savings, lease, discounted mortgage yield, APR with fees,
Canadian mortgage, amortization of a mortgage, ARM and GPM, interest rate
conversions, dates) give its answers; the tests have most of them.

### The Solver

Step 9d, built 2026-11-28 after HP Calc's Solver was tried in DOSBox the
same day and chapter 19 of the User's Guide read. The language and its
solving are `solve.c` (solve.h), the catalog and the values `solver.c`
(solver.h), the three screens `app_solve.c`.

**The language** is the 200LX's basic one (19-13 to 19-21): numbers,
variables of up to 15 characters (case kept, ASCII here), `+ - * / ^` and
parentheses with functions first, then `^` (left to right, its exponent may
carry a sign), then `* /`, then `+ -`; a sign binds looser than `^`
(`-X^2` is `-(X^2)`); no implied multiplication; one `=` or none (`= 0`);
comments between two `!`. The functions are those of HP Calc's Math, Trig,
Conv and Prob typing aids, all 9a's arithmetic, in any case; a name
followed by `(` is a function and without it a variable, as the Guide's
leasing example uses PMT, PV and N as variables. RND and TRN take places
0-15, digits -1 to -16 and 16 for the display's places, as on the 200LX.
The rest of the 200LX's language came with step 9j (below). An
equation is read into a tree of nodes; the reader's nesting and the tree's
depth are limited to 24 each for the editor's task of 16 KB, and a run of
`+ - * /` is evaluated in a loop so long sums cost no depth. On the
CoreS3-SE (2026-11-28) a level costs about 290 bytes while reading and
about 270 while evaluating (`eval_node` and `eval_fn`; each function's
arithmetic is in a leaf kept out of line, as it was 704 bytes a level when
inlined). Measured with the task's stack raised to 32 KB, the deepest
equations at the limits take at most 10.2 KB (start-up takes 9.1 KB), so
about 6 KB is left; at the earlier limits (40 and 32) an equation 38 deep
took more than the 16 KB and crashed the board.

**Solving.** When the unknown appears once, the operations around it are
undone from the top (`+ - * /`, powers either way, the functions with an
inverse: SQRT and SQ, EXP and LN, ALOG and LOG, EXPM1 and LNP1, INV, the
trigonometric pairs in the angle mode, DEG and RAD, HR and HMS); if the
result does not make Left equal Right to the digit, the search starts
from it. Otherwise the search (`e200_solve_run`, a step at a time) starts
from two guesses: secant steps, no step more than 64 times the last, a
level stretch stepped along four times wider each time; when a step makes
|Left - Right| worse, the lowest point of the parabola through the last
three; once the sign changes, secant steps inside the bracket with halving
when three of them have not halved it, until its ends are neighbouring
12-digit numbers. The outcomes are the 200LX's four (19-11): an answer
(Left = Right, a sign change between neighbours, or secant steps that
have come to rest); an answer with Left and Right shown (a lowest point
that is not 0, or solving again that changed nothing beyond the 12th
digit, as the Guide's "additional information"); `Try again. Bad guesses`
when there is no value at either guess nor between them; `Solution not
found` when the guesses run off past 10^98 or 800 evaluations pass. What
HP Calc gave in DOSBox: `X^2+1=0` from 0 `Solution not found`, where this
gives the lowest point with Left 0 and Right 1; `X*X-2*X+2=0` from 2.2 the
lowest point at 1 with Left and Right, as here; `INT(X)-1.5=0` 2, then
Left and Right on solving again, as here; `1/(X-2)=0` `Solution not found`,
and `LN(X)+X=5` from -1 and -2 `Try again. Bad guesses`, as here.

**The catalog** (`calc/equations.txt` in the vault) is one row a line,
`name | equation`, an equation alone, `name |`, or blank; the Guide's
`{name|equation}` for files made on a PC (19-35) is read too. Blank rows at
the end are dropped; a 16th character of a name and a line past 2,279
characters are cut. It is written whole through `safefile.h` after each
change, its folder made if need be, and read again when the Solver comes
to the front if its time or size changed (Notes may have edited it).
HP Calc's File menu for other lists (Open, New, Copy, Merge) is not built.

**The values** are shared by name between the equations, as on the 200LX,
in one list of up to 1,024, kept in `calc.txt` as `sv NAME value` lines
(`e200_calc.solver` points at the list, so that `calc.c` keeps them).
Opening an equation in Solve Calc gives each of its variables a place in
the list, 0 when new. Delete (Variables or Both) forgets the row's names
from the list, shared ones too, as HP Calc warns.

**Keys.** A variable's key follows the rule of the other applications: a
fresh X is stored, the key alone solves. A store that follows a store into
the same variable makes the two values the two guesses (19-12: one guess
is a number stored and the key again, two are both stored and the key
again); otherwise the variable's value is the first guess and the second
is 1.001 times it (0.001 from 0). The search runs for 40 evaluations at
once and then 40 a tick, with `wants_tick` true; the screen shows its
two last points with the sign of Left - Right and `Solving` on the calc
line, as HP Calc's. Any key stops it (`Interrupted`), the best point into
the variable and X, and does nothing more; the key again goes on from
the last two points. Up and Down highlight a variable, storing a number
being typed into the one left, and Space solves for it: the Guide's
point-and-shoot (19-4).

**Screens** after HP Calc's: the catalog with a name field (16 cells, 10 on
40 columns) and the equation field, the highlight in one of them and the
catalog's own empty row at the end; typing starts a name or an equation
(on a row with an equation, a new one goes in before it); F2 Insert, F3
Delete (a name, a blank row, or HP Calc's Delete Equation box: Equation,
Variables, Both, Both first), F4 Find (with Case Sensitive, Prev and Next),
F6 Edit, F9 Calc and Enter, F10 Plot (below). Calc on an equation
that breaks the rules says `Invalid equation` in a Warning Message box and
opens the editor with the cursor at the fault. The editor wraps the
equation over the screen; F2-F5 open the typing aids, the 200LX's pages
less the functions not built (Fin and Other wait for S1-S3), each putting
in `NAME(,)` with the cursor after the parenthesis and the page kept; F8
NUM→ puts in X in full; F9 Cancel; F10 OK; Esc asks HP Calc's Save
changes? (Yes, No, Cancel) when the text changed. Solve Calc has the
equation on top (`Carpet: PPSY*L*W/9=COST`), the variables of the page on
the right (eight and F10 More when there are more than nine, as HP Calc),
the rule and the calc line; Esc goes back to the catalog.

**The whole language** (step 9j, built 2026-11-28 with all four optional
parts, the owner's choice on open question 20):

- **S1.** Comparisons `< <= > >= = <>` after arithmetic, then NOT, then
  AND, then OR and XOR (19-22), each giving 1 or 0, any number but 0
  true; IF(cond, then, else). `=` compares inside parentheses and
  function arguments and is the equation's own outside them, which is
  how `IF(A=0,...)=X` reads. IF works out only the branch taken, AND and
  OR their right side only when it decides, so `IF(X>0, LN(X), 0)` has a
  value at 0. An IF makes the equation jump; the search's bracket copes,
  and solving again shows Left and Right at a jump, as for INT.
- **S2.** S(var) is true while solving for var (the search, the direct
  solution and the graph, where XVAR counts as solved for), so that
  `IF(S(WPAY), WPAY-WAGE*HRS, SLPAY-SALRY-.05*SALES)` gives two equations
  one set of keys (19-23). G(var) is var itself. L(var, x) stores x in
  var as it goes and gives x; what L stored at the answer is kept as the
  variable's value. SIGMA(counter, from, to, step, x) sums x with the
  counter set from `from` by `step` (worked out as from + k step, so steps
  do not drift) while it has not passed `to`, at most 10,000 terms; its
  counter is a variable of the equation with no key and no kept value
  (as in DOSBox). Whether a variable set only by L gets a key was not
  settled in DOSBox; it gets one here, as on the HP-17B. An equation with
  L or SIGMA is never solved directly, as they change values as they go.
- **S3.** N, I%YR, PV, PMT and FV as functions of the other four, P/YR
  and the mode (1 Begin, 0 End), through TVM's own arithmetic and
  separate from TVM's values (19-24); SPFV, SPPV, USFV and USPV through
  ln(1 + i) so that a small rate keeps its digits; DATE and DDAYS through
  Date Arithmetic's (dates YYYY.MMDD as there, the 200LX taking them in
  its Setup's format; cal 1 actual, 2 365-day, 3 360-day); CDATE and
  CTIME (H.MMSS) from the time the app gives with each solve, so that the
  answer moves with the clock.
- **S4.** FLOW(list, n) (the initial flow is 0), #T(list, n) (its count,
  1 unless given), SIZEC(list) (the last flow's number), ITEM(list, row,
  col) (rows from 1, column 1 or 2, 1 when left out) and SIZES(list),
  the list by the name of its file beside the equations (`cashflow`,
  `stat`; a name in capitals finds the file in small letters). The
  Guide's table gives #T a third argument (19-20), and HP Calc in DOSBox
  refused both forms there; #T here takes two, as the HP-17B's, and a
  third is read and not used. The lists an equation names are read once
  each time it is solved (`read_lists`), not on every step; a row or a
  list missing has no value (`Insufficient data`).

The editor's typing aids have all their pages: Math's third with SIGMA,
Conv's second (CTIME, CDATE, DATE, DDAYS), Fin (the TVM functions and
the four series), and Other, whose first page holds the lists' functions
where the 200LX has 1-2-3's, and whose second is HP Calc's IF, OR, XOR,
AND, NOT, S, L, G (the words go in with spaces, NOT before a space). The
Guide's examples give its answers in the tests: the bonus and other IF
equations, S's pay equation (400 and 1,100), SIGMA's 63, the leasing
payment of $64.45, the simple interest of $1,316.52, the discounted
note's 96.28 and 9.04%.

**On the CoreS3-SE** (step 9k, 2026-11-28, the Tab5 Keyboard on Port A):
the Guide's examples above were typed in over the console and gave its
answers, the same screens as the simulator's. The device build logs
`[e200-solve]` per solve and `[e200-plot]` per curve (`E200_CALC_TRACE`).
Each solve of the examples took 0-7 ms (direct, or 2-8 evaluations of a
search); the NPV of the cash flows through SIGMA, FLOW and SIZEC searched
in 20 evaluations and 149 ms, and its RATE matched Cash Flows' IRR%/YR
to the shown digits (11.92624988); a 113-point plot took 12-22 ms and
Solve on the graph 1 ms. With the graph open, internal RAM had 116 KB
free (79 KB at the lowest). An equation 38 levels deep crashed the board
on its first solve, which led to the limits of 24 and the smaller frames
above.

### Plotting

Step 9i, built 2026-11-28 after HP Calc's Function Plotting was tried in
DOSBox the same day and 19-36 to 19-46 of the Guide read. The arithmetic
is `plot.c` (plot.h), on the 12-digit numbers; the conditions are a value
screen of `app_calc.c`; the graph is `app_plot.c`.

**What is plotted** follows the Guide's table (19-42) and DOSBox: when the
left side is a variable alone (`Y=X^2+1`), the right side; otherwise the
left less the right. RES + 1 points from XMIN to XMAX (the last exactly
XMAX) are joined by lines; a point with no value breaks the line.

**The conditions** (F10 in the catalog): the equation on top, then XMIN,
XMAX, YMIN, YMAX, XVAR and RES with HP Calc's long labels (X-minimum ...
Plot-variable, Resolution). F3 Auto, F4 Draw, F5-F8 the bounds, F9 XVAR
going round the equation's variables (the first other than a lone left
one to start), F10 RES (a whole number from 1 to 999, else `Invalid
Input`); a fresh X is stored, as with the other applications' values.
Clear, Data sets the 200LX's first conditions: -5 to 5, -3 to 3, RES 112.
They are kept in `calc.txt` (`plot_xmin` ... `plot_xvar`), one set for all
equations as on the 200LX.

**Auto** takes the least and greatest of the points' values with a
twentieth of their spread to spare at each end: Y=X^2+1 on -5 to 5 gives
-0.25 and 27.25 as in DOSBox, and the Guide's x^2+10x=75 gives -105 and
5 (19-40).

**The graph** fills the content area: the Y labels' width at the left, a
frame on the left and at the foot, ticks at steps of 1, 2 or 5 times a
power of ten (about five, eight across on a wide screen) with labels where
they fit (one a text row up the side, apart across the foot), dotted lines
at X = 0 and Y = 0, the curve, and the cursor as + (a tick on the curve
while tracing) and Z-Box's mark as x, drawn by inverting pixels. The
points' pixels are worked out once for each set of conditions and size
(two numbers a point, in PSRAM on the board), and each segment is cut to the area
before it is drawn, so a curve far off the graph costs nothing. The
cursor holds values, not pixels: it starts in the middle, an arrow moves
it a 28th of the width (as HP Calc's, measured in DOSBox) or a 20th of the
height, Shift and an arrow a pixel, and Solve leaves it on the root
exactly (HP Calc leaves it on the nearest pixel). Ctrl and an arrow move
the graph by a quarter. Z-In and Z-Out scale by 5 about the cursor,
Center puts the graph about it; with Shift each changes only the width
and scales Y to the curve, as does the second Z-Box with Shift. (X,Y) goes
round HP Calc's three modes: plain, COORD and TRACE (Left and Right
follow the curve). The coordinates, and `ROOT X= Y=` after Solve, are a
line over the graph rather than in the title row, as 640 × 200 shows no
title. Solve searches with 9d's search for a root of what is plotted (the
lone left variable at 0), from the cursor's X or between the mark's and
the cursor's, at once (800 evaluations at most); `EXTREMUM` for a lowest
point, and the 200LX's boxes when there is no answer. X Enter or Enter
brings the cursor's X to the calc line as RCL does, Y Enter its Y, so X
Enter then Y Enter leaves X in Y and Y in X (19-46). Esc goes back to the
conditions.

Cash Flows' and List Stat's plots (9e) are this graph and these
conditions too, one set of conditions for all three as on the 200LX: the
graph's function is a callback (`e200_plot_fn`), and Solve searches with
`e200_solve_start_fn` for a zero of whatever is drawn.

### Cash Flows and List Stat

Step 9e, built 2026-11-28 after both were tried in DOSBox and chapters 15
and 17 of the Guide read. The arithmetic is `decmath.c` (cash flows, at 18
digits) and `stats.c`; the lists `lists.c`; the screens `app_lists.c`,
with Stats, Forecast and Sums as value screens of `app_calc.c`.

**The lists** are rows of one or two numbers, either of which may be
blank while it is typed in, kept as files in the vault:
`calc/cashflow.txt` (a flow and its count a line) and `calc/stat.txt` (X,
or X and Y, a line; "- Y" for a blank X; `#` starts a comment), written
whole after each change and read again when the application comes to the
front if they changed. HP Calc's .CFL and .STA files and its File menu
for other lists are not built. A list shows a row a line with HP Calc's
labels (`Init Flow:`, `Flow#  1)`, `Item  1)`), the highlighted cell, and
an empty row at the end. A number typed and Enter stores it in the cell
and moves on (down; across, then down, with two columns), and so does an
arrow while a number is typed; Enter here does not push the stack. A
flow's count is 1 unless another is stored, and must be a whole number
from 1 (`Invalid Input`).

**Cash Flows** (Ctrl+F; F3 in Arithmetic): F2 Insert, F3 Delete, F4
IRR%/YR, F5 NPV, F6 NUS, F7 NFV, F8 I%YR, F9 P/YR, F10 Plot, as HP Calc's.
P/YR and I%YR are shown in a framed box at the left where the screen is
wide, else on a line on top, and follow the rule of stored values. NPV
sums each group of k equal flows after t periods as CF (1 + i)^-t a(k),
with TVM's (1 + i)^-k and a(k) through ln(1 + i); NUS is NPV over a(N),
NFV NPV times (1 + i)^N, N the periods in all. IRR shares I%YR's search
in TVM (the rate search took a function of the rate for it), from 1% a
period; `No solution` when NPV never reaches 0. IRR does not change
I%YR, as in DOSBox. Clear, Data asks HP Calc's `Delete cash flow list?`
and sets P/YR to 12 (15-7). The plot is NPV against I%YR (the conditions'
XVAR row says I%YR and has no key), and Solve on it finds the IRR.

**List Stat** (Ctrl+L): the list with F2 Insert, F3 Delete, F4 1-Var or
2-Var, F5 SwapVar, F6 Sort (by the highlighted column, pairs kept, blanks
last), F7 SUM, F8 Frcast (two columns), F9 Stats, and a framed Sum row at
the foot. The title says the column (`Statistics: Edit X`) and the rule
`1-Var` or `2-Var`. Stats shows MEAN, STDEV, MIN, MEDIAN, MAX of the
highlighted column and, with two columns, W.MEAN and G.STDEV (X weighted
by Y); F9 switches Sample and Popul (on the rule), F10 or Esc goes back.
Deviations are taken about the mean in two passes. Forecast fits the four
models (Linear, Log, Exp, Power, chosen in HP Calc's Select Forecast
Model box) from the sums, as the 200LX keeps them, which is exact for
whole numbers where centring on a mean like 3.333 would round; CORR,
SLOPE and INTRCPT are of the straightened data (INTRCPT is B for Exp and
Power), XVALUE and YVALUE store a fresh X or work themselves out from the
other through the curve. Sums shows the five sums. List Stat's plot draws
each pair as a small diamond and the curve, and its Auto fits both ranges
to the data with a twentieth to spare (0.8 to 5.2 and 821.5 to 2,988.5 for
the Guide's pet store, as in DOSBox). Too few numbers say `Insufficient
data`, HP Calc's words.

The values of the Guide's examples come out: 11.93, 4,774.63, 1,275.66,
7,865.95, 2,762.43, 11.30, 6,728.63, 9.72, 182.30 for cash flows; 435.83,
211.37, 0.90, 425.88, 376.25, 3,357.38 and the sums for statistics; and
HP Calc's at P/YR 12 and for weighted data.

### Conversions

Step 9f, built 2026-11-28 after HP Calc's Conversions were tried in
DOSBox the same day (every page of units, the currency Edit screen and
its Name box) and chapter 16 of the Guide read. The units and currencies
are `conv.c` (conv.h); the screens are value screens of `app_calc.c`,
their rows and keys made at run time from the unit tables (`conv_rows`,
`conv_fkey`).

Ctrl+O, or Conversions in the menu, opens HP Calc's Select Conversion box
(a choice of six, the first letter going to one); Esc on a conversion
screen opens it again, and Cancel leaves the screen as it was. The units
are the 200LX's, with its long labels and key names: length (miles to
millimeters, then nautical and US survey miles, chains, rods, US survey
feet and fathoms), area (square miles to square centimeters with
hectares, then acres, square US survey feet and miles, square rods and
chains), volume (US gallons, quarts, pints, liters and cubic yards, feet,
inches and meters, then cups, fluid ounces, tablespoons, teaspoons,
milliliters, imperial gallons, bushels and pecks), mass (pounds, ounces,
troy ounces, kilograms, grams, milligrams, short tons, short
hundredweight and metric tons, nine keys and no More) and temperature
(°F, °C, °R, K). Each unit is an exact fraction of the SI unit, its
numerator and denominator whole numbers; the international foot, pound,
acre and nautical mile, the US survey foot (1200/3937 m) for the survey
units with chains and rods of it, US liquid gallons, the US bushel of
2150.42 cubic inches. A conversion cancels the fractions, then multiplies
and divides at 18 digits and rounds once (`e200_dec_ratio`); a
temperature is one step of (v + offset) × scale too (`e200_dec_affine`).
`tools/dec_check.py conv` compares them with exact fractions: 20,000 of
20,000 correctly rounded (before the fractions were cancelled, ties such
as hundredweight to tons, exactly 1/20, rounded the wrong way; before the
one step, temperatures lost digits through kelvins).

Each kind keeps the number last converted and the unit it was in, so
the unit typed always shows the number typed, and the others are worked
out from it; a unit's key converts X, just typed or not, as HP Calc does.
RCL and a unit's key brings that unit's value into X. Clear, Data sets the
kind's value to 0.

Currency has HP Calc's 21 places, three pages of seven: its sixteen
currencies with the rates of its manual (Dollar 1, Yen 123 ... Rupee
28.7) and five empty ("....."). The values start as one Dollar, so the
screen shows the rates. A rate is what one of the first currency buys; a
currency's value is the amount times its rate over the rate of the
currency typed, rounded once (`e200_dec_muldiv`); a rate of 0 leaves a
currency out, and its key says HP Calc's `Currency rate can't equal 0`.
F2 Edit shows `Update currency conversion rates.` and each currency's
Rate, with a highlight that Up and Down move (and the page with it); a
number and Enter sets the highlighted rate, an arrow while a number is
typed sets it and moves, a number and a currency's key sets that one's;
F2 Name opens HP Calc's Edit Currency Name box. On a screen too narrow
for the long labels the names stand in for "Rate". The names and rates
are kept in `calc.txt`.

**Rates from the net** (step 9g, built 2026-11-28): `fx.c` reads the
European Central Bank's daily reference rates (`eurofxref-daily.xml`, 1.5
KB, about 30 currencies against the euro with their day) and fetches it on
a worker thread with `net.h`: one HTTP/1.1 GET with `Connection: close`,
chunked replies put together, one redirect followed, 64 KB at most,
nothing in the request but a generic User-Agent. The URL is
`E200_FX_URL` (`off` for none). Each currency place has an ISO code (HP
Calc's sixteen are given theirs; the Edit Currency Name box has a Code
field besides HP's Name), a typed mark and the rate last fetched. The euro
area's former currencies are not in the ECB's file; they are worked out
from the euro by their irrevocable rates (a Mark is 1/1.95583 euro), so HP
Calc's Mark, Franc, Lira, Peseta, Escudo, Guilder and Belgian Franc follow
the euro. Applying a table converts each rate to the first currency's
(per euro of it over per euro of the first, rounded once); a rate typed on
the Edit screen keeps its value and shows `Rate*`, and Del there puts back
the fetched rate; a first currency the table lacks changes nothing.
Options, Update Currency Rates fetches; Currency fetches by itself from
the app's tick when it is in front, the device online and the rates more
than a day old, at most once in ten minutes, never otherwise. The status
row says `Fetching rates...`, then `Rates of 2026-11-27`; a failure is an
Information Message box (`Rates not updated: no connection`, `HTTP 404`,
`not rates`) and changes nothing. A line above the currencies says
where the rates are from (`ECB rates of 2026-11-27`, `Rates as typed`);
the day, the time of the fetch and each currency's code, mark and fetched
rate are kept in `calc.txt`. Checked against a stub server in the tests
and once against the ECB from the desktop (2026-11-28: its rates of
2026-11-27, USD 1.0957) and on the CoreS3-SE (2026-11-28, the same
rates; the handshake 2.6 s). The handshake with the ECB (ECDHE-ECDSA)
took 6.5 KB of the worker's stack, against text completion's 4.3 KB, so
the device build gives the worker 12 KB (`E200_FX_STACK`, only while a
fetch runs; 5.7 KB left). On 320×240 `Rates of 2026-11-27` does not fit
beside `Currency Conversions`: the title shortens to fit the message, and
a message that fits beside no title has the row alone.

### Custom and the Startup Application

Step 9h, built 2026-11-28 after both were tried in DOSBox the same day
and chapter 20 of the Guide read. Options has HP Calc's Startup
Application and Custom Application.

**Set Custom Keys** is HP Calc's box: a field for each of F1-F10 in two
columns, F1 Help to start and changeable too. Each holds one of HP
Calc's 42 choices, in its order as DOSBox stepped through them: none;
TVM, CFlows, Bus%, Solver, Stat, Currncy, Length, Area, Volume, Mass,
Temp, Math, Date, Arith; →M, RM, M+, M-; PI, SIN, COS, TAN, ASIN, ACOS,
ATAN, RND, IP, FP, ABS, LN, E^X, LOG, 10^X, →DEG, →RAD, →HR, →HMS, N!,
RAN#, SEED; Help. Tab and Shift+Tab move between the fields, Left and
Right between the columns, Up and Down go through the list, a letter or
digit goes to the next entry beginning with it (HP Calc's: the same
letter again goes on), F3 Clear empties a field, F10 or Enter keeps them
and starts Custom (as HP Calc's F10 does), Esc or F9 cancels. The box is
drawn by `app_calc.c` (`draw_pick`), with the fields outlined, as the
dialogs of `dialog.h` have no such list control. **Custom** (Ctrl+U) is
laid out as Arithmetic, the stack with the registers where Show
Registers puts them; its F1-F10 run their choices: an application opens
(a kind of conversion opens Conversions on it), an M register key or a
Math function works as on Arithmetic or Math.

**Set Startup Application** lists HP Calc's sixteen: Last Screen (the
start), TVM, Cash Flows, Business%, Solver, List Stat, Currency, Length,
Area, Volume, Mass, Temperature, Math, Custom, Date Calcs, Arithmetic,
with Up, Down, letters, Enter and Esc. The application chosen comes to
the front when the calculator's file is read at start and when Calc is
opened again after Quit (the host's `reopen`); Esc that nothing else
takes (TVM's main screen, Arithmetic, Math, the Solver's catalog, the
lists, Custom) goes back to it, as the Guide says (20-2), while Esc keeps
its own meaning where it has one (TVM's other screens back to TVM,
Conversions to the Select Conversion box, the Solver's screens to the
catalog). Custom's keys and the Startup Application are kept in
`calc.txt`.

### The app

`app_calc.c` puts it on the app host as "Calc", third in the launcher
(Fn+3). The 200LX's keys are kept where this keyboard has them: its
Calculator redefines the bottom row of letters (Z √x, X 1/x, C x⇄y,
V R↓, B LAST, N STO, M RCL, L +/-), and F7-F10 are its Arithmetic app's
M-register keys (→M, RM, M+, M-). The 200LX's Menu commands for the
format and for clearing were on F2 and F3 too, each asking for one more
key on the rule above the calc line; since 9e all of F2-F5 open HP Calc's
applications, clearing is in the Clear menu, and the registers' switch is
Calculator Modes'. Since step 18e the menu bar has them as
well ("Menus in the other apps"). Departures from the 200LX: RPN only
(its algebraic mode is out of scope), no ZOOM, and Ctrl+Q closes, as in
the editor (F8 is RM here).

The screen follows the 200LX's: the calc line at the bottom, a rule above
it with the annunciators (`RPN`, and the prompt while STO, RCL, the format
or Clear waits), the stack above the rule, all right-aligned. A STO to a
register the screen does not show puts `R7 = 42.00` on the calc line
until the next key. Errors and overflow come in the 200LX's boxes,
centred with a title bar and a shadow: an Error Message with OK (F10 in
the key bar), closed only by Enter, Esc or F10, and an Information
Message that any key closes before acting. The
registers go above the stack in two columns of five where 50 columns fit,
in one column where 15 rows do, and otherwise (40 × 15 on the CoreS3-SE)
F5 shows them in place of the stack.

The state is kept in a text file of its own (`e200_hal_calc_file`:
`/flash/calc.txt` on the device, beside the session in the simulator),
one `name value` line each with every digit, through `safefile.c`: after
a pause of 2 s, at deep standby (the host's checkpoint) and when the app
or the program closes.

Checked on the CoreS3-SE 2026-11-26 (bench UART build, through the
XIAO): the 200LX's example gives 298.12, STO, the registers' view (F5),
Sci 3 and division by zero (then on the status line) show as in the
simulator; after a reset the
calculator was in front again with its stack and registers, and a STO
made 0.3 s before deep standby (inside the 2 s pause) was there after
waking, so the checkpoint keeps it. The app adds 656 B of static internal
RAM; after the first flush the bench build had 104,895 B of internal heap
free (minimum 72,864, largest block 31,744).

## Filer

Step 19a: the file manager on the card, after the HP 200LX's Filer (User's
Guide, chapter 22) and the Connectivity Pack's, compared in DOSBox on
2026-11-27. One window can show a server over SSH (19d, below), with the
jobs working to and from it (19e).

- **A file system as a table** (`fs.h`): stat, list, mkdir, rmdir,
  remove, rename (which refuses an existing target), replace (a complete
  temporary file over the target, possibly existing), open, read, write,
  close (synced), set the time, and the room left. `fs_local.c` is the
  card through the C library and POSIX; replace does what `safefile.c`
  does, so that FAT, which will not rename onto a file, and a power cut
  leave the old file or the new one, and a listing puts a leftover
  `.e200old` back. The room left comes through a hook the main loop sets
  to `e200_hal_storage_free` (`statvfs` in the simulator,
  `esp_vfs_fat_info` on the device), so the core and its tests need no
  hardware layer for it. An SFTP table (19d) will be the second one, on
  the SSH client's file requests (step 19c, "SSH client").
- **Windows** (`filer.c`): a directory kept relative to the root (the
  storage root; the card on the device) and shown as `/notes`, never left
  above it: typed places are normalised and refused if they climb out.
  `..` first below the root, then directories, then files in the sort
  order (name, extension, date or size, descending if asked; directories
  always first); the filter (`*` and `?`, `;` between patterns, `*.*` as
  every file) picks files only. Names starting with a dot are hidden
  unless asked for; a safefile leftover is hidden and put right by the
  editor's listing, and a `.NAME.e200part` left by a copy that a cut
  stopped is removed. Entries and names are two growing blocks, so a big
  directory is one allocation (PSRAM on the device), up to 5,000 entries.
  Tags and the choice are kept by name across a new reading.
- **Jobs** (`fsjob.c`): Copy, Move and Delete never block the screen. A
  job first lists the sources a directory per slice and makes a plan
  (directories to make, files to copy or remove, directories to remove
  deepest first), then carries it out a block (32 KB) at a time; Filer
  works on it for 60 ms each tick in 32 KB slices, with its loop ticking
  every 20 ms while a job runs, so keys (Esc) are read about ten times a
  second, and draws the progress box at most every 200 ms. A file is
  copied to `.NAME.e200part` beside the target and put in place by
  replace only when complete, with the source's time; a cancel or an error
  removes the temporary file. An existing file at the target stops the job
  with a question (Yes, No, All, Cancel); a directory there is merged into.
  Move renames when nothing is at the target, otherwise copies each file
  and removes its source once the copy is in place, and removes a source
  directory at the end only if it is empty then (so files kept with No
  stay where they were). Copying a file onto itself or a directory into
  itself is refused before anything is written, and so is a copy larger
  than the room left. The plan is two growing blocks too (up to 50,000
  steps). A job's calls are blocking calls into the table, so a remote
  table can run the same job on its SSH worker.
- **The app** (`app_filer.c`, "Filer", fourth in the launcher, Fn+4):
  Filer's screen and keys (docs/user/User-Filer.md lists them) with the menu, dialog
  and help toolkits. Two windows side by side where the content has 76
  columns, each the same width so that both show the same columns: name,
  size or `<DIR>`, and the date (`yy-mm-dd`) and time where a name of 10
  cells still fits; below 76 columns (the CoreS3-SE) one window, and F7
  shows the other in its place. Filer's `◆` tag mark and `▲View Up▲` are
  drawn as `*` and `View Up` when the font has those characters only at
  full width, as Shinonome does. Enter on a note opens it in Notes through
  a new host call (`e200_host_open_file`, the editor's `open_file`, which
  follows it as a link does: the note on screen saved first, kept in the
  history). Filer reads nothing at start-up: the host tells an app when it
  comes to the front (`shown`), and Filer reads its windows and the room
  left then, so the lists are also fresh after the editor made a note.
- **Tree, Sync, Backup, Text Search** (step 19b, after Filer's in DOSBox
  on 2026-11-27). A window in the Directory Tree lists `..` and the
  directories below its own, three levels deep, each level by name, as
  entries whose names are paths from the window's directory, so the same
  path, copy and delete code serves both; a directory at the third level
  is marked `...` when it has more below (one more listing each). The
  tree stops at 2,000 directories and 600 listings. Enter re-roots it,
  as Filer's does. Sync keeps the other window on the directory chosen in
  the tree after every key, and forces two windows where they fit. Backup
  is a Copy job of what the directory holds (hidden names included,
  never a `.e200part` or safefile leftover), into a target made after
  asking, with two job options: Modified files only leaves a file whose
  target has the same size and a time not older (2 s either way, for
  FAT's clock) alone, in place of DOS's archive bit; Overwrite replaces
  without the question. Backing up into the directory itself or below it
  is refused. Text Search (`e200_filer_search` in `filer.c`) reads the
  matching files of one directory in 4 KB blocks, keeping the end of each
  block so a text across two is found, ASCII letter case aside, up to 500
  files found; it runs from the tick like a job, Esc stopping it, and
  its results box lists them with View (F8) and OK, as Filer's. Nothing
  found gives Filer's Information box.
- **Jobs with the server** (step 19e). `fs.h` gained `E200_FS_AGAIN`:
  a back end on the network never waits, a call answers AGAIN until its
  answer has come and the caller makes the same call again to take it
  (a read answers minus an `e200_fs_err`); a call not made again is
  still carried out, and a close is finished by the back end. `fsjob.c`
  is resumable at every call: planning keeps the source it is on and the
  directories it has listed, a copy goes through phases of one call each
  (stat the target, compare for Modified files only, ask, open both,
  data, close both, the source's time, set it, replace, remove the
  source for Move), and a step that meets AGAIN stops the slice
  (`e200_fsjob_waiting`), so Filer's tick waits for the next tick rather
  than spinning. The card never answers AGAIN, so its jobs run as
  before. The temporary file counts as made from the moment its open is
  sent, so a cancel removes it even before the answer. The target must
  be a directory that is there, unless the job is to make it (Backup to
  the server, each missing directory down to it). The server's
  `e200_fs` (`remote.c`) keeps one call out at a time (a different call
  leaves the earlier answer to be dropped; one waiting for room in the
  queue is sent first), sends writes ahead four at a time and reads
  ahead the same, closes in the background, and closes a handle whose
  open answer no one took. Directories a job lists are read by a second
  reader, apart from the window's, and handed over once. The SSH queue
  is eight deep; `STAT_LINK` stats with links followed and `link` set.
  Links are never gone through: Copy leaves them, Delete removes the
  link, a link chosen as a source is refused. In Filer a place typed is
  on the other window's side when the server is involved; Rename and
  Create Dir on the server wait for their answer in the tick (other
  commands on the server say Busy meanwhile); after a job the window on
  the server is read again. A connection that breaks during a job
  cancels it (the card's temporary file removed) before the window goes
  back to the card; the server's temporary file, if the connection
  could not remove it, goes when Filer next lists that directory.
- **Notes on the server** (step 19g; `rnote.c`, `rnote.h`). Enter on a
  note in the window on the server opens it in the editor through a copy
  on the card, `ROOT/.esp200/remote/HOST/<the server's path>` (HOST as
  Filer names the connection, with characters FAT refuses made `_`), so
  that it is an ordinary note to the editor and its session: a restart
  reopens the copy. The dot keeps the folder out of Filer's lists and
  the vault's index. Beside each copy, `.NAME.e200rn` (written through
  safefile.c) keeps the server's size and time when it was last fetched
  or sent (the base), whether the copy has unsent changes, and the
  conflict copy its changes go to, if any. Opening stats the server's
  file: a copy that matches the base, or holds unsent changes, or has
  unsaved changes in the editor (Filer asks it, `e200_app_editing`), is
  opened as it is; otherwise the file is fetched with an fsjob copy
  (temporary name, time kept) and the base written. The editor tells
  Filer of each save of a copy (`e200_app_remote`); the copy is then
  unsent, on the card and in memory. Sending stats the server's file
  again: if it is as the base says, an fsjob copy replaces it and the
  server's new size and time become the base; if it changed or is gone,
  the copy goes beside it as `NAME (conflict YYYY-MM-DD HHMM).md` (a
  number added if that name is taken, so no earlier copy is
  overwritten) and later saves go there, until the note is fetched
  again. A save made during a send is sent again after it. Unsent
  copies are sent whenever Filer is connected to their host and has no
  job of its own (the two share the connection, so each waits for the
  other); at each connect the host's copies on the card are looked
  through for unsent ones, so a save made offline goes at the next
  connect, across restarts. The editor shows `host:/path`, with ↑ while
  unsent and ! after a conflict, and says Sent or Conflict copy; Filer
  marks unsent notes `^` in the window on the server. Checked on the
  CoreS3-SE (USB, the tailnet build) against the owner's server
  2026-11-27: a note opened, a save sent at once; Wi-Fi off (bench
  command), a save kept with ↑ and the server's file unchanged; a restart
  reopened the copy with ↑, and the next connect sent it, the server's
  file then holding every save; a change made on the server before the
  next save sent that save beside it as the conflict copy, the server's
  note left as changed. The check found that the editor was not drawn
  when a tick brought it to the front (the host now draws whenever a tick
  changes the app in front), and that the title gave up one cell too
  many and cut the note's name at its end (now the room is the status
  row's, and when even `host:.../NAME` does not fit, NAME alone); both
  fixes were then seen on the board, the note opening from Filer
  without a key.
- **Departures from Filer:** the date as `yy-mm-dd` (year first); the Sort
  dialog's order as a Descending check box (the dialog toolkit has one run
  of radio buttons), without "make default"; Tag as Tag All and Untag All;
  Esc at the top does nothing; Ctrl+Q closes, as in the other apps. Left
  out: Print, Undelete, running programs, formatting a card, Hangup and
  the serial settings. Backup's Modified files only compares size and
  time, not an archive bit; Text Search's results close with the file
  chosen in the window. Connect has no Remote Settings: the SSH alias
  file stands in for Filer's `.FCF` files.
- **The window on the server** (step 19d; `remote.c`, `remote.h`). F10
  Connect opens a box of its own (the dialog toolkit has no list): a
  field for `user@host[:port]` and the hosts of the alias file, picked
  with Up and Down, resolved as the terminal does (`e200_ssh_resolve`).
  `e200_remote` opens an SFTP handle on the SSH client, which joins a
  connection the terminal has to the same user, host and port (19c), so
  nothing is asked twice; its questions become boxes (the host key with
  No and Yes; a password or passphrase in a field shown as stars, the
  dialog's `secret`, wiped once sent). After an answer Filer waits for
  the connection to move (`e200_ssh_take_change`) before asking again,
  so a wrong passphrase is asked for once more, not twice. A question
  answered in the terminal closes Filer's box. Once in, `REALPATH .`
  gives the home directory, and the window that pressed F10 goes there.
  A directory is read in the background: `OPENDIR`, then
  `READDIR_MANY` requests (as many entries as fit in 32 KB, links
  followed on the worker, so a listing is a few round trips, not one an
  entry), then `CLOSE`, a step a tick (20 ms while anything is under
  way). Once read, it is what the remote `e200_fs` lists and stats, so
  `filer.c` makes the window's list, sort and filter from it in one step
  as on the card. A reading that
  fails leaves the window where it was, with the error; a newer one
  replaces one under way. The window's root is the server's `/`, its
  title `host:/path` (the end kept when it is too long) with `Remote` at
  the right, a link to a directory `<LINK>`; the status row says
  Connecting, Reading... or Connected. F6 moves the window between the
  card and the server, each keeping its place; making one window remote
  takes the other back to the card, as the two are never both remote.
  Text Search, File View, the tree, Sync and Enter on a file say "Not on
  the server yet" where the server is either side of them. Disconnect
  frees the handle (the
  connection ends if the terminal is not on it); a connection that fails
  (the SFTP channel lost, the session broken) takes the window back to
  the card with an Error box ("Connection lost", or why it could not
  connect); the terminal on the same connection goes on when only SFTP
  broke.

Checked on the CoreS3-SE 2026-11-27 (PPK2 bench, the bench UART build),
all in `/e200test` on the card. The device build logs one `[e200-filer]`
line per reading of the windows and per job, with counts and times only
(`E200_FILER_TRACE`). Results:

- Nothing is read at start-up: with Notes in front, the boot log has no
  Filer line.
- Reading the root (19 entries) took 48 ms, and the room left 92 ms the
  first time and 0-1 ms after (FatFs keeps the free count). A
  sub-directory reads in 13-17 ms.
- Copying the two files from `e200test` (52 KB) into a new directory took
  746 ms. A 31 MB file took 60.7 s; a second run, with each tick working
  for 60 ms in 32 KB slices rather than 64 KB a tick, took 62.0 s.
- Esc stopped a copy within 50 ms, with no `.e200part` left; the old file
  kept all its bytes, and copies kept their source's dates.
- Enter on a note opened it in Notes, and Alt+Left went back.
- Rename, Create Dir and Move by rename (181 ms for the 31 MB file) all
  worked, as did File View with PgDn and Delete of a tree (314 ms).
- Afterwards the room left was back to the byte it had been.
- 19b, the same day: Text Search over `/e200test` (2 files, 52 KB) in 64
  ms, finding the note with a Japanese name; the tree of a new
  `f19b/a/b/c/d` with `b...`; a Backup of two files in 528 ms, then
  again with Modified files only, 0 copied and 2 unchanged in 40 ms (the
  times survive FAT); the tree deleted again.

Found and fixed on the way:

- Keys that came before File View's first drawing, such as PgDn right
  after F8, found no lines; the lines are now made when it opens.
- Deleting only directories said "Deleted 0 files"; directories are now
  counted.

**With the server** (step 19f), checked on the CoreS3-SE 2026-11-27 on
the PPK2 bench: the bench UART build with the tailnet
(`build-uart-tailnet`), Wi-Fi at -69 dBm, the keyboard source `i2c`
(the XIAO stand-in), and `tools/test_sshd.sh` as the server, a private
sshd on the dev machine's tailnet address reached over a direct
WireGuard path, with a key made for it that has no passphrase. The test
tree was 42 files, 6.5 MB: a 1 MB and a 5 MB file and 40 notes of 5.4 KB
with Japanese names in a Japanese-named directory. Everything on the card
was in `/e200test`.

- Connect, the host key box, the server window, Goto and Create Dir there
  worked. The terminal opened to the same alias joined Filer's
  connection: the sshd logged no second login.
- Down to the card: 6,512,896 bytes in 53.8 s, about 121 KB/s. Up to the
  server: 47.4 s, about 137 KB/s. The tree that went up again had the
  same bytes, and times to the second (all SFTP carries), as on the
  server at the start. 1 MB with `top -d 0.5` running in the terminal on
  the same connection: 7.3 s.
- The rate is not the TCP window: 17,280 bytes in place of 5,760 gave
  54.7 s. Plain TCP through the tunnel (the tailnet probe fetching 1 MB
  over HTTP, no SSH) took 3.5-4.7 s, 220-300 KB/s, so MicroLink's
  WireGuard is the first limit and SFTP gets about half of it. The SSH
  worker carries out one file request at a time, each one or more round
  trips; more requests in flight on the worker is the next thing to try.
- While files move, `port_power_transfer` holds the CPU at full speed (a
  `transfer` PM lock, which also keeps light sleep away) and deep
  standby waits; Wi-Fi was already held by any open session. The SSH
  worker turns it on while file requests are queued and for 2 s after
  the last (`sftp_busy` in `e200_ssh_ops`). The lock dump showed it held
  through every copy and released after; short idle (the screen off)
  came during a long copy and did not slow it.
- Internal RAM: 65 KB free with the tailnet up (largest block 31 KB);
  with Filer connected and the terminal running `top`, at least 35.7 KB
  through a copy, the largest block 31.7 KB, against the step 13
  margins of 16 KB and 8 KB.
- A power cut (`ppk2.py cycle`) 15 s into downloading the 5 MB file left
  no file of that name and no temporary file once Filer listed the
  directory. The room left was 640 KB lower than before: FatFs writes the
  chain of a file being written to the FAT as it goes, but the file's
  directory entry, which points to the chain, only at sync or close, so
  removing the temporary file after the cut cannot free the clusters
  (a PC's disk check does).
- Against the owner's server the same day (OpenSSH 9.6's
  `sftp-server`, its key unlocked by passphrase on the board; the board
  on USB with the Tab5 Keyboard and the keyboard source `i2c`): the
  same tree down in 54.6 s (119 KB/s) and up in 45.1 s (144 KB/s), the
  same bytes; times came back a second early where the source's was
  odd, as FAT keeps two-second times, which Backup's comparison allows
  for: Backup from the server to the card copied 42 files in 54.8 s and,
  run again with Modified files only, "Backed up 0, 42 unchanged" in
  1.9 s. Create Dir, Rename and Delete of a 42-file tree (1.4 s) on the
  server worked. The 640 KB lost in the power cut above was still gone
  after restarts.

Found and fixed on the way:

- With the keyboard source `any` (BLE scanning) and the tailnet, internal
  RAM after the tailnet started was 22-27 KB with an 11 KB largest
  block, too little for the SSH worker's 16 KB stack: Connect said "Out
  of memory". The tailnet's start takes 58 KB of internal RAM and BLE
  about 36 KB. Fixed in step 12 (2026-11-29, "The tailnet through
  MicroLink"): with BLE scanning, the tailnet and an SSH session running
  `top`, 41.6 KB stays free, 15 KB the largest block.
- The host key box lost the fingerprint on the CoreS3-SE: a dialog's
  text rows were centred, and a row wider than the screen (the
  fingerprint is 50 characters, the screen 40) started off its left
  edge. A row too wide now wraps from the left (`dialog.c`), so the
  fingerprint shows whole over two lines.

### Known limits

- A rename that changes only the letter case is refused on FAT ("Name
  already used"): the card sees the same name. Rename through another name.
- Filer does not tell the editor when the note it has open is renamed,
  moved or deleted; the editor's next save writes it back at the old path.
- No Japanese input in Filer's boxes yet, so a Japanese name cannot be
  typed for Rename or Create Dir (it can be copied and listed).
- The windows' places, the sort and the filter are not kept across a
  restart.
- File View reads the first megabyte and wraps it as text; it does not
  guess other encodings than UTF-8.
- Copying runs at about 500 KB/s from the card to the card (a 31 MB file
  in 61-62 s), whatever the pacing: the card and its SPI bus are the
  limit, read and write sharing them. With a server over the tailnet it
  is 120-140 KB/s either way (19f).
- A power cut while a file is being written to the card leaves its
  clusters taken until a PC's disk check (19f): the temporary file is
  removed at the next listing, but its directory entry never pointed to
  them. Syncing the temporary file once after its first block would let
  that removal free them.
- The app's state is about 9 KB of static internal RAM (the dialog's
  fields, the help state and the paths, 3.3 KB more for the server's
  places and the key file in 19d); 19f found internal RAM enough with it
  where it is (above), so it stays. The alias list for Connect (about 19 KB) is
  allocated when Connect first opens.
- A note on the server is taken to have changed there when its size or
  its time (to the second, as SFTP gives it) differs from the base; a
  change in the same second that keeps the size is not seen, and is
  overwritten by the next send.
- Filer does not keep its place on the server across a disconnect: the
  window comes back at the home directory.
- On the server: no Text Search or File View yet. A directory of more than 5,000 entries is cut, as on the
  card. Goto there takes directories only. A place typed for Copy or
  Move on the server must be there (Backup makes it); one file onto a
  new name there is not offered. Create Dir there makes one directory,
  in one that is there. The connection is not kept alive: a dead
  network shows at the next request, up to 15 s later, and the screen
  keeps working meanwhile but the job waits.
- Replace on the server is atomic through OpenSSH's posix-rename where
  libssh2 has it (the device); the simulator's libssh2 1.11.0 moves the
  old file aside first.
- A name of full-width characters is cut to the window's width with its
  extension, as `日本語メモ.m` on the CoreS3-SE.

## App launcher

`launcher.c` follows the Icons View of the 200LX's Application Manager
(User's Guide, chapter 24): a 32 × 32 icon per app with its name below,
the chosen name in inverse and its first letter underlined as the letter
that opens it, "Applications" and the date and time in the status bar,
and the device's state on the lines under the icons: the network in words
(`Wi-Fi -62 dBm  Tailnet up`; the status row has it as icons), then free
and total memory (`102K free / 323K`, as the 200LX's "426K Free / 529K
Total"; on the device the internal RAM, the scarce part) and the battery's
charge from the AXP2101's fuel gauge. Its keys are those of the Application
Manager that apply: Enter or F5 Open, F6 Close, a letter; Esc or F9 goes
back. Add, Edit, Delete, Order, List and paging are left out while there
are two apps.

- Each place is 10 cells and at least 48 pixels wide, so that a 320-pixel
  screen has four in a row and 640 eight, as the 200LX; a short screen
  without a status bar (640 × 200 at 16 dots) shows the title and clock
  in the first row instead.
- What it shows of the device comes through a function the owner gives
  (`e200_launcher_device_status` in `app_run.c` reads the hardware layer:
  `e200_hal_unix_time`, `e200_hal_battery`, `e200_hal_memory`,
  `e200_hal_net_status`), so the launcher needs no hardware layer and the
  tests draw it with fixed values. It is drawn again every 10 s while it
  shows, for the clock.
- **The clock** is set by SNTP (`pool.ntp.org`) once Wi-Fi first comes up
  (`hal_net.c`) and shown in the zone `E200_TZ` gives (POSIX `TZ`; UTC on
  the device without it). It reads `--:--` until then: no real-time clock
  is read yet.

### Emulator

`e200_term` keeps the screen of a remote program as a grid of cells, each a
code point, attributes and a flag for the two halves of a wide character.
It is fed the bytes the program sends and answers with the bytes a key
press sends. It does no I/O, so tests drive it with byte strings.

- **Sequences.** The xterm subset that a shell, less, vim, tmux and top
  use: cursor movement, erase in line and display, insert and delete of
  characters and lines, scrolling regions, origin mode, autowrap with the
  cursor held on the last column until the next character, tab stops,
  saved cursor, the alternate screen (47, 1047, 1049), insert mode, DEC
  line drawing through G0/G1, bracketed paste, window title (OSC 0 and 2),
  and answers to cursor position and device attribute queries. DCS, APC,
  PM and other OSC strings are skipped whole.
- **Widths.** Cells follow the widths a remote system gives (wcwidth, with
  ambiguous characters narrow), not the font: East Asian wide characters
  take two cells and are never split, and combining marks are dropped.
  Overwriting one half of a wide character blanks the other. When the font
  disagrees, for example Greek or ○, which the Shinonome fonts have only at
  full width, a box is drawn in the one cell; a wide character the font
  lacks shows as 〓.
- **Drawing.** Box-drawing characters (U+2500–U+257F, heavy and double
  drawn light) and block elements are drawn as lines and rectangles, so
  they join across cells at every font size. The cursor is an inverse
  block.
- **Attributes on 1 bit.** Bold, dim, underline and reverse map to the
  grid's attributes. Colours are dropped, except that a background colour
  brighter than dark blue shows as inverse (reverse on such a background
  cancels out), so status bars and selections drawn with colour stay
  visible. Erasing takes the background, as in xterm.
- **Scrollback.** Lines that scroll off the top of the whole main screen
  are kept in a ring of a size fixed at creation; scrolling inside a
  region or on the alternate screen keeps nothing. The view can be scrolled
  back; new output does not move what is in view.
- **Memory.** Both screens, the tab stops and the scrollback are taken
  with `malloc` at creation and on resize, nothing while running. 80 × 24
  with 500 lines of scrollback is about 200 KB.

### SSH client

`e200_ssh` runs each connection on a worker thread, in the manner of the
completion client; the apps poll it and are never kept waiting by the
network. A connection carries a shell for the terminal and SFTP for Filer
(step 19c).

- **Protocol from the target.** The core makes the TCP connection and
  hands the socket to `e200_ssh_ops` (hal.h). The simulator's ops are
  libssh2 in non-blocking mode, each call retried while it waits for the
  socket, up to a time limit. The ops are called from the worker only.
- **Host keys.** The device keeps its own known-hosts file, one
  `host:port type SHA256:fingerprint` line each, apart from OpenSSH's. A
  new host is asked about (trust on first use); a different key for the
  same host and key type is refused with a warning, and the user must take
  the old line out by hand. A new key type for a known host is asked about
  like a new host.
- **Host offered.** The connect screen starts with `E200_SSH_HOST`
  (`user@host[:port]`) in its field, when set.
- **Login.** First the key file from the settings, if the server offers
  `publickey`; a locked key asks for its passphrase (three tries). Then a
  password, by the `password` method or, when the server offers only that,
  by `keyboard-interactive` answering each prompt with it (three tries).
  Secrets are copied into the client, used once and wiped; the app wipes
  its field too.
- **Bytes.** What the shell sends goes into a 16 KB buffer that the app
  drains on each tick; when it is full the worker stops reading, so a fast
  remote program waits for the screen instead of growing memory. Typed
  bytes queue in 4 KB. The worker wakes every 15 ms to send them, which
  bounds key-to-send latency; on the device this polling may need to give
  way to an event for power (step 13j).
- **Terminal type** is `xterm`, and the size is sent at the start and on
  every change.
- **Host aliases.** A file in a subset of OpenSSH's client config (`Host`,
  `HostName`, `User`, `Port`, `IdentityFile`) gives short names, so entries
  can be copied from `~/.ssh/config`. Settings before the first `Host` or
  under `Host *` apply to every host; the first value found wins, as in
  OpenSSH; other patterns and `Match` blocks are skipped. A host with
  `ProxyJump` or `ProxyCommand` is refused rather than reached directly,
  which would not be what the entry means. What is typed (user, port) wins
  over the file. The key file is the alias's, then the one for every host,
  then `E200_SSH_KEY`. The file is read again each time the connect screen
  opens, and its hosts are listed there to pick with Up and Down.
- **Connecting again.** A target whose network may still be coming up sets
  `E200_SSH_CONNECT_RETRY_MS` (the device: 30 s), and a failed TCP connect
  is tried again every 0.5 s for that long, until the app cancels. The
  simulator sets none and fails at once.
- **Stack.** The worker gets `E200_SSH_STACK` bytes when it is set (the
  device: 16 KB), and its send and read buffers live in the session, not on
  the stack.
- **One connection per host** (step 19c; open question 17 in the project
  brief, planned as shared until 19f's measurements). A handle is a shell
  or SFTP; a second handle for the same user, host and port joins the
  connection the first one opened (or is opening) instead of logging in
  again, and either may answer its questions (host key, passphrase,
  password), so the terminal and Filer ask once between them. A
  connection has one shell slot and one SFTP slot; a slot already taken,
  a failed connection, or one whose last handle has just gone is not
  joined. The worker owns the libssh2 session, which allows one thread
  only, and serves both in turn: it closes a channel whose owner left
  (the files open on it too), opens one for a new owner, does one file
  request, then reads the shell for up to 15 ms (1 ms for 200 ms after a
  file request, so that a request sent after an answer is not kept
  waiting: 5 MB down in 0.2 s on the local machine rather than 2.7 s).
  Each new owner of a slot bumps its generation, and bytes, answers and
  handles of an older one are dropped, so nothing of one owner reaches
  the next. The connection ends when its last handle is freed. A shell
  that ends leaves the connection to SFTP; a shell read that finds the
  session broken (the ops' read returns -2) fails every handle with
  "broken" (the terminal used to say "Closed" for it).
- **File requests** (`e200_sftp_req`). Stat and lstat, real path, open
  and read a directory (`.` and `..` skipped; or, for Filer's listings,
  `READDIR_MANY`: as many entries as fit in 32 KB packed as
  `e200_sftp_dirent`, a link's info that of what it points to, with
  `link` set), open for reading or for
  writing (an existing file emptied), read and write up to 32 KB, close,
  set the time, rename (refusing an existing target), replace (over one),
  remove, make and remove a directory. A request is copied into a queue
  of four with its data, and its answer, an `e200_fs_err` with the info,
  name or bytes, waits until taken by its id, so the caller can send
  writes or reads ahead. Files and directories are small handles (eight
  open), valid until closed or the SFTP handle is freed. OpenSSH answers
  most refusals as a plain failure, so after one the worker looks again:
  an existing target is EXISTS (rename, make directory), a directory
  still there is NOT_EMPTY (remove directory). A call that times out (15
  s) or finds the session broken answers LOST: the SFTP channel is then
  in no state to be used, so it is stopped, the queue behind it answers
  LOST and the SFTP handle fails ("broken"), while the shell goes on; a
  new SFTP handle opens SFTP again on the same connection.
- **SFTP on libssh2** (`sim/ssh_sftp.inc`, included by `sim_ssh.c` and the
  device's `hal_ssh.c`). The ops keep their own list of open handles, so
  that stopping SFTP closes what was left. Links are listed as links
  (`E200_FS_LINK`), as the server's directory listing gives them; stat
  follows them. Replace uses OpenSSH's `posix-rename@openssh.com`
  (rename(2) on the server, atomic) where libssh2 has it (1.11.1, the
  device's copy). The simulator's libssh2 1.11.0 lacks it, so there the
  old file is renamed aside to `.NAME.e200old` first and removed after,
  and a cut between the two renames leaves the old file under that name.
  Times go as SFTP version 3's 32 bits. Files are made 0644 and
  directories 0755, less the server's umask.

### SSH on the device

`port/components/e200port/hal_ssh.c` is the simulator's `sim_ssh.c` on
ESP-IDF, built when `CONFIG_ESP200_SSH` is on (the default).

- **Library.** libssh2 is vendored in `third_party/libssh2` and built by
  `port/components/libssh2` with only its mbedTLS backend. ESP-IDF v6.1.1
  ships mbedTLS 4.1.1, whose public API is PSA alone; libssh2 1.11.1 and
  its master branch do not compile against it, so the copy is the head of
  libssh2's unmerged pull request 2284, which moves the backend to PSA.
  That code had been tried only as far as the key exchange, and a key
  login needed three local fixes (the curve sizes, the ECDSA signature's
  wire format, and the algorithm in each private key's PSA policy), listed
  in its README. Move to a release once one has the change.
- **Keys.** mbedTLS has no Ed25519 or curve25519, so the device logs in
  with ECDSA (or RSA in PEM format), and the key exchange is
  ecdh-sha2-nistp256. mbedTLS cannot work out the public key from a key in
  OpenSSH's format, so the `.pub` file goes beside the key. libssh2 reports
  a passphrase that does not open the key and a signature that fails alike
  (-19, "Callback returned error"); a locked key's failure is taken as a
  wrong passphrase and asked again, and the log line has libssh2's message.
  Before the key is tried, `hal_ssh.c` reads its header to know whether it
  is locked, so that the passphrase is asked first.
- **Files.** The key, its `.pub` and the alias file are in the `settings`
  flash partition (`/flash/ssh_key`, `/flash/ssh_key.pub`,
  `/flash/ssh_config`), copied by `tools/device_settings.py` through the
  settings upload, whose header names the file (`<len> <hash> <name>`;
  without a name it is the settings file). Key files are read into PSRAM
  and wiped once used.
- **Memory.** libssh2's allocations go to PSRAM (`libssh2_session_init_ex`);
  the worker's stack stays in internal RAM, as it writes to flash (the
  known-hosts file). The handshake and the login hold the CPU at full speed
  (a PM lock).
- **Network.** While a session is open, short idle does not turn Wi-Fi off
  (`port_power_net_hold`); while files move over it, the CPU stays at full
  speed and deep standby waits (`port_power_transfer`, step 19f). A key that ends idle brings Wi-Fi back and the
  tailnet joins again about 7-15 s later, which the connect retries cover.

Measured 2026-11-25 on the CoreS3-SE (tailnet build, BLE and I2C keyboard
sources, an ECDSA P-256 key in OpenSSH format with a passphrase, 24 bcrypt
rounds), to OpenSSH 9.6 over the tailnet: the handshake 0.7 s
(ecdh-sha2-nistp256, an ecdsa-sha2-nistp256 host key, chacha20-poly1305);
the key login 5.4 s, nearly all of it bcrypt unlocking the key. Internal
heap at least 23.5 KB free throughout; with the shell open, 32.7 KB free
against 50 KB before, the largest block 15 KB against 31 KB, and about
120 KB more PSRAM in use. The worker's stack kept 8.3 KB of its 16 KB
unused at the deepest (the login), so it could go to about 12 KB.

### Terminal app

The app (`term_app.h`) has a connect screen with a key bar (F10 Login, F9
Close, F3 Font), then shows the emulator below the status row, with no key
bar. Questions while connecting (a new
host key, a password, a passphrase) are printed into the terminal, as
OpenSSH asks them, and answered there; typed secrets are not echoed.

- **Keys.** While the shell runs, every key goes to the remote program,
  the function keys included, because full-screen programs use them. The
  device's commands are then on Ctrl and the same function key: Ctrl+F1
  the list of the device's keys, Ctrl+F3 font, Ctrl+F8 end, Ctrl+F10 back
  to the editor. The session has no key bar, as its labels would name
  keys that go elsewhere; the list (decided 2026-11-25) is how the keys
  are found instead. It covers the terminal with the usual status row
  and key bar (F9 Close), scrolls as the editor's F1 list does, keeps
  every key from the remote program while it shows, and closes with
  Esc, Enter, F9, F10 or Ctrl+F1; before connecting F1 alone opens it,
  as F3 alone is the font there. Ctrl+Space and the Kana
  key switch Japanese input; Ctrl+\\ goes to the remote program (SIGQUIT),
  and Ctrl+@ sends the NUL that Ctrl+Space would. In the questions while
  connecting, F10 is Yes or OK and F9 No or Cancel; after the session,
  Enter or F10 goes back to the connect screen and Esc or F9 to the editor.
- **Japanese input** uses its own `e200_ime` on the editor's converter.
  The text being composed is drawn over the terminal at its cursor and
  the candidate row below it (above on the last row); settled text is sent
  as typed text. Ctrl and Alt chords go to the remote program while
  nothing is being composed.
- **Size.** The terminal takes everything below the status row (the screen
  with no key bar, also while the connect screen shows, so that its size
  does not change on connecting) and follows font changes; the remote
  side is told.
- **With the editor.** `e200_app` holds the terminal app and passes keys,
  drawing and ticks to it while it shows. The session is ticked while the
  editor shows too, so the remote side never stalls. Closing the window
  goes through the editor's question about unsaved changes.
- The candidate row is shared with the editor through `ime_ui.c`.

### Known limits

- Host patterns (`*.example.org`) other than `Host *` are not matched.
- One shell and one SFTP channel per host, on one connection. No port
  forwarding, agent forwarding or X11, and no ssh-agent on the simulator.
- No keepalive: a connection carrying only SFTP and left idle does not
  notice a dead network until its next request, which then waits the full
  15 s before answering LOST.
- SFTP on the device builds but has not been run on the board yet (19f);
  libssh2's SFTP over the PSA-based mbedTLS copy is untried there.
- On the device: no Ed25519 keys or curve25519 key exchange (mbedTLS), one
  key on the board, and libssh2 from an unmerged pull request with local
  fixes. Only ECDSA P-256 login has been tried there; RSA keys and
  password login have not.
- No mosh-style resilience: a dropped connection ends the session.
- No locale is sent (no `LANG`): the remote side's own setting applies,
  which is UTF-8 on an ordinary server. Without it, programs such as vi
  show Japanese as escaped bytes. Sending one was left out because no
  single name (`C.UTF-8`, `en_US.UTF-8`) exists on every system.
- Password login on the live test is not exercised (it needs PAM); the
  stand-in covers the client's side of it.
- Resizing does not reflow text and clears the scrollback.
- No mouse reporting, no colours, no italic, blink or strike-through, no
  double-width lines, no character sets besides ASCII and line drawing.
- Ambiguous-width characters are always narrow; a remote set up for
  ambiguous-wide (common with older Japanese setups) will misplace text.

## Capture

Step 20 (2026-11-30): the first part of the Personal Memory Computer
direction. The owner writes something down from any app, with no name,
folder or tag to choose; the device keeps it on the card and sends it to the
Hub on the dev machine, which stores it and hands it to the agent there
(Hermes). The design reasons are in the project brief; here is what is
built.

```
capture key ─► capture box (app_capture.c) ─► pending/ID.json (capture.c, safefile)
                                                 │  tick, online, Hub set
                                                 ▼
                         sender (upload.c, worker) ── PUT /v1/captures/ID ──► Hub
                                                 │  201 or 200                 │ stores, then answers
                                                 ▼                             ▼
                                            sent/ID.json             hermes-inbox/*.md ─► agent
```

- **The key.** `E200_KEY_CAPTURE` is F21 (HID usage 0x70; kitty's CSI
  57384 u over the console): Fn+9 on the ZMK keyboard, Sym+C on the Tab5
  Keyboard, Ctrl+Alt+9 in the simulator. The host keeps it (host.h), also
  while the app in front asks a question, since a thought must not wait for
  an answer to a dialog.
- **The box is a pop-up app.** It is an app on the host with a `capture`
  function: the host calls it with the name of the app in front and that
  app's `where` (a new, optional function; the editor gives the note's path
  in the vault and the cursor's line), then brings the box to the front. It
  is not listed in the launcher, never the app used last (Ctrl+F10) and
  never in the front file, so the other apps' keys behave as before. Done
  (the capture key, F10, Ctrl+Enter) and Cancel (Esc, F9, after a question
  when there is text) go back with `E200_HOST_LEAVE`.
- **The box itself.** The editor engine (`editor.c`, no Markdown styling)
  and an input method of its own on the shared converter, drawn as the
  editor draws text being composed. Its first row says where the capture
  was made, after a ` Capture ` title on screens without a status row.
  The capture's time is the moment the box opened, not the moment it was
  saved.
- **Files.** `capture.h` has the format. One JSON file per capture,
  written through `safefile.c` into `.esp200/captures/pending`; the move to
  `sent` or `rejected` is a rename, and the device never removes anything
  from pending. Dot folders are not notes (vault.h), so the switcher, search
  and backlinks never see them; Filer shows them. Text left in an open box
  goes to `.esp200/captures/draft.txt` after 2 s without typing, before deep
  standby and when the program closes, and comes back at the next start.
- **IDs.** UUID version 7: the time in milliseconds, then random bits from
  `e200_hal_random`. IDs sort by time, so the queue is the pending folder
  in name order, and the ID is the idempotency key on the Hub. With no
  clock (no RTC time and no network since the start) the time part is 0,
  `captured_at` is null and the Hub's receiving time stands in.
- **Sending.** The box's tick, on the main thread, lists pending (at most
  16 IDs) and starts a run of `upload.c` when online with a Hub set; the
  run is a detached worker that PUTs each file over plain HTTP with the
  key, oldest first, one connection each, and moves what the Hub took.
  Only the main thread lists pending, because listing recovers files left
  half-written, which would be wrong for one the main thread is writing at
  that moment. The answers and what each does are in `upload.h`. After a
  failure the next run waits 5 s, doubling to 5 minutes; after success it
  looks again in 3 s while captures wait and every 30 s otherwise.
- **The worker's stack** is the pthread default (8 KB on the device), which
  plain HTTP needs little of; a Hub over https would want
  `E200_UPLOAD_STACK` set as for the rate fetch. It exists only during a
  run.
- **The Hub** (`server/hub`, its README) answers only after the capture is
  on its disk, so a capture is either still in pending or stored on the
  server: a reset between the two sends it again, which the Hub answers
  with 200.

### Voice memos

Step 20f (2026-11-30). The memo key (`E200_KEY_MEMO`, F22: Fn+0, Sym+V,
Ctrl+Alt+0) goes to the capture app's `memo` function whatever is in
front, which stays in front: the first press starts, the next stops. The
memo button planned for the device sends the key at both edges, which
makes it push to talk without the core knowing about releases. While
recording, the capture app's `overlay` (drawn by the host over any app,
after it) shows `● M:SS` and five blocks of 12 dB in the top right
corner; its tick asks for a redraw when the second or the blocks change.

- **Recording** (`recorder.c`): two threads. The reader only reads the
  microphone (20 ms at a time) into a ring of 4 s, in PSRAM on the device;
  the writer moves the ring to `pending/ID.wav.part` in pieces of 4096
  samples and syncs every 2 s. On the CoreS3-SE one thread doing both lost
  0.4 s in 10 s to I2S DMA overflows (its 90 ms of DMA buffers do not
  cover a card sync on the shared SPI bus); split, 10.32 s gave exactly
  165,120 samples and no overflow. At the end the header gets its sizes
  and the `.part` is renamed. The capture's JSON (kind `voice`, the audio's
  size, length and rate, no text) is written after, so a capture in
  pending always has its whole audio.
- **Ending**: the key, 5 minutes, the input failing (10 empty reads, 2 s),
  deep standby (the checkpoint waits for the file) or the program closing.
- **After a power cut**: at the next start `ID.wav.part` is finished from
  its length (`e200_wav_repair`) and gets its capture with
  `"interrupted":true`; an `ID.wav` without a capture gets one too, unless
  its capture is already in `sent` or `rejected`, where it is moved. Such
  a capture has the ID's time but not the app it was made over.
- **Sending**: `upload.c` PUTs the audio to `.../ID/audio` first, read
  from the card in 4 KB pieces, and the capture only once the Hub stored
  it; the Hub answers 424 to a voice capture whose audio it has not got.
  Moving a capture to `sent` moves its audio after it; `tidy` removes both.
- **On the CoreS3-SE** (M5Unified's settings for the board): the ES7210 at
  0x40 on the internal bus, I2S master on MCLK G0, BCLK G34, WS G33, data
  G14, 16-bit stereo, the two microphones summed into mono; 6 DMA buffers
  of 240 frames (5.6 KB internal). Recording takes about 6 KB more internal
  RAM at the lowest (43.6 KB left at worst with the tailnet up) and holds
  full speed (`port_power_transfer`), so no light sleep while it runs. A
  quiet room measures about -50 dBFS RMS; the first 60 ms are the
  codec's silence and a click as it starts. The log has `mic:` lines and,
  at the end, the frames read, the time and the DMA overflows.

### Transcription and dictation

Step 20g (2026-11-30).

- **The Hub transcribes.** A thread of its own sends each stored voice
  memo's WAV to an OpenAI-style `audio/transcriptions` endpoint
  (`ESP200_HUB_STT_URL`, `_KEY`, `_MODEL`, optional `_LANGUAGE`; the
  owner's choice is Aqua Voice's Avalon, OpenRouter's
  `openai/gpt-4o-mini-transcribe` stands in until it is set up), keeps the
  text as `ID.transcript.json` beside the capture, which stays as the
  device sent it, and then hands the memo to the agent with its text.
  Failures are tried again after 30 s, doubling to an hour; dictation goes
  before other memos. A memo with nothing said is kept but not handed on.
  Measured from the dev machine: 1 to 2 s for 4 to 12 s of English or
  Japanese.
- **Dictation** (Ctrl+D in the editor, Edit, Dictate) is a voice memo of
  the capture app marked `"use":"dictation"`. When it stops, the capture
  app saves it, sends it at once and starts `e200_transcript` (upload.c),
  a worker that asks `GET .../ID/transcript` each second: 404 (the upload
  is still on the way) and 202 (being transcribed) are asked again, 200
  brings the text, anything else or 60 s plus the audio's time over a slow
  relay ends it. The editor polls through `e200_app_dictation` (app.h),
  which the main loop points at the capture app, and puts the text at the
  cursor as one undo step, after the input method has finished anything
  being composed; in another note than the one dictated in, into the
  clipboard. The memo is a capture whatever happens, so a dictation that
  fails (offline) still reaches the agent later.
- On the CoreS3-SE (2026-11-30, a quiet room): Ctrl+D, 4.3 s, Ctrl+D; the
  first ask came before the upload (404), then the audio and the capture
  were stored, two 202s, and the (empty) text about 3 s after the upload.
- `E200_SIM_MIC=FILE.wav` makes the simulator's microphone play a file in
  real time, and `--keys` works in its window's run (one key every 30 ms,
  `Wait` a second), so a dictation can be run end to end with known
  speech: `SDL_VIDEODRIVER=dummy E200_SIM_MIC=speech.wav esp200-sim
  --config FILE --keys 'Ctrl+End Ctrl+D Wait*5 Ctrl+D Wait*10 Ctrl+S'
  --exit-after-ms 22000 note.md`. Checked that way in English and Japanese.

### Long recordings

Step 20h (2026-11-30). The recording keys (`E200_KEY_REC_ON`, `_OFF`:
F23 and F24, the slide switch's two positions) go to the capture app's
`record` through the host, whatever is in front. A switch gives a state,
not a toggle, so two keys: on when on does nothing, as off when off.

- **Format.** Ogg Opus (`oggopus.c` over libopus 1.5.2 in `third_party/opus`,
  fixed point on both targets, `cmake/opus.cmake`), 16 kHz mono, 16 kbit/s
  VBR, complexity 3, 20 ms frames, a page about every second. An hour is
  about 7 MB instead of WAV's 115 MB. Decoded and transcribed, the test
  speech came back word for word in English and Japanese.
- **Cost on the CoreS3-SE** (`CONFIG_ESP200_OPUS_BENCH`, 240 MHz, encoder's
  stack in PSRAM): a 20 ms frame takes 7.6 ms at complexity 0, 9.9 ms at 3,
  13.1 ms at 5 and 19 ms at 8 (16 and 24 kbit/s alike): complexity 3 is
  half a core. The encoder's state is 24.5 KB (in PSRAM) and its stack
  peaks at 27 KB, so the writer thread gets 40 KB in PSRAM
  (`e200_recorder_stack_hint`, `e200_hal_slow_stacks`). A 57.7 s recording
  with typing in the capture box meanwhile: no I2S overflow, 921,920
  samples, 90 KB; internal RAM at its lowest 39.7 KB.
- **Measured on the PPK2 bench** (2026-11-30, 5 V in, no USB data, the
  owner's settings with the tailnet). A 25.5 min recording (speech from a
  podcast, two bookmarks, a capture typed meanwhile): 24,453,440 samples in
  1,528,366 ms, no overflow; three segments (1.21, 1.21, 0.66 MB) decoding
  to 9,600,000 + 9,600,000 + 5,253,440 samples, the microphone's count
  exactly, so nothing is lost or doubled at a segment's end; ffmpeg joined
  them in 32 s; slices across the first cut transcribed cleanly. The
  board stayed out of light sleep and standby throughout, and went idle and
  dropped Wi-Fi as usual. Current at 5 V:

  | | not recording | recording |
  |---|---|---|
  | active | 47 mA | 108 mA |
  | idle, Wi-Fi on | 35 mA | 85 mA |
  | idle, Wi-Fi off | 10.5 mA | 65 mA |
  | the 25.5 min as a whole | | 77 mA (0.39 W) |

  The upload after it (3 MB) averaged 90 mA for about 30 s. Most of the
  extra 55 mA is the CPU held at 240 MHz for the whole recording (the
  transfer lock), not the encoding (half a core). Power cuts (the PPK2's
  output off): a recording cut at about 75.5 s came back with 74.0 s, its
  bookmark and `"interrupted":true`; a memo cut at about 20.3 s with
  20.0 s.
- **Files.** The recorder (`e200_recorder_open`) writes `ID.000.opus`,
  `ID.001.opus`... in `pending`, each ten minutes long and finished (last
  page, sync, rename from `.part`) as the next begins; up to 12 hours.
  Pages reach the card at each 2 s sync, so a power cut loses about a
  second; at the next start `e200_oggopus_repair` trims the file to its
  last page whose CRC checks, and the recording gets its capture with
  `"interrupted":true`.
- **Bookmarks.** The memo key while recording appends `{"at_ms":..,
  "unix_ms":..}` to `ID.bookmarks.jsonl` and syncs it at once, and the
  capture lists them. Dictation waits while a recording runs; the memo or
  dictation running when the switch goes on is finished first.
- **Sending.** Segments go to `.../ID/audio/NNN` in order before the
  capture; the Hub answers 424 to a capture whose segments it lacks. The
  Hub joins them with ffmpeg into `ID.ogg` and posts that to
  the meeting service's `/api/upload/` with the ID as `client_ref`
  (`ESP200_HUB_MYVAULT_URL`, `_KEY`), then hands the recording to the agent
  with the meeting's ID and the bookmarks in local time; without that service
  it hands it on at once, saying it was not transcribed.

Known limits: segments are sent only after the recording ends; the device
stays at full speed while recording (no light sleep), about 55 mA more
than idle (above; holding full speed only while a frame is encoded, with
light sleep merely blocked between, would save part of it, not tried); a
power cut loses about 1.5 s, not the 1 s the 2 s sync suggests; a
recording made 2.7 min after another ended was stamped 18 s early (its ID
and bookmarks; captures before and after had the right time, and nothing
set the clock between; the board's uptime runs about 5% fast in light
sleep on the internal RC slow clock, `RTC_CLK_SRC_INT_RC`, perhaps
related; not yet reproduced); dictated text goes in at the cursor with no
space after the sentence before it; the badge covers part of the status row
on narrow screens; bookmarks have no note of their own; a capture's text is at most 64 KB; the box has no clipboard or Find; a
capture made over the terminal or Filer says only the app's name; the
device's Wi-Fi is off in short idle, so captures wait until it comes back
with the next keys; memos are WAV (about 1.9 MB a minute) until Opus is
measured (20h); nothing on the device shows captures once sent (they are
the Hub's and the agent's from then on).

## AI Editor

Step 14 (2026-12-01): a conversation with Hermes beside the note. Hermes,
the agent on the dev machine, answers through the Hub, which holds
Hermes's key; the device holds only its own Hub key. Hermes only reads
here: its API server has the read-only toolsets `esp200_read` (the
plugin in `server/hermes/esp200-read`: the wiki, Hermes's memory folder,
the Hub's captures, the meeting service's search), `session_search`, `todo` and
`web`, and no terminal, code or file writing.

```
Notes ─ chatpane.c ─► chat.c (worker) ── POST /v1/chat ──► Hub ── /v1/chat/completions ──► Hermes
          │  ▲              SSE: esp200.session, esp200.tool,        X-Hermes-Session-Id
          │  └── text ◄──── text chunks, ": keepalive", esp200.end/error
          ▼
     chatlog.c ─► chat/YYYY-MM-DD HHMM title.md (safefile, after each answer)
```

- `chat.c` is the client: one question at a time on a worker thread, a
  new connection each (`Connection: close`), the body cut on character
  boundaries to the Hub's limits. `e200_stream` (completion's decoder)
  reads the SSE event names. The answer's leading blank lines are left
  out; 32 KB are kept. It gives up after 120 s with nothing and 60 s of
  silence once the answer has started (the Hub's keepalive comes every
  15 s). Cancel (Esc, a newer question) hangs up, and the Hub then hangs
  up on Hermes, which stops the turn.
- `chatlog.c` keeps the transcript as Markdown turns (`**You** 10:41`,
  quotes as `> path:line` blockquotes, `**Hermes** 10:41`, a failure as
  `*(Stopped: why)*`) and saves it with the session in its frontmatter
  and a `/resume --all` line for Discord. In memory it is cut, whole
  turns already saved, past 64 KB; a save keeps the file's turns as they
  are (edits made in the editor survive) and adds the new.
- Keys: Ctrl+F7 and Ctrl+F2 borrow Filer's F7 (the other window) and F2
  (Copy) with Ctrl, since Memo's F-keys are all taken; F10 sends as in the
  capture box. Fn+5 is App5 (F17), the first app key past the apps
  listed with keys (Setup, listed fifth, has none, so that it does
  not take Fn+5), which the host gives to the app that takes it; on the Tab5
  Keyboard it is Sym+% (`tab5kbd.c`), beside Sym+& for the launcher.
  The help page is Notes' `conversation`.
- `chatpane.c` is the pane: a title row (session, state), the transcript
  (a read-only editor that follows the log as it grows), the question
  with its own input method, and quotes from the note waiting above it.
  Notes (`app_editor.c`) places it (side by side from 77 columns, else in
  the note's place), gives it the keys (Ctrl+F7, Fn+5 through the host's
  `app_key`), moves text with Ctrl+F2 (one undo step into the note), and
  asks for no completion while an answer streams.
- Offline: a question asked with the network down is refused at once
  (`Offline`, the question kept); an answer arriving is given up after
  10 s without the network, what came kept. Before deep standby the
  checkpoint stops an answer arriving (saved as stopped) and writes the
  question being typed, the conversation and the pane's place to
  `.esp200/chat-draft.txt`, which the next start takes back.

Measured on the CoreS3-SE on the PPK2 bench (UART console through the
XIAO, Wi-Fi, the tailnet direct to the dev machine, the dictionary open),
2026-12-01; times from the question being sent:

| Case | Result |
|---|---|
| First question, new session, 3 tools | Hub connection 11 ms, session event 80 ms, first text 8.8 s, end 9.4 s |
| Continued session, about 1000 Japanese characters, no tools | first text 7.7 s, the rest streamed over 8.7 s (2962 bytes) |
| A question typed in kana, converted (0.7 s) and sent | first text 4.9 s, end 5.0 s |
| Esc while Hermes is in a tool | the device hung up at once; the Hub saw it at 19.8 s (its next keepalive) until it watched the socket, then at the same moment (4.4 s) |
| Wi-Fi off, then a question | before the change: `Hub offline` after 7.2 s; after: `Offline` at once, the question kept |
| Wi-Fi off during an answer | before: `Timed out` 60 s after the last text; after: `Offline` 10 s after the drop; text kept (1148 and 1403 bytes) |
| Deep standby with a question half typed | the pane, the conversation and the question back after the wake (editor ready 1.2 s after it) |
| Deep standby during an answer | stopped at the checkpoint (554 bytes kept, `*(Stopped)*`), shown after the wake |
| Memory | the chat worker's 8 KB stack (internal) kept 5.9-6.0 KB spare; internal heap free about 58 KB during a question, lowest since start 39.8 KB, largest block 31.7 KB; editor task 7.2 KB spare |

Hermes holds the sessions the device makes, titled by the Hub
(`ESPuur200 01a22e85: What is Opus? One sentence.`), and the owner continued
the board's conversation on Discord with `/resume --all <session>`
(2026-12-01). Resuming moves the session to Discord: Hermes's API server then
refuses it (`permission_denied`), which stranded the device's
conversation in the field the same day. The Hub now asks again in a new
session when that happens and tells the device the new ID. Hermes's own time
dominates: the device and the Hub add tens of milliseconds.

## Setup app

`app_setup.c` (`setup_app.h`) is the 200LX's Setup for the device: it
lists the settings a user may want to change without the USB console, and
writes them back into the settings file. The Connectivity Pack's Setup
(checked in DOSBox, 2026-12-01) has Display, Printer, Comm, Date/Time and
International; the palmtop's (User's Guide, chapter 21) adds the Owner's
Topcard, sound, memory, battery and sort order. Of those, the date and
time formats, setting the clock, the power timeout and the owner's card
apply here; the system password, which the palmtop set with the DOS
`PASSWORD` command, became the lock (below). Printer, ports, colours,
number punctuation, memory and battery have nothing to set on this device.

- **What it lists**, under headings: Wi-Fi (the four networks, name and
  password); Clock (Date, time; `E200_DATE_FORMAT`, `E200_TIME_FORMAT`,
  `E200_TZ`); Keyboard (`E200_KEYBOARD`, `E200_KEYBOARD_SOURCE`); Power
  (`E200_SCREEN_OFF`, `E200_STANDBY`); Lock (`E200_PASSWORD`,
  `E200_LOCK_AFTER`); Owner (`E200_OWNER_NAME`, `_CONTACT`, `_NOTE`);
  Completion (`E200_COMPLETE`, `OPENROUTER_API_KEY`, `E200_MODEL`); Hub
  (`E200_HUB_URL`, `E200_HUB_KEY`); Tailnet (`E200_TAILNET`,
  `E200_TAILNET_AUTH_KEY`, `E200_TAILNET_NAME`). A choice steps through
  its values (Enter, Space, Left and Right): the power and lock times are
  a few fixed values (30 s to 10 min, 5 min to an hour, 1 min to an hour,
  and Never or At start only); a value in the file that is not one of
  them is shown as it is. Text, keys and networks open a dialog. A value
  typed is checked with `e200_settings_set` on a scratch copy, so the app
  takes what the parser takes; one refused keeps the box open with the
  reason on the status row. An empty text takes the name out of the file,
  for its default. `e200_setup_app_choose` picks a row by its name in the
  file, for the tests.
- **Keys are never shown.** The app reads the file into a scratch
  `e200_settings`, keeps of each key and password (the lock's included)
  only whether it is set, and wipes the copy. The list says `Set
  (hidden)`; the box for a key opens empty with the field shown as stars
  (the dialog's `secret`), and an empty field keeps the stored key. Clear
  takes it out. A key typed is held until saved or dropped, then wiped;
  nothing is logged. The test suite checks that no stored key is anywhere
  in the app's memory. A network's empty password keeps the stored one
  while its name is unchanged; with a new name it means an open network,
  since the old password belongs to another network.
- **The clock** (`I_CLOCK`) is not in the file: its row shows the time
  now (`e200_setup_app_set_clock` gives `e200_hal_unix_time`), drawn
  again as the minute moves on, and its box takes a date and a time in the
  formats in use (`e200_datefmt_parse_date`, `_parse_time`), made a time
  with `mktime` in the time zone set, and sets it at once with
  `e200_hal_set_time`: `settimeofday` and the RTC on the board (the next
  SNTP sync sets both again), an offset on `e200_hal_unix_time` in the
  simulator.
- **The time zone** (`E200_TZ`, a POSIX `TZ` rule, which is all newlib and
  picolibc's `tzset` read: there is no zone database on the device) is
  chosen from a list of places (`tzones.c`: about forty, each with
  tzdata's POSIX footer as of 2026 and its offsets for the list, names in
  plain letters rather than `<+03>` to stay within what every libc
  parses), drawn over the app's list (`picking`); Other... opens the text
  box. `settings.c` checks a rule with `e200_tz_valid` (names, offsets,
  `Mm.w.d`, `Jn` and `n` dates with times), so a zone name such as
  `Europe/Paris`, which `tzset` would quietly take as UTC, is refused.
  The clock's row and box add the zone's abbreviation (`strftime` `%Z`).
  Like the other settings it is used after a restart; the clock box until
  then works in the zone running, which it names. Rules hold for today's
  dates only: times before a country's last change of rules show with
  today's rule.
- **Writing** (`e200_settings_update` in `settings.c`): the whole file is
  read (64 KB at most), and the first line naming each changed key takes
  its new value (an `export ` prefix kept), later ones are dropped, a key
  not there is added at the end; comments, blank lines and unknown names
  stay. A value with blanks at its ends, or quotes at both, is written in
  double quotes, which the loader takes off; a line break is refused, so a
  value cannot add a line of its own. The new file replaces the old in one
  step (`safefile.h`; FAT on the `settings` partition included), mode 600
  on the desktop. The buffer read is wiped.
- **When changes apply**: the board reads the settings at start (Wi-Fi in
  `hal_net.c`, the keyboard in `keyboard.c`, the tailnet, the apps, the
  formats, the power timeouts and the lock in `app_run.c`), so the app
  offers Restart after saving where `e200_hal_can_restart` says the target
  can. The restart checkpoints every app first (the editor's session, so
  unsaved text comes back as after deep standby) and calls
  `e200_hal_restart` (`esp_restart`). The simulator cannot restart: it
  says the settings are used at its next start. Changes not saved wait
  while another app is in front; closing the app (F6 in the launcher, the
  program closing) asks Yes, No or Cancel. When it comes to the front with
  no changes waiting it reads the file again, as the console may have
  replaced it.
- **On the host** it is listed after Filer and opened with S, but has
  `no_app_key`: the app keys count only the apps that have one, so Fn+5
  is still the conversation.
- Not listed: the API URL, the reasoning effort, the completion delay,
  the wrap column, the SSH host and key file, the device name and the
  tailnet's test settings. They stay in the file, kept as they are.

### Date and time formats

`datefmt.c` (`datefmt.h`) holds the date style and the 12 or 24 hour clock
for the whole program; `app_run.c` sets them from the settings at start
(ISO and 24 hours until then, and in the tests). Six styles, the
200LX's choices that give a whole date with the year in four digits, plus
the year-first slash form common in Japan: `YYYY-MM-DD` (the default),
`YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`. They
are for what a person reads and types: the launcher's clock
(`e200_datefmt_when`; with a two-digit year when the whole date would cut
its title short, as `DD-MMM-YYYY` with a 12-hour clock does on the
CoreS3-SE), Filer's columns (`_date_short` with a two-digit
year, 8 or 9 cells, and `_time_short`, 5 or 6: the time column drops
sooner on a narrow window), Calc's calc line and Date Arithmetic, the lock
screen and Setup's clock. Dates in files for programs (conversation logs,
capture stamps, `rnote` names) stay ISO whatever the choice.

Calc follows HP Calc, which takes its date numbers from the 200LX's Setup:
`e200_datefmt_set` sets `e200_dec_set_date_order`, and `decmath.c` reads
and makes dates as YYYY.MMDD, DD.MMYYYY or MM.DDYYYY (six places shown on
Date Arithmetic's screen for the last two). Date Arithmetic, the Solver's
DATE, DDAYS and CDATE all go through `e200_dec_date_split` and `_make`, so
they follow together. Dates kept in Calc's state file are numbers, so the file
records the order they were written in (`date_order ymd|dmy|mdy`; a file
without it is year first, as before), and `e200_calc_load` converts DATE1
and DATE2 into the order in use (`e200_dec_date_reorder`). Seen on the
board 2026-12-01: dates saved as 2026.1128 came back as 28.112026 after a
change to `DD-MMM-YYYY`, and back again after the change was undone.

## Lock

`lock.c` (`lock.h`), after the 200LX's password protection (User's Guide
1-4): with `E200_PASSWORD` set, the run loop starts locked, and locks again
after `E200_LOCK_AFTER` minutes without a key (0: only at start) or at
Ctrl+Alt+Enter (the 200LX's ON+Enter, Ctrl+Alt standing in for ON as for
the brightness). Every start asks, so deep standby and the power key,
which end in a start, ask too; short idle does not by itself.

- Every key goes to `e200_lock_key` before the host (after the brightness
  chord). While locked it takes all of them except Quit (the simulator's
  window) and RecOff (a recording's switch, so that the switch and the
  recording do not disagree after unlocking): printable ASCII is typed,
  Backspace and Esc edit, Enter compares (all of both, whatever differs).
  The screen is `e200_lock_render`'s: the owner's card, the time and the
  password as stars. The apps beneath keep their ticks (sending,
  recordings, completion's replies).
- After three wrong tries each try waits, 5 s doubling to 5 min, keys
  dropped meanwhile; `e200_lock_tick` asks for a redraw as the wait counts
  down. The password is kept in `e200_lock` from the settings (which
  `app_run.c` wipes) and wiped when the run ends; what is typed is wiped
  after each try.
- It is deliberately light: the password is plain in the settings file, on
  the board in `/flash`, and the console can still copy settings, read the
  screen dump and send bench commands. It keeps casual hands off. Scripts
  that type over the console meet the lock like a person does, so a bench
  board should run without a password.
- `sim/main.c`'s screenshot path has the lock too (keys through it, its
  screen while locked), with the formats and the owner's card, so they can
  be seen without a window.

### Owner's card

`E200_OWNER_NAME`, `_CONTACT` and `_NOTE`, after the 200LX's Topcard (name,
title, company, shown when no application was open): on the lock screen,
all three, the name in bold; in the launcher, name and contact on one bold
line above the network's, only when every row of icons still fits.

## Settings and the API key

Settings are `KEY=value` lines in a text file, with `#` for comments, the
same form as a `.env` file:

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

An optional `export ` prefix and matching quotes around the value are
taken off. Lines that cannot be understood are skipped, and so is a value
that does not fit, keeping the default. `settings.env.example` at the top
of the repository has every name with its default. The core knows these
names (`core/src/settings.c`, one parser for both targets); each is
described in the section given:

| Name | Values (default) | Target | Described in |
|---|---|---|---|
| `OPENROUTER_API_KEY` | the key (none: completion off) | both | this section |
| `E200_MODEL` | a model name (`openai/gpt-6-luna`) | both | Text completion, "Request" |
| `E200_API_URL` | a chat completions URL (OpenRouter's) | both | Text completion, "Request" |
| `E200_REASONING` | an effort, or `off` to leave the field out (`none`) | both | Text completion, "Request" |
| `E200_COMPLETE` | `on`/`off`, `1`/`0`, `true`/`false` (`on`) | both | Text completion, "When a suggestion is asked for" |
| `E200_COMPLETE_DELAY_MS` | 0 to 60000 (`400`) | both | Text completion, "When a suggestion is asked for" |
| `E200_TZ` | a POSIX `TZ` rule, checked (the desktop's; UTC on the device) | both | App launcher; Setup app, "The time zone" |
| `E200_SSH_HOST` | `user@host[:port]` (none) | both | Terminal, "SSH client" |
| `E200_SSH_KEY` | a private key file (none) | both | Terminal, "SSH client" |
| `E200_WIFI_SSID`, `_2` to `_4` | 1 to 32 bytes (none: offline) | device | Device platform and acceptance gates, "The network" |
| `E200_WIFI_PASSWORD`, `_2` to `_4` | empty, 8 to 63 characters or 64 hex digits (empty) | device | Device platform and acceptance gates, "The network" |
| `E200_KEYBOARD` | `us` or `jis` (`us`) | device | Device platform and acceptance gates, "The keyboard" |
| `E200_KEYBOARD_SOURCE` | `any`, `i2c`, `ble`, `none` (the build's) | device | Keyboard sources |
| `E200_TAILNET` | `on`/`off` (`off`) | device | The tailnet through MicroLink |
| `E200_TAILNET_AUTH_KEY` | `tskey-auth-...` (none) | device | The tailnet through MicroLink |
| `E200_TAILNET_NAME` | a DNS label (`esp200`) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST` | `host:port` (none) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST_EVERY` | seconds, 1 to 3600 (`10`) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST_RELAY` | `on`/`off` (`off`) | device | The tailnet through MicroLink |
| `E200_DATE_FORMAT` | `YYYY-MM-DD`, `YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`, any case (`YYYY-MM-DD`) | both | Setup app, "Date and time formats" |
| `E200_TIME_FORMAT` | `24h` or `12h` (`24h`) | both | Setup app, "Date and time formats" |
| `E200_SCREEN_OFF` | seconds, 0 (never) to 3600 (`60`) | device | Power states |
| `E200_STANDBY` | minutes, 0 (never) to 1440 (`15`) | device | Power states |
| `E200_PASSWORD` | printable ASCII, up to 63 (none: no lock) | both | Lock |
| `E200_LOCK_AFTER` | minutes, 0 (only at start) to 1440 (`0`) | both | Lock |
| `E200_OWNER_NAME`, `_CONTACT`, `_NOTE` | up to 63 bytes each (none) | both | Lock, "Owner's card" |

The simulator reads the device-only names without using them, so one file
serves both. docs/user/User-Getting-Started.md, "Every setting", lists them for the user.

The file is kept apart from the notes. The vault is synced to other
machines, so a key stored in it would travel with the notes.

| Target | Location |
|---|---|
| Simulator | `~/.config/esp200/settings.env` (or under `XDG_CONFIG_HOME`), readable by the user only (mode 600); the simulator warns if others can read it. `--config FILE` names another file and `--no-config` reads none. |
| Device | `/flash/settings.env`, in the `settings` FAT partition on internal flash. `tools/device_settings.py` writes it over the USB console (see "Device port: settings and the key"). |

- The hardware layer names the file, as it names the vault root. The core
  reads it with the C standard library, so one parser serves both targets.
- `OPENROUTER_API_KEY` in the environment takes precedence over the file.
- The Setup app (above) writes the file on the device and in the
  simulator; `tools/device_settings.py` still copies a whole file over the
  console, with the SSH key.
- The key and the Wi-Fi password are never logged and never drawn. It is held by the completion
  client only, and wiped from memory when the client is freed.
- With an `http://` endpoint the key travels unencrypted. That is meant for
  the tests and for a proxy inside a private network.
- Tests use a made-up key and a stub server on the local machine. They
  never contact OpenRouter, and the simulator's own tests run with
  `--no-config`.
- The key should be one made for this device alone, with a spending limit,
  so that a lost device costs little and the key can be revoked by itself.

## Display profiles

A profile names a panel: its size in pixels, a default font and flags such as
"slow refresh" for e-paper. Built-in profiles cover the panels under
consideration and the development boards used to try layouts. The simulator
also accepts any `WIDTHxHEIGHT`.

## Testing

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
  `E200_SCREEN_DIR` set it writes its screens there as PBM. Jobs with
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
  the board's real FAT stack (see the CoreS3-SE storage notes).

## Direction

Planned, in execution order (hardware behavior is not yet validated):

1. **Dependable offline Japanese writing on the CoreS3-SE.** Bring up the
   display, input, SD storage and dictionary. Verify save recovery, cold and
   warm conversion latency, input responsiveness and sleep/resume behavior.
2. **Connected hardware feasibility.** Measure completion on Wi-Fi and run a
   minimal MicroLink compatibility test, including a relay path and reconnects.
   Stress the editor, dictionary, BLE keyboard, display and TLS together with
   MicroLink before committing to full integration. Done for the spike on
   2026-11-20 ("The tailnet through MicroLink" below): it works on the
   pinned v6.1.1 with two build settings, but the device could not open a
   relayed connection to an idle peer, and internal RAM was tight. Both
   fixed in step 12 (2026-11-29, same section), and the tailnet is in the
   CoreS3-SE's usual build.
3. **Editor features.** Search, backlinks and heading navigation: built
   2026-11-29 (step 11, "Search, backlinks and headings"), with jumps to a
   `#heading`, task boxes, hanging list items and quotes, and linked-note
   context for completion. The conversation beside the note is built
   (step 14, 2026-12-01, "AI Editor" above): Hermes through the Hub rather
   than a language model directly, streamed answers taken into the note
   with Ctrl+F2, each conversation saved as a note. Dictation is built too
   (step 20g, "Capture"). Later, completion in the middle of a line.
   Whole-sentence LLM conversion (step 6) was built ahead of this order, in
   the simulator; it is checked on the device with completion in item 2.
4. **App host and launcher**, before more apps. A small host owns the
   apps behind one interface (keys, tick, drawing, a checkpoint for deep
   standby, the unsaved-changes question) and the keys every app shares;
   the editor and the terminal move onto it unchanged, then a launcher
   after the HP 200LX's Application Manager (see "Function keys"). Done
   2026-11-20: the function-key conventions, the host ("App host") and the
   launcher ("App launcher").
5. **RPN calculator.** Decimal arithmetic, then its equation solver. The
   core and its app are built (2026-11-26, "Calculator"); the math
   functions are in the core (9a, 2026-11-28), and putting them in the
   app, the rest of HP Calc's applications and the Solver come next. The
   SSH terminal (step 7) was built in the simulator ahead of this order.
   On the device it logs in over the tailnet since 2026-11-25 (libssh2 on
   mbedTLS, "SSH on the device"); a memory check with everything else
   running (completion and Japanese input with a shell open) is still to
   do.
6. **File sync** through a server-side file interface, after specifying and
   testing conflict handling and interrupted-transfer recovery.
7. **Memo's menus and keys in the editor** (step 18, planned 2026-11-26
   after comparing the editor with Memo of the Connectivity Pack). In
   order: (a) Alt alone and the Menu key open a menu bar on every
   keyboard, a menu toolkit in the core, every editor command in Memo's
   menus, Memo's function keys (F2 Bold, F3 Underline, F4 Find, F5 Find and
   Replace, F7 Promote, F8 Demote), with completion, the font size, the
   file browser, Back and Close moved into the menus; (b) Find, Repeat
   Last Find, Find and Replace and Goto Line in boxed dialogs, as a dialog
   toolkit; (c) typeover, word movement, Memo's exit box and status
   indicators; (d) View options, Save As, Insert File, New, the notes used
   last, a right margin on wide screens; (e) help pages after Memo's, then
   menus for the other apps. See "Menus" for what is built.

### Device platform and acceptance gates

Use ESP-IDF in C with its integrated FreeRTOS and no Arduino layer. The
version pin is v6.1.1 (v6.1 until 2026-11-16, moved for a fix to the BLE
keyboard host); v5.5.6 is a fallback candidate requiring its own
component/API validation. Keep the portable core as a shared component and
reuse the host source list and font generation. Zephyr is worth revisiting
if other MCU families become a concrete requirement; standalone FreeRTOS
would add platform integration work without a current benefit.

The port lives in `port/`. `port/components/e200core` is the core as an
ESP-IDF component: it takes its source list and font generation from
`cmake/e200core.cmake`, the same file the top `CMakeLists.txt` uses, so a
new core file reaches both builds or neither. `port/components/e200port`
is the port code every board shares (split out 2026-11-24): the start-up
(`main.c`), keys from the console and the keyboards, Wi-Fi and TLS, the
uploads over the console, the flash partition, the storage checks, power
states and the tailnet, with the Kconfig options and the pinned registry
components. Each board is an ESP-IDF project beside it (`port/cores3`, and
`port/waveshare5` for the Waveshare 5 inch board) whose `main` component
holds only that board's own files: `board.c` (power and I/O start-up, and
the I2C bus the keyboard is on), `hal_display.c` and `storage.c` (the SD
card). `e200port/port.h` is the boundary: it lists what each board
defines, and a board without something (a power key, a switch on the
card's supply, a battery gauge) returns `ESP_ERR_NOT_SUPPORTED` or the
value given there, so the shared code carries on without it. Calls between
a board's own files are in its `board.h`. Both port components are linked
as whole archives, because each calls the other and the core, which links
after them, calls them both. The core is compiled as GNU C11
with the desktop warnings except `-Wpedantic`, which ESP-IDF's own libc
headers trip, and ESP-IDF's `-Werror`. Its system headers must exist on
both: `<sys/poll.h>`, not `<poll.h>`, which ESP-IDF lacks.

On the CoreS3-SE the configuration sets 16 MB flash, the 8 MB quad PSRAM
added to the heap, the console on USB Serial/JTAG, a 1 kHz tick and a
16 KB main-task stack. The partition table gives the app 4 MB and a 1 MB
FAT partition named `settings` for the settings, learned conversions and
the terminal's files; the rest of the flash is spare. FatFs has long names
(up to 255 characters, buffer on the heap) and UTF-8 at its API, so note
names can be Japanese.

Storage (the card in `port/components/e200port/storage_sd.c`, with each
board's slot and SPI bus in its `storage.c`, and the flash partition in
`port/components/e200port/storage_flash.c`): the SD card is mounted at
`/sdcard`, the storage root, and the `settings` partition at `/flash`,
through wear levelling; it holds `settings.env`, `learn.tsv`, `ssh_config`,
`ssh_key`, `ssh_key.pub` and `known_hosts`, and is formatted if it has no file system (the card
never is). A board without a mounted partition reports no settings
file. When no card is found at start-up, the editor still runs and saving
fails; the mount is tried again each time the editor starts.

The card shares SPI2 with the LCD (SCK G36, MOSI G37, MISO G35, CS G4,
20 MHz). G35 is also the LCD's D/C line. esp_lcd in ESP-IDF 6.1 enables
the D/C output only for the length of each LCD transaction (its pre- and
post-transaction callbacks), and the SPI driver never runs two devices'
transactions at once, so the bus is set up with G35 as MISO and nothing
else is needed. The card's CS is driven high before the bus starts, so the
card never takes LCD traffic for commands.

On the Waveshare board the card is alone on SPI2 (MOSI G11, SCK G12, MISO
G13, 20 MHz) and its CS is the CH422G's EXIO4, held low from start-up on,
as Waveshare's demo does: switching it over I2C for each transfer would be
far too slow, and nothing else is on the bus. The slot is described to
`storage_sd.c` with no CS pin. With CS always low the card never sees the
clocks with CS high that an SPI host sends before CMD0, and its supply stays
on across a restart of the chip, so it kept whatever state it was in: the
first mounts failed with a CRC error on a command and then with no answer
to CMD0. `storage.c` therefore raises CS through the CH422G and sends 128 clocks
before each mount, and with that the card (a 488 MB SD v1 card, FAT16)
mounts in about 210 ms. That was not enough for resets during saves: with
the card still selected and powered, a reset in the middle of a write left
it in that write, and a directory sector of `e200test` was found reading as
0xFF, after which every save there failed. So before each mount the port
now also, with CS low, sends 600 bytes of 0xFF (a block the card was still
receiving is completed and refused, as its CRC, on since the last CMD59,
does not match), then the stop token 0xFD (ending a multiple-block write;
an idle card takes it as an unknown command and refuses it), then clocks
until the card has sent eight 0xFF bytes in a row. On a freshly formatted
card, 40 resets during saves then gave 0 failures (saves of 16-64 KB, median
107 ms, longest 198 ms). Without a way to cut the card's supply, a crash in
the middle of a write is the case these steps exist for; a real power cut
(the battery switch) takes the card down with the chip, as on the
CoreS3-SE. The slot's supply cannot be switched, so the storage checks'
card removal does not run there. With the card mounted, internal RAM after
the first flush is 70,263 bytes free (minimum 39,780), about 13 KB less
than without it.

The Tab5 Keyboard on the Waveshare board is on the terminal block's SDA
and SCL, which reach the board's bus (G8/G9) through an NDC7002N level
shifter set to 3.3 V by jumper H8, and is powered from its VOUT (3.3 V as
shipped). The board has no free GPIO for its interrupt line, so for now
`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO` is -1: the keyboard is read every
5 ms, and only the reset button wakes the board from deep standby; the
touch panel stays on its socket H1. The line to use later is G15, the CAN
transceiver's TXD: the TJA1051T/3 (U12) has its logic side at 3.3 V (VIO on
3V3), TXD is an input with a pull-up to VIO, and G15 is an RTC GPIO, so it
can both signal reports and wake the board. The wire goes to U12 pin 1 on
the board's underside, or the module's IO15 pad; CAN is then unusable and
its termination switch should stay off (`hardware/case/README.md`,
"Wiring", has the details and the other candidates). G0, the BOOT button,
cannot serve: it is a panel data line and a strapping pin. Checked on the board
(2026-12-04): the keyboard answers at 0x6D beside the touch controller,
the clock and the I/O expander; letters, digits, shifted symbols and Enter
type as on the CoreS3-SE, and a key brings the backlight back after the
60 s screen-off. With no interrupt line the 5 ms poll also wakes the chip
from light sleep 200 times a second; its cost is for W7 to measure.

The slot has no card-detect line, and ESP-IDF's disk driver never
initialises a card again, so a card pulled out and put back would stay
dead. The port registers its own FatFs disk driver for the card: the
status FatFs asks for on each call sends CMD13, and a card that does not
answer, or whose transfer has failed, is reported "not initialised";
FatFs then asks to initialise it, the port runs the card's start-up again,
and FatFs mounts the volume afresh, so a card put back is read from
scratch and files open across the change report errors. A failed transfer
is retried once after initialising the card again: after a cut in its
supply, a card was seen to fail its first writes, and to answer CMD13
while failing every transfer, until it was initialised again. Looking for
a card that is not there takes about 3 s (ESP-IDF's wait for the card to
finish starting), so after a failed attempt the port does not look again
for 2 s and calls fail at once; a card put back is found by the first
access after that.

Bench checks on the real FAT stack are built in behind
`CONFIG_ESP200_STORAGE_TEST` (`storage_test.c`, read by
`tools/storage_test.py`), all in `e200test` folders: overwrites, each
leftover state, card removal (the SD slot's supply, the AXP2101's ALDO4,
switched off and on, also in the middle of saves) and full storage (the
flash partition, filled). `CONFIG_ESP200_STORAGE_TEST_LOOP` instead saves
one note endlessly, a new self-checking version each time, so that the
board can be reset or have its power cut at any moment and the note
checked at the next start; the start also reports the folder as broken if
it holds anything but the note and the safe save's two side files. Real power cuts checked on 2026-11-26 on the
PPK2 bench (`storage_test.py --watch` through the bridge, `ppk2.py cycle`
every 4-9 s, the output off 1 s; saves of 16-65 KB taking 95-220 ms): 31
starts, the note whole every time, 24 at the last version saved and 7 at
the one being saved when the power went.

The CoreS3-SE's display path (`port/cores3/main`): `board.c` opens the
internal I2C bus (SDA G12, SCL G11), switches on the AXP2101's LDOs for the
LCD and the SD slot, sets up the AW9523B expander and pulses the LCD reset
on its P1_1; the backlight is the AXP2101's DLDO1, switched on only after
the panel has been cleared. Its brightness has nine levels, one per 0.1 V
step of DLDO1 from about 2.5 V (below that the LEDs go dark) to 3.3 V;
level 7 (3.1 V) was the fixed level before it could be changed and is the
default. Ctrl+Alt with + or - (or = and _, as a chord's character comes
without Shift) steps it, after the HP 200LX's ON with + and - for contrast,
Ctrl+Alt standing in for ON. The run loop (`app_run.c`) takes those keys
before the app host, so they work in every app and question and never
reach the terminal's remote program, and calls `e200_hal_brightness`.
`hal_display.c` keeps the level in NVS (namespace `e200`, key `bright`),
read at start-up; erasing the `nvs` partition sets it back to 7. The
simulator returns -1 and leaves its window alone. Checked on the CoreS3-SE with the Tab5
Keyboard 2026-11-21. `hal_display.c` drives the ILI9342C through
esp_lcd's SPI panel IO on SPI2 at 40 MHz (SCK G36, MOSI G37, CS G3, D/C
G35). It sends only standard MIPI DCS commands (reset, sleep out, 16-bit
colour, BGR order, inversion on, display on), because the board has
shipped with an ILI9342C and later an ILI9342E whose vendor commands
differ, and their defaults show black and white well. A flush expands the
dirty rectangle to RGB565 (ink black, paper white) a strip at a time, in
two 12,800-byte DMA-capable internal buffers taken in turn, so one strip
is expanded while the other is sent. esp_lcd sends each command only after
the queued colour transfers have finished, so the buffer being filled is
never still in flight; the turn is kept across flushes for the same reason.
A full-screen flush takes about 31 ms, which is the wire time of 153,600
bytes at 40 MHz.

The editor draws the whole screen afresh for each key, so the dirty
rectangle is nearly always the whole panel. The driver therefore keeps a
copy of what the panel shows (9,600 bytes, internal RAM, taken at the first
flush) and sends only rows that differ from it, narrowed to the bytes that
differ and grouped into bands where changed rows are fewer than five apart.
A key then costs about 1 ms of flushing instead of 31. After a failed
flush every row is compared on the next one.

The Waveshare ESP32-S3-Touch-LCD-5 (`port/waveshare5`, Rev 1.2, checked
2026-12-02) has a 16-bit RGB panel at 800×480 with no controller of its
own, so the S3's LCD peripheral scans it out all the time: 16 MHz pixel
clock, HSYNC and VSYNC 4/8/8 (pulse, back, front porch), data on PCLK's
falling edge, about 39 frames a second; pins and timings are Waveshare's
demo's. The reset and the backlight (on or off, no levels) are outputs of
the CH422G expander on the board's I2C bus (G8/G9), which also has the
PCF85063 clock (0x51) and the touch controller (0x5D, held in reset; touch
is not used). Two designs were tried on the board, with a 1-pixel grid on
the panel while 4 KB flash sectors were erased and written for 30 s and
then while both cores copied 256 KB blocks in PSRAM for 30 s:

- A, the driver's usual way: a 768,000-byte RGB565 frame in PSRAM, copied
  by the driver's interrupt into two 10-row bounce buffers in internal
  RAM. The image shimmered without a break in both phases: while flash is
  written the cache is off and the copy from PSRAM stalls, and under PSRAM
  load the copy falls behind. The editor itself looked right.
- B, kept: no frame buffer. The driver's refill callback expands rows of
  the 1-bit image (48,000 bytes, internal RAM, in `.bss`) straight into two
  4-row bounce buffers (6,400 bytes each), a byte to eight pixels through a
  4 KB table. The callback, the table and the image are in internal RAM and
  `CONFIG_LCD_RGB_ISR_IRAM_SAFE` is on, so the scan neither touches PSRAM
  nor stops for flash writes: both phases were stable, and refills went on
  at the same 4,700 a second throughout. A refill costs about 5,200 cycles,
  about 10 % of one core at 240 MHz. A flush only copies changed rows into
  the image (about 1.4 ms for a whole screen). The image is also the
  screen dump's source.

B's 4-row buffers leave about 200 µs for each refill. In the editor the
picture flickered: power management's frequency changes between 80 and
240 MHz held the refill interrupt off for up to about 0.5-0.7 ms, and some 3
refills a second came after the scan had run out of data (until
`CONFIG_LCD_RGB_RESTART_IN_VSYNC`, also on, restarted it at the next frame).
With the CPU held at 240 MHz the longest gap between refills was 280 µs and
none was late. `hal_display.c` therefore holds an `ESP_PM_CPU_FREQ_MAX`
lock while the panel is lit and releases it in short idle, when the
backlight is off and a glitch cannot be seen. Buffers long enough to ride
out the switches would cost about 50 KB of internal RAM. The RGB driver
also holds a no-light-sleep lock for as long as the panel exists, and has
no call to stop the scan short of deleting the panel, so light sleep and a
stopped scan in idle are left to W7.

Cost in internal RAM: after the first flush with BLE up and no Wi-Fi,
83,783 bytes free (minimum 47,616, largest block 31,744), against 107,615
(minimum 71,448) with design A and 111,395 (minimum 79,364) on the
CoreS3-SE. The difference from A is roughly the image and B's bounce
buffers less A's 32,000 bytes of them, and it is the budget to check when Wi-Fi and TLS come in
(W6). PSRAM gives nothing to the panel.

Key to screen in W2, measured with the latency trace and keys over the
console 0.6 s apart: 33 ms on a short note and 166-171 ms with the screen
full of text (about 3,000 characters), of which the flush was 1.5 ms. The
rest was the core drawing all 100 × 30 cells for each key, five times the
CoreS3-SE's 40 × 15.

W5 (2026-12-04) found where that went, with timing marks in the render on
the board, a full screen of Latin text at 16 dots: wrapping to find the
cursor's row 18-30 ms (a note written as one 3,300-character line is
wrapped from its start three times a key; with paragraphs, 3 ms), filling
the text area 7 ms, drawing the text 46-130 ms (about 10,000 cycles a
glyph: a pixel-at-a-time blit into the framebuffer in PSRAM, three font
lookups by binary search, a UTF-8 encode and decode per character). The
changes, in the order measured (median key to display, full screen at 16
dots / short note):

| Change | Full screen | Short note |
|---|---|---|
| Before | about 200 ms | 84 ms |
| Byte and word blits, whole-byte fills, direct ASCII lookups | 63 | 12.7 |
| Byte-aligned glyphs copied a byte per row | 30 | 12.1 |
| One lookup per glyph, no second fill of the content area | 26.7 | 10.4 |
| Flash in quad I/O | 24.9 | 9.0 |
| Rows kept as drawn (`e200_rowcache`) | 18.4 | 8.5 |

At 12 dots (133 × 40 cells, 6-pixel cells off byte boundaries) a full
screen took 66 ms before the word-wide path for unaligned glyphs and
21.5 ms with everything above. Moving the framebuffer to internal RAM, as
an experiment, saved only 2-4 ms (mostly the clear), and there is no room
for it there with BLE up. What is left is the editor's work per character
that a cached row still needs to find its hash (decoding, Markdown styling)
and the clear: about 9 ms on a full screen.

Japanese input then, with the dictionary on the card and
`tools/ime_bench.py` (12 sentences, 2 passes, completion off, BLE scanning,
no Wi-Fi), at 16 and at 12 dots alike: a key while composing 8.9 ms median
in the first pass and 12-13 in the second (p99 under 16, worst 16.4);
Space to the converted text 247 ms median cold (worst 585) and 48 ms warm
(worst 71); the candidate list 15-19 ms; Enter 9-12 ms. All within the
limits agreed for the CoreS3-SE (a key median 25 ms, p99 100, worst 250;
warm conversion median 80 ms; any conversion 800 ms), and the conversion
times are the CoreS3-SE's (13g), as the card and the dictionary cache are
the same. The dictionary went on with `tools/device_dict.py` in 88 s
(338 KB/s; the CoreS3-SE's card took 68 s). Internal RAM after the first
flush is unchanged at 70.4 KB free (minimum 39.8 KB).

W6 (2026-12-04/05): Wi-Fi, completion and the tailnet, with the owner's
settings (`E200_KEYBOARD_SOURCE=i2c`) and the CoreS3-SE's MicroLink
options. Wi-Fi came up 3.8 s after the start (-70 dBm); completion took
2.4-2.7 s on a new connection (TLS handshake 1.5 s) and 0.7-1.0 s on the
kept one; the tailnet joined 20.7 s after Wi-Fi the first time and 6.7-7.2 s
afterwards (its keys in NVS), and the test service answered every probe:
direct 28 ms median (worst 126), relayed through DERP 210 ms median with
the first, which sets up the path, 6.2 s. Internal RAM was the problem:

| Build, with the tailnet up and completion | Free | Lowest | Largest block |
|---|---|---|---|
| MicroLink as on the CoreS3-SE, Bluetooth built, not started | 16.7 KB | 6.2 KB | 7.7 KB |
| `ml_coord`'s stack in PSRAM too | 28.0 KB | 20.1 KB | 15.9 KB |
| and Bluetooth left out of the build (kept) | 47.7 KB | 35.7 KB | 31.7 KB |

BLE started beside Wi-Fi (source `any`) left 9.9 KB at the first flush;
with the tailnet MicroLink could not start, and without it TLS completed
its handshake with 6.3 KB left and failed on its first write (`esp-aes:
Failed to allocate memory`). The panel's image and bounce buffers (about
65 KB) are what the CoreS3-SE does not spend, and BLE takes 36.5 KB when
started and 19.7 KB when only built. So the Waveshare build has no
Bluetooth (the owner's choice, 2026-12-05): the I2C keyboard is its
keyboard, and the source `any` means just that. `ml_coord` never touches
flash (the keys are written by `microlink_init` on the caller's task), so
its 12 KB stack joined `ml_net_io`'s and `ml_derp_tx`'s in PSRAM under the
same local option, on both boards (`third_party/microlink/README.md`).
Stack margins were unchanged: `ml_coord` 5,496 of 12,288 B. The lowest
point is now the card's mount at start-up (39.8 KB), not the network.

Keys come from the serial console and, since 13h, from a Bluetooth LE
keyboard (below), both at once (`hal_keys.c`): the USB Serial/JTAG driver is installed so that input can
be read with a timeout, and the console's output moves onto it (with no host
listening, output is dropped after a short wait rather than blocking). The
bytes go through `e200_keyseq` (`core/src/keyseq.c`), a portable decoder of
what xterm-style terminals send: UTF-8, control characters as Ctrl chords
(0x00 is Ctrl+Space, 0x1C is Ctrl+\\), CR, LF and CR LF each as one Enter,
Esc and a key as Alt with that key, the CSI and SS3 forms of the cursor,
editing and function keys up to F10, xterm's modifier parameter, and the
"CSI u" form of fixterms and kitty (`ESC [ code ; modifier u`, any key by
its code point), for chords that have no byte of their own: Ctrl+Alt+= for
the brightness, Ctrl+Enter, Ctrl+Backspace, or Ctrl+] while 0x1D is the
dump request. `tools/device_screenshot.py` sends that form for those
chords.
Sequences it does not know (F11, F12, mouse and focus reports) are dropped
whole rather than typed. A lone Esc is told from the start of a sequence by
a 30 ms gap. `test_core` checks it, including that what the terminal app
sends for each key decodes back to that key.

The screen dump is the device's debugging view, the counterpart of the
simulator's `--screenshot`. With `CONFIG_ESP200_SCREEN_DUMP` (on by
default), the byte 0x1D (Ctrl+]) on the console is not a key: the key
reader calls `port_display_dump`, which writes the display driver's copy of
what the panel shows as hex rows between a header and a line with a 32-bit
FNV-1a checksum. Dumping that copy rather than the app's framebuffer shows
what the panel really got, and it outlives the editor's run loop. The byte
is taken in order with the keys, so every key sent before it has been drawn
when the dump goes out. `tools/device_screenshot.py` sends keys (in the
simulator's key script syntax, encoded as a terminal would send them, with
a pause after a lone Esc), asks for the dump, checks it, asks again if a log
line or a dropped byte broke it, and saves the image. idf.py monitor uses
Ctrl+] to exit and never sends it, so the dump does not get in the way of
typing.

The network (`hal_net.c`, `hal_tls.c`). At start-up, after the flash
partition is mounted, the port reads the settings file and, if it names a
network, starts the Wi-Fi station; with none it stays offline and starts
nothing. Up to four networks can be named, in order of preference
(`E200_WIFI_SSID` with `E200_WIFI_PASSWORD`, then `E200_WIFI_SSID_2` with
`E200_WIFI_PASSWORD_2`, and so on to `_4`; a password left out or empty
means an open network). With one, the driver joins it as
before (it scans every channel and takes the strongest access point). With
more, each join is a scan of the port's own, then the first network in the
settings' order that was heard, on its strongest access point by BSSID and
channel; if that join fails the next network heard in the same scan is
tried at once. A network joined is kept while a preferred one comes into
range; the next join picks again. The SSIDs and passwords go to the driver
with RAM storage, so they are not copied into NVS; with one network the
port's copies are wiped, with more they stay in RAM to be handed over at
each join. A lost link, or a join that failed on every network heard, is
tried again after 1 s, doubling to 30 s. Measured 2026-11-19 with two
networks: the scan takes 4.7 s and the join on a known channel 0.1 s, so
the network is up in 5.9-6.0 s as with one (whose 4.8 s "association" is
the driver's own scan); a wrong password fails in 75 ms (reason 14) and
the next network is joined. Shorter scan dwell times could save seconds
on every join; not tried. The log names a network by its number only. `e200_hal_net_state`
reports UP once DHCP has given an address, and the editor asks for nothing
until then. The `wifi` log tag is kept at warnings, because its info lines
name the network.

TLS is mbedTLS 4 (ESP-IDF 6.1, TLS 1.2, PSA crypto set up by ESP-IDF before
`app_main`) on the socket the core has connected: one shared configuration,
made on first use, with `MBEDTLS_SSL_VERIFY_REQUIRED` and ESP-IDF's full
certificate bundle; the session sends SNI and checks the name. The bundle's
own check looks only at the top certificate of the chain as sent, and
OpenRouter (Cloudflare) sends WE1, then GTS Root R4 cross-signed by
GlobalSign Root CA, which the bundle no longer has; with
`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY` mbedTLS finds GTS
Root R4 in the bundle as the intermediate's issuer. Certificate dates are
not checked (`MBEDTLS_HAVE_TIME_DATE` is off), as the clock is not set
until SNTP has run (for the launcher), which is after the first
connections. The handshake waits with `poll` on the non-blocking socket within
the core's timeout, as the simulator's OpenSSL code does.

Memory: the completion worker is a pthread made by the core with default
attributes, so its stack is `CONFIG_PTHREAD_TASK_STACK_SIZE_DEFAULT`, 8 KB
(ESP-IDF's default of 3 KB is far too small for a handshake); the measured
peak is about 4.3 KB, logged with each handshake. mbedTLS allocates from
PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`, about 20 KB per session), and
Wi-Fi and lwIP prefer PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Wi-Fi's
static buffers still take internal RAM, so they are cut to 6 receive and 6
transmit (from 16 each), and Wi-Fi's speed options that put its code in
internal RAM are off (`CONFIG_ESP_WIFI_IRAM_OPT`, `_RX_IRAM_OPT`, about
18 KB); completion moves a few KB per request. Internal heap free after the
first flush: 201,755 B offline (no network in the settings) and 158,943 B
with Wi-Fi and the completion client, minimum 118,460 B and largest block
79,872 B while requests run. The 13e firmware, measured the same day with
the completion client made, had 237,807 B: Wi-Fi, lwIP and mbedTLS take
about 31 KB of static internal RAM and the running station about 45 KB more.

Settings upload: the console byte 0x1D followed by `S` starts it
(`settings_upload.c`, `CONFIG_ESP200_SETTINGS_UPLOAD`): a header line with
the length (4 KB at most) and FNV-1a checksum, then the file, which replaces
`/flash/settings.env` through `safefile.c`. The board answers one line and
never sends the file back. A 0x1D not followed by `S` within 100 ms is the
screen dump, as before, and the byte after it is read as a key.

With the CPU at 240 MHz and `-O2` (from 160 MHz and `-Og`, which took
19-34 ms), a key takes 12 ms from arrival to the end of the flush on a short
note, rising about 3 ms per 500 characters in the note (38 ms at 3,000);
almost all of it is drawing the screen, not the flush.

The dictionary (13g) is the full 31 MB file on the SD card, at
`/sdcard/.esp200/dict.bin`; the vault does not list names that start with a
dot. A card reader can put it there, or `tools/device_dict.py` sends it over
the console (`dict_upload.c`, `CONFIG_ESP200_DICT_UPLOAD`): after 0x1D `D`
and a header line with the length and FNV-1a checksum, the file comes in
1 KB pieces, each answered by the board, with at most two unanswered,
because the USB Serial/JTAG driver drops what arrives while its receive ring
(4 KB) is full. The board writes it through `safefile.c`, refuses if the
card would keep less than 32 MB free, reads the file back against the
checksum and restarts: the editor still holds the previous dictionary open,
and its clusters are free once it has been replaced. The 31 MB took 68 s
(440 KB/s) and 20 s to read back. Without a card when the editor starts
there is no dictionary until it starts again (F8).

FatFs fast seek is on (`CONFIG_FATFS_USE_FASTSEEK`): a file opened for
reading gets a map of its clusters (64 words, enough for about 30
fragments), so a seek does not follow the cluster chain through the FAT.
The bench card (512 MB) does not take the 40 MHz high-speed mode and runs
at 20 MHz.

Measured with `tools/ime_bench.py` (firmware with
`CONFIG_ESP200_LATENCY_TRACE`, Wi-Fi joined, completion off): twelve
sentences of 4 to 26 kana typed key by key, each converted (Space), its
first phrase's candidates listed (Space), converted again after Esc, and
accepted, three passes after a restart. The core logs each conversion and
candidate list with the dictionary's reads (`E200_KKC_TRACE`), and the
port the time from reading a key's bytes to the end of its flush.

| Space to the end of the flush | median | p90 | worst |
|---|---|---|---|
| Conversion, first pass after a restart (cold) | 232 ms | 464 ms | 548 ms |
| Conversion, later passes and the same kana again (warm) | 45-48 ms | 64-67 ms | 72 ms |
| Candidate list | 19-23 ms | 22-24 ms | 29 ms |
| A key while composing (not converting) | 10-14 ms | 14-15 ms | 40 ms |

A warm conversion takes 30 ms of CPU (median; 54 ms worst) and reads
nothing. A cold one is mostly reading: 175 ms median of its 216 ms, with
the slowest the first sentence after the restart (107 rows and 24 blocks,
0.54-0.6 s). The first pass read 362 rows and 256 blocks, 1.96 MB at
about 800 KB/s, a few KB at a time, each a seek and an SD command. With
the old cache (8 blocks, 48 rows) conversions took 0.8-1.3 s in every pass,
as the cache was too small to keep anything between them (3,190 rows read
per pass); with the cache and no fast seek, 274 ms median cold and 590
KB/s. The dictionary opens in 134 ms (the index and the id flags).

The LCD and the card share SPI2 but are driven from the editor's one task,
one transaction at a time, so they only meet when a conversion's first
read waits for the tail of the previous flush (at most one 12.8 KB strip,
about 2.6 ms). A key's flush takes 0.6 ms median and 27 ms worst (a full
redraw), so sharing the bus does not slow typing or conversion noticeably.

Memory with the dictionary open, after the first flush: internal heap free
152,667 B (minimum 120,636, largest block 79,872), PSRAM 4,350,092 of
8,388,608 B free (the cache 3.2 MB of it), main-task stack margin 7,840 of
16,384 B. Image 1.9 MB of 4 MB.

The keyboard (13h). A HID keyboard reports only which keys are down: a
modifier byte, a reserved byte and up to six usages (the boot format, which
BLE keyboards also use in report mode). `e200_hidkbd`
(`core/src/hidkbd.c`, no HAL, tested in `test_core`) is shared by every
board: it finds the keys newly down, maps them through the US or JIS layout
(`E200_KEYBOARD`), applies Caps Lock (letters only), and repeats the last
key held after 500 ms at 33 ms, as a PC does; a caller that falls behind
gets one repeat, not a burst. Plain typing comes out as text with Shift
applied and no modifiers, as from the simulator and a terminal; a Ctrl or
Alt chord names the unshifted key and keeps Shift (Ctrl+Shift+S is `s`
with both). A report of all 0x01 usages (too many keys down) changes
nothing. On a JIS keyboard Hankaku/Zenkaku (0x35) and Katakana/Hiragana
are the Kana key, the yen key gives a backslash (so Ctrl+\ works from it),
and Shift+0 gives nothing; LANG1 (Kana on a Mac) is the Kana key in either
layout. Keys held with the GUI key give nothing.

`hal_keys.c` takes keys from one FreeRTOS queue: a reader task moves the
console's bytes into it (at most 126 per item, blocking when the queue is
full, so the driver's ring fills and the upload flow control works as
before), and the keyboard code posts reports into it as they are. The
editor's task decodes both and waits on the queue until the next key, the
caller's deadline or the next repeat. Bytes for a console command (screen
dump, uploads) are read from the same queue; keyboard reports that arrive
during one are dropped and every key counts as up.

`ble_keyboard.c` uses ESP-IDF's HID host on NimBLE. ESP-IDF builds the host
only with NimBLE's HID service, which needs the GATT server and so the
peripheral role, though only the central role is used. A task scans until
it sees a keyboard to take. The scan is fast (active, 30 ms in every 120) in
the first two minutes after start-up and for 30 s after a keyboard goes
away, and slow (passive, 60 ms in every 1.28 s) the rest of the time, since
the fast scan alone cost about 27 mA at 5 V, awake or in short idle, for as
long as a bonded keyboard was away (measured 2026-11-19). The slow scan
still sees a keyboard advertising to reconnect or in pairing mode within
about 1.3 s; the choice of keyboard reads the advertisement only, never the
scan response, so a passive scan finds what an active one does. In short
idle the slow scan is slower still (passive, 120 ms in every 5.12 s,
`port_power_idle`): there, with Wi-Fi off, the 1.28 s scan cost about 7 mA
at 5 V (15.8 mA median, 15.2 mean, against 8.7 mA with the source `i2c`),
and the idle pace brings it to 13.0 mA mean, with spikes to about 26 mA in
the second that holds a window and about 10 mA between them; that 1.3 mA
above the source `i2c` stays while BLE is on (2026-11-26). With Wi-Fi still
up (the first 5 minutes of short idle), the idle pace costs about 5.5 mA:
21.4 mA mean against 15.9 mA with the source `i2c` (two runs of 90 s each;
on 2026-11-19 the 1.28 s scan cost 11 mA there, 28.1 against 17 mA). The
scan costs more beside Wi-Fi than without it (4.3 mA), perhaps because the
two share the radio. A 120 ms window
holds at least one of a ZMK keyboard's advertisements (every 100-150 ms),
so the window after the keyboard comes back finds it: in 6 trials on the
bench it was connecting 2.3-6.0 s after the ZMK board was switched to
Wireless mode, its own restart included. A scan under way when the screen
goes off or on keeps its pace until it ends (30 s). A keyboard
to take is: one it
is bonded to, advertising (also directed) to be connected again, or one
advertising the HID service or a HID appearance in discoverable mode,
while pairing is allowed: while no keyboard is bonded, and in the first
two minutes after start-up, so that a neighbour's keyboard in pairing mode
is not taken later. It then opens the device through the HID host, which
connects, starts security and reads the report maps.

Two faults in ESP-IDF v6.1's HID host on NimBLE (`nimble_hidh.c`) kept
every key from arriving; both were found with the scripted keyboard below.
A misplaced brace from the commit "Address review comments for hidd / hidh
code" makes service discovery skip every characteristic of the HID
service, so a keyboard opens with no reports. v6.1.1 fixes it ("Fix nimble
HID service discovery"), and the project moved its pin to v6.1.1 for it
(2026-11-16; for one commit before that, an override component built
v6.1.1's file on v6.1). The second fault is still there in v6.1.1: the host starts security when
the link comes up but reads the services at once, and a keyboard that
lets only an encrypted link read its report map (HOGP asks for that) gives
an empty one. NimBLE's `GATTC_AUTO_PAIR` does not help, since pairing is
already under way when the read fails. The port wraps the host's call to
`ble_gap_connect` (`-Wl,--wrap`), so that the link's events reach
`ble_keyboard.c` first: it starts encryption itself and passes the connect
event on only once the link is encrypted (240-270 ms after connecting to a
bonded keyboard); a failure or a drop before that reaches the host as a
failed connection. The host's own security request then fails harmlessly
as already done (it logs a warning). A keyboard that has lost its half of
the bond is paired again while pairing is allowed and dropped otherwise,
and the same holds when one asks to pair again. The open call also
returns before the host's open event, so the task counts the keyboard as
connected from just before the call (and again not connected if it fails);
before, it scanned again, found the keyboard's last advertisement and tried
to open it a second time. A close event during the call counts too: the
first fix set the flag after the call returned, which undid a close that
came while the host was still subscribing to the reports, and the board
never looked for the keyboard again (found with the ZMK keyboard, K6,
2026-11-19). The HID host connects with NimBLE's default timing, which the
controller makes a 50 ms interval; the wrapper gives it a 15 ms interval,
peripheral latency 30 and a 4 s supervision timeout instead (what ZMK and
Zephyr's HID defaults ask for), since ZMK's own request was seen to land 2
to 45 s after connecting, and until then keys were slower and the service
discovery took 3 s instead of about 1. A keyboard that wants other values
asks for them as before. The HID host sets
pairing up for a passkey typed on this side and injects a fixed one; the
device has nothing to type it on, so the port changes that to Just Works
(no input, no output), with Secure Connections, bonding, and the
encryption and identity keys both ways. Bonds are kept in NVS (four at
most; a keyboard that lost its bond may pair again). Keyboard reports of
at least 8 bytes go to `hal_keys.c`; a shorter or N-key bitmap report is
logged once and not understood. When the keyboard goes away every key is
let go and the scan starts again. The log names the keyboard but gives only
the last two bytes of its address. A keyboard with a resolvable private
address is not recognised when it reconnects unless it advertises to this
device directly (the port has no resolving list); not seen yet.

Memory is the cost of BLE. The controller takes about 28 KB of internal RAM
when started (33.5 KB before advertising, BLE 5 features, the test mode and
most of the duplicate filter were turned off, with at most three
activities), and about 19 KB of static RAM; the HID host's event task and
NimBLE's host task about 9 KB more. NimBLE's own allocations and the keyboard
task's stack are in PSRAM. That left 57 KB of internal heap at worst after
the first flush, because ESP-IDF serves every `malloc` of up to 16 KB from
internal RAM first, and the editor's small buffers took 64 KB of it. With
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` at 2 KB they go to PSRAM (the editor
then takes 19.5 KB); drivers that need internal or DMA memory ask for it.
Typing did not get slower measurably: in `tools/ime_bench.py` with BLE
scanning, a warm conversion is 48 ms median from Space to the end of the
flush (p90 67-70, worst 74; 45-48 in 13g), a key while composing 14 ms
(p90 16, worst 40), a candidate list 25 ms, and cold conversions are as
before.

Memory with Wi-Fi, BLE scanning and the dictionary, after the first flush:
internal heap free 138,339 B (minimum 106,308, largest block 65,536), PSRAM
4,269,472 B free; while completion requests ran, 98,732 B at the lowest.
Completion with BLE on: the TLS handshake 1,615 ms; a full suggestion 3.49 s
after the pause on a new connection and 0.83-0.91 s on the kept one (four
requests). Image 2.2 MB of 4 MB.

Tried with a scripted keyboard: a Seeed XIAO nRF52840 running CircuitPython
10.3.2 with `tools/ble_kbd/code.py` (a keyboard-only report map, report ID
1, key codes up to 0xFF so that LANG1 is in range), driven over USB by
`tools/ble_keyboard.py`, which also reads the board's log. It pairs with
Just Works and bonds; the link runs at the 30 ms interval the XIAO asks
for, with no peripheral latency. Key to display (from the command leaving
the dev machine to the board's `[e200-lat]` line arriving back, 200 keys
at random gaps, completion off): 34 ms median, p90 54, worst 88, of which
the board's own part, from the report reaching `hal_keys.c` to the end of
the flush, is 9.6 ms median (p90 12.8); the USB legs take about 3 ms. With
the board asking for a 15 ms interval it was 24 ms median, p90 34, worst
56; the port left the interval to the keyboard then (since K6 it connects
at 15 ms, above). Reconnecting
(three times each): from the keyboard advertising again to the board
finding it 0.01-0.3 s, and to the keyboard open 2.2-2.8 s, whether the link
was dropped or the keyboard was quiet for 5 or 30 s; after the keyboard
restarts, 6.8-7.2 s from its reset (4.4 s of that its own start-up). Of the
2.4 s, connecting takes about 0.9 s and encryption 0.25 s, and the rest is
the HID host discovering and reading the services, which it does again on
every connection (NimBLE's GATT cache is not used). After the board
restarts, the keyboard is back 2.8-5.2 s after the editor is up, depending
on when the keyboard notices that the old link is gone (4 s supervision
timeout). The first key after a reconnection arrives as quickly as any
other. Japanese input works from it (Kana, romaji, Space, Enter), and so
do keys the console cannot send, such as Ctrl+Enter. With the keyboard
connected, completion took 2.98 s on a new connection (1.73 s connecting
and TLS) and 1.29-1.58 s on the kept one (three requests); internal heap
132,347 B free afterwards, 95,648 B at the lowest, largest block 57,344 B.

CircuitPython on the XIAO has three traps: its BLE file-transfer workflow
holds the only advertising set until `boot.py` turns it off; its
`advertising` flag can stay set after an advertisement became a connection,
so the script restarts advertising itself whenever the link goes; and after
a soft reload (Ctrl+D) its advertisement may not go out at all, so the tool
restarts it with a hard reset (`reset`). The XIAO's own bootloader carries
SoftDevice S140 7.3.0, which CircuitPython's build for this board (S140
7.0.1) works with.

USB keyboards are not done. ESP-IDF 6.1 no longer includes the USB Host
Library; it comes from the component registry (`espressif/usb`, and
`espressif/usb_host_hid` for HID), so it adds a downloaded dependency to
pin. The board's 5 V output for the keyboard (the AXP2101 and AW9523B lines
behind BUS_OUT and USB OTG) has to be confirmed against M5Stack's sources,
and while the Type-C port is a USB host the console and flashing need a
USB-serial adapter on Port C (G17/G18).

#### Keyboard plan: a keyboard controller on I2C (decided; the I2C source built)

The finished device's keyboard gets its own microcontroller, which scans
the keys and sends HID boot-format reports to the ESP32-S3 over I2C with an
interrupt line. The reasons:

- Memory. A BLE keyboard costs the main chip about 57 KB of internal RAM
  (above), more than half of what is left for MicroLink and SSH. I2C costs
  almost nothing: the driver is already there for the power chips. A USB
  host has not been measured (an estimate is 10-20 KB) and takes the
  ESP32-S3's only USB port.
- Wake-up. The interrupt line can wake the main chip from sleep; a BLE
  radio that is off cannot.
- The keyboard can become its own project: I2C inside this device, BLE and
  a USB cable to any other computer.

The controller is an nRF52840 (prototype board: Seeed XIAO nRF52840) with
ZMK as its firmware and an I2C output to be added to it. Considered and
dropped: the nRF54L15 (no USB), the ESP32-C3, C6 and H2 (their USB port is
serial/JTAG only and cannot be a keyboard), and any ESP32 for the current
it draws while holding a BLE connection.

On the main chip every source (I2C and BLE now, a USB host perhaps later)
posts boot reports into the queue in `hal_keys.c`, and `e200_hidkbd`
decodes them all. The settings choose which run; see "Keyboard sources"
below.

The I2C side is built first against M5Stack's Tab5 Keyboard (70 keys in a
14 × 5 matrix, STM32F030, 3.3 V, address 0x6D, an interrupt pin; firmware
under MIT in `m5stack/M5Tab5-Keyboard-Internal-FW`). Its protocol, read
from the protocol sheet (V1.0) and the firmware source:

| Register | Access | Content |
|---|---|---|
| 0x00 | R/W | Interrupt enable: bit 0 normal mode, bit 1 HID mode, bit 2 character mode (default 0x07) |
| 0x01 | R/W | Interrupt status, the same bits; writing 0 clears it and lets the line go high |
| 0x02 | R/W | Events queued in the current mode, 0-32; one less after each event read; writing 0 empties the queue |
| 0x03 | R/W | LED brightness, 0-100 |
| 0x10 | R/W | Mode: 0 normal, 1 HID, 2 character; changing it empties the queue |
| 0x11 | R/W | LED mode |
| 0x20 | R | Normal-mode event, 1 byte: bit 7 pressed, bits 6-4 row (0-4), bits 3-0 column (0-13); 0xFF when the queue is empty |
| 0x30 | R | HID-mode event, 2 bytes: modifier, key code; 0xFF 0xFF when empty |
| 0x40, 0x50 | R | Character mode: length, then modifier and up to 9 characters |
| 0x60 | R/W | LED colours |
| 0xFE | R | Firmware version |
| 0xFF | R/W | I2C address |

The interrupt line is high at rest, goes low when an event is queued and
stays low until the status register is cleared; it goes low again if
events are still queued.

The register frame suits this project and its own keyboard will copy it.
The HID mode does not suit an editor:

- An event is one modifier byte and one key code, not the set of keys down.
- A release is key code 0 and does not say which key, so letting one key
  go while another is held ends the held key's repeat.
- There is no Shift key. Aa and Sym are sticky layers inside the firmware,
  which adds Shift to the modifier for symbols by itself; Shift with an
  arrow key cannot be typed. Only Ctrl and Alt are real modifiers.
- There are no function keys, and the editor's screens are on F1-F10.

The normal mode loses nothing (every key's press and release, including
Aa, Sym, Ctrl and Alt), so the test bed uses it, with a key map on the
port's side that keeps the set of keys down and builds boot reports: Aa as
Shift and Sym as a layer for F1-F10 and the missing keys. The addresses
are the firmware source's (`user_i2c_reg.h`, which also has a
firmware-update register at 0xFD). The Tab5 Keyboard itself works on the
CoreS3-SE (2026-11-21, below).

The project's own keyboard queues whole 8-byte boot reports in the same
frame, which ZMK already makes for USB and BLE. It adds one mode and one
register:

| Register | Access | Content |
|---|---|---|
| 0x00, 0x01 | R/W | Interrupt enable and status: bit 3 is the report mode's |
| 0x02 | R/W | Reports queued, 0-32 |
| 0x10 | R/W | Mode 3: boot reports (setting it empties the queue) |
| 0x70 | R | The oldest report, 8 bytes (modifiers, 0, six key codes), taken off the queue by the read; all 0xFF when it is empty |

A read of a register is a write of its number, then a read after a
repeated start. Empty is told by the second byte, which is 0 in every boot
report.

`i2c_keyboard.c` (step 2 below, done 2026-11-17) runs this on its own bus
on Port A (SDA G2, SCL G1, 100 kHz, the chip's own pull-ups). While nothing
answers at 0x6D, a task probes once a second; a probe that finds nothing
logs nothing. When a device answers, the task reads its version, sets mode
3 and reads the mode back. The Tab5 Keyboard ignores the write (it takes
modes 0-2 only), so the task then sets its normal mode, 0, and reads the
mode back again; a device that takes neither is left alone. In mode 0 the
task reads register 0x20 one byte at a time (0xFF when empty; interrupt
bit 0) and the core's `e200_tab5kbd` (`core/src/tab5kbd.c`) makes each
press or release into a boot report: it keeps every key held with the
usage it had when pressed, Ctrl and Alt as modifiers, Aa as Shift while
held, a tap of Aa alone as Shift for the next key and a second tap as Caps
Lock (sent as a press and release of the Caps Lock usage), and Sym as a
layer with the second symbols printed on the keys, F1-F12 on the top row,
Page Up and Down, Home and End on the arrows, Insert on Del and the
launcher (F20) on `&`. Keys whose
printed symbol is shifted (`+`, the row of `! @ #`, `_`, and Sym's `? < >`)
carry Shift in the report while held. The usages are US ones. Checked
2026-11-19 with the XIAO stand-in playing the Tab5 Keyboard (`tab5 1` in
the sketch: it ignores modes above 2 and serves single events at 0x20),
and on 2026-11-21 with the Tab5 Keyboard itself, wired to the M-Bus as in
docs/user/devices/Device-CoreS3-SE.md, with its own firmware: the board finds it in matrix mode and
typing works well. The interrupt line comes in on Port B's G8
(`CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO`): a falling edge wakes the task,
which reads the count and the reports until the count is 0, then writes 0
to the status. As on the Tab5, the keyboard sets the status bit again at
once if a report came in meanwhile, so the line stays low and the task
goes round again; an edge between reading the level and waiting is kept
by the semaphore the interrupt gives. Without an edge the task still reads
the count once a second, which notices a keyboard that has gone and any
edge that was missed. With the option at -1 (no line) it polls the count
every 5 ms instead. The reports go into `hal_keys.c`'s queue as the BLE
keyboard's do. Three failed reads in a row, 5 ms apart, mean the keyboard
is gone: every key goes up and probing starts again. It costs about 1 KB of internal RAM (the bus driver; the
task's 3 KB stack is in PSRAM): internal heap free after the first flush
135,111 B, with BLE scanning and Wi-Fi as in 13h.

The stand-in is the XIAO nRF52840 with an Arduino sketch
(`tools/i2c_kbd/i2c_kbd.ino`, Seeed's nRF52 core 1.1.13) that takes report
lines over USB serial as the CircuitPython BLE script does, and is driven
by `tools/i2c_keyboard.py`. CircuitPython could not do it: its nRF port has
no I2C target module. The core's `Wire` library could not either: as a
target it passes on what was written only at a STOP, so it cannot tell
which register a write-then-read asks for. The sketch drives TWIS0 itself
and takes the register number at the READ event. Results on the bench
(2026-11-17), with the XIAO wired to Port A by loose wires:

- Typing, F-keys, Japanese input (F9, romaji, Space, Enter) work; no bus
  errors over some 14,000 transactions.
- Key to display 15.7 ms median, p90 19.5, worst 61 (200 keys); the board's
  own part 10.7 ms median. The other 5.4 ms is USB both ways, the XIAO and
  the wait for the next poll (2.5 ms on average). BLE, for comparison: 34
  ms median at the keyboard's 30 ms interval.
- A key held while the keyboard went away stopped repeating; the board saw
  it gone about 20 ms later and found it again within the probe interval.
- With the interrupt line (same day, sketch version 2): key to display
  13.4 ms median, p90 16.5 (200 keys); the part off the board fell from
  5.4 to 3.2 ms median, the 5 ms poll's wait gone. Idle traffic fell from
  200 reads a second to one. A keyboard that goes away is now seen at the
  next once-a-second read (220 ms in the runs, by chance of timing), and
  its held keys still go up. Typing and Japanese input as before; no bus
  errors. The polled build (`-1`) builds clean.

Next steps, in order:

1. BLE half of 13h, scripted: a XIAO nRF52840 on the dev machine's USB
   running CircuitPython with a script that takes key names over USB
   serial and sends them as a BLE HID keyboard (ZMK cannot take keys from
   the host). Done 2026-11-16 (results above, where it found two faults in
   ESP-IDF's HID host). The owner's own keyboard is still to be paired by
   hand.
2. I2C source in the port (`i2c_keyboard.c`), with the same XIAO as a
   stand-in that queues boot reports in the frame above. It is wired to
   Port A (G2 SDA, G1 SCL, ground; not the 5 V wire while the XIAO is
   powered from USB), which has no wire for the interrupt, so the port
   polls at first; the interrupt goes to a Port B pin later. Done
   2026-11-17 (results above), and the interrupt the same day: XIAO D2
   to Port B's G8 (PB_IN), open drain on the XIAO's side with the
   ESP32-S3's pull-up; G8 is free on the CoreS3-SE and can wake the chip
   (an RTC GPIO), which is not used yet.
3. The source setting and the Kconfig switches; internal heap measured
   for each configuration. Done 2026-11-17 ("Keyboard sources" below).
4. The Tab5 Keyboard in normal mode with the key map. Built 2026-11-19
   (above) and checked with the stand-in; the keyboard itself, bought the
   same day, tried on the CoreS3-SE 2026-11-21 and works well.
5. ZMK on the XIAO with an I2C output. Planned 2026-11-19 ("Keyboard
   firmware" below).
6. USB host last; it may be dropped.

#### Keyboard firmware (planned; K0-K6 built)

Planned 2026-11-19. Built so far (K0-K4, on the bench XIAO since the
same day): the workspace, the test shield, the command port, the I2C
link and ZMK's reports on it, the mode switch and the sketch's bench
protocol, described below; K5, the bench checks in I2C mode; and K6, the
Wireless mode with the ESPuur200's BLE source, checked. The keyboard's nRF52840 runs ZMK,
which already makes boot-format reports for USB and BLE, with an I2C output
added.

**Layout of the code.** ZMK is pinned at a release and stays unchanged
apart from patches kept in this repository and applied by a script, so no
public fork is needed. Under `keyboard/` (to move to a repository of its own
when the keyboard stands alone):

- `keyboard/patches/`: two small patches. ZMK's outputs are a fixed list in
  `endpoints.c` (USB and BLE), which a module cannot extend, so the first
  adds a third output that hands each keyboard report to a hook. The second
  adds a hook that keeps BLE from advertising.
- `keyboard/zmk-e200/`: a Zephyr module with the I2C output, the mode
  switch and a test key injector.
- `keyboard/config/`: the board overlay (XIAO nRF52840 first) and the
  keymap.

**Modes.** A three-position slide switch:

| Position | What runs |
|---|---|
| Off | The supply is cut |
| I2C | The I2C target at 0x6D with the interrupt line. BLE never advertises, so no host connects and the radio does not transmit (it is enabled, as Zephyr's settings need; K3). USB still enumerates when a cable is in, but reports go to I2C only |
| Wireless | Stock ZMK: USB when a cable is in, otherwise BLE with its profiles, the ESPuur200's BLE source being one of them |

The I2C and Wireless positions are read at start-up on a GPIO with a
pull-up, and moving between them restarts the chip (well under a second),
so the mode never changes within a run. Meanwhile the ESP32-S3
sees the keyboard gone, lets go of every key and finds it again within its
once-a-second probe, as it already does.

**The I2C output** uses Zephyr's I2C target API on TWIS and serves the
frame in "Keyboard plan" above as it stands: 0x00 and 0x01 interrupt enable
and status (bit 3), 0x02 the count, 0x10 mode 3, 0x70 the oldest report,
0xFE the version. It queues up to 32 boot reports and holds the line low
until the status is cleared. A full queue has its newest report replaced
rather than a report dropped, so a release is never lost. The report is
ZMK's 6-key HKRO keyboard report, whose body is the 8-byte boot report;
consumer (media) reports do not go over I2C for now. `i2c_keyboard.c`
needs no change; it may log the version to tell the ZMK firmware from the
stand-in.

**The bench bridge and testing without hands.** The module also does
what the stand-in sketch does for the bench, so the ZMK XIAO takes the
sketch's place on the same wires (Port A, G8, UART0, RESET and G0) and
`tools/i2c_keyboard.py`, `tools/board_port.py` and the PPK2 runs do not
change:

- A USB CDC port beside ZMK's HID speaks the sketch's protocol as it is:
  command lines answered with `ok` or `err`, the board's console framed
  with 0x1E and 0x1F, and the commands `bridge`, `run`, `boot`, `baud`,
  `raw`, `wake`, `uf2` (the restart into the UF2 bootloader that ZMK's
  `&bootloader` does), `gone` and `r HEX16` (a raw report, past the
  keymap).
- New commands `kbd press POS` and `kbd release POS` raise ZMK's position
  events, so the host types through the whole of ZMK (keymap, HID, output).
- The UART is uart0 receiving on D7 and UARTE1 sending on D6, as in the
  sketch (K4, below); D6 is let go between frames (input with no pull),
  so it does not feed the board when the board has no power; the 0xF8 wake
  bytes keep the sketch's timing. RESET and G0 are open drain on D8 and D9.
- ZMK prefers USB when a cable is in, so in Wireless mode on the bench keys
  would go to the dev machine instead of over BLE. A bench build leaves
  ZMK's USB HID out and keeps only the CDC port.
- Pins on the XIAO: D2 interrupt, D4 and D5 I2C, D6 and D7 UART, D8 and D9
  RESET and G0; of D0, D1, D3 and D10, one takes the switch's I2C/Wireless
  pole and the rest test buttons on direct GPIOs. A real matrix needs a
  larger nRF52840 module. Off cannot be tried on the bench, where the XIAO
  runs from the PC's USB.
- A restart of the nRF52840 (the switch moved, a flash, a fault) takes the
  bridge and the board's log down for that moment; RESET and G0 float
  meanwhile and the board's pull-ups hold them.

The sketch stays for playing the Tab5 Keyboard, on the other XIAO. In the
final device the same module is how the nRF52840 resets and flashes the
ESP32-S3 (`hardware/board_split.md`).

**What K0 built.** `tools/zmk.py setup` makes the west workspace with
`keyboard/` as its top (`keyboard/config/west.yml`; `zmk/`, `zephyr/`
and `modules/`, about 3 GB, are git-ignored), installs Zephyr's Python
requirements into `~/.local/share/esp200/zmk-venv` and applies
`keyboard/patches/` (none yet) as commits over the pin. ZMK is pinned at a
commit on main (2026-11-13) rather than the v0.3.0 tag: v0.3.0 is on Zephyr
3.5, main moved to Zephyr 4.1 in December 2025, and the patches are to be
written once. The toolchain is Zephyr SDK 0.16.9 with only the ARM
toolchain (`~/.local/share/esp200/zephyr-sdk-0.16.9`), as ZMK's CI uses.
`tools/zmk.py build` builds for `xiao_ble/nrf52840/zmk` with the shield
`e200_test` (`keyboard/zmk-e200/boards/shields/`): four keys on direct
GPIOs D0, D1, D3 and D10 (positions 0-3: E, 2, 0, Enter), and positions
4-11 with no pin (Space, Shift, Backspace, the output, BLE bonds, the
bootloader). ZMK's USB name is "ESPuur200 test", and its USB is still the
legacy Zephyr stack, so the command port is a `zephyr,cdc-acm-uart` node
(`e200_bench_uart`) as in ZMK's own logging snippet. The port
(`src/bench.c`) has `st` (`ok zmk e200 v1 out=USB|BLE:n connected=0|1
up=MS`), `uf2`, `reset`, `kbd press POS` and `kbd release POS` (a
position event raised on the system work queue, so it goes through the
keymap as a scanned key does), `out usb|ble|tog`, `bt clear` and `bt sel N`.
`tools/zmk.py flash` and `i2c_keyboard.py flash` each find the other's
firmware by its `st` answer and send `uf2`, so the XIAO moves between the
sketch and ZMK without a button (sketch to ZMK checked). On USB it is five
interfaces: the board's Zephyr console (`-if00`, where a crash report
would go), HID (`-if02`) and the command port (`-if03`). Checked from the
dev machine on 2026-11-19: it pairs with BlueZ (Just Works, bonded, an
input device made from its HID service), taps go out over USB and over
BLE without errors, and it reconnects 4.2-8.5 s after a restart (BlueZ's
scan is most of it). The reports themselves were not seen: the dev
machine's only desktop is a remote one with no input devices, and its
`/dev/input` and `hidraw` nodes are root's. The image is 205 KB of flash and 55 KB of
RAM.

**What K1 built.** The I2C link (`src/i2c_link.c`, on when the device
tree has an `e200,i2c-link` node) serves the register frame of "Keyboard
plan" on the XIAO's I2C pins with the TWIS (`xiao_i2c` with compatible
`nordic,nrf-twis`, the `TWIS_SDA` and `TWIS_SCL` pin functions on D4 and
D5 and the nRF's pull-ups, as the sketch had them), with the interrupt line
on D2, open drain. Zephyr 4.1's driver (`i2c_nrfx_twis.c`, buffer mode)
was the open question: nrfx raises "write done" with the bytes written
before "read request" when a repeated start turns the write into a read,
and the TWIS holds the clock low until each buffer is given, so the
register number is known when the reply is asked for, even when another
interrupt delays ours. Both callbacks run in the TWIS interrupt under a
spin lock shared with the queue. A report is taken off the queue when the
read is asked for, not when it ends, since the driver passes nothing on
after that. Register 0xFE says 16 (`CONFIG_E200_I2C_LINK_VERSION`; the
sketch says 1-3). A full queue has its newest report replaced. The command
port adds `i2c st` (registers and counts of probes, reads and writes),
`i2c log` (the last 16 transactions, such as `W10=03`, `R70`, `P`), `i2c r
HEX16` (a report queued past the keymap) and `wake` (the line low for 20
ms). Checked on the bench 2026-11-19 with the board's bench UART build:
after `wake` the board left deep standby and made `P Rfe W10=03 R10 W02=00
W00=08`, then `R02 W01=00` once a second; two reports queued were read
as `R02 R70 R02 W01=00` each, and the line went high again. The board's
own log could not be read (the bridge is the sketch's), so whether it
logged the keyboard as found is not seen. The driver has a slip that does
not matter yet: its suspend path calls `shim_nrf_twis_disable()` without
its argument, which fails to build with `CONFIG_PM_DEVICE` on (ZMK's sleep
turns it on; K7).

**What K2 built.** The first patch
(`keyboard/patches/0001-endpoints-external-output.patch`) adds
`CONFIG_ZMK_ENDPOINT_EXTERNAL` to ZMK: while the module's
`zmk_endpoint_external_active()` returns true, `endpoints.c` hands each
keyboard report to `zmk_endpoint_external_send_keyboard()` and each
consumer report to `_consumer()` instead of USB or BLE, and drops mouse
reports. ZMK's own endpoint selection carries on underneath (USB with a
cable, BLE when connected), but its changes no longer clear the reports
while the external output is on: a first version let a BLE reconnection or
a profile switch put an empty report into the I2C queue, which lets go of
every held key on the ESP32-S3. The I2C link is that output
(`src/i2c_link.c`): the report body, 8 bytes with HKRO and 6 keys (checked
at build time), goes into the queue as it is, and nothing is queued until
the main chip has set the report mode, as a USB report goes nowhere with
no host. Consumer reports are dropped. The output was on from the start
(`CONFIG_E200_I2C_LINK_OUTPUT`) until K3's switch decided it (now on in
I2C mode and off in Wireless); on the
command port `out i2c` turns it on and `out usb|ble|tog` off, each letting
every key go on the side left and the side taken (one empty report each),
and `st` says `out=I2C(BLE:0)` and the like. `i2c st` adds the reports
queued, those made before the report mode, and the last read from 0x70;
`i2c log` shows each report read as `R70:MM.KK` (modifiers, first key).
The test shield has Right and Left at positions 12 and 13, keys that change
no text in the note. Checked on the bench 2026-11-19 from the keyboard's
side: Right and Left through the keymap were read as `R70:00.4f` and
`R70:00.50` with their releases, a key held across an endpoint change got
no extra report, and `out ble` then `out i2c` gave one empty report each
way. Not seen yet: the keys arriving in the editor, as the board's log
and screen need the bridge (K4).

**What K3 builds (2026-11-19, checked on the bench XIAO the same day).** The mode switch
(`src/mode.c`, an `e200,mode-switch` node) is read once at start-up,
before ZMK's BLE and the I2C link: active means I2C, inactive Wireless.
The test shield takes D10 for it (open, pulled up: I2C; to ground:
Wireless), so the bench XIAO with nothing on D10 runs in I2C mode, and
its Enter key (position 3) has no pin any more. A move of the switch
restarts the chip after 30 ms of debounce. In the Wireless mode the I2C
target is never registered and the line is left alone, so the ESP32-S3
finds no keyboard on I2C, and the I2C output is off (`out i2c` is
refused). For the bench, `mode i2c|wireless` on the command port restarts
in that mode whatever the switch says, and `mode switch` goes back to the
switch; the choice is kept in GPREGRET2, which a restart keeps and a
power-up clears (GPREGRET is the UF2 bootloader's), and a move of the
switch clears it too. `mode` alone says the mode, the switch and whether
it was forced, and `st` starts with `mode=`.

The second patch (`keyboard/patches/0002-ble-hold-off.patch`,
`CONFIG_ZMK_BLE_HOLD_OFF`) makes `update_advertising()` ask the module's
`zmk_ble_hold_off()` and not advertise while it says so. The plan was to
skip `bt_enable()` altogether, and the first build did that; it halted the
XIAO at every start-up. ZMK loads all settings in `main()`, and Zephyr's
`bt/` handlers run even before `bt_enable()`. With a bond stored, the GATT
hash commit compares the stored hash with one that cannot be computed yet
(PSA crypto is started by `bt_enable()`), calls `sc_indicate()`, and that
schedules `gatt_sc.work`, which only `bt_enable()` initialises; the system
work queue then calls a null handler. Zephyr's default fatal handler halts
the chip, and USB stops answering, so the XIAO could not be reached
without a double press of its reset button. Bluetooth is therefore
enabled in both modes and kept silent in I2C mode; what the enabled host
and an idle controller cost is for K7. The command port's firmware now
also has `CONFIG_E200_BENCH_FATAL_TO_UF2`: a fatal error restarts into
the UF2 bootloader, so that a bad image can always be replaced from the
command line.

Checked on the bench: in I2C mode the dev machine, bonded on profile 0,
stays disconnected and the board finds the keyboard; after `mode
wireless` the I2C target does not answer and the dev machine connects
(20-40 s after the restart, as BlueZ's background scan takes it); `mode
switch` goes back. ZMK sends to BLE only while its active profile is
connected, so a host bonded on another profile can be connected with
`out=USB` still; `st` shows the active profile and whether it is
connected (`ble=P/C`) and ZMK's preferred transport (`prefer=`). ZMK
picks USB while the cable is in, whose reports the bench build drops
(K4), so in the Wireless mode that build makes BLE the preferred
transport 2 s after the start. ZMK saves `bt sel` and `out` a minute
after the change (`CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE`), so a restart
sooner loses them. Not measured: the XIAO's current with the radio off,
as the PPK2 powers the board; for K7.

**What K4 builds (2026-11-19, checked on the bench the same day).** The sketch's
bench protocol in the module, so that the ZMK XIAO takes the sketch's place
on the same wires. `src/bridge.c` (an `e200,bench-bridge` node) receives
the board's console on uart0 (D7, RX only in its pinctrl, no pull, 460800
at start), in Zephyr's asynchronous mode with two 256-byte DMA buffers and
a 200 µs timeout: the legacy UARTE shim's interrupt-driven mode takes one
byte per interrupt, which at 460800 baud is a byte every 22 µs. The bytes
are counted by TIMER2 through PPI (`CONFIG_UART_0_NRF_HW_ASYNC`, which
Zephyr calls deprecated): the shim's default enhanced mode stops and
starts the receiver at every pause as long as the timeout, and when the
board's output came in bursts (its radio starting, about 1.3 s after each
start) a byte now and then began during the restart; the receiver took up
the middle of it, a framing error stopped it again, and a stretch of the
line came out bit-shifted, in a third of the starts. The sketch's single
continuous DMA receive never showed it on the same wires. An error stops
the shim's receiving; a lone one starts it again at once, while errors in
a row (the board in reset, in deep standby or without power, which leave
its TX line low or floating) wait 50 ms each time, about 20 restarts a
second, with `rx_errors=N/0xR` in `st` counting them. The shield's
`.conf` also has `CONFIG_UART_0_INTERRUPT_DRIVEN=n`, while the USB
command port keeps the interrupt-driven API, and
`CONFIG_UART_USE_RUNTIME_CONFIGURE`, which ZMK turns off, for `baud`. What
goes to the board is sent by a thread on UARTE1 through its registers (the
`uart1` node stays disabled), as the sketch does: the pin is driven high
and given to the UARTE before a frame and let go 50 ms after the last,
since letting go through a pinctrl sleep state would need
`CONFIG_PM_DEVICE`, which the TWIS driver does not build with. RESET and
G0 are open drain on D8 and D9 (`run`, `boot`). The command port
(`src/bench.c`) parses the 0x1F frames in its USB interrupt and puts
their bytes on a 1 KB queue to the board; when that queue is short of room
it stops reading USB until the thread has sent some, so the host waits
rather than losing bytes (esptool's stream). The board's bytes go to USB
with 0x1E doubled, and the port's own lines start with 0x1E while the
bridge is on; DTR going low ends the bridge. The sketch's `r HEX16`
(answered `ok T0 T1` in microseconds, for `latency`), `gone SECS` (the
TWIS target unregistered, then registered again in mode 0, with a `back
T` line), `bridge`, `run`, `boot`, `baud`, `raw` and the unsolicited `mode
N T` lines are there; `tab5` and `k` are not (the Tab5 Keyboard stays the
sketch's). Two differences: a full queue replaces its newest report rather
than answering `err full`, and `gone` does not hold up other commands.
`CONFIG_E200_BENCH_NO_USB_HID` drops the reports ZMK would send over USB
(through the external output), so on the bench keys never reach the
computer the XIAO is plugged into. `tools/i2c_keyboard.py` finds the ZMK
firmware as well as the sketch, and `tools/zmk.py` goes through the
bridge's pty while a bridge holds the port.

Checked on the bench with the board on the PPK2, the ZMK XIAO in the
sketch's place: the bridge carried the board's log through 17 starts with
no byte wrong; `flash-board` wrote the bench build twice (2 min 42 s each,
the hashes verified); `run` restarts the board; `latency` gave key to
display 14.7 ms median, p90 16.7, worst 38 (100 keys; the sketch's 13.7,
17.2 and 29 over 200); `gone` was seen by the board after 180-220 ms and
the keyboard found again 90-210 ms after it came back; deep standby at
5.0 mA was left by a key (`keys 'Right'`, woken by the keyboard line,
editor ready at 988 ms) and by `wake`, and after `ppk2.py cycle` the board
started and found the keyboard. The 600-key burst is K5's. Found on the
way, in the tools: `i2c_keyboard.py -p` now defaults to the bridge's
console while a bridge runs (`/dev/ttyACM0` was the PPK2, and a `latency`
run opening it made the PPK2 drop its output and the holder exit), its
`latency` and `gone` send `run` through their open keyboard port (the
reader on it took the answer from a second opener), and `zmk.py` expects
the port to go away after `mode ...`.

**What K5 found (2026-11-20, on the bench with the board on the PPK2).**
The ZMK XIAO in I2C mode, the board's bench build with
`CONFIG_ESP200_LATENCY_TRACE`. So that scripts type through ZMK's keymap
as scanned keys would, the test shield's keymap now has 91 positions: 0-13
as before, then A-Z (14-39), 1-0 (40-49), the punctuation keys (50-60,
GRAVE at 57), Tab, Esc, Ctrl, Alt, the arrows and editing keys and Menu
(61-72), F1-F10 (73-82), and LANG1, LANG2, INT1-INT5 and LANG5 (83-90).
`i2c_keyboard.py --keymap` reads the positions from the keymap file and
presses them (`kbd press POS`, modifiers first) instead of queueing
reports past the keymap (`r`). Both firmwares now time each report from
queued to the board's read of 0x70 (`i2c wait`). Results:

- Key to display, 100 keys each, the note emptied first: ZMK through its
  keymap 14.5 ms median, p90 16.5 (four runs 14.4-14.6), the same as ZMK's
  raw reports; the stand-in sketch on the same bench the same night 13.3
  and 13.5 ms (its 13.4 of 13h). The board's own part is 8.6 ms with
  either. The note matters: without emptying it, each run adds 100
  characters to the recovered note and the board's part grew to 17 and 21
  ms, so `latency` now empties it after F1 (K4's 14.7 was taken on a short
  note). The 1.1 ms between the two firmwares is not at the link: a report
  waits 2.0-2.1 ms median from queued to read with ZMK (1.0-3.9 ms) and
  1.95 ms with the sketch (whose clock counts in steps of 0.98 ms); the
  command port answers 0.2 ms slower in ZMK, and the rest is, by
  elimination, the board's trace line coming back through ZMK's bridge
  (UART receive with a 200 µs timeout, then USB). Neither path exists in
  the device, so ZMK costs nothing measurable over the stand-in for key to
  display.
- 600 keys in a burst (`burst`: 30 numbered lines of 20 keys, a capital
  and a comma in each, then the board's screen at the end and on each page
  from the top compared with the simulator's): none lost at 31, 45 and 57
  keys a second (every screen identical), lost from about line 10 at 95 a
  second (269 of 1,260 reports replaced in the full queue), and most of
  them at the command port's full speed of 463 a second (952 replaced).
  The board drains about 130 reports a second, some 60 keys, because the
  editor draws and flushes after every key (`core/src/app_run.c`) and the
  drawing grows with the note; above that rate the keyboard's 32 reports
  fill and a full queue replaces its newest, so taps go and no key is left
  held. 57 keys a second is three times the fastest typing, but the 13d
  burst over the console ("faster than it is handled") passed only because
  the console has a 4 KB ring. Since then (same day) the editor takes
  every key already waiting before it draws (`app_run.c`, for up to
  100 ms): none lost at 155 keys a second, 1-8 of 1,260 reports replaced
  at 231-232 a second, 127 at 307 and 368 at 496, where the I2C link and
  the reads of the report count are the limit rather than the drawing.
  Key to display 14.8-15.0 ms median, the board's part 8.9 ms (8.6 before):
  the look for a waiting key costs about 0.3 ms. A first build lost 0.6 ms
  more, as the look gave the CPU's speed back to power management and took
  it again, and waited one tick, which `ticks()` makes of 0 ms. `burst`
  now waits 2.5 s after the board goes quiet before it pages: the recovery
  copy of the unsaved text is written 2 s after the last change and holds
  keys while it is written (160-315 ms for a short note, 863 ms for the 30
  lines), and a page key in that time came after its screen dump.
- The keyboard going away with a key held (`--keymap gone -n 5`): seen
  gone after 178-221 ms, found again 106-191 ms after it came back. Once,
  after a burst run, the board's first probe at start-up missed the
  keyboard and the next, a second later, found it, after the editor's
  first flush; `start_with_keyboard` now takes the two in either order.
- Deep standby (0x1D `P` `s` over the bridge) and a key through the
  keymap, three times: woken by the keyboard line each time, editor ready
  at 1,025-1,033 ms, the note, the cursor and the unsaved text back. The
  waking key is not typed (the wake is a restart), as designed.
- Japanese keys through the keymap, on the US layout: LANG1, INT2
  (Katakana/Hiragana) and LANG5 switch Kana (日本語 from "nihongo", あい);
  INT1 gives `\` and `_`, INT3 `\` and `|`; LANG2, INT4 and INT5 do
  nothing; GRAVE gives a backtick. With `E200_KEYBOARD=jis`: GRAVE
  (Hankaku/Zenkaku) and LANG1 switch Kana, INT1 and INT3 as before,
  Shift+2 gives `"`. All as `hidkbd.c` decodes them; ZMK's 6-key report
  takes usages up to 0xFF.

**What K6 found (2026-11-19, on the bench with the board on the PPK2).**
The ZMK XIAO in the Wireless mode (`mode wireless`), on BLE profile 1 (the
dev machine has profile 0), and the board's bench build with the default
source `any`. Restarted with no bond, the board took ZMK's advertisement in
its pairing window, paired with Just Works and opened it: ESP-IDF's HID
host takes ZMK's report map (report IDs, keyboard and consumer reports),
and keys through ZMK's keymap (`zmk.py tap`) and as raw reports reached
the editor. For scripted keys over BLE, the command port's `r HEX16` now
sends the report through ZMK's HID to the connected BLE profile when the
I2C output is off (`err not connected` otherwise), and `bt drop`
disconnects the active profile; `tools/ble_keyboard.py` drives the ZMK
firmware as it does CircuitPython (through the bridge while one runs), with
no quiet cases in `reconnect`. Two board-side changes came out of it (BLE
source, above): connecting at a 15 ms interval with latency 30, and the
connected flag set before the open, as a drop during the open left the
board deaf for good. Measured with `CONFIG_ESP200_LATENCY_TRACE` in the
bench build, `ble_keyboard.py latency -n 100`: at the old 50 ms start the
whole run, key to display 48.6 ms median, p90 81, worst 111; at 15 ms,
29.9 ms median, p90 38, worst 61, of which the board's own part 13.1 ms
median (8.3 at 50 ms; not explained). The command and the board's line
pass the bridge both ways, which the CircuitPython runs did not. Opening a
bonded keyboard, from found to ready: 1.1-2.0 s (4.3-5.0 s at 50 ms; the
HID host's service discovery is a run of round trips). `reconnect -n 5`:
after `bt drop`, found 0.64-1.61 s and connected 1.68-3.46 s after the
drop, including one drop during the open; after a restart of the XIAO,
connected 5.5-6.2 s after its reset, found only 4.5-5.3 s after it,
because the board notices the old link gone at the 4 s supervision timeout
while ZMK advertises again after about 1 s. The first key after
reconnecting 28-58 ms. Profiles: `bt sel 0` leaves the board's link up and
its keys stop; `bt sel 1` and the next key reaches the board at once, with
no reconnection. A key woke the board from short idle (21 ms to the end
of the flush). Current with the keyboard connected at 15 ms, Wi-Fi up
(PPK2, 1 s means): editor waiting 113-121 mA, about 116 (93.5 mA with the
bonded keyboard away and the slow scan, 86 mA with I2C only); short idle
39-54 mA, mostly 40-45 (28.1 and 17 mA). ZMK asks for 15 ms whatever the
board connects with, so this is the steady state with this keyboard; a
longer interval in short idle (asked for by the board, at the cost of a
slower first key) is the obvious saving, not tried. Internal heap in the
bench build: 108,987 B free after the first flush, 68,128 B at the lowest
during a TLS handshake, largest block 32,768 B at idle; lower than 13h's
figures (138,339 B), not looked into.

**Open points:**

- ~~Whether Zephyr's nRF TWIS target driver (buffer mode only) hands over
  the register number of a write-then-read before the read is served.~~
  It does (K1, above).
- ~~Whether ESP-IDF's HID host takes ZMK's BLE report map (report IDs, as
  CircuitPython's had).~~ It does (K6, above).
- Once in K6 the board did not find ZMK: after the board spent 4 minutes
  flashing (its link to ZMK lost), it started and scanned for 90 s without
  taking ZMK's advertisement, though the dev machine saw ZMK advertising
  on the bonded address and nothing was connected to it; a restart of ZMK
  and the board connected at once. Holding the board in its ROM loader for
  3 minutes and restarting it did not do it again (found 2.5 s after the
  start). Not explained; watch for it.
- ~~Keys faster than the board handles them (K5). The board takes about
  60 keys a second, as the editor draws and flushes after each key.~~ The
  editor now takes every key already waiting before it draws: about 200
  keys a second (K5, above). The keyboard still queues only 32 reports
  (16 keys), so a stall of the editor longer than about a second of fast
  typing would still cost taps; the recovery copy of a long note (863 ms
  for 30 lines) and a save come near it. A longer queue on the keyboard
  (1 KB per 128 reports; the count register goes to 255) is the remaining
  answer, not done.
- The mode pin's pull-up draws about 0.25 mA while the switch holds it to
  ground. The final switch should drive the pin both ways (a second
  contact to the supply), so that no pull is needed, or the low position
  should be the one used less.
- Sleep in I2C mode. A wake from ZMK's system off restarts the chip and
  loses the key that woke it, which is also the key meant to wake the
  ESP32-S3 through the line. Idle with interrupt-driven scanning may be low
  enough; to be measured with the PPK2 powering the XIAO before deciding.
- The key matrix and keymap wait on the key layout. The Tab5 Keyboard
  cannot run ZMK (its STM32F030 has its own firmware).

#### Keyboard hardware: earlier prototypes and tools

The owner built two HP 200LX-style keyboards in 2024, neither finished
(first prototypes only). They are not designs to copy; they show what the
owner tends to want, which the keyboard's own hardware (K8 and after)
should weigh.

| | Choc version | 5×5 version |
|---|---|---|
| Keys | 88 Kailh Choc v1, 15 × 6, 15.4 mm pitch, 3D-printed keycaps | 83 6×6 mm SMD tactile switches, 14 × 6 and an on/off key, 10.6 mm pitch |
| Board | 231 × 92 mm, two layers | 152 × 68 mm, two layers (the 200LX is about 160 × 86) |
| Controller | Feather nRF52840 Express, every row and column on a GPIO | XIAO nRF52840, most rows and columns on a PCF8575 I2C expander |
| LEDs | Status and indicator LEDs on a PCA9685 (I2C PWM) | A backlight LED under every key on one PCA9685 channel, Fn and Shift indicators |
| Other | Three slide switches; case with a tilt base, side walls and a leather bottom | TrackPoint on PS/2 (5 V charge pump that can be switched off, level shifters), rotary encoder with push, LiPo connector, Qwiic (I2C) connector, power slide switch |
| Firmware | CircuitPython and KMK, BLE | The same; Mac layout with 英数 and かな beside Space, a Fn layer with the USB and BLE controls; deep sleep on a pin tried |

Both are grid layouts with 15 or 14 columns. The Choc version's printed
face plate puts the shifted symbols and the Fn functions above each key in
two colours, as the 200LX does (orange for shifted, blue for Fn): F11,
F12, Insert, Print Screen, Caps Lock, Page Up and Down, Home and End on the
arrows, off, brightness and volume.

Tendencies: the nRF52840 on a XIAO-sized module, which the firmware plan
already uses; I2C for every helper chip, which suits the I2C link to the
ESP32-S3; a hard power switch; indicator and backlight LEDs; a pointing
device and an encoder; Fn legends printed 200LX-style; Japanese input keys
next to Space; parts that can be hand-soldered (0805) and boards made by
JLCPCB. If the matrix goes through an I2C expander again, ZMK's support for
scanning through it needs checking first, and the expander must leave pins
for the mode switch and the interrupt line.

**The 5×5 version under ZMK (shield `lxm5x5`, 2026-12-06).** The
prototype runs this repository's ZMK as a BLE (and USB) keyboard:
`tools/zmk.py flash --shield lxm5x5`, built in `keyboard/build-lxm5x5`.
The pins come from its board file (the schematic's netlist has a column
too many) and its KMK firmware: the matrix's diodes have the anode on the
row, rows 0-2, 4 and 5 and columns 0-10 are on the PCF8575 (0x20), row 3
and columns 11-13 on D1, D6, D9 and D0. ZMK scans it with its own matrix
driver, `col2row` with every pin active low (columns sunk one at a time,
rows read with the expander's weak pull-ups), polled every 10 ms because
the expander's INT is not connected; a scan is about 40 I2C transfers at
400 kHz. Zephyr's `pcf857x` driver cannot do this (it writes 0 to a pin
configured as an input, which on this chip drives it low, and refuses the
pull-up flag), so the module has its own small GPIO driver for the chip
(`src/pcf8575.c`, compatible `e200,pcf8575`). The PCA9685 (0x40) comes
out of reset with its outputs pushed and low, which lights the Fn, Shift
and ON LEDs (wired from the battery to the pins), and asleep it holds every
output in its off state, which is that same low: the first version, which
put the chip to sleep with the outputs as they come from reset, kept all
three lit whenever no LED was meant to be. `src/pca9685_indicators.c`
therefore makes the outputs open-drain and inverted (MODE2 INVRT, OUTDRV
clear), so that off is floating and on sinks: it lights the ON LED for a
second at start, the Fn LED while the Fn layer is on and the Shift LEDs
while a Shift is in the report, and puts the chip to sleep (it draws
milliamps awake) while all are dark. The backlight's BSS138 gate has a 10 k
pull-down, so its floating channel keeps it off; open-drain outputs could
not light it. The ON key (D10 to ground) held for 2 s turns the keyboard off
(ZMK's soft off, through a sideband kscan) and a press wakes it. EN5V
(NFC1) is held low, so the TrackPoint's charge pump stays off; the
TrackPoint, the encoder and the backlight are not used. The keymap is the
KMK firmware's Mac layout with Fn momentary instead of a toggle, ESPuur200's
app keys on Fn+1-0, - and = (as in `e200_test`), the KMK firmware's
output, bond, restart and bootloader keys on Fn+Q-T, BLE profiles on
Fn+A-G and PgUp, PgDn, Home and End on Fn and the arrows. The command port
is in (`zmk.py st`, `tap`, `uf2`), so the tools reach it as they reach the
bench XIAO; its USB and BLE name is "ESPuur200 LXM5x5". The KMK files on the
XIAO's CircuitPython drive were saved in
`~/.local/share/esp200/lxm5x5-circuitpy-backup` before the first flash.
Checked 2026-12-06: both chips answer, the matrix scans with no I2C
errors and no phantom keys, it pairs with the dev machine's BlueZ (an input
device made from its HID service) and keys pressed through the keymap go
out over BLE without errors. The owner's presses all reached the expected
positions, the Fn layer included, and the ON key's hold took the keyboard
off USB and a press brought it back (seen in the log; with the first LED
driver nothing on the board showed it).

**Tools and suppliers (decided 2026-11-23).**

- Schematic and board layout in KiCad.
- Boards made and assembled by JLCPCB. Parts are chosen from JLCPCB's
  parts library (jlcpcb.com/parts): Basic parts first, then Extended parts
  in stock (each Extended part type adds a setup fee to an assembled
  order). Parts JLCPCB does not list come from LCSC.
- Helpers to try: `kicad-jlcpcb-tools` (BOM and placement files for
  JLCPCB, part search), `easyeda2kicad.py` and `kicad-lcsc-manager`
  (symbols, footprints and 3D models from LCSC part numbers), SKiDL
  (schematics written in Python), and the `@jlcpcb/mcp` server for part
  searches.
- Mechanical parts (case, keycaps, plates) in Python with build123d, and
  SolidCraft (solidcraft.io), a CAD program with an MCP server built in.

**Key switch under consideration (2026-11-24): Panasonic EVQQ2B03W**
(LCSC C79178). A light-touch switch said to be of better quality than the
cheap 6×6 tactile switches of the 5×5 prototype: 0.25 mm travel, 0.5 N,
3.1 mm tall, a φ3 mm plunger, rated for 2,000,000 cycles; body 6.5 × 6.0
mm, J-bent terminals 6.6 mm apart. Panasonic's land pattern for reference
spans 10.0 × 5.0 mm (pads 3.2, 3.6 and 3.2 mm across, 4.0 mm between
rows), wider than the body.

- Pitch. With the reference pads along the row, the tightest pitch is
  about 10.5 mm (0.5 mm between neighbouring pads); front to back the body
  would allow about 7 mm, so the keycap decides. At the 5×5 prototype's
  10.6 mm, 14 × 6 keys take 148.4 × 63.6 mm, about 152 × 68 mm with a 2 mm
  edge (10.5 mm: about 151 × 67; 11 mm: about 158 × 70), inside the
  200LX's width of about 160 mm. The controller, the on/off key and any
  encoder or pointing device are extra, under the keys or beside them.
- Room on the board. At 10.6 mm only about 0.6 mm is left between the pads
  of neighbouring switches in a row, which reflow at JLCPCB handles but
  which leaves no place there for the matrix diodes and LEDs (the 5×5
  board had them between switches). They go in the strip of about 4.6 mm
  between rows or on the back. Turning the switch 90° puts the 10 mm front
  to back and frees room in the row. Pads trimmed towards the 6.6 mm
  terminals (about 8 mm overall) would still reflow and free room too.
- Keycaps sit on the φ3 mm plunger, so they need a socket or glue joint
  for it rather than the 6×6 switch's stem.

**Key switch chosen for now (2026-12-01): ALPS Alpine SKRWAME030
(LCSC C19724052), a metal dome switch,** in place of the EVQQ2B03W above.
A metal dome may give a click closer to the 200LX's
than a tactile switch. KeebDeck Basic (github.com/solderparty/keebdeck_basic_hw)
shows a simple stack with metal domes under a silicone keypad, but its
domes are a sheet made to its own layout, which is hard to have made for
another layout. The SKRW is a single dome switch placed like any SMD part:
3.7 × 3.7 × 0.35 mm, 0.15 mm travel, "sharp feeling type", reflow at most
twice.

| Model | Force | Rated life | Supply |
|---|---|---|---|
| SKRWANE030 | 1.27 N | 1,000,000 | not on LCSC when looked up; datasheet on DigiKey |
| SKRWAME030 | 1.57 N | 1,000,000 | LCSC C19724052 (chosen) |
| SKRWAEE030 | 1.57 N | 500,000 | LCSC C110294 |
| SKRWADE030 | 2.35 N | 50,000 (Alps; JLCPCB's page says 500,000) | LCSC, JLCPCB C110290 |

- Force. All are much stiffer than the EVQQ2B03W's 0.5 N, and a keycap with
  a nub over the dome passes the force through unchanged. Whether 1.27-1.57
  N feels like the 200LX or tiring is the first thing to try. The ADE030's
  2.35 N and (by Alps) 50,000 presses rule it out for typing keys; at most
  for the on/off key.
- Room on the board. At 10.6 mm pitch about 7 mm is left between switches,
  so the diodes and backlight LEDs go beside each key again, as on the 5×5
  board, and the EVQQ2's pad crowding goes away.
- Keycaps carry the design. Alps asks for stemless types to be pressed at
  the centre and warns that a hinged actuator shifts the activation point,
  so a cap of about 10 mm over a 3.7 mm dome needs a nub over the dome's
  centre (the datasheet's operating range is a 0.7 mm circle, so the nub
  must be within about 0.35 mm of it), guidance that keeps it level when
  pressed off centre, and
  something to hold it, as the dome's 0.15 mm stroke does not. The custom
  part moves from the dome sheet to the keypad: a cast silicone mat with
  nubs (KeebDeck's stack with single domes), or a printed face plate with a
  guide per key and caps with a nub and a retaining lip.
- Assembly. No washing, no flux on the switch's top and no flux on the
  board before soldering (flux under a dome kills the click), so one reflow
  pass at JLCPCB with the switches in it. The footprint in
  `hardware/keyboard_pcb` is drawn from the land dimensions in the
  datasheet on DigiKey (four 0.6 × 0.65 mm pads at x ±1.55, y ±1.375 mm;
  pins 1-3 and 2-4 joined inside), as EasyEDA's could not be downloaded;
  check it against EasyEDA's, and the AME030's JLCPCB part number, before
  ordering. The force-stroke curve is members-only.
- Debounce. The datasheet leaves bounce to the firmware per model; ZMK's
  debounce settings may need a look once real switches are on a board.

Next step: a small test board, for example one row at 10.6 mm pitch with
AME030 (and ANE030 if it can be had) beside EVQQ2B03W, with one or two
keycap designs printed in build123d, pressed side by side with the owner's
200LX. `hardware/keyboard_pcb` already has the 83 switches on the 5×5
board's grid and outline (no circuit yet) and a 3D assembly with the
Waveshare 5 inch display beside it.

Keypad (2026-12-02, `hardware/keyboard_pcb/keypad.py`): one printed part
(PA11 or PETG) after the 200LX's, whose keypad is one moulding with each
key hung from the frame by two thin strips at its front edge, the stem
under its rear edge over the contact, and the top rising toward the rear.
Modelled the same way over the SKRW, with the stem over the switch's centre.
A beam estimate puts the click at about 1.9 N pressed at the rear edge and
2.5 N mid-key, with about 0.12 mm of stroke mid-key against the 200LX's
0.5 mm (the 200LX's dome is a plastic dome sheet, softer and longer than
the SKRW). Stroke, printing and fixing are open; see the folder's README.
The 200LX's keypad, layer by layer, with the teardown it comes from:
`hardware/keyboard_pcb/hp200lx_keypad.md`.

**Controller module under consideration (2026-11-24): Raytac
MDBT50Q-1MV2.** An nRF52840 module (10.5 × 15.5 × 2.05 mm, 61 SMD pads,
chip antenna, 48 GPIOs, USB, NFC, certified in the main markets
including Japan) to replace the XIAO on the keyboard's own board. Its pins
are enough for a direct matrix with no expander:

| Use | Pins |
|---|---|
| Key matrix, 14 × 6 (a 15th column for the on/off key and spares) | 20-21 |
| I2C link to the ESP32-S3 and the interrupt line | 3 |
| Mode switch (I2C / Wireless) | 1-2 |
| Indicator LEDs on PWM (Fn, Shift, Caps, power), backlight through a MOSFET | 5 |
| Rotary encoder: A, B, push | 3 |
| TrackPoint: PS/2 clock and data, 5 V enable | 3 |
| Battery voltage (analog) and the divider's enable | 2 |
| Charger status | 1 |
| Optional: the ESP32-S3's RESET and G0 and a UART, as the bench XIAO has | 4 |
| Total | 38-40, 42-44 with the optional pins, of 48 |

USB, VBUS and SWD have pins of their own. Driving the LEDs from the
nRF52840's PWM drops the PCA9685, and with it a second I2C bus (the one
link to the ESP32-S3 is a target). To check before choosing it:

- Pins with limits (from the nRF52840's datasheet, to be confirmed against
  Raytac's spec): P0.00 and P0.01 go to a 32.768 kHz crystal if one is
  fitted (whether the module has one is not on its page; a crystal is
  better for BLE timing and sleep current); P0.09 and P0.10 are NFC and
  become GPIOs by a UICR setting, which ZMK supports; P0.18 stays the
  reset; a few pins near the radio are for low-frequency use only, which
  suits a matrix and LEDs; only eight pins (P0.02-P0.05, P0.28-P0.31) take
  analog input. That still leaves some 4-8 spare.
- The module's inner rows of pads may need finer design rules or four
  layers to reach every GPIO; Raytac's footprint and design guide say.
- Supply: LCSC lists the -1MV2 as C5118826 (about US$6.65, out of stock
  when looked up); JLCPCB's library had only the -U1MV2 (u.FL, C2688382)
  and the -P1MV2 (PCB antenna, C5119772). All are Extended parts. If the
  -1MV2 is not stocked, JLCPCB's parts sourcing or the -P1MV2.
- The antenna needs Raytac's copper-free keep-out at the board's edge,
  facing away from the metal plate that joins the keyboard to the
  CoreS3-SE, or the Wireless mode suffers.
- ZMK needs a board definition of the project's own (same chip as the
  XIAO, so the I2C output and the patches carry over).

#### Keyboard sources

The setting `E200_KEYBOARD_SOURCE` (core `settings.c`: `i2c`, `ble`,
`any` or `none`; empty when not set) names the keyboard sources the board
starts. `port/components/e200port/keyboard.c` reads it with the layout
(`E200_KEYBOARD`) once, after the flash partition is mounted, and calls
the chosen sources' start functions and no others, so a source not chosen
has no task, no driver and no heap. `any` starts every source in the
build, so that whichever keyboard is there types without the file being
changed: the I2C source probes Port A once a second and BLE scans for its
bonded keyboard. It is meant for one keyboard at a time: both sources post
into one decoder, so keys held on two keyboards at once would mix up, and
a keyboard going away lets go of every key. The serial console's keys work
with any choice, `none` included. Without the setting the build's default
runs (`CONFIG_ESP200_KEYBOARD_DEFAULT_*`, `any` unless changed; the final
device will want `i2c`, to keep BLE's heap free). A setting that names a source the build leaves out is
logged (`keyboard: this build has no ble keyboard; using i2c`) and the
default runs instead, so a settings file shared between builds cannot
leave the board without its keyboard. The log line `keyboard: source i2c,
layout us` says which one runs.

Each source has a Kconfig switch, `CONFIG_ESP200_I2C_KEYBOARD` and
`CONFIG_ESP200_BLE_KEYBOARD`; a source switched off is left out of the
build (`port/components/e200port/CMakeLists.txt` drops its file, and BLE's `--wrap` goes with
it). The BLE switch depends on NimBLE's HID service, so it goes when
Bluetooth is turned off, and only that removes Bluetooth's own static RAM
and code. `port/cores3/sdkconfig.no_ble` holds that one line, to be added
after the defaults in a build directory of its own:

```sh
idf.py -C port/cores3 -B build_no_ble -D SDKCONFIG=build_no_ble/sdkconfig \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.no_ble" build
```

Measured on the CoreS3-SE (2026-11-17), with Wi-Fi joining and the
dictionary open, internal heap free after the first flush (minimum so far,
largest block), and the image:

| Build | Source | Internal free | Minimum | Largest | Image |
|---|---|---|---|---|---|
| Both sources, Bluetooth on | `i2c` | 172,231 | 140,200 | 98,304 | 2,262,928 |
| Both sources, Bluetooth on | `ble` (scanning, one bond) | 135,743 | 103,712 | 63,488 | 2,262,928 |
| Both sources, Bluetooth on | `none` | 173,279 | 141,248 | 98,304 | 2,262,928 |
| Both sources, Bluetooth on | `any` (I2C keyboard found, BLE scanning) | 134,695 | 102,664 | 61,440 | 2,262,928 |
| Bluetooth off (`sdkconfig.no_ble`) | `i2c` | 191,943 | 159,912 | 118,784 | 2,016,400 |
| I2C source off | (not run) | | | | 2,258,752 |

So BLE costs 36.5 KB of heap when started and 19.7 KB of static RAM
whenever Bluetooth is built (56 KB in all, as estimated in 13h), plus 246
KB of image; the I2C source 1 KB of heap and 4 KB of image. The build
without Bluetooth with `E200_KEYBOARD_SOURCE=ble` fell back to I2C as
above. With `any`, the XIAO typed over I2C, then (switched to
CircuitPython) over BLE, then over I2C again, into the same note with no
change to the settings or a restart.


Validate the MicroLink revision against the chosen IDF version early. Its
upstream README names IDF 5.3 as tested, which does not establish compatibility
or memory headroom for this application on 6.1.

At each bring-up stage, measure internal heap (free, minimum and largest free
block), PSRAM consumption and task stack margins. Set the completion pthread
stack from measurements. Include large notes, undo history and dictionary
caches; the simulator's 4 MB note limit is not a proven device capacity.
Measure cold/warm conversion and input-to-display latency under shared SPI
traffic, then with BLE, TLS handshakes and VPN reconnects. Define numeric
latency and memory-margin limits before accepting the combined workload.

`tools/load_bench.py` runs the combined workload without restarting the
board, so that an SSH session opened by hand stays open behind the editor:
the sentences of `tools/ime_bench.py` with completion off, then English
lines and conversions with completion on (a few paid requests), then
again with Wi-Fi switched off and on while typing (bench commands `n`,
`N`), with a memory report (`m`) after each phase. Its limits (in the
script): a key while composing median 25 ms, p99 100 ms, worst 250 ms;
warm conversion median 80 ms; any conversion 800 ms; internal heap at
least 16 KB, largest free block 8 KB. First run 2026-11-25 on the
tailnet build with `top` in an SSH session: all met; keys 12-18 ms
median, worst 66 ms; conversion worst 627 ms (cold); heap at least
19,268 B, largest block 15,360 B; the tailnet back 15 s after Wi-Fi, the
SSH session kept.

Power states and targets (step 13j, agreed 2026-11-17; figures for the
CoreS3-SE development board, measured at its 5 V USB input, not targets for
the final device):

| State | When | What is on | Wakes on |
|---|---|---|---|
| Offline writing | typing, Wi-Fi off | CPU scaled 80-240 MHz with automatic light sleep between keys, backlight on | the I2C keyboard's interrupt (G8), timers |
| Connected writing | typing, Wi-Fi joined | as offline, with Wi-Fi modem sleep and the connection kept | as offline, and Wi-Fi |
| Short idle | 60 s without a key (`E200_SCREEN_OFF`, 0 for never) | backlight off, panel asleep, light sleep; Wi-Fi in modem sleep, dropped after 5 minutes | any key; RAM is kept, nothing to restore |
| Deep standby | 15 minutes without a key (`E200_STANDBY`, 0 for never) | the session written (`e200_app_checkpoint`), the touch controller hibernated, every AXP2101 LDO off, deep sleep | the I2C keyboard's G8 (EXT1) or the reset button, then a full start |
| Off | a short press of the power button | the session written, then the AXP2101 off | the power button, then a full start |

- Wake to edit: from short idle the screen is back within 150 ms and the
  key that woke it is kept; from deep standby the editor is usable within
  2.5 s with the note, the cursor and any unsaved text back (the waking key
  may be lost), and Wi-Fi is back in the background within 8 s.
- Unsaved text: the session's recovery copy (see "Session and recovery
  copy"): a reset or power cut loses at most what was typed since the last
  2 s pause (30 s of steady typing at worst); deep standby and off lose
  nothing. If the session cannot be written the board stays on.
- Current, provisional until today's firmware is measured as a baseline:
  offline writing at most 120 mA on average, short idle at most 25 mA, deep
  standby at most 3 mA.
- A BLE keyboard wakes the board from short idle only; its radio is off in
  deep standby and off.
- The power button reaches only the AXP2101's PWRON, and the AXP2101's IRQ
  pin no GPIO (M5Unified's CoreS3 notes say the same; touch, through the
  AW9523B on G21, is the only wake pin it uses). So the button cannot wake
  the chip from deep sleep. While the board runs, `power.c` reads the
  AXP2101's latched key status (register 0x49) every 250 ms over I2C; a
  short press writes the session and turns the AXP2101 off (register 0x10
  bit 0), which the button itself undoes. From deep standby the button does
  nothing until it is held for 4 s, the AXP2101's own power-off, after
  which a press starts the board. The final device should route its power
  key to a GPIO that can wake the chip. Not done: ESP32-S3's ULP could read
  the AXP2101 over I2C in deep sleep and wake the chip on a press.

How it is built (`port/components/e200port/power.c`, step 13j):

- Frequency scaling and light sleep: `CONFIG_PM_ENABLE` with tickless idle,
  80-240 MHz. The key wait (`hal_keys.c`) holds a CPU-at-maximum lock from
  each key until it blocks for the next, so that the editor's work runs at
  240 MHz and only the waits run at 80 and may sleep; a TLS handshake holds
  one too (about 1.6 s of CPU at 240 MHz). BLE's controller keeps the chip
  out of light sleep unless it may sleep between connection events itself
  (`CONFIG_BT_CTRL_MODEM_SLEEP`, timed from the main crystal, which then
  stays on in light sleep).
- Pins in light sleep: ESP-IDF puts every GPIO in an isolated state in
  light sleep (`CONFIG_PM_SLP_DISABLE_GPIO`, selected with tickless idle on
  the S3), which would float the shared SPI bus with the LCD's and card's
  chip selects and the I2C buses (Port A's pull-ups are the chip's own).
  Each driver exempts its pins (`gpio_sleep_sel_dis`). The keyboard's
  interrupt line is a level interrupt rather than an edge, because only a
  level wakes the chip from light sleep; its handler masks it until the
  task waits again.
- USB host: the USB Serial/JTAG console stops working across light sleep.
  ESP-IDF's `CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION` holds the chip awake
  while the host sends USB frames, but lets go after 3 ms without one,
  counted in ticks; a flash erase or the radios hold the tick off that
  long, and in short idle the chip then slept with the host connected and
  dropped off the bus (seen at once on the bench). `power.c` instead holds
  its own lock until `usb_serial_jtag_is_connected()` has been false at
  every key wait for 2 s (5 s after a start, while the host enumerates the
  board again). So on the bench, with the USB cable in, light sleep never
  happens; current runs power the board from a Power Profiler Kit II on
  VUSB (the USB-C socket's 5 V) with no data connection and the internal
  LiPo unplugged (otherwise its charging is measured and a power cut cuts
  nothing), and type through the I2C stand-in.
- Bench UART: for those runs, a build with `sdkconfig.bench_uart` makes
  UART0 on the M5-Bus (G43 TX, G44 RX, 460800 baud) the console, with USB
  Serial/JTAG as ESP-IDF's secondary output, and `hal_keys.c` reads it as
  a second console. The XIAO passes it through its one USB serial port
  (`i2c_keyboard.py bridge`, which splits it into two ports on the PC
  again). UART0's RX on G44 is its IO_MUX pin, and its edges wake the chip
  from light sleep (three at the least), losing the bytes that do it: so
  after half a second with nothing sent, the XIAO sends six 0xF8 bytes
  (never in UTF-8, dropped by the board) over 6 ms before a frame, and
  each byte the board receives holds light sleep off for 2 s. The UART
  driver has no transmit ring, so it holds its APB lock only while a
  write fills the FIFO, and light sleep waits for the FIFO to empty: the
  log is never left in a ring across a sleep. The XIAO drives D6 only while
  it sends and puts no pull on D7, so neither feeds the board through its
  pins when the board has no power; in deep standby the board holds G43
  high (a pad hold, as G43 has no RTC pull; released by `hal_keys.c`, so
  the start's first lines after a wake are not sent) so that the XIAO does
  not read noise. With the log on the UART the start takes about 40 ms
  longer (editor ready 0.996 s after deep standby). The XIAO also has the
  board's RESET (D8) and G0 (D9), open drain: the tools restart the board
  through it (`tools/board_port.py`), and `i2c_keyboard.py flash-board`
  holds G0 low across a reset and runs esptool on the bridge, with the
  bytes passed unchanged (0x1E, which marks the sketch's own lines, is
  doubled when it comes from the board) and no wake bytes. UART0 is the
  ROM loader's UART, which is why the bench console is there and not on
  Port C's G17/G18. On the XIAO nRF52840, D6 to D10 are on GPIO port 1
  (P1.11 to P1.15, 43 to 47 in the core's pin map) and D0 to D5 on port
  0, so the sketch picks the port from the pin number: the first version
  wrote D8 and D9 on port 0, and the board's RESET and G0 never moved
  while the XIAO answered `ok`.
- Short idle: `port_display_sleep` turns the backlight (DLDO1) off and
  sends DISPOFF and SLPIN; the panel keeps its memory, and flushes go on.
  Waking sends SLPOUT (at least 120 ms after SLPIN), waits 5 ms, DISPON,
  backlight. In short idle the app's 250 ms waits are stretched to 1 s.
  Wi-Fi is stopped after 5 minutes (`port_net_pause`: no retries until it
  starts again) and started on the next key, unless an SSH session is open
  (`port_power_net_hold`, taken by `hal_ssh.c` from the handshake until the
  session is freed): a shell left untouched stays connected.
- Deep standby: every wake source is cleared first (automatic light sleep
  leaves a timer armed, which woke the board after a few seconds), then
  EXT1 on G8 low with the chip's pull-up, every AXP2101 LDO off and
  `esp_deep_sleep_start`. The start after it is an ordinary one, which
  finds the session; `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP` skips
  the image check on that start (0.4 s) and the PSRAM test is off
  (`CONFIG_SPIRAM_MEMTEST=n`, 0.9 s of every start). The I2C keyboard's
  queue, with the key that woke the board, is emptied when the port takes
  the keyboard again.
- Bench commands: 0x1D 'P' and a letter on the console: `i` short idle now,
  `s` deep standby, `b` as the power button, `w` the wake cause and when the
  editor first waited, `l` the power-management locks
  (`tools/device_power.py`), `n` and `N` Wi-Fi off and on again (a
  network drop for `tools/load_bench.py`; a key does not undo `n`), `m` a
  memory report (the heap minimum is since the start).
- Echo at open: when the board comes back on the USB bus, the host's new
  tty starts with echo on (and 9600 baud), and the first program to open it
  sends back whatever arrives before it sets raw mode: log text sitting in
  the board's FIFO, which became keys in the note (seen: one `I`, once a
  whole `I (2836) power: U...`). `hal_keys.c` notes, from a tick hook, when
  its TX FIFO drains after being full for 20 ms (no program reading) and
  drops console input for 250 ms after that; the tools wait 0.3 s after
  opening the port before sending. The start no longer logs as the host
  takes the board back, which is what put text in the FIFO at that moment.

Measured on the bench (2026-11-18, USB connected, so no light sleep; I2C
stand-in on Port A, BLE scanning, Wi-Fi joined):

- Deep standby, woken by a key on the I2C stand-in: the editor waiting for
  keys 0.96 s after the chip starts (955-964 ms in some 80 wakes; 2.35 s
  before the PSRAM test and the image check were cut), with the note,
  the cursor and unsaved text back (`Recovered`). Wi-Fi up 6.7-6.8 s
  after the start, of which association 4.8 s (a scan of every channel)
  and DHCP 1.2 s; remembering the access point's channel and BSSID across
  deep sleep could cut the association.
- Short idle, woken by a key on the I2C stand-in: 18-21 ms from the key
  arriving to the end of its flush, the panel's wake included (5 runs).
  Left in short idle, Wi-Fi went off 5 minutes after the last key; the
  next key started it again, and it was up 6.06 s later (association 4.85
  s, one run).
- Typing with frequency scaling, over I2C: key to display 13.7 ms median,
  p90 17.2, worst 29 (200 keys; 13.4 median before).
- Internal heap after the first flush with BLE and Wi-Fi: 116,059 B free,
  minimum 84,028, largest block 43,008.
- Not checked then (all since checked, below and in K6): light sleep itself (needs the board off the USB data
  lines), the power button (needs a hand on it), a BLE keyboard with BLE
  modem sleep, and every current.

The measurement bench was wired and checked on 2026-11-19: the PPK2 at
5000 mV on VUSB through the power-only breakout, the LiPo out, no USB data
to the board, the XIAO on Port A, Port B and the M5-Bus (G43, G44, RST,
G0), the bench UART build on the board. The board's log and screenshots
come through the bridge, `i2c_keyboard.py run` restarts it (editor ready
1.007-1.015 s after the start, 4 starts), and `tools/ppk2.py cycle`
(output off for 1 s) restarts it as a power cut does. Not tried yet:
`flash-board`. A first look at the current, not yet the baseline (the
firmware of step 13j, Wi-Fi joined, BLE scanning, the I2C stand-in
polled, no key typed, the log on the UART; with no USB host the log says
light sleep is allowed):

- From the editor's start until light sleep is allowed (6 s, `power: no
  USB host`): about 160 mA in each 1 s mean, peaks to 1.1 A; it falls to
  about 115-145 mA as Wi-Fi joins.
- Editor waiting, Wi-Fi up, before short idle: 115.5 mA (50 s; 1 s means
  110.6-125.0 mA).
- Short idle (backlight and panel off, from 60 s after the start; Wi-Fi
  still on, as it stops only after 5 minutes): 45.5 mA (200 s; 1 s means
  40.7-56.3 mA), against the provisional 25 mA target.

The baseline (2026-11-19, the same bench, 1 s means; light sleep allowed 6 s
after the start):

| State | I2C keyboard, offline | I2C keyboard, Wi-Fi up | `any`, Wi-Fi up, bonded BLE keyboard away: fast scan | the same, slow scan |
|---|---|---|---|---|
| Editor waiting | 75.5 mA | 86 mA | 113-115 mA | 93.5 mA |
| Typing, about 8 characters a second | 87 mA | | | |
| Short idle (Wi-Fi still on) | 10.0 mA | 17 mA | 43.5-45.5 mA | 28.1 mA (1 s means 20.9-46.6) |
| Deep standby | 5.2 mA (4.1 mA since 2026-11-26) | | | |

The panel and backlight are about 65 mA of the 75.5. Woken from deep
standby by the keyboard line, the editor was ready at 880 ms.

Typing with light sleep, on the same bench (2026-11-26,
`CONFIG_ESP200_LATENCY_TRACE`, `i2c_keyboard.py latency`, keys 50-150 ms
apart, completion off): key report to the end of its flush 10.7-13.2 ms
median, p90 16-20 ms (13.7 ms median on USB without light sleep), so light
sleep costs nothing noticeable. Two kinds of slow key, both left as
possible fine tuning:

- About 30 s into steady typing, one key takes 360-375 ms (key 246 and 250
  of 300 in two runs): most likely the session file written at the latest
  every 30 s (`/flash`, through `safefile.c`) on the editor's own task,
  holding up the key behind it. Over the combined-load check's 250 ms
  limit; runs of 200 keys (about 24 s) never reached it. Writing it from
  another task, or putting the 30 s write off to the next gap between
  keys, would take it off the key path.
- Keys 3, 9, 15, 25 and 30 of the test sentence (spaces after the first
  words, the first time through only; the space after "fox" is not one)
  take 60-120 ms, the same keys in every run. Not yet explained.

Deep standby, looked into on 2026-11-26 (the same bench, 15 s medians;
4.9 mA before, with the ZMK board as the stand-in): the touch controller
(FT6336U, on the chip's own 3.3 V, which stays on) kept scanning, and
putting it into hibernate in `port_rails_off` brought standby to 4.1 mA.
With the AXP2101 switched off (`b`) the input draws 1.1 mA, so about 3 mA is
on the 3.3 V side. None of these changed it: every XIAO wire unplugged
(4.17 mA, so the bench adds nothing), the IMU and light sensor put to sleep,
the ES7210 powered down, the AW88298 held in reset, DCDC3 off, the internal
I2C pull-ups off, the RTC peripherals left unpowered (no keyboard wake), the
SPI pins to the panel and the card floated or held low, the AXP2101's fuel
gauge, charger and ADCs off. Driving every expander output low raised it
(4.6 mA), and making them all inputs switched something on (66 mA). The
rest is not found from the firmware; it misses the provisional 3 mA target
by 1.1 mA. A measurement on the battery's side would tell whether the 1.1
mA on VUSB applies on battery at all. Accepted as it is for the CoreS3-SE on 2026-11-26:
the only CoreS3 figure found published is about 12 mA at 4.2 V at the
battery with M5Stack's own touch-to-wake sleep, and nobody reports lower. Left 15 minutes without a key on the
same day (Wi-Fi up, the source `any` with a bond): backlight on 60-70 mA,
short idle 40-45 mA, Wi-Fi off 12-18 mA (the slow BLE scan), then deep
standby.

Verification proceeds from existing host tests to board storage fault tests,
then combined-load latency/memory tests and power/resume tests. Preserve the
firmware configuration, component revisions, card model, note sizes and
sentence set alongside measurements so later boards can be compared.

#### The tailnet through MicroLink

Built in two steps: a spike (13i), which answered whether MicroLink runs on
the pinned ESP-IDF beside everything else, what it costs, and how it
behaves on a relay and across reconnects; then the integration (step 12,
below the spike's account), which closed the gaps the spike found and put
the tailnet into the CoreS3-SE's usual build.

**What the spike built.** MicroLink v2.3.0 (CamM2325/microlink, tag v2.3.0) and
cJSON 1.7.19~2 come from the ESP Component Registry, pinned exactly in
`port/components/e200port/idf_component.yml`. `e200port` always requires MicroLink (the
build system cannot make a requirement depend on Kconfig), but only
`tailnet.c`, built with `CONFIG_ESP200_TAILNET`, calls it, so without the
switch the linker leaves it out (the usual image grew 160 bytes, the
settings code). The overlay `sdkconfig.tailnet` turns the switch on for a
build of its own (the command is in the file; with `sdkconfig.bench_uart`
too for the measurement bench). Settings (core, `settings.h`):
`E200_TAILNET=on|off` (off by default), `E200_TAILNET_AUTH_KEY` (only to
join; without it MicroLink asks for an interactive login and `tailnet.c`
logs the URL), `E200_TAILNET_NAME` (default `esp200`) and
`E200_TAILNET_TEST=host:port`.

`tailnet.c` waits for Wi-Fi (`hal_net.c` stays in charge of it), then
starts MicroLink from a short-lived task whose stack is internal RAM:
`microlink_init` writes the node's keys to NVS the first time, and a task
with its stack in PSRAM must not write to flash (the first try did, and
ESP-IDF's `esp_task_stack_is_sane_cache_disabled` assert restarted the
board). MicroLink keeps its keys and the peers it has seen in NVS, beside
Wi-Fi's calibration and the BLE bonds, so erasing `nvs` also forgets the
node. Its tunnel is an lwIP netif for 100.64.0.0/10 with no default route:
plain lwIP sockets to a tailnet address go through it, everything else
(completion) goes out as before, so the core's own HTTP code can reach
tailnet hosts unchanged. To check that, the task fetches
`E200_TAILNET_TEST` over HTTP every 10 s with a plain socket and logs the
times, the path MicroLink reports (direct or relayed) and the internal
heap; `tools/tailnet_test.py serve` is the service on the dev machine,
`watch` reads the log and sums the fetches up by path. When Wi-Fi comes
back after a drop, the task calls `microlink_rebind`.

**Compatibility with v6.1.1** (MicroLink's maintainer tested on hardware
with 5.3; its CI only builds on 6.1):

- ESP-IDF's `-Werror` at this project's `-O2` stops on two deliberate
  `strncpy` truncations (`ml_peer_nvs.c`, `ml_wg_mgr.c`) that MicroLink's
  `-Os` builds do not flag. `port/cores3/CMakeLists.txt` turns
  `-Wstringop-truncation` off for MicroLink's library only.
- Bringing the tunnel up crashed (LoadProhibited in `netif_callback_fn`,
  `esp_netif_lwip.c`). ESP-IDF 6.1's esp_netif watches every lwIP netif's
  status and, unless `LWIP_ESP_NETIF_DATA` is on, takes `netif->state` for
  its own `esp_netif_t`; on MicroLink's WireGuard netif it is WireGuard's
  state. `LWIP_ESP_NETIF_DATA` has no option of its own; PPP or the bridge
  turns it on, so `sdkconfig.tailnet` sets `CONFIG_LWIP_PPP_SUPPORT=y`
  (26.5 KB of flash, 16 B of RAM; PPP is never started). MicroLink's
  cellular builds have PPP on, which is likely why it went unnoticed;
  worth reporting upstream.

No change to MicroLink's source was needed, and the pin stays.

**Measured** on the bench (2026-11-20; the bench UART build, source `any`
with the bonded ZMK keyboard in I2C mode, so BLE slow-scanning; Wi-Fi at
-54 dBm; the test peer the dev machine on the same LAN; home DERP region
set to 7, Tokyo, by `CONFIG_ML_DERP_REGION`, since MicroLink does not
measure the regions; the image 152 KB larger with MicroLink, and 26.5 KB
more for PPP, 2.49 MB in all):

- Joining: first registration with the auth key, connected 7.1 s after
  Wi-Fi was up; after a restart (keys in NVS) 6.8-7.2 s, of which the TLS
  handshake with the DERP server is 2.4-2.5 s and MicroLink waits for it
  before it says connected. The direct WireGuard session with the dev
  machine was up 2.4 s before that.
- Direct path, the dev machine's HTTP service: whole fetch 47-52 ms median,
  p90 74-81, worst 90 (connect about 22-31 ms median). The one fetch made
  0.5 s after the first registration, before the peer list arrived, timed
  out (15 s) though the session was up 3 s later; MicroLink's own
  `microlink_tcp_connect` retries once for this reason. Integration should
  wait for the peer's session, or retry.
- Relayed path (UDP port 51820 dropped on the dev machine): no connection
  at all from the board, 7 fetches out of 7 timed out. MicroLink adds peers
  passively ("waiting for peer-initiated handshake"): it starts a WireGuard
  handshake itself only once DISCO finds a direct path, and its transmit
  path drops a packet for a peer without a session (`ERR_CONN` in
  `wireguardif.c`). An idle Tailscale peer starts none either. Once the
  dev machine sent the board a packet (a ping), the dev machine started
  the handshake over DERP and the fetches worked: 248 ms median, p90 257
  (connect 118 ms median). For the device this is the case that matters,
  since the server is idle until the device calls it: step 12 needs
  MicroLink to start a handshake through DERP when an outgoing packet finds
  no session, best fixed upstream.
- Wi-Fi off in short idle and back after a key: Wi-Fi up 6.0 s after the
  key, `rebind` ESP_OK; DERP again after 3.8 s, the direct session after
  5.2 s, but MicroLink went through registering again (17.5 s) and said
  connected 21.6 s after Wi-Fi, three times a fresh start. The first of
  two such drops recovered too, without a restart.
- Memory (internal heap): 98.5 KB free before MicroLink, 40.4 KB when it
  had started (its four task stacks are 42 KB of internal RAM, and its
  static RAM 7.2 KB), 44-45 KB while connected, 34.4 KB at the lowest over
  every run, with completion's TLS handshakes (mbedTLS's buffers are in
  PSRAM, so a handshake took 0.4 KB more at the low point), Japanese
  conversion and BLE scanning; largest free block 23.5 KB. PSRAM about
  130 KB more. The 108,987 B this bench build had after the first flush
  before (K6) is lower than 13h's 138,339 B, not yet looked into.
- Completion with the tailnet up: TLS handshake 1,532 ms, a suggestion 3.1 s
  on a new connection and 0.94 s on the kept one (13h: 2.98 s and
  1.29-1.58 s). Japanese input and conversion worked on the screen meanwhile.
- Current (PPK2 at 5 V, 1 s means): short idle with Wi-Fi and the tailnet up
  (and a fetch every 10 s) 44.7 mA, against 28.1 mA without the tailnet
  (K6); 16.8 mA once short idle had turned Wi-Fi off. MicroLink sends a
  DISCO heartbeat every 3 s and STUN every 23 s.

**What it decides.** Keep the ESP-IDF pin and MicroLink for step 12,
with the two build settings above. Before integration: the relayed
connection to an idle peer (a MicroLink change), the slow re-registration
after `rebind`, and memory. 34 KB of internal heap at worst leaves no room
for SSH; the first candidates are MicroLink's net_io and derp_tx stacks
(22 KB) in PSRAM if they never write to flash, the 30 KB gap between this
build and 13h's figures, and leaving BLE out where the I2C keyboard is used.
Funnel stays the fallback for sync only.

**Step 12, the integration** (2026-11-29). MicroLink is now a copy in
`third_party/microlink` (v2.3.0, the registry's package; nothing upstream
after the tag touches the changes), an ESP-IDF component of its own that
both board projects list in `EXTRA_COMPONENT_DIRS`; cJSON still comes from
the registry. Its README lists six local changes, each marked "ESPuur200" in
the source, to be offered upstream:

1. A handshake when data finds no session. A packet from an ordinary lwIP
   socket to a peer without a WireGuard session was dropped, and MicroLink
   waited for the peer to start one; only its own `microlink_tcp_connect`
   asked for a handshake. wireguard-lwip now calls back for such a packet
   (once per 5 s for a peer, not while it already retries), and wg_mgr
   posts the same request `microlink_tcp_connect` does: a handshake through
   DERP, another to a direct path if DISCO has one, and CallMeMaybe. TCP's
   retransmission then carries the connection, so the terminal, Filer and
   the core's HTTP code reach an idle peer unchanged.
2. The tunnel's link stays up. wireguard-lwip marked it down while no peer
   had a session, and lwIP then routed 100.64.0.0/10 out of Wi-Fi: the
   first packets to a peer went to the router in clear, and the
   connection kept the Wi-Fi address as its source, so it never worked
   once the session came up. This, as much as the missing handshake, was
   why the spike's relayed fetches all timed out.
3. A reconnect asked for starts at once. `microlink_rebind` queues a
   reconnect for the coord task; while the task was backing off after the
   network went (up to 16 s by then), the command was taken and the
   backoff still ran in full. That was the spike's 21.6 s; the reconnect
   itself (DNS, TCP, Noise, register, map) takes about 4 s.
4. "DERP output cb: not connected" once a minute, not for every keepalive
   (two lines a second while the network was down).
5. `CONFIG_ML_NET_STACKS_IN_PSRAM`: `ml_net_io` (8 KB) and `ml_derp_tx`
   (14 KB) never write to flash, so their stacks go to PSRAM; coord and
   wg_mgr write keys and peers to NVS and keep theirs internal.
6. `microlink_set_relay_only`, a test aid: DERP only, direct DISCO and
   WireGuard packets dropped, so peers must relay too. The setting
   `E200_TAILNET_TEST_RELAY=on` turns it on, which checks the relayed path
   without touching the dev machine's firewall; `E200_TAILNET_TEST_EVERY`
   sets the probe's interval.

Three of MicroLink's larger tables (`pending_probes`, the DISCO shared-key
cache and the packet filter's flows, 5.9 KB) are marked
`EXT_RAM_BSS_ATTR`, and `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` is on
for the CoreS3-SE, which also puts the static data of lwIP, Wi-Fi and
Bluetooth in PSRAM: static internal RAM fell from 196.5 KB to 175.3 KB.
`sdkconfig.tailnet` is gone: `CONFIG_ESP200_TAILNET`, PPP for esp_netif,
the DERP region and the PSRAM stacks are in `port/cores3/sdkconfig.defaults`,
so the usual and the bench builds have the tailnet, joining only with
`E200_TAILNET=on`. The image is 2.79 MB, 180 KB more than without it. The
Waveshare project has the same settings since its W6 (2026-12-04), with
`ml_coord`'s stack in PSRAM as well (on both boards).

Measured on the PPK2 bench (bench UART build, Wi-Fi at -59 to -65 dBm,
the dev machine as the peer on the same LAN, region 7 for DERP):

- Relayed, with `E200_TAILNET_TEST_RELAY=on`: the first fetch after
  joining worked every time, the board starting the handshake itself:
  connect 0.6-1.0 s, including the handshake through Tokyo's DERP.
  Before change 2, the first fetch still timed out (its SYN had left over
  Wi-Fi). After the board had been off for 10 minutes, so that the dev
  machine's tailscaled had dropped it, the first connect took 717 ms.
  Later fetches: connect 50-150 ms, a small page 130-330 ms whole; 1 MB
  in 25.7-27.5 s (about 40 KB/s) with an SSH session running `top` over
  the same path.
- Direct: 1 MB in 6.7-7.3 s (about 150 KB/s), the same with the two
  stacks internal or the static data internal (built and measured both
  ways), and whether the CPU was at 240 or 80 MHz: lwIP's 5,760-byte TCP
  window over the tunnel's round trip is the limit, as 19f found for
  SFTP. (19f's 220-300 KB/s for the same probe was not reproduced.)
- MicroLink's 25 s keepalive keeps a session with every peer it has
  talked to, and the peer renews the keys over it, so a peer is cold only
  after the board has been away for some minutes.
- Wi-Fi off for 25-40 s and back (bench commands `n`, `N`): the tailnet
  connected 4.3-4.6 s after Wi-Fi (21.6 s in the spike; DERP itself
  2.5-2.9 s), the first fetch after it worked, and an SSH session running
  `top` across the drop carried on.
- The control server closed the long-poll once, about 60 s after joining;
  MicroLink registered again within 5 s, the WireGuard sessions staying
  up (upstream behaviour, not changed).
- Internal RAM with the keyboard source `any` (BLE scanning) and the
  tailnet: 59 KB free once joined, largest block 31.7 KB, 42.9 KB at the
  lowest (19f: 22-27 KB and 11 KB, too little for SSH). With the terminal
  logged in to the test sshd over the relay and running `top`: 41.6 KB
  free, 25.8 KB at the lowest, largest block 15 KB, against the step 13
  limits of 16 KB and 8 KB. Each change's part, measured the same way:
  the PSRAM stacks 22.5 KB, the PSRAM static data 21.2 KB. With the source
  `i2c`, before the static data moved: 107 KB free before MicroLink
  started, 72 KB after (the spike: 98.5 and 40.4 KB), 76 KB once joined.
- SSH over the relay with BLE scanning: handshake 1,029 ms, key login
  373 ms. MicroLink's stack margins: net_io 5.2 KB, derp_tx 9.8 KB, coord
  5.3 KB, wg_mgr 5.4 KB (of 8, 14, 12 and 8).

Not checked here: a BLE keyboard typing with the static data in PSRAM (BLE
started and scanned, but the bench's XIAO ran the I2C bridge), and the
combined-load script (`tools/load_bench.py`), which types over the
console and needs the latency-trace build; the console over the bench's
bridge drops keys.

### Sync contract

Keep the device independent of LiveSync's storage format by using a server
file interface. Before implementation, specify revision-aware writes that
reject stale updates, preserve both versions as a visible conflict, track
deletions with tombstones and make retried requests idempotent. Pending local
changes must survive resets. Define rename/move behavior and interrupted
transfer recovery. Test concurrent offline edits, edit/delete conflicts and
replayed requests before using real notes. These are planned requirements,
not features of the current simulator.

### Device port: settings and the key

The settings upload waits for the board's `[e200-settings ready]` after
its header before it sends the file (settings_upload.c). Until 2026-11-30
it sent everything in one write, and when the board missed the command
byte (still starting) a whole settings file, keys included, was typed into
the open note as keystrokes. Now a missed command costs at most the
header's digits.

On the CoreS3-SE the settings file lives in the `settings` partition on
internal flash, separate from the SD card that holds the vault. Flash
encryption is not on yet, so anyone with the board can read the key and
the Wi-Fi password out of the flash. For development it is copied over the
USB console with `tools/device_settings.py`, and since 2026-12-01 the
Setup app changes the Wi-Fi networks, the keys and the other settings
it lists on the board itself; whether a finished device also takes them
over USB, and how the SSH key gets there, is not decided. A proxy on the owner's server that keeps the
key off the device, reached over plain HTTP inside a private network,
remains an option if the handshake or the key on the device proves a
problem; the endpoint URL is already a setting.

The terminal's files go in the same partition: the SSH private key, the
host alias file and the known-hosts file. None of them may sit in the
vault, which is synced to other machines. The key should be one made for
the device alone, so that a lost device is dealt with by taking its public
key out of each server's `authorized_keys`. Entering a passphrase for it
on each connection keeps it useless on a stolen device without flash
encryption. `tools/device_settings.py` copies the key named by
`E200_SSH_KEY`, its `.pub` and the alias file with the settings, and
points the settings and aliases at the board's copy; the board takes one
key.

### Display

**Targets (decided 2026-12-05).** Three builds: the CoreS3-SE (320×240
LCD) and the Tab5 (1280×720 LCD, drawn with doubled pixels), both
ready-made, and a device of the project's own around the 5.79" 792×272
e-paper strip, with the CrowPanel 5.79" as its test bed. The e-paper with
the project's own waveform types well enough (below), while a 5-inch-class
800×480 LCD without its own frame memory is tight on the ESP32-S3's
internal RAM; the Waveshare board's port keeps building but is no longer
developed.

Before that decision the candidate panels were a 640×480 reflective
memory-in-pixel LCD and the 792×272 e-paper strip, with a target of 640
pixels of width or more, so that a terminal could show 80 columns.

The first port goes to the CoreS3-SE, with a 2 inch 320×240 SPI LCD and
SD storage sharing the SPI bus (the `320x240` profile: 40 × 15 cells at 16
dots, 53 × 20 at 12). This establishes driver structure and storage
behavior, not final-display readability or battery life. The next board has
a 5 inch 800×480 colour LCD (the `800x480` profile: 100 × 30 cells at 16 dots,
133 × 40 at 12). It is backlit and is not the final panel; its driver will expand the 1-bit
framebuffer to black and white pixels. Validate its RGB scanout bandwidth and
memory needs separately from the CoreS3-SE. Another board carries the 792×272
e-paper panel, for trying how fast partial update can follow typing.

**Panel memory decides the internal RAM (W6, 2026-12-05).** A panel with
no memory of its own (a parallel RGB panel such as the Waveshare board's)
must be scanned out all the time, and the image it is scanned from has to
be in internal RAM: PSRAM cannot be read while flash is written, and a
frame in PSRAM shimmered under load (W2, design A). With the 1-bit image,
two 4-row RGB565 bounce buffers and the byte-to-pixels table, that costs
about W × H / 8 + 16 × W + 4 KB of internal RAM, 65 KB at 800×480. A panel
that keeps its own image (a controller with frame memory on SPI or 8080,
as on the CoreS3-SE; a memory-in-pixel LCD; e-paper) is sent only the rows
that changed, so the framebuffer stays in PSRAM and the panel costs a few
KB of transfer buffers whatever its size.

That decides whether Bluetooth fits beside Wi-Fi, completion and the
tailnet. On the Waveshare board, with Bluetooth built but not started, the
lowest internal heap under the tailnet and completion was 20.1 KB; starting
BLE takes about 36.5 KB more (the CoreS3-SE's figure), against the 16 KB
floor agreed for combined load. A memory-less panel can therefore cost
about 30 KB (±5) at most if BLE is to stay:

| Resolution | Image | Bounce buffers | Total | BLE beside Wi-Fi |
|---|---|---|---|---|
| 800 × 480 | 48.0 KB | 12.8 KB | 65 KB | no |
| 640 × 480 | 38.4 KB | 10.2 KB | 53 KB | no |
| 800 × 320 | 32.0 KB | 12.8 KB | 49 KB | no |
| 640 × 240 | 19.2 KB | 10.2 KB | 33 KB | borderline |
| 640 × 200 | 16.0 KB | 10.2 KB | 30 KB | just |
| 480 × 320 | 19.2 KB | 7.7 KB | 31 KB | just |
| 320 × 240 | 9.6 KB | 5.1 KB | 19 KB | yes |

So a memory-less panel fits BLE only up to about 75,000 pixels, below the
640-pixel, 80-column target at any useful height, and then with no room
for SSH. For a large screen with BLE, choose a panel that keeps its own
image. The price is that a whole-screen redraw goes out over the bus
rather than being free. Ways to keep a memory-less panel all have a visible
cost: 2-row bounce buffers save 6.4 KB but risk the flicker of W2, and an
image in PSRAM saves 48 KB but glitches the screen at every flash write.

**The e-paper board (CrowPanel 5.79", `port/crowpanel579`, 2026-12-05).**
The panel is 792×272 (the `792x272` profile: 99 × 17 cells at 16 dots),
driven by two SSD1683 controllers on one write-only SPI bus (SCK G12, MOSI
G11, one CS G45, D/C G46, RES G47, BUSY G48; the panel's supply is G7).
Commands with bit 7 set go to the second controller, which drives the left
half: x 0-395 are its RAM pixels in order, a row being the framebuffer's
bytes 0-49 as they are. The first drives the right half mirrored, x 396-791
being its RAM pixels 395 down to 0, a row being bytes 98 down to 49 each
bit-reversed; the last four RAM pixels of each are not on the glass.
`0x21`'s second byte must have bit 4 (cascade) set, or the second
controller gets no clock and only the top right quarter of the panel is
driven. Checked by eye on the board.

A refresh takes far longer than a flush may, so `hal_display.c` never
waits for one. A flush copies the changed rows into a 1-bit "wanted" image
(in PSRAM) and wakes the display task, which refreshes the panel from it
one refresh at a time: rows changed meanwhile go into the next, so the
screen trails typing by one or two refreshes and never queues up. Each
refresh writes the changed rows to the controllers' new-image RAM, drives
the panel from the difference against their old-image RAM (display mode
2), then writes the same rows to the old-image RAM. The screen dump gives
"wanted".

Times measured on the board (2026-12-05), key to glass with the latency
trace:

| Refresh | Panel time | One key to the glass |
|---|---|---|
| Full, the OTP's waveform (`0x22 0xF7`, flashes) | 2,272 ms | |
| Partial, the OTP's waveform (`0xDC`) | 320 ms | 330 ms; 340-750 ms at 6-7 keys a second |
| Partial, the OTP's waveform for 100 °C written to the controller | 318 ms | no gain: the partial waveform is the same at every temperature |
| Partial, own waveform, 8 frames at 100 Hz (the default) | 106 ms | 120 ms, one refresh per key at a steady pace |
| Own waveform, 5 frames | 74 ms | 83 ms; slightly thinner strokes |
| Own waveform, 3 frames | 56 ms | 68 ms; too faint |

The own waveform (E6) is written to the LUT registers (`0x32`, `0xB2`)
after the OTP's voltages are loaded (`0x22 0xB1`): in display mode 2 only
pixels that change are driven, white to black with VSH1 and black to white
with VSL for the frames chosen, VCOM at DCVCOM, unchanged pixels not
driven at all. The other polarity draws each change the wrong way. Of the
datasheet's two LUTs for a changing pixel, the one it calls LUTBW (bytes
84-125) is used for white to black. The
analog supply is kept on between refreshes (`0x0C` drives the panel
alone; turning it on each time cost about 115 ms) and goes off after 3 s
without a change.

Black to white is the harder way: with 8 frames, erased text and the cells
the cursor crossed stay grey, and after three rounds of typing, erasing
and retyping the same lines the earliest text could still be read. So
when typing pauses for a second, a cleaning pass drives every pixel
towards the colour it already has (the WW LUT with VSL, BB with VSH1) for
16 frames, 182 ms: as nothing changes colour it does not flash, and it
whitens what erasing left grey. On that test 8 frames left a faint grey
where the cursor had been and 20 frames nothing; with 16, watching a
paragraph typed at a human pace with corrections and pauses, the owner
found typing fast enough, the pass natural, and at most a very faint grey
on the last line. The pass is not balanced in charge (a black pixel is
only ever pushed towards black); the full refresh with the OTP's balanced
waveform comes when another app comes to the front
(`e200_hal_display_new_screen`, called by the run loop) and after 100
partial refreshes. Whether that is enough to keep the panel from
retaining images over months is not known. In short idle the
controllers go into deep sleep; the next change resets them and writes the
shown image back to the old-image RAM, about 60 ms before the refresh.

Each refresh writes only the runs of rows that changed (runs fewer than
four rows apart go as one): the status row and the line being typed are
far apart, and writing every row between them twice made each refresh
longer than the gap between keys. Typing faster than a refresh cycle (about
115 ms) puts each key behind the refresh under way: at a key every 120 ms,
about 210 ms to the glass; every 150 ms, 120 ms. The first key after 3 s
without a change waits about 100 ms more for the analog supply.

Charge balance: the full refresh with the OTP's waveform comes when
another app comes to the front, and in short idle (the screen "off", which
on e-paper changes nothing to see) when there were 20 partial refreshes or
more since the last; while typing only after 1,000. (At 100 while typing
it flashed the panel for 2.3 s in the middle of the Japanese input bench.)

Measured with `tools/ime_bench.py` (which also reports the `[e200-ink]`
times) at 16 and 12 dots, 2026-12-05: a key while composing 7.7 ms median
to the end of the flush, conversion 220 ms median cold (522 ms worst), 30
ms warm, all as on the other boards; each key on the glass 137 ms median.
With Wi-Fi, BLE, the tailnet and completion the internal heap stays above
70 KB; with an SSH session above 52 KB. With Bluetooth scanning for a
keyboard too (`E200_KEYBOARD_SOURCE=any`), `tools/load_bench.py` (SSH
running `top` behind the editor, 6 completions, Japanese input, a Wi-Fi
drop) met every limit: internal heap at worst 39.8 KB, largest block 31.7
KB (the CoreS3-SE's worst under the same load was 19.3 KB), so a panel
that keeps its own image leaves room for BLE as the rule above says. A
connected BLE keyboard was not tried. A completion arrives as one
refresh. `top` over SSH redraws about twice a second, a 111 ms refresh
each.

Deep standby leaves the last image on the glass: `port_rails_off` first
waits for the display task to have the controllers asleep (a refresh or
the full refresh of short idle may take up to 2.3 s), takes the panel's
lines low and holds them, then cuts the panel's ground switch. Waking is a
new start, which shows the screen after a full refresh (about 3.8 s from
the reset). Only the reset wakes it until the buttons or the keyboard's
line are wired (E4).

On e-paper a screen that changes with no key pressed costs a visible
refresh each time. The simulator's flush log (`E200_SIM_FLUSH_LOG=1`)
lists the flushes that change pixels: in the editor nothing changes while
idle, in the launcher the clock's row once a minute.
