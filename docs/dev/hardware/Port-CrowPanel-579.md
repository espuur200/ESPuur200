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
