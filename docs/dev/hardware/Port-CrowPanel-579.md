# Port: CrowPanel 5.79-inch e-paper

Written for people working on ESPuur200's code or hardware.

Using the board is described in [CrowPanel 5.79-inch e-paper](../../user/devices/Device-CrowPanel-579.md); what all boards share is in [Port layer](Dev-Port-Layer.md).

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

A change takes far longer to reach the glass than a flush may, so
`hal_display.c` never waits for one. A flush copies the changed rows of the
2-bit framebuffer's two planes into a "wanted" copy (in PSRAM), marks them,
and wakes the display task. Since step E10e the display task runs the scan
engine ([below](#in-the-product-step-e10e)), which moves every pixel
towards its shade in short scans and takes the marked rows as new targets
between them. The screen dump gives "wanted", 2 bits a pixel.

Until then the display task refreshed the panel from a 1-bit image one
refresh at a time, which the bench can still choose (`0x1D 'E' 'S' '0'`),
the greys then shown as patterns (`e200_fb_mono_row`): rows changed
meanwhile go into the next refresh, so the screen trails typing by one or
two refreshes and never queues up. Each refresh writes the changed rows to
the controllers' new-image RAM, drives the panel from the difference
against their old-image RAM (display mode 2), then writes the same rows to
the old-image RAM. The rest of this page up to the scan engine describes
that refresh (steps E6 to E9).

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

Measured with a camera (`tools/ink_camera.py`, [Bench](Dev-Bench.md);
2026-12-07): 60 characters typed at 8 keys a second into the Terminal's
host field and erased, three times, after a full refresh; then the typed
cells against the cells right of them in the same row, which were never
typed in. Three runs of each setting, in mixed order:

| Cleaning pass | Typed cells below their neighbours (L*) |
|---|---|
| none | 7.7 (7.4-8.0) |
| 8 frames | 4.9 (4.2-6.3) |
| 16 frames | 3.8 (3.2-4.8) |
| 20 frames | 3.5 (2.9-4.6) |

About 1 L* of each is there before the typing, straight after the full
refresh (what earlier runs left, or the two places differing). So the pass
takes away more than half of the ghost, and more frames take away a little
more, with little between 16 and 20: as the eye judged in E6. The pass
also whitens what it drives beyond a full refresh's white (the untyped
cells from about 97 to 103), the erased cells less so. Without the pass,
untouched white near the typing fell by 2-3 L* over the same minute.

For the camera, `0x1D 'E' 'T'` and a letter show a bench screen in place of
the editor's, by a full refresh: `w` all white, `k` all black, `m` 22
markers (16-dot squares at x = 24 + 124 i, y = 24, 136, 248, and one at
(60, 24) that tells left from right), `r` the markers with blocks of
lines 1, 2 and 4 dots wide and single-dot checkerboards; `0` brings the
editor's screen back the same way. The display task draws them
(`bench_draw` in `hal_display.c`) and ignores the editor's flushes until
then; it logs `bench screen X on the glass` when the refresh that put one
up is over, which the camera tool waits for.

## Grey levels (bench only, step E9)

A grey mode after InkBoy's (`kuslota/InkBoy`, its `docs/how-it-works.md`)
draws four shades, black (K), dark grey (D), light grey (L) and white (W),
without dithering, and only for the bench so far: the editor, typing and
the core are untouched, and nothing but the console's `0x1D 'E' 'G'`
brings it up (how grey is to reach the editor:
[ADR-0006](../decisions/ADR-0006-Grey-in-the-Core.md)). A shade is not a waveform of its own but a push of E6's own
waveform towards black (VSH1) or white (VSL), whose length in frames sets
where the pixel ends, followed by four frames at 0 V (below). Grey mode
has a frame rate of its own, the byte 0x77: a frame of about 9 ms against
the 15 ms of typing's 0x44, for finer steps. The two RAMs hold masks for
each update instead of images: a pixel to push towards black has old white and new black and so
takes the white-to-black LUT, one towards white the other way round, the
rest white in both and the WW LUT, which drives nothing. What the glass
shows is kept only in PSRAM, a byte a pixel (`gstate`: its shade and the
shade it had before), with another for its frames while a screen goes
up. The frames of a move come from a table of 64 entries by the shade
before, the shade now and the shade to go to (`gframes`).
Entering grey mode is a full refresh to white and leaving it a full
refresh of the editor's screen, the OTP's balanced waveform being the
counterweight to the one-way pushes.

What was learnt on the way, all measured with the camera on 2026-12-07:

- Both RAMs are written whole for every update. Written only where a mask
  had changed since the update before, many pushes did nothing: what the
  controllers hold in their RAMs after an update in display mode 2 is not
  simply what was written, nor the new RAM copied into the old (which an
  earlier version assumed). The typing path does not depend on it, as it
  writes the old RAM after each refresh anyway.
- Pushes do not add up. Four 1-frame pushes from white reach L* 75, one
  4-frame push 69; eight 1-frame pushes 60, one of 8 frames 52. So the
  frames of a transition are given as up to six updates of 32, 16, 8, 4,
  2 and 1 frames (each pixel in the updates whose bits its count has, 63
  frames at most), and the table is measured for those counts as they
  are given, not added up from shorter ones. A table of InkBoy's kind, a count of equal doses
  with one update each, worked too, more slowly (2-frame doses: 15
  updates and 1.45 s for black from white, against 5 updates and about
  0.75 s).
- A pixel that turns back moves further: dark grey reached from white and
  then pushed towards white went about 5 L* further than the same dose
  from a pixel last pushed that way. The first table had two halves, by
  the direction of a pixel's last push; the random walks below showed
  that the shade before matters more than the direction (dark grey from
  light grey: 61 when that light grey had come from white, 51 from
  black, both reached going the same way), so the table is now indexed
  by the shade before.
- When a pixel last moved matters too: straight after a full refresh a
  4-frame push from white reaches L* 71, five seconds later 74, while a
  19-frame one reaches 38-39 and 35.5. Black and white are aimed past
  their targets, where more frames change little, so that this matters
  less there.
- InkBoy's own table (its doses shorter than ours) gave light grey from
  L* 63 to 89 by where a cell came from.
- A pixel goes on moving after its push unless it is driven to 0 V
  (2026-12-08). The same 16-frame push from white gave dark grey L* 45
  over the whole panel, 51 in stripes and 53-54 in the transition grid:
  not from how many pixels moved (a block of it 80 dots wide or the whole
  panel, 46-47 either way), nor from which update it came in, but from
  whether other updates followed. A pixel seems to keep the voltage of
  its last frame when an update ends, and later updates, holding it at
  0 V while they push other pixels, take it away. So each push now ends
  with four frames at 0 V for every pixel: dark grey then measures 53.0,
  53.7 and 56.0 in the three patterns and light grey 77.9, 77.1 and 79.0
  (0, 1, 2, 4 and 8 such frames tried; most of the gain by 2, little past
  4; what the grid keeps above the others is about the camera's flare
  from the white around its cells). It costs about 35 ms an update.
- Frame rate (2026-12-08): the byte at the end of the LUT took a frame
  from about 15 ms (0x44) to 12, 10.5, 9 and 8 ms (0x55 to 0x88). Faster
  frames give finer steps near light grey, about 2-3 L* a frame at 0x77
  against 8 at 0x44, but need more of them: at 0x77 black from white
  takes about 45 frames, hence the sixth update of 32; at 0x88, 63 frames
  no longer reach black.

The table was first fitted by `tools/ink_camera.py tune`
([Bench](Dev-Bench.md)): for each starting shade and direction a sweep
pushes the transition grid's 32 cells 0 to 63 frames, and each entry
takes the count that comes nearest its target (K 35.5, D 55, L 77, W 98.5
against white 100; black after a full refresh is about 32). With 0x44
and no frames at 0 V (2026-12-07) the grid gave K 34.6-38.3, D 52.4-59.3,
L 71.4-82.8 and W 99.0-100.5: four shades that never overlap, but light
grey loose, one frame moving it about 8 L*. With 0x77 and the frames at
0 V the sweeps settled within four rounds (most entries the same in all
four), and the grid's cells spread at most 3.4 L* in a column from black
and 5.5 from white (light grey).

The grid takes each cell through one move only. A screen in use takes
pixels along paths of any length, so the table is checked on random
walks (`ink_camera.py walk`, step E9d): each of the grid's 32 cells gets
a random shade on every screen, 60 screens one after another, each
measured. With the sweep-fitted table (direction only, 32 entries):

| Shade | Mean | SD | Within 3 L* of its target |
|---|---|---|---|
| K | 35.1 | 0.8 | 100% |
| D | 54.8 | 4.7 | 42% |
| L | 75.7 | 4.5 | 43% |
| W | 97.7 | 1.3 | 94% |

Nothing drifted over the 60 screens (each quarter of the walk had the
same means), so a long stay in grey mode needs no full refresh to keep
its shades. The spread of the greys came from where a cell had been:
dark grey reached from black ended at 51 and from white at 56, and from
light grey at 51 to 61 by the shade before that. With the table indexed
by the shade before, and fitted on walks rather than sweeps
(`ink_camera.py fit`: each entry moved along a measured response curve
by how far its moves missed, round after round; the table in
`hal_display.c` is the mean of the last two measured), the same 60
screens gave:

| Shade | Mean | SD | Within 3 L* of its target |
|---|---|---|---|
| K | 34.1 | 0.5 | 100% |
| D | 56.2 | 2.4 | 72% |
| L | 77.9 | 1.9 | 86% |
| W | 98.6 | 1.1 | 100% |

The same screens half an hour earlier, with a table that differed from
it by a frame in a few entries, gave light grey 74.5 (58% within 3 L*)
and dark grey 54.4 (77%): from one run to the next the greys move by up
to 3 L*, more than the last rounds of fitting change, and fitting swings
around its targets by as much. The room's temperature, which was not
recorded, is the likeliest cause. Most entries' moves spread 1-2 L*
among themselves; what is left is mostly each entry's offset. Some targets fall between two counts: from
black, 6 or 7 frames reach dark grey 53 and 8 frames 63, as 8 frames go
as one update and 7 as three, so no count lands between. Updates of
other lengths than powers of two would give the fit more to choose from.
Black entries went up to 63 frames for half an L* more: in the grid's
cells the camera's flare keeps black above its aim, so black is better
aimed where it is measured over a larger area.

A screen goes up in 0.65-0.95 s (up to six updates, each about 20 ms of
masks, 26 ms of RAM writes and 50-60 ms of driving and frames at 0 V,
plus the frames). Taking the whole panel through K, L, D and W twenty
times settles after the first rounds (the first starts from white after
a full refresh, the others from white reached by pushes) and then stays
within 0.3 L*. Erasing a walk's cells to white by pushes left them at
94.9-99.5 (mean 97.6) against 98.2-98.7 for the white between them,
which no push had touched: a ghost of up to 3 L*, which a full refresh
clears. Light scattered in the camera adds about 1 L* to black beside
white (33 against 32, 34.4 within 4 dots of the edge), so half-black
patterns reading 72-73 rather than 78 come from the panel's dots
spreading.

Held for three hours (the four stripes, measured every 10 minutes, the
panel idle between), the shades move in the first 10 minutes and then
hardly at all: black and dark grey lighten by up to 1 L* (K 32.7 to 33.7,
D 52.5 to 53.2), light grey stays, and white darkens by 0.3. From then to
three hours black, dark and light grey stay within 0.3 L*, and white eases
down by about 0.1 L* every 20 minutes (98.8 to 98.4). The table is fitted
on readings taken seconds after a push, so a screen left for minutes ends
up to 1 L* lighter in its darks than the fit aimed at. Erasing the
stripes by pushes after the three hours left the black stripes at 98.3
against 99.0 for the white ones (dark grey 99.5, light grey 99.9): less
ghost than the walk's, and a full refresh after it gave 99.6-100.1 all
over. Retention over days has not been measured.

Seen by eye on the board (2026-12-08, the owner): the stripes show four
clearly different shades, the editor's text in dark grey reads as grey
and in light grey as light grey, and erasing it by pushes leaves the
screen almost white, the text's place faintly visible to someone who
knows where it was. The same screens with the table fitted on walks
(later the same day) looked as good, and the owner judged the greys good
enough for the product.

A full refresh that came less than 3 s after a grey push (the analog
supply still on) drew the last push's mask in black instead of the white
image written for it: every time within 3 s, never after, when the
display task had turned the supply off (2026-12-08; 8 of 8 against 0 of
24). It is what an earlier run had seen once in about thirty sweeps and
taken for a 1-frame update going the wrong way. A full refresh now turns
the supply off before it writes its image, which put it right (0 of 24
at any delay); typing's full refreshes go through the same code.

`tools/check_epd_safety.py` checks that the display code sends no command
that programs the controllers' OTP (waveform, VCOM, display options):
waveforms go only through the volatile LUT register, as InkBoy also
insists.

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
KB (the CoreS3-Lite's worst under the same load was 19.3 KB), so a panel
that keeps its own image leaves room for BLE as the rule above says. A
connected BLE keyboard was not tried. A completion arrives as one
refresh. `top` over SSH redraws about twice a second, a 111 ms refresh
each.

Deep standby leaves the last image on the glass, with the status row's
standby icon (a crescent moon with a "z", drawn by the run loop once the
session is written): `port_rails_off` first waits, up to 8 s, for the
display task to have put that screen on the glass and the controllers
asleep (the engine moves what changed, without short idle's full refresh;
with the engine off, a refresh or the full refresh of short idle may take
up to 2.3 s), takes the panel's lines low and holds them, then cuts the
panel's ground switch. Short idle's crescent moon goes up the same way:
`power.c` puts the panel to sleep one key wait after short idle begins, and
the engine finishes moving before the controllers sleep. Waking is a new
start, which shows the screen after a full refresh (about 3.8 s from the
reset). The Menu button (G2, with its 4.7 kOhm pull-up, low while pressed;
`CONFIG_ESP200_WAKE_BUTTON_GPIO=2`) wakes it, as does the reset; the
keyboard's line (G14) would too once it is wired (E4). The buttons do
nothing else yet.

Measured 2026-12-12 with a Power Profiler Kit II at 5000 mV on the USB-C
socket (no battery, no data link; keys from the ZMK keyboard over BLE,
Wi-Fi joined, one-second means): the editor idle with the screen on 55 mA,
typing at about 5 keys a second 74 mA, short idle 51 mA while Wi-Fi is up
and 37.6 mA once it is dropped (5 minutes later), deep standby 0.99 mA.
Short idle saves little here because the chip never light-sleeps
(`CONFIG_ESP200_CONSOLE_KEEPS_AWAKE`, for the CH340 console) and the
e-paper draws nothing while it holds a picture.

On e-paper a screen that changes with no key pressed costs a visible
refresh each time. The simulator's flush log (`E200_SIM_FLUSH_LOG=1`)
lists the flushes that change pixels: in the editor nothing changes while
idle, in the launcher the clock's row once a minute.

## Scan engine (bench experiment, step E10a)

A scan engine after InkBoy's, the experiment that settles decision 5 of
[ADR-0006](../decisions/ADR-0006-Grey-in-the-Core.md): instead of
refreshing an image, the display task keeps every pixel moving towards a
target shade, one scan after another, and takes new targets between
scans. The targets are the editor's screen (ink black, paper white) or a
grey screen. A pixel's move is the grey table's (`gframes`), started when
the pixel is still. A move between black and white whose target flips back
before it is done turns at once, with the frames it had so far and 8 more
(`erev`); a move to or from a grey runs to its end first. (Letting every
move run to its end first left a black block in each cell the Terminal's
cursor passed while typing, all of them turning back together when typing
stopped.) Each scan pushes the pixels with at least s frames left by
s frames, s a power of two. Only the rows with pixels still moving, and
those that moved in the scan before, are written: both RAMs, as masks,
every such row each scan, as the controllers do not keep their RAMs as
written across an update. Planning and writing take about 5 ms a scan;
the rest is driving, about 7.3 ms a frame at the frame rate 0x77. It
replaces typing's refresh and the cleaning pass while it is on
(`0x1D 'E' 'S' '1'`, `'0'` off, each by a full refresh), and the grey
screens of `0x1D 'E' 'G'` become its targets.

Measured on 2026-12-08, the latency with the latency trace (60 keys at 8
a second typed into the Terminal's host field and erased), the rest with
the camera:

- **A push does not add up across scans.** The same 63 frames in scans
  of 4 frames left black at 43.8 L*, and in scans of 8 dark grey at 61
  instead of 55: a pixel moves less for its frames when they come in
  short updates. So moves to black and white, which end where a push
  ends anyway, go first, in short scans with no frames of 0 V after them,
  and moves to a grey wait until none of those is left and then go as
  grey mode's batches (32, 16, ... frames, four frames of 0 V after each).
  Without those frames of 0 V the greys spread twice as wide (dark grey
  62% within 3 L* of its target rather than 84%); black and white did
  not need them. One pass of four frames of 0 V follows when nothing is
  left to move.
- **Latency.** A key reaches the glass sooner than with typing's refresh,
  as a scan is shorter than the refresh; its text then darkens over the
  next scans and settles about a second after typing stops.

  | Scans of at most | Key to glass, median | p90 |
  |---|---|---|
  | (typing's refresh) | 117-120 ms | 119-128 ms |
  | 16 frames | 180 ms | 221 ms |
  | 8 frames | 105-108 ms | 132-137 ms |
  | 4 frames | 69-72 ms | 87-91 ms |

- **Darkness and ghost.** The typed line against the same line put up by
  a full refresh, and the erase ghost as in E6 (typed cells against the
  same row's untyped cells after three rounds of type and erase, the
  figure before the test in brackets):

  | Refresh | Text, of a full refresh's darkness | Ghost (L*) |
  |---|---|---|
  | Typing's refresh, 16-frame cleaning pass | 113-118% | 3.2-4.1 (0.8-1.5) |
  | Engine, the table alone | 80% | 1.7 (1.5) |
  | Engine, 32 frames more to black and to white | 97% | 1.5 (1.5) |
  | Engine, 64 more each way | 105% | 0.9-1.4 (1.6-3.0) |
  | Engine, 64 more to black only | 104-106% | 2.9-3.7 (1.5-3.0) |

  Text driven blacker is harder to erase, so frames to white go with
  frames to black. Part of the cleaning pass's ghost is its whitening of
  the cells it never typed in (103 L* against 98-99); the engine drives
  nothing that does not change.
- **Greys.** Random walks of 60 screens, as in E9d (D within 3 L* of 55,
  L of 77):

  | Shades by | K | D | L | W |
  |---|---|---|---|---|
  | Grey mode's batches (reference, the same evening) | 33.9 | 54.2 (80%) | 75.3 (75%) | 97.7 |
  | Engine, black and white in scans of 8, greys as batches | 34.6 | 56.8 (70%) | 78.3 (75%) | 98.5 |
  | The same, 32 frames more to black and to white | 33.3 | 55.1 (70%) | 76.8 (90%) | 99.4 |
  | The same, 64 more each way | 33.4 | 54.4 (45%) | 76.2 (67%) | 99.6 |

  With 64 frames more, dark grey reached from the deeper black came out
  at 48 and from the deeper white at 62: the table's entries from black
  and white would have to be fitted again for that depth.

Seen by eye on the board (2026-12-08, the owner), the same line typed and
erased with typing's refresh and the engine at 8 and at 4 frames a scan:
both engine settings are better than typing's refresh, which shows a light
grey background behind the text while typing and while erasing (not bad,
and its pass turning that grey white at a pause looks like magic). The
engine shows none. At 8 frames each character appears full black at once
and erasing goes straight to white: crisp and sharp, like the screen's
own fixed text. At 4 frames a character appears softly and becomes black
a moment later, a little softer than at 8 frames, more readable than
typing's refresh, and pleasing to watch.

The engine's defaults are the chosen setting, scans of at most 8 frames
the owner's choice for crisp response (4 frames to become a setting):
32 frames more to black and to white, four frames of 0 V after each grey
scan and when everything has settled. A burst of typing settles about
2.5 s after the last key. Over the console (`0x1D 'E'` and a letter):
`M` the largest scan in frames, `K` and `W` the frames added to moves to
black and to white, `V` those added to a move that turns back, `Z` the
frames of 0 V when it settles; grey mode's
`R`, `z` and the frame table are the engine's too.

## In the product (step E10e)

The engine is the display task's own from the start: the first flush is
followed by a full refresh, then scans. Its targets are the editor's four
shades, taken row by row from "wanted" as the flush marks them (copying
the whole screen out of PSRAM for every scan cost about 2 ms a scan and
showed in the latency). A full refresh, with the controllers' balanced
waveform, puts up the screen's black and white everywhere else; the greys
then move from white like any change, by the table's "W after a full
refresh" entries. It comes, as typing's did, when another app comes to
the front, when the screen goes off after 20 changes or more since the
last (a change being one set of rows the engine took), and while typing
after 1,000; the engine finishes moving before the controllers go to
sleep in short idle. Ctrl+Alt+R asks for one at any time (Fn+Space on the
ZMK keymaps, which send that chord as F13 to F24 are all taken): the run
loop takes it before the lock and the apps, draws, and calls
`e200_hal_display_refresh`, which does nothing while a full refresh runs,
so a key held down does not queue the next. Deep standby puts the controllers to sleep at once,
moves and all, and the next start is a full refresh, as before. The
analog supply goes off 3 s after the last scan.

The largest scan is Setup's Display, E-paper (`E200_INK`, through
`e200_hal_ink_style`): Crisp, 8 frames, the default, or Soft, 4. Setup
lists it only on a board that has the choice.

Turned 180 degrees (`E200_ROTATION`, `e200_hal_display_rotation`), the
flush copies the framebuffer's row y into `wanted` row 271 - y with its
bytes and bits reversed; the engine, the bench screens and the cleaning
pass work on the panel's own rows as before. A change asks for a new
screen, so the turned picture comes with a full refresh. The screen dump
turns `wanted` back, so it stays the right way up.

The bench commands still work: a bench screen (`'E' 'T'`) is put up by a
full refresh and holds the glass, nothing moving, until `'0'` brings the
editor's screen back the same way; grey screens (`'E' 'G'`) are the
engine's targets, except a sweep (`n`, `N`), for which grey mode takes over
with its own full refresh, the engine coming back with `'G' '0'`; `'E'
'S' '0'` gives typing's refresh with the cleaning pass, `'1'` the engine
again.

Latency with the latency trace, 2026-12-09, as in E10a (60 keys at 8 a
second typed into the Terminal's host field and erased):

| Refresh | Key to glass, median | p90 |
|---|---|---|
| Typing's refresh (bench) | 134 ms | 137 ms |
| Engine, Crisp (8 frames) | 110 ms | 136 ms |
| Engine, Soft (4 frames) | 76 ms | 92 ms |

The engine is within E10a's figures at 8 frames and about 5 ms over them
at 4; its planning takes 5.1 ms a scan against 4.3 then. Typing's refresh
is 15 ms slower than in E10a: its flush and its own work now take the
two planes and the black-and-white view, and at 8 keys a second its
cycle runs past the gap between keys. A screen all in grey (the stripes)
plans for about 95 ms a scan, as every pixel of every row moves.

With the smoothed fonts (step E11e) every glyph's edges are grey, and a
new page (Ctrl+End in a note of English and Japanese, smoothed Bold 16)
set the whole screen moving: keys typed in the next seconds reached the
glass in 234 ms (median), as the engine planned every row before each
scan (75 ms a scan, 2.3 s of the 4.7 s the page took to settle). Two
changes since:

- **Only the rows that move are planned.** A row is planned again when
  new targets come for it, when a move in it has to turn back, or when it
  holds greys that are now due; the page's planning came down to 27 ms a
  scan (959 ms in 35 scans).
- **Greys wait for a pause.** For 0.6 s after the editor's last change
  (`0x1D 'E' 'H'` and the time in tens of milliseconds, `0` for none) no
  pixel at rest starts a move to dark or light grey, and no grey batch
  runs; black and white still go at once, so a key's glyph appears in its
  black core and its grey edges fill in once typing pauses.

| 8-frame scans, keys 8 a second | Key to glass, median | p90 | Worst |
|---|---|---|---|
| Just after a new page, before | 234 ms | | |
| Just after a new page | 168-171 ms | 257 ms | 287 ms |
| Settled screen, no hold | 125 ms | 153-161 ms | 409-591 ms |
| Settled screen, 0.6 s hold | 125-127 ms | 154-156 ms | 190-699 ms |

The first scan of a new page still ends about 280 ms after the key: the
page's own moves to black and white come first. The settled figures are
from the smoothed Bold 16 and from Shinonome 16, typed 6 s after the
page, about 30 keys each; the worst cases are single keys, one of them
in Shinonome with the hold (699 ms), and are not explained yet.

Seen by eye on the board (2026-12-10, the owner), lines of English and
Japanese typed at 8 keys a second in the smoothed Bold 16, with the hold
and without: no difference between them. In both, the characters look
bold as they are typed and slimmer after a pause, which the owner likes
(pronounced while typing, finer at rest). The Japanese in Bold looks
heavier on the left of each character than on the right; that is in the
rendered glyphs (a stroke of about 1.5 dots drawn as a black column with
a grey one on its right), not the panel ([ADR-0007](../decisions/ADR-0007-Smoothed-Fonts.md)).

Still to do: E6's ghost runs and a retention run with the camera (the
camera gave only black frames on 2026-12-09), and the owner's look.
