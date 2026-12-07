# ADR-0006: Grey in the core

Written for people working on ESPuur200's code or hardware.

- **Status:** proposed (2026-12-08), for the owner to accept.

## Decision

The core's framebuffer gets two more planes for four shades: black (K),
dark grey (D), light grey (L) and white (W). The 1-bit image the core draws
today stays as it is, drawn by the same code, and the new planes say which
of its pixels are meant as grey and how dark. Grey is used only where the
1-bit image already stands in for a grey with a pattern. On the e-paper
panel the fast black-and-white refresh shows that 1-bit image while
typing, and an idle pass then turns its patterns into true greys. The
decisions in detail:

1. **Three planes: the 1-bit image and two for its greys.** `e200_fb`
   keeps `bits` as today: a set bit is ink, every board can show it, and
   its golden images do not change. A framebuffer made for grey also has
   a plane of the pixels drawn as grey, and a plane that picks D or L for
   each of them. A pixel not drawn as grey is K or W, as `bits` says. A
   board that shows no grey allocates `bits` alone, and nothing else
   changes. The three planes take 3 bits a pixel: 81 KB at 792×272, 86 KB
   at 640×360 and 29 KB at 320×240. Every board's framebuffer is already
   in PSRAM (a `malloc` over 2 KB goes there).
2. **Grey refines a pattern and never changes what a pixel means.** A
   drawing call that makes grey writes the same 1-bit pattern into `bits`
   as today, and its shade into the grey planes:
   - dimmed text (`E200_ATTR_DIM`, `E200_BLIT_DIM`, every third pixel of a
     glyph dropped) is dark grey;
   - the 50% checkerboard (`E200_FILL_DITHER`: menu shadows, the
     terminal's shade characters) is light grey, and the terminal's `▓`
     is dark grey.

   Selection, inverse cells, the cursor and composed text stay black and
   white. They change with every key, and on the e-paper panel they must
   go up at the fast refresh's speed, which only black and white has.
3. **Not now: smoothed glyphs and images.** The fonts are 1-bit bitmaps.
   Smoothed edges would make every glyph grey at its edges, so after each
   pause in typing the e-paper panel would push grey into all the text
   around the edit. At about 145 dots an inch, 1-bit text at 16 dots
   reads well, so this would cost a lot for little gain. The product has
   no image to show yet. When it has one, its 1-bit image is dithered and
   its grey planes carry four shades, so this decision does not have to
   change.
4. **The LCD boards show the greys.** The CoreS3-SE and the Tab5 already
   expand `bits` into colour pixels when they flush, so they can pick
   from four colours instead of two. They show what the e-paper device
   shows, without its delay. The Waveshare board is no longer developed
   and stays 1-bit.
5. **The simulator draws grey, and its screenshots stay 1-bit.** The
   window shows the greys for a profile with grey. `--mono` shows the
   1-bit image, which is what the e-paper panel shows while typing and
   what a board without grey shows. `--screenshot OUT.pbm` writes the
   1-bit image as now, so the existing golden images, tools and tests
   keep working. `OUT.pgm` writes the four shades. The render tests keep
   every PBM golden image byte for byte, check each case's grey planes
   against the 1-bit image (a grey pixel must sit where the drawing call
   meant grey), and add a few PGM golden images for the screens that use
   grey.
6. **On the e-paper panel, grey comes after typing.** The display task
   keeps its fast refresh (106 ms a key) from `bits`. When typing pauses,
   an idle pass drives each pixel from what the glass shows to its shade.
   The pass takes the cleaning pass's place (that pass drives every
   pixel towards the colour it already has, which is the same job for
   black and white). The task already keeps what the glass shows, one
   byte a pixel, from the grey mode (E9). A pixel that the glass shows
   grey but that should now be black or white (an accepted suggestion, a
   closed menu's shadow) goes into the next fast refresh as a change,
   even though `bits` did not change. The full refresh with the
   controller's own waveform stays as today (a new screen, every 100
   partial refreshes), with an idle pass after it if the screen has grey.
   The display profile gets a flag for a panel that shows grey (beside
   `E200_DISPLAY_SLOW_REFRESH`), and the core asks for a grey framebuffer
   only when the board sets it.

