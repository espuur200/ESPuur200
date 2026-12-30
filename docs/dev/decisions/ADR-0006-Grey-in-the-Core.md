# ADR-0006: Grey in the core

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-12-08). Decision 5 settled by the bench
  experiment (step E10a, 2026-12-08): the scan engine, which the owner
  judged better than typing's refresh by eye and which measured faster
  (105-108 ms a key against 117-120), with no erase ghost added and the
  greys as accurate as grey mode's; how it does it is in [Port: CrowPanel
  5.79](../hardware/Port-CrowPanel-579.md#scan-engine-bench-experiment-step-e10a).

## Decision

The core draws four shades, black (K), dark grey (D), light grey (L) and
white (W), into a framebuffer of 2 bits a pixel. That framebuffer is the
only image the core keeps. Every board being developed shows the four
shades. The drawing calls take colours, so the LCD boards can be built
with a framebuffer in full colour as an option, while the user interface
stays in the four shades until a feature needs colour. On the e-paper panel, a scan engine that keeps running, after
InkBoy's, is to bring both typing and grey to the glass; a bench
experiment decides whether it can.

1. **A 2-bit framebuffer replaces the 1-bit one.** `e200_fb` holds a shade
   for each pixel. The drawing calls take a colour instead of ink and
   paper (decision 6); the four shades are named colours, and a 2-bit
   framebuffer takes each colour as the nearest of them. The layout of the
   bits in memory was chosen in the first core step (E10b): two planes of
   1 bit a pixel, one set for dark grey and black, the other for light
   grey and black, so that the glyph code works a plane at a time as it
   did on one, and a driver can take either plane as it is. It takes 54 KB at 792×272, 58 KB at 640×360 and
   19 KB at 320×240. Every board's framebuffer is already in PSRAM (a
   `malloc` over 2 KB goes there).
2. **Every board being developed shows the four shades.** The CrowPanel
   and the own device show them by pushes of the project's own waveform
   (step E9). The CoreS3-Lite and the Tab5 show them as LCD greys, chosen to
   look like the e-paper's: about 56 L* for dark grey and 78 L* for light
   grey. The Waveshare board's RGB LCD could show them too, but its panel
   has no frame memory: an interrupt draws every frame from a copy of the
   image kept in internal RAM, as reading PSRAM there made the picture
   shimmer. A 2-bit copy would take 96,000 bytes instead of 48,000, and
   with Wi-Fi and the tailnet up the board has 47.7 KB of internal RAM
   free, 35.7 KB at the lowest ([Port: Waveshare
   5](../hardware/Port-Waveshare5.md)). So its driver dithers the shades
   into its 1-bit copy as it takes each flush.
