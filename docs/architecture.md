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
apps            editor | terminal, calculator       (editor exists; rest planned)
UI toolkit      layout regions, status bar, key bar (first version)
text            cell grid, fonts, UTF-8
framebuffer     1 bit per pixel
hardware layer  display, keyboard, clock, storage, network
target          desktop simulator (SDL2) | device (planned)
```

Everything above the hardware layer lives in `core/`. A target provides one
implementation of `core/include/e200/hal.h`.

## Hardware layer

| Area | Interface |
|---|---|
| Display | The target reports a display profile and shows the framebuffer on request. It receives the changed rectangle with each flush. |
| Keyboard | The core waits for key events. An event is a logical key, an optional Unicode character and modifier flags. |
| Clock | Milliseconds since start, and wall-clock time when known. |
| Storage | The target names a root directory. The core uses the C standard library for files beneath it. |
| Network | The target reports link state. The core uses BSD sockets. |

Storage and network deliberately reuse standard interfaces. ESP-IDF provides
the C file functions through its virtual file system and BSD sockets through
lwIP, so the same core code runs on the desktop and on the device.

## Framebuffer

- One bit per pixel. A set bit is ink.
- Rows run top to bottom with the most significant bit on the left. This is
  also the layout of a binary PBM image, which keeps test images trivial.
- The caller owns the memory. The core does not allocate.
- Drawing calls record a dirty rectangle. A driver for a slow panel can use
  it to refresh only what changed.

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
| 640×480 | 16-dot | 80 × 30 |
| 792×272 | 16-dot | 99 × 17 |
| 640×172 | 14-dot | 91 × 12 |
| 400×300 | 16-dot | 50 × 18 |

Pixels left over after fitting whole cells are split evenly as a margin.

A full-width character is never split at the edge of a field. If one cell
remains, it is left blank.

### Fonts

The built-in fonts are Shinonome 12, 14 and 16-dot, which are in the public
domain. `tools/bdf2c.py` converts them to C arrays at build time:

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
- With fewer than 64 columns, the key bar takes two rows of five keys.
- Otherwise key slots are at least 8 cells wide, with as many as fit, up to
  ten.
- The smallest supported grid is 40 × 10.

On 640×200 with the 16-dot font (80 × 12) this leaves 11 text rows and eight
key slots beside the info field. The editor's messages are kept to the 14
usable cells of that field so that they fit on this panel.

These rules are a first version and are open to review.

## Editor

### Text buffer

The document is UTF-8 bytes in a gap buffer. Positions are byte offsets kept
on character boundaries. The buffer stores whatever bytes a file contains, so
a file that is not valid UTF-8 loads and saves unchanged; each malformed byte
acts as one character and is shown as a box.

Files up to 4 MB load. CR LF line ends are edited as LF and written back as
CR LF. Saving writes a temporary file beside the target and then renames it
over the target, so a failed save leaves the previous file intact.

Unlike the rest of the core, the buffer, the undo history and the clipboard
allocate memory.

### Wrapping

Text is soft-wrapped to the width of the window:

- A row may break after a space or tab, and before or after any full-width
  character. Japanese line-breaking rules (kinsoku) are not applied yet.
- A word longer than the row is cut where it runs out.
- A full-width character is never split.
- When a row is exactly full, the end of the line goes on a row of its own.
  This guarantees every cursor position has a cell to be drawn in.
- A tab advances to the next multiple of four cells.

Rows are computed from the start of the logical line each time they are
needed. Nothing is cached.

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

### Known limits

- The whole screen is redrawn after each key. That is fine for an LCD and
  wasteful for e-paper.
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
the start of the document.

### Vault

A vault is a folder of notes. Paths shown to the user are relative to it, and
the editor will not follow a link that leads outside it.

- `[[Note]]` is looked up by name: first as a path from the vault root, then
  as a file name anywhere in the vault, ignoring letter case. The shortest
  matching path wins. `[[Note#heading]]` and `[[Note|shown]]` open `Note`.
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

### Known limits

- Jumping to a `#heading` is not done yet; the note opens at the top.
- There are no backlinks and no search across notes yet.
- The switcher matches words anywhere in the path. It does not rank results.
- A paragraph longer than 16 KB is drawn without styling.
- Walking the folder for each `[[link]]` and each switcher open is fast on a
  PC. It has not been measured on an SD card with a large vault.

## Display profiles

A profile names a panel: its size in pixels, a default font and flags such as
"slow refresh" for e-paper. Built-in profiles cover the panels under
consideration and the development boards used to try layouts. The simulator
also accepts any `WIDTHxHEIGHT`.

## Testing

- Unit tests cover the core's building blocks.
- App tests drive the editor with key presses on a small vault created on
  disk, and check which note is open and what was saved.
- Rendering tests draw a fixed screen for each profile and compare it byte
  for byte with a reference image. A layout that breaks at one size fails
  the build.
- The simulator has a smoke test that runs without a display.

## Direction

Planned, in rough order:

1. **Text completion.** Suggestions from an LLM shown as ghost text. Models
   are reached through OpenRouter, so the model is a setting. The device holds
   the API key and calls the OpenRouter endpoint directly; the first model
   is `openai/gpt-6-luna`. A proxy that keeps the key off the device is a
   later option. See "Settings and the API key" below.
2. **More editor features.** Search within a note and across the vault,
   backlinks, jumping to headings.
3. **Japanese input.** Romaji to kana, then phrase-level kana-kanji
   conversion with an on-device dictionary. An LLM can supply a better
   whole-sentence conversion when online, to start with through the same
   model and key as completion.
4. **SSH terminal** with UTF-8 and double-width characters.
5. **RPN calculator** using decimal arithmetic, later with an equation
   solver.
6. **File sync** through a server-side file interface.
7. **Device port** to an ESP32-S3 board.

### Settings and the API key

Planned with text completion; none of this exists yet.

Settings are `KEY=value` lines in a text file, with `#` for comments, the
same form as a `.env` file:

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

The file is kept apart from the notes. The vault is synced to other
machines, so a key stored in it would travel with the notes.

| Target | Location |
|---|---|
| Simulator | `~/.config/esp200/settings.env`, readable by the user only (mode 600). A `--config FILE` option names another file. |
| Device | A small partition on internal flash, separate from the storage that holds the vault. |

- The hardware layer gains one call: the target names a settings directory,
  as it already names the vault root. The core reads the file with the C
  standard library, so one parser serves both targets.
- On the simulator, `OPENROUTER_API_KEY` in the environment takes
  precedence over the file.
- The key is never logged and never drawn in full. A settings screen or an
  error message shows the last four characters at most.
- Tests use a made-up key and a stub server on the local machine. They
  never contact OpenRouter.
- The key should be one made for this device alone, with a spending limit,
  so that a lost device costs little and the key can be revoked by itself.
- On hardware, flash encryption protects the partition. How the key is
  entered on the device (a settings screen, or a copy over USB) is not
  decided.

### Display

Candidate panels are a 640×480 reflective memory-in-pixel LCD and a 792×272
e-paper strip. The target is 640 pixels of width or more, so that a terminal
can show 80 columns.
