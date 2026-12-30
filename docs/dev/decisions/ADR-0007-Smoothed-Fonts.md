# ADR-0007: Smoothed fonts

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-12-09), after the smoothed-glyph trial of
  step E10f ([ADR-0006](ADR-0006-Grey-in-the-Core.md), decision 4). The
  weights and the CrowPanel's sizes were chosen on the boards in step E11e
  (2026-12-09); built in step E11, the licence's notice last (E11f,
  2026-12-10).

## Decision

Text of 16 dots and larger can be drawn in smoothed glyphs: Noto Sans
Mono CJK JP, rendered on the desktop into fixed cells of two bits a pixel
and kept in a flash partition of its own. The bitmap fonts stay as they
are, and Shinonome stays the default at 16 dots.

1. **The font.** Noto Sans Mono CJK JP (SIL Open Font License 1.1), in
   sizes of 16, 20, 24, 28 and 32 dots. Under 16 only the bitmap fonts
   are offered: at 12 dots Shinonome read clearer than any smoothed
   rendering in the trial. At 16 both are offered, Shinonome by default,
   and Setup chooses. At 16 the smoothed face is Bold: on the CrowPanel
   and the Tab5 the owner found Regular too light there, Bold a little
   heavy but the quicker to read at a glance, and Shinonome the best
   looking but thin, so Shinonome and the Bold stay side by side in Setup
   for a while. Above 16 it is Regular, which reads well at 24. Bold text
   (`**bold**`) is the glyph inked one pixel wider, as in the bitmap fonts,
   so the file holds one weight a size (3.8 MB rather than 7.7).
2. **Above 16 dots, only the note's text.** The bars, menus, dialogs and
   the candidate window keep the size of the rest of the interface, so
   that a note can be read large on a small screen without the screen's
   controls growing with it.
3. **Made on the desktop, not by the board or the firmware build.**
   `tools/fetch_fonts.py` downloads the fonts from one fixed release of
   noto-cjk, checked by SHA-256, into `third_party/noto` (not checked in).
   `tools/make_fonts.py` renders them with Pillow into `fonts.bin`, which
   the desktop build makes when the fonts and Pillow are there. ESP-IDF's
   Python has no Pillow, so the firmware build does not make it;
   `tools/device_fonts.py` copies it to the board.
4. **A flash partition of its own.** Each board gains a data partition
   `fonts` after its existing ones, so nothing that is there moves:
   8 MB on the CoreS3-Lite and the Tab5, the 3.08 MB left on the CrowPanel's
   8 MB chip. The board maps it at start and hands the core a pointer and
   a length. An empty or broken partition leaves the bitmap fonts only.
5. **The glyphs keep Shinonome's cells.** The file holds Shinonome 16's
   code points with Shinonome's widths, one cell or two, so text wraps
   the same in either font. Each glyph is drawn into its cells with the
   em at 15/16 of the cell height and the baseline at 0.88 of the em, as
   in the trial. Latin-1 letters and signs, which this Japanese font draws
   wider than half its em, are centred by their ink and narrowed only
   where the ink is wider than the cell. A character the font lacks (≒)
   is Shinonome's glyph scaled to the cell.
6. **Two bits a pixel, deflated glyph by glyph.** Each pixel's coverage
   becomes the shade whose reflectance on the e-paper panel is nearest to
   what ink covering that much of the pixel would reflect, so the levels
   are the framebuffer's shades. Each glyph is deflated on its own, with
   an offset table for each size, so any glyph is reached at once. The
   core inflates with miniz's `tinfl`, vendored so that the desktop and
   the boards run the same code, and keeps recently drawn glyphs decoded
   in a cache.
7. **Drawn by the grid, like today's glyphs.** `grid.c` draws a smoothed
   glyph through a 2-bit blit that mixes each level between the pen's
   foreground and background: black on white gives the four shades as
   they are; dimmed text, inverse text and the light selection each take
   their own four steps; a colour framebuffer blends. Bold sets each
   pixel to the larger of itself and its left neighbour, as the bitmap
   rule does, until a Bold face is chosen for it.