3. **What is grey.** Patterns that stand in for grey today become grey:
   - dimmed text (`E200_ATTR_DIM`: completion's suggestions, disabled
     dialog items, hints, empty folders, the lock screen's messages)
     becomes dark grey, and the pattern that drops every third pixel goes;
   - the 50% checkerboard (`E200_FILL_DITHER`: menu shadows, the
     terminal's `░` and `▒`) becomes light grey, and `▓` dark grey.

   Two things wait for the bench experiment (decision 5): completion's
   suggestion at 12 dots, underlined today because dimming it makes it
   unreadable, and a light-grey selection behind black text. The
   selection changes with every Shift+arrow, so it can be grey only if
   grey keeps up with typing on the e-paper panel.

   **Smoothed glyphs are an option to try, not decided.** The fonts
   (Shinonome, Misaki, M+) are hand-tuned 1-bit bitmaps, and no
   maintained Japanese font is drawn at 2 bits a pixel. A 2-bit font
   would be rendered from a monospaced outline font under the SIL Open
   Font License (Noto Sans Mono CJK JP, M PLUS 1 Code or BIZ UDGothic)
   into the same fixed cells, at build time on the desktop. The board
   draws it as it draws today's glyphs, with no outline renderer of its
   own.
   - **For.** Kana, Latin letters and curves smooth out.
   - **Against.** Kanji with many strokes may look softer than
     Shinonome's at 16 dots with only four shades. Every glyph's edges
     are grey, so on e-paper each pause settles grey around the text
     near the edit.
   - **Cost.** About 440 KB of flash for the 16-dot font against 220 KB.

   It is tried after the core and the e-paper engine are in (step E10f):
   a page rendered both ways, side by side on the CrowPanel and on an
   LCD board, for the owner to judge. The fonts are kept or replaced on
   that judgement; the 2-bit framebuffer needs no change either way.

   **Images need no change to the framebuffer.** No feature shows one
   yet, and that is all that keeps them out. Showing one takes a decoder
   on the board (JPEG through Espressif's `esp_jpeg`, which scales by
   1/2, 1/4 or 1/8 while decoding, or the Tab5's hardware decoder; PNG
   through a small decoder such as stb_image), scaling to the screen, and
   error diffusion down to the four shades. The diffusion uses the
   panel's measured shades (about 34, 56, 78 and 99 L*) rather than
   evenly spaced ones, so that the picture's tones land where the glass
   puts them; the LCD boards' greys match them (decision 2). On e-paper a
   picture goes up as a screen of grey. Images in Filer's File View come
   first ([Roadmap](../../future/Future-Roadmap.md#writing-and-notes)).
   A board built in colour (decision 6) shows them in colour, scaled but
   not diffused.
4. **The simulator shows the shades, and screenshots and golden images are
   PNG.** The simulator's window draws the four shades with the LCD greys
   of decision 2, or full colour with a flag, to stand for a board built
   in colour (decision 6). `--screenshot OUT.png` writes a 2-bit
   greyscale PNG, or an RGB one in colour, which any image viewer opens. The render tests' golden images become
   PNG, regenerated once with this change, and are compared pixel by
   pixel after decoding. The PNG code comes from stb (`stb_image_write`
   and `stb_image`, vendored in `third_party`). It is used in the desktop
   build only, the simulator and the tests, and never on a device. The
   board's screen dump sends 2 bits a pixel (16 in a colour build), and
   `device_screenshot.py` writes PNG as before.
5. **The e-paper engine is decided on the bench first.** The aim is one
   engine for everything: each flush hands the latest image to a scan
   engine on the display task. In each scan, every pixel not at its
   target gets one dose towards it. Only the rows still moving are
   written, and the masks are worked out on both cores. Text appears on
   the first scan and finishes over the next few, greys arrive the same
   way, and the cleaning pass folds into it.
   - **If it works.** It works if the bench experiment (step E10a, below)
     shows a key on the glass about as fast as now (120 ms) and black text
     and the greys reaching their shades within the accepted level (the
     E9 walk figures), with no more ghost than the cleaning pass leaves.
     Then the engine replaces the fast black-and-white refresh, the
     cleaning pass and the bench grey mode.
   - **If it does not.** The driver makes a 1-bit view of the shades
     (each grey as a fixed pattern) for the fast refresh, and an idle pass
     after typing turns the patterns into greys, in place of the cleaning
     pass.
   - **Either way.** The full refresh with the controller's own waveform
     stays where it is today, for a new screen and after a set number of
     updates. The core sees only the 2-bit framebuffer.
6. **Full colour is a build option for the LCD boards.** The drawing calls
   take a colour (RGB). A board's build chooses the framebuffer's format,
   a Kconfig choice:
   - **2 bits a pixel**, the four shades: always on the CrowPanel and the
     own device, and the default on the CoreS3-Lite and the Tab5, which then
     show on a cheap LCD what the e-paper device shows.
   - **16-bit RGB565**, full colour: an option on the CoreS3-Lite (153.6 KB
     of PSRAM at 320×240 against 19 KB) and the Tab5 (460.8 KB at 640×360
     against 58 KB), the format both panels take. The CoreS3-Lite's driver
     copies strips of rows into its DMA buffers instead of expanding
     them; the Tab5's writes its 2×2 blocks from colours instead of
     shades.

   Only the formats a build chooses are compiled into it, so an e-paper
   build carries no colour code and no colour memory. A drawing call
   checks the format once, never for each pixel. The desktop build
   compiles both, for the simulator and the tests.

   **Every colour must read as one of the four shades.** The user
   interface stays in the four shades, and when a feature brings colour
   (images in Filer first, terminal colours or Markdown styling later),
   each colour it uses must still mean the same as its nearest shade on
   e-paper. The render tests draw every colour case in both formats, and
   a golden image of each form is kept.

## Context

The CrowPanel's bench grey mode (step E9; [Port: CrowPanel
5.79](../hardware/Port-CrowPanel-579.md#grey-levels-bench-only-step-e9))
draws the four shades by pushes of the project's own waveform. The table
of pushes is fitted with a camera. Over 60 random screens the shades
measured K 34, D 56, L 78 and W 99 L*, with no drift. Three hours' hold
changed the darks by up to 1 L* in the first ten minutes and little after.
On 2026-12-08 the owner judged the greys good enough for the product.

The bench mode puts up a whole screen in 0.65-0.95 s, as one batch of six
scans planned for a fixed image. InkBoy (`kuslota/InkBoy`, `docs/how-it-works.md`) reaches
about 30 updates a second on a 200×200 SSD1681 panel because it counts
images handed over, not pixels settled ("it does not mean every pixel has
finished settling in 33 ms"). Its white to black takes 7 one-frame doses,
about 130 ms over several scans, and a pixel's target may change at any
scan. Its scans are also cheap: two 5,000-byte planes at 20 MHz, about
4 ms, planned on both cores. Ours write both RAMs of the whole 792×272
panel each scan: about 20 ms of masks, 26 ms of writes and 50-60 ms of
controller time and frames at 0 V before any drive. Most of that can go:
write only the rows still moving, plan on both cores, and keep only as
many frames at 0 V as are needed. Our black-and-white entries are slower
than they need to be, too. They sit at the 63-frame cap partly because
the fit chased the last half L*: the camera's flare in black, and a white
the pushes never quite reach.

The core's 1-bit framebuffer (`core/include/e200/fb.h`) is touched
directly only by `fb.c`, the boards' display drivers, the simulator and a
few tests, so changing what a pixel holds stays inside those.

## Alternatives considered

- **The 1-bit image kept, with two grey planes beside it** (the first
  draft of this record). The fast refresh on e-paper would have shown the
  1-bit image, and the golden images would not have changed. Rejected:
  every board being developed shows grey, so the 1-bit image would only
  serve the e-paper's fast path, and a driver can make that itself from
  the shades. One image is simpler, and it takes 2 bits a pixel, not 3.
  Regenerating the golden images is a single command
  (`E200_UPDATE_GOLDEN=1`), checked through a pixel diff, so that is not
  a reason to keep them.
- **A 1-bit fast refresh with an idle pass after typing** as the e-paper
  design. This is kept as the fallback of decision 5. It shows patterns
  while typing and changes them to grey a second later, and it cannot
  make the selection grey.
- **A monochrome mode in the simulator.** It would show what no board
  being developed shows. Dropped.
- **PGM golden images.** They are a byte a pixel, about 31 MB for the
  current 201 cases each time they all change. PNG is far smaller, and
  any viewer opens it without converting.
- **Dithered grey only.** That is what the device has now. The bench shows
  that true grey looks clearly better.
- **Colour added later, after the grey framebuffer is in.** Every drawing
  call and every golden image would then change twice, about 5-7 days
  against 2-3 when the calls take colours from the start.
- **The format chosen at start-up from the settings** rather than at
  build time. One build would serve both, but every build would carry
  both formats, the e-paper ones included.

## Consequences

- Every drawing call and its callers change from ink to shades, and all
  golden images are regenerated once and checked by a pixel diff. Those
  that change only in dimmed and checkerboard areas are what the change
  intends; any other difference is a fault to fix.
- The boards' drivers read shades, or colours in a colour build.
  `e200_hal_display_flush` keeps its signature, and the display profile
  gains no flag, as every board's driver handles its own format.
- The CoreS3-Lite's panel runs on its reset gamma, which has only been
  checked for black and white (ILI9342C and ILI9342E units differ there),
  so its greys and colours are checked by eye on both kinds of unit.
- The CoreS3-Lite and the Tab5 have two builds each where e200port changes
  call for building every board, and the render tests keep a second form
  of golden image for each case that uses colour.
- A colour build writes 8 times the bytes of a 2-bit one when it redraws
  the screen; the cost on the CoreS3-Lite is measured when it is built.
- Tools that read PBM change to PNG: `device_screenshot.py`, and
  `i2c_keyboard.py burst`, which compares the board's screen with the
  simulator's. So do the docs that tell people to convert screenshots.
- The pushes are not balanced in charge, as the cleaning pass is not.
  Three hours' hold left nothing a full refresh did not clear; months
  are not known.
- The greys moved by up to 3 L* from one run to the next, probably with
  the room's temperature. A table for each temperature band, using the
  controllers' temperature sensor, may be needed. It is measured before
  it is built.
- When to revisit: if the smoothed fonts are taken up after their trial
  (they were, in [ADR-0007](ADR-0007-Smoothed-Fonts.md)), if the e-paper engine
  shows its work too visibly while typing, if a feature wants a colour
  that cannot be read as a shade, or if the Waveshare board is developed again and needs its
  greys (its image would need 48 KB more internal RAM).

The work is planned as its own step in the [Roadmap](../../future/Future-Roadmap.md#boards).
