# Architecture overview

Written for people working on ESPuur200's code or hardware.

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
framebuffer     2 bits per pixel (four shades), or RGB565
hardware layer  display, keyboard, clock, storage, network
target          desktop simulator (SDL2) | device (ESP-IDF; CoreS3-Lite being brought up)
```

Everything above the hardware layer lives in `core/`. A target provides one
implementation of `core/include/e200/hal.h`.

## Hardware layer

| Area | Interface |
|---|---|
| Display | The target reports a display profile and shows the framebuffer on request. It receives the changed rectangle with each flush. |
| Keyboard | The core waits for key events. An event is a logical key, an optional Unicode character and modifier flags. A wait of 0 returns only a key already waiting; the main loop uses it to take every waiting key before it draws. |
| Clock | Milliseconds since start, and wall-clock time when known. On the device the wall clock comes from the RTC at start-up and from SNTP once Wi-Fi is up, which also sets the RTC. |
| Audio in | The microphone: start at a rate, read mono 16-bit samples with a timeout, stop. On the CoreS3-Lite the ES7210 and I2S (both microphones summed), with full speed held and deep standby put off while it runs; SDL's capture on the simulator. |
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
libssh2 on mbedTLS (`hal_ssh.c`; see [SSH on the device](Dev-Terminal-and-SSH.md#ssh-on-the-device)).

## Framebuffer

- Four shades: black, dark grey, light grey and white
  ([ADR-0006](../decisions/ADR-0006-Grey-in-the-Core.md)). The drawing
  calls take colours (`e200_color`, 0xRRGGBB); the shades are named colours
  (`E200_BLACK`, `E200_DARK`, `E200_LIGHT`, `E200_WHITE`), and a 2-bit
  framebuffer keeps any other colour as the nearest shade by its luma.
- The 2-bit format is two planes of one bit a pixel, rows top to bottom
  and the most significant bit on the left: `hi` is set for dark grey and
  black, `lo` for light grey and black, so a pixel's shade is
  `hi * 2 + lo` and white is all zero. A glyph is drawn into each plane
  with the same word-wide code as before, and a driver that can show only
  black and white takes `e200_fb_mono_row`, a row with dark grey and light
  grey as the patterns the core drew before it had grey (every third pixel
  left out along the diagonals, and a checkerboard).
- An RGB565 format, full colour, sits beside it for the LCD boards
  (decision 6). A build compiles the formats it names (`E200_FB_GREY2`,
  `E200_FB_RGB565`); the desktop compiles both, a device build the one its
  Kconfig choice names (RGB565 an option on the CoreS3-Lite and the Tab5).
  A drawing call checks the format once, never for each pixel.
  The main loops take the format in use (`e200_fb_use_format`), which the
  simulator's `--colour` sets to RGB565.
- The caller owns the memory; the framebuffer code does not allocate. The
  main loops (`app_run.c`, `demo_run.c`) take storage of exactly the
  panel's size once, at start, with `malloc`, so a 320×240 panel costs
  19,200 bytes rather than the largest panel's worth.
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
  the blit against a pixel-at-a-time one on random cases in both formats.
- The note's rows are kept as drawn (`e200_rowcache` in `editor.h`, owned
  by the app and given to the editor for its draw). Each row is found by a
  64-bit hash of what decides its pixels: its characters with their widths
  and attributes (Markdown styling, selection, text being composed, a
  suggestion), its hanging indent, a selected line end or pilcrow and the
  font. A row found is copied back in place of drawing its glyphs; one not found is
  drawn and kept, in the slot used longest ago (twice the window's rows).
  The cursor, the candidates and anything over the text are drawn after it
  as before, so the frame is the same as drawing it all; `test_editor`
  draws random edits both ways and compares the frames. The pixels go to
  PSRAM on the boards (about 188 KB at 800×480).

Each board's driver turns the framebuffer into what its panel takes. The
CoreS3-Lite and the Tab5 show the four shades as LCD greys, or colour when
built for it; the e-paper boards show `e200_fb_mono_row` until their
drivers learn the greys, so they look as they did with one bit a pixel.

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
domain, and M+ 10-dot and Misaki Gothic 2nd 8-dot, which may be used, changed
and distributed freely, commercially too. `tools/bdf2c.py` converts them to C arrays at build
time.

M+ comes as three files like Shinonome. Its half-width box is 5 × 11 pixels,
and the build makes the cells 5 × 10 (`bdf2c.py --height 10`), so 640×200
holds 20 rows: only letters with descenders, brackets and ruled lines use the
11th row, and each of those glyphs gives up one row below its baseline or, in
brackets and lines, near its foot. No kanji changes. The 10-dot font was
Naga10 until 2026-12-24; its terms ask that its author be consulted before
commercial use, and the author could no longer be reached. See
`third_party/mplus/README.md`.

Misaki is one Unicode BDF file holding both widths; a glyph's advance says
which it is. Its half-width cell is 4 × 8 pixels and its full-width glyphs are
8 × 8, so 640×200 holds 160 × 25 cells (80 full-width characters a line).
Nearly all glyphs stay inside 7 × 7, so lines do not touch and the last row
is free for an underline. It has only a few Latin-1 characters half-width;
the others JIS has (such as `×`) are full-width.

Shinonome and M+ come as three files per size:

- Half-width: ISO 8859-1 (U+0020 to U+00FF) and half-width katakana
  (U+FF61 to U+FF9F).
- Full-width: JIS X 0208, mapped to Unicode.
- Code points are stored sorted and found by binary search.

Characters present in both sets, such as `×` and `°`, are drawn half-width at
their shared code point. A few common alternative code points (for example
U+FF5E for the wave dash) are added as aliases.

Only the Basic Multilingual Plane is covered. A character the font lacks is
drawn as a hollow box of the right width.

### Smoothed fonts

Noto Sans Mono CJK JP at 16 to 32 dots, rendered on the desktop into a
fonts file ([ADR-0007](../decisions/ADR-0007-Smoothed-Fonts.md); the
format is in `tools/make_fonts.py`). Each face of the file is an
`e200_font` too, with Shinonome 16's code points and widths, so measuring
text (`e200_font_cells`, `e200_text_cells`) works the same for both
kinds; its glyphs are two bits a pixel (no ink to full ink) and deflated
one by one.

- `e200_fonts_load` takes the file where it lies (a board's mapped flash
  partition, the simulator's memory) and checks it before any glyph is
  read: the header, that every table lies inside the file, code points in
  ascending order and the offsets in order, and the CRC when asked for (a
  pass over the whole file: 36 ms for 7.7 MB on the desktop). A file it
  refuses leaves only the bitmap fonts.
- `e200_font_glyph2` unpacks a glyph with miniz's inflater
  (`third_party/miniz`, `core/src/tinfl.c`) into the face's cache: sets of
  four slots of a full-width glyph each, the least recently used giving
  way, 64 KB a face by default, made when the face first draws. A glyph
  that does not unpack is drawn as a missing character. The cache is not
  locked, so glyphs are drawn from one thread, as the framebuffer is.
- The grid draws a smoothed glyph through `e200_fb_blit2`, which puts each
  level a third of the way between the pen's background and foreground,
  in shades: black on white gives the four shades as they are, dimmed
  text (dark grey) white, light, light and dark grey, inverse the four
  reversed, and the selection (on light grey) light, dark, dark, black.
  Both formats give the same shades; a colour other than the four is
  blended in RGB565. A row is built 32 pixels at a time from a table of
  two-pixel pieces and put into each plane as a word. Bold takes each
  pixel's level as the larger of its own and its left neighbour's.

On the desktop, unpacking a glyph takes about 5 µs, and a 640×360 screen of
16-dot kanji draws in about 0.7 ms once its glyphs are cached, against
0.17 ms in Shinonome 16.

Which font a size gets is `e200_font_by_px`'s answer, as before: the
bitmap fonts at 8 to 14, at 16 Shinonome or the smoothed face when
Setup's 16-dot font says so (`e200_font_set_smooth16`), and above 16 the
smoothed face, from the fonts file the target loaded and handed to
`e200_font_use` at start (the simulator's `use_fonts`). `e200_font_sizes`
lists the sizes there are, for Character Size. Every app keeps the
display's size (`default_font_px`, 16 or less), so only the editor meets
the larger ones, and there only the note's text takes them
([ADR-0007](../decisions/ADR-0007-Smoothed-Fonts.md), decision 2): the
screen's grid, its layout, the bars, menus, dialogs and the candidates
stay in the display's font, and the note's text is drawn in a second grid
of its own font over the pixels its region has (`text_area_of` in
`app_editor.c`), with the ruler and the right margin counted in that
grid's columns. The candidates go on the screen grid's first row below
the cursor's text row (or the last above it), found by pixels, and the
text rows they cover part of are blanked under them.


### Attributes

Text can be normal, inverse, bold, underlined, dimmed or shaded (light grey
behind black text, the editor's selection), in any combination; inverse
wins over shaded.

Two attributes change with the font, because small glyphs do not survive
them: in a font under 12 dots high dimmed text is drawn plain, and in a font
whose cells are under 6 pixels wide bold text is underlined instead (bold
inks each pixel's right neighbour, which fills a 3-pixel glyph in).

Dimmed text is dark grey, or light grey on an inverse cell, which is as far
from black as dark grey is from white. It was drawn by leaving out every
third pixel along the diagonals before the framebuffer had grey, which lost
single-pixel details such as the dots of a colon at small sizes. In the
editor it turned out to work for Markdown punctuation (`#`, `**`,
brackets), but it made link targets and code fences unreadable with the
12-dot font, so those are drawn plain, and fonts under 12 dots still draw
dimmed text plain: how grey reads at those sizes is still to be judged on
the e-paper panel.

## Display profiles

A profile names a panel: its size in pixels, a default font and flags such as
"slow refresh" for e-paper. Built-in profiles cover the panels under
consideration and the development boards used to try layouts. The simulator
also accepts any `WIDTHxHEIGHT`.