## Context

The trial of step E10f put the editor's screen side by side in Shinonome
and in Noto Sans Mono CJK JP, Regular and Bold, at 16 and 12 dots on the
CrowPanel's 792×272. The owner found Shinonome clearer at 12 dots and
perhaps still the most readable at 16, Noto nicer at 16, and smoothed
glyphs worth building above all because they allow sizes larger than the
bitmap fonts' 16.

Measured for this record over Shinonome 16's 253 half-width and 6875
full-width code points:

| Size | Raw | Deflated glyph by glyph, with its tables |
|---|---|---|
| 16 | 0.45 MB | 0.44 (Bold 0.47) |
| 20 | 0.70 | 0.59 (0.61) |
| 24 | 1.01 | 0.79 (0.81) |
| 28 | 1.38 | 0.92 (0.94) |
| 32 | 1.79 | 1.02 (1.07) |

Kanji are dense, so cropping empty rows or run-length coding gains only
5-25%; deflate gains more as the glyphs grow. All five sizes take 3.76 MB
in Regular and 3.90 MB in Bold, against 4.98 MB raw.

The firmware is about 3.2 MB in a 4 MB app partition (6 MB on the Tab5).
The flash after the settings partition is 11 MB on the CoreS3-Lite, 9 MB on
the Tab5 and 3.08 MB on the CrowPanel. Both chips carry miniz's inflater
in ROM, but the desktop needs one as well.

Only `grid.c` draws glyphs (through `e200_fb_blit`); every app picks its
font with `e200_font_by_px`, and today one font sets the whole screen.

## Alternatives considered

- **The fonts compiled into the firmware**, as the bitmap fonts are.
  There is about 0.8 MB left in the app partition, less than the 16-dot
  font alone with room to grow, and every firmware flash would rewrite
  several megabytes that rarely change.
- **Raw glyphs, not deflated.** Drawing is simpler and a little faster,
  but one weight takes 4.98 MB, which does not fit the CrowPanel's free
  flash with more than three of the sizes.
- **Cropping empty rows, or run-length coding.** Little gain on kanji
  (above).
- **Rendering the outlines on the board** (FreeType or stb_truetype). Any
  size would be possible, but the outline fonts are 16-17 MB each, and a
  subset of them would still be several megabytes beside a renderer, a
  cache and the time to draw each new glyph on the chip. Rendering ahead
  on the desktop gives the board only fixed cells to copy.
- **The fonts on the SD card**, as the dictionary is. Text must be drawn
  whether a card is in or not, and the card is slower to read at random.
- **Pillow installed into ESP-IDF's Python**, so that the firmware build
  could make the file. Every machine's ESP-IDF environment would need it,
  ESP-IDF's install script rebuilds that environment without it, the
  firmware build would depend on a download, and `idf.py flash` would
  write the fonts each time.
- **The fonts from the operating system's packages** (such as Debian's
  fonts-noto-cjk) rather than downloaded. Not every system has them, and
  a fixed release keeps the result the same from machine to machine.
- **Other fonts** (M PLUS 1 Code, BIZ UDGothic): the owner chose Noto
  Sans Mono CJK JP after the trial.
- **More levels of coverage for the LCD boards** (four bits a pixel).
  The flash doubles, and the framebuffer holds four shades anyway; a
  colour build blends the four levels.
- **The larger sizes for the whole screen.** At 32 dots the CoreS3-Lite has
  20 columns, too few for the key bar, the menus and Japanese input's
  candidates.

## Consequences

- Making the fonts needs a download of about 28 MB and Pillow on the
  development machine. `fonts.bin` is the same only for the same Pillow
  and FreeType versions, which its notice records with the fonts' sums.
- Each board's partition table gains `fonts`, written once by
  `idf.py flash`; nothing else in it moves, so settings and NVS are kept.
  The fonts are then copied with `tools/device_fonts.py`, separately from
  the firmware.