## Context

The CrowPanel's bench grey mode (step E9; [Port: CrowPanel
5.79](../hardware/Port-CrowPanel-579.md#grey-levels-bench-only-step-e9))
draws the four shades by pushes of the project's own waveform. The table
of pushes is fitted with a camera. Over 60 random screens the shades
measured K 34, D 56, L 78, W 99 L*, with no drift, and three hours' hold
changed the darks by up to 1 L* in the first ten minutes and little
after. Erasing grey by pushes leaves up to 3 L* of ghost, which a full
refresh clears. On 2026-12-08 the owner looked at the bench's grey
screens and judged the greys good enough for the product. A screen of
grey takes 0.65-0.95 s to go up, against 106 ms for a black-and-white
refresh. So grey cannot follow typing, but it can arrive in the pause
after typing, where the cleaning pass runs today.

The core draws into a 1-bit framebuffer (`core/include/e200/fb.h`). Only
`fb.c`, the boards' display drivers, the simulator and a few tests touch
its bits. Grey is already in the screens as patterns: about 30 calls draw
dimmed text (completion's suggestions at 14 dots and above, disabled
dialog items, hints, empty folders, the lock screen's messages), and the
menus' shadows and the terminal's shade characters use the checkerboard.

## Alternatives considered

- **A 2-bit framebuffer in place of the 1-bit one.** This takes less
  memory (2 bits a pixel instead of 3). But every board and the typing
  path would then have to work out the 1-bit image from the shades, with
  a fixed pattern for each shade. Today's patterns differ by where they
  come from: dimmed text drops every third pixel, the checkerboard is a
  half, and dimmed inverse text inks a third. So the 1-bit images would
  change slightly, and so would the golden images, for no gain on the
  boards without grey.
- **Two planes without the 1-bit image** (ink, and a grey flag). With
  only these, a uniform dark grey would need ink set throughout, so the
  1-bit image would show it as solid black (dimmed text as bold text)
  unless a pattern were applied on the fly, which is the 2-bit case
  again.
- **Grey for selection.** A light-grey selection behind black text reads
  well on paper. But the selection changes with every Shift+arrow: the
  fast refresh would show it as a checkerboard behind the text, and the
  idle pass would then redraw it as grey, a visible change after every
  move. This could be looked at again on the LCD boards alone.
- **Dithered grey only, with no grey on the glass.** That is what the
  device has now. The bench shows that true grey looks clearly better,
  and the owner judged it ready for the product.

## Consequences

- The drawing API keeps its calls. Dimmed text and the checkerboard
  record their shade in the grey planes when there are any. A new fill
  for each grey (`E200_FILL_DARK`, `E200_FILL_LIGHT`) draws today's
  patterns into `bits` for the cases to come.
- The boards' drivers receive the same `e200_fb` and read the grey planes
  only if they show grey. `e200_hal_display_flush` keeps its signature.
- The idle pass needs entries the bench table does not have: what a pixel
  looks like after a fast refresh's 8 frames rather than after a grey
  push. Those entries are fitted with the camera as in E9. The cleaning
  pass's figures (E6) and the ghost and retention runs (E9d) are measured
  again with the pass in place.
- The pushes are not balanced in charge, as the cleaning pass is not.
  Three hours' hold left no retention a full refresh did not clear;
  months are not known.
- The greys moved by up to 3 L* from one run to the next, probably with
  the room's temperature. A table for each temperature band, using the
  controllers' temperature sensor, may be needed. It is measured before
  it is built.
- When to revisit: if smoothed fonts come (an outline font renderer), or
  images to show, or if the idle pass turns out to be visible enough to
  get in the way of typing.

The work is planned as its own step in the [Roadmap](../../future/Future-Roadmap.md#boards).
