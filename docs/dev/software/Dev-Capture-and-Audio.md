# Capture and audio

Written for people working on ESPuur200's code or hardware.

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

## Voice memos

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
  samples and syncs every 2 s. On the CoreS3-Lite one thread doing both lost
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
- **On the CoreS3-Lite** (M5Unified's settings for the board): the ES7210 at
  0x40 on the internal bus, I2S master on MCLK G0, BCLK G34, WS G33, data
  G14, 16-bit stereo, the two microphones summed into mono; 6 DMA buffers
  of 240 frames (5.6 KB internal). Recording takes about 6 KB more internal
  RAM at the lowest (43.6 KB left at worst with the tailnet up) and holds
  full speed (`port_power_transfer`), so no light sleep while it runs. A
  quiet room measures about -50 dBFS RMS; the first 60 ms are the
  codec's silence and a click as it starts. The log has `mic:` lines and,
  at the end, the frames read, the time and the DMA overflows.

## Transcription and dictation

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
- On the CoreS3-Lite (2026-11-30, a quiet room): Ctrl+D, 4.3 s, Ctrl+D; the
  first ask came before the upload (404), then the audio and the capture
  were stored, two 202s, and the (empty) text about 3 s after the upload.
- `E200_SIM_MIC=FILE.wav` makes the simulator's microphone play a file in
  real time, and `--keys` works in its window's run (one key every 30 ms,
  `Wait` a second), so a dictation can be run end to end with known
  speech: `SDL_VIDEODRIVER=dummy E200_SIM_MIC=speech.wav esp200-sim
  --config FILE --keys 'Ctrl+End Ctrl+D Wait*5 Ctrl+D Wait*10 Ctrl+S'
  --exit-after-ms 22000 note.md`. Checked that way in English and Japanese.

## Long recordings

Step 20h (2026-11-30). The recording keys (`E200_KEY_REC_ON`, `_OFF`:
F23 and F24, the slide switch's two positions) go to the capture app's
`record` through the host, whatever is in front. A switch gives a state,
not a toggle, so two keys: on when on does nothing, as off when off.

- **Format.** Ogg Opus (`oggopus.c` over libopus 1.5.2 in `third_party/opus`,
  fixed point on both targets, `cmake/opus.cmake`), 16 kHz mono, 16 kbit/s
  VBR, complexity 3, 20 ms frames, a page about every second. An hour is
  about 7 MB instead of WAV's 115 MB. Decoded and transcribed, the test
  speech came back word for word in English and Japanese.
- **Cost on the CoreS3-Lite** (`CONFIG_ESP200_OPUS_BENCH`, 240 MHz, encoder's
  stack in PSRAM): a 20 ms frame takes 7.6 ms at complexity 0, 9.9 ms at 3,
  13.1 ms at 5 and 19 ms at 8 (16 and 24 kbit/s alike): complexity 3 is
  half a core. The encoder's state is 24.5 KB (in PSRAM) and its stack
  peaks at 27 KB, so the writer thread gets 40 KB in PSRAM
  (`e200_recorder_stack_hint`, `e200_hal_slow_stacks`). A 57.7 s recording
  with typing in the capture box meanwhile: no I2S overflow, 921,920
  samples, 90 KB; internal RAM at its lowest 39.7 KB.
- **Measured on the PPK2 bench** (2026-11-30, 5 V in, no USB data, the
  usual settings with the tailnet). A 25.5 min recording (speech from a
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