- `fonts.bin` is a Modified Version of the fonts under the OFL: it is not
  named with a reserved name, and its notice carries their copyright line,
  the Reserved Font Name and the licence's whole text, as the OFL asks of
  every copy ("in the appropriate machine-readable metadata fields ... as
  long as those fields can be easily viewed by the user"). Help shows it:
  About in Notes, Calc and Filer leads to Fonts Licence, whose text is the
  notice of the file in use (`e200_font_notice`), ended by a 0 byte the
  file has after it since step E11f; an older file has none and the page
  says to make it again.
- The core gains a loader that checks the file before using it, `tinfl`,
  a cache of decoded glyphs in PSRAM, and a 2-bit blit; the tests use a
  small font made from text (`tests/data/font2`), as the dictionary's
  tests use their own.
- Drawing a glyph that is not in the cache costs an inflate. On the
  CrowPanel (step E11d) a page of Japanese text redraws in 11-22 ms at
  every size, against 11 ms in Shinonome 16, and typing reaches the glass
  as fast in the smoothed 16 as in Shinonome (122 ms median) and 12 ms
  later at 24. On the CoreS3-Lite a page of mixed English and Japanese
  redraws in 15-25 ms at every size the first time and 15-17 ms once its
  glyphs are in the cache, against 11 ms in Shinonome 16; with the LCD's
  flush a page is 38-54 ms from the key, against 40 ms. On the Tab5 a page
  of its 640×360 takes 10-14 ms at every size, Shinonome 16 13 ms, and the
  flush into its panel's frame 42-47 ms, so 53-61 ms from the key in
  every font.
- The board checks the file's structure at start (7 ms for 2.8 MB on the
  CrowPanel, 29 ms for the whole 7.7 MB on the CoreS3-Lite, 53 ms on the
  Tab5) but not its CRC
  (205 ms for 2.8 MB), which
  `CONFIG_ESP200_FONTS_CHECK_CRC` adds; `tools/device_fonts.py` checks
  what it writes.
- Every edge of a smoothed glyph is grey, so on e-paper more grey moves
  around the edit while typing. The erase ghost on the CrowPanel, measured
  with the camera as E6's (a line of English and Japanese typed and erased
  three times on a note's first row, its cells against the same row's
  untyped cells; the figure just after the full refresh in brackets):
  Shinonome 16 0.3 L* (0.2), the smoothed Bold 16 1.0-1.1 (0.3-0.4),
  Regular 24 1.4 (0.6-0.7), within the 0.9-1.7 L* the scan engine left
  with the bitmap fonts in step E10a (step E11e). After a new screen
  (a page, a scroll) the grey edges of the whole screen take some seconds
  to settle, and keys typed meanwhile reached the glass in about 210-250
  ms rather than 120-135 (E11d). Most of that was the engine planning
  every row before each scan; it now plans only the rows that changed or
  still move, and holds back moves to a grey for 0.6 s after a change, so
  keys typed just after a new page take about 170 ms and typing on a
  settled screen stays at about 125 ms (medians; step E11e, [Port-CrowPanel-579](../hardware/Port-CrowPanel-579.md#in-the-product-step-e10e)).
- The smoothed Bold 16's strokes are about 1.5 dots wide, and where a
  glyph falls in its cell puts the whole dot on the left of a vertical
  stroke and the grey on its right, so Japanese looks heavier on the left
  of each character (the owner on the CrowPanel, 2026-12-10: "not too
  bad"). Shifting the glyphs by part of a dot in `make_fonts.py` would
  even the strokes and soften them; not tried.
- Which file goes to which board is chosen with `make_fonts.py --sizes`
  (and `--weights`, which by default makes the chosen weight of each
  size); the CrowPanel's leaves out 32 dots (`--sizes 16,20,24,28`,
  2.77 MB).
- When to revisit: if the own device has more flash than the CrowPanel,
  if drawing proves too slow (raw glyphs where the flash allows), if
  sizes under 16 dots are wanted smoothed, or if another font is wanted.

The work was step E11 (E11a to E11f); what is left of it is under "When
to revisit" above.
