# Reading aloud

Written for people working on ESPuur200's code or hardware.

Ctrl+R in Notes sends text to a speech model and plays what comes back
([for users](../../user/User-Editor.md#reading-aloud)). Built 2027-01-01
for the CoreS3-Lite, the Tab5 and the simulator.

```
Notes ─ app_editor.c ─► speech.c ─ network thread ── POST /audio/speech ──► OpenRouter
                           │            │  raw PCM, chunked
                           │            ▼
                           │       ring buffer (2 MB) ─► player thread ─► e200_speaker_ops
                           └── poll: loading, playing, done, failed
```

## The request

`E200_TTS_URL` takes the OpenAI-style body: `model`, `voice`, `input` and
`response_format` `pcm`. The answer is raw 16-bit little-endian mono, and its
rate is read from the content type (`audio/pcm;rate=24000`), 24 kHz if it
gives none. An answer of any other type is refused ("Not PCM sound"), as
it would be loud noise if played. `e200_stream`, completion's decoder, unpacks the HTTP and hands
the bytes on through `on_raw`. PCM needs no decoder on the device and can
start before the answer has ended; 24 kHz is 48 KB/s, which Wi-Fi carries
many times over. The default model is Gemini 3.8 Flash Lite TTS, the
owner's choice from samples of several models for how it reads Japanese and
English mixed.

## The text

- `e200_speech_plain` takes out what is not heard: marks of headings,
  lists, tasks, quotes, emphasis and code, rules, and a link's target. A web
  address is read as its host.
- `e200_speech_piece` cuts a text into pieces of about 25 seconds of
  speech (65 ms a narrow character, 150 ms a wide one), at a paragraph's
  end, a sentence's, a space, in that order of preference. The next piece is
  asked for when the one before has arrived, on the same connection, so a
  long text needs no more memory than a short one and stopping early wastes
  at most the pieces already asked for.

## The threads

Two threads exist only during a reading, and share a job counted by its
users, so that the editor can stop or close without waiting for either.
Their stacks are in PSRAM on the device (`e200_speech_stack_hint`). The
player starts after 400 ms of sound has come, and after running dry waits
for 1000 ms. A piece that fails before any of its sound has come (no
connection, 429, a 5xx, an empty answer) is asked for once more after a
second; any other failure ends the reading with its reason, after what came
before it has been heard.

## The speaker

`hal.h` has the boundary: `e200_hal_speaker` gives `start(rate)`, `write`
and `stop(drain)`, or NULL for a target without one, and
`e200_hal_volume(delta)` steps the volume and returns it, or -1.

On the boards `hal_audio.c` owns the one set of I2S clocks that the
microphones and the speaker share. A recording takes it: the reading ends, and a
reading cannot start while something records. The DMA holds 120 ms. While
sound plays the board stays at full speed with Wi-Fi up. A board says what it has with
`port_speaker` (pins), `port_speaker_on`, `_off` and `_tick` (`port.h`);
without them there is no speaker, as on the CrowPanel. The
[Palmtop's](../hardware/Port-Palmtop.md) codec has a driver that has not run yet.

The volume has ten steps of 4 dB, and off, and is kept in NVS (`e200`,
`volume`). It is a factor on the samples (`e200_volume_gain`), except where
the board sets it in the codec (`port_speaker_volume`): the Tab5 does, at
the ES8388's analog outputs, in steps of 1.5 dB, and so does the Palmtop, at
the NAU88C22's, in steps of 1 dB.
Ctrl+Alt+Up and Down are taken in the run loop beside the brightness keys,
Ctrl+Alt standing in for the HP 200LX's ON, which changes its contrast; the 200LX
has no volume keys to follow.

### Never loud by accident

On 2027-01-01 the Tab5 gave loud white noise. The player thread had read the
volume from NVS at the first sound after a start, and ESP-IDF aborts when
flash is read from a stack in PSRAM. The reading had just switched the
amplifier on, and the expander that holds it on and the ES8388 keep their
state when the ESP32-P4 restarts. That the noise came from this is what the
code and the times say; it was not made again to prove it. Since then:

- The threads of a reading never touch flash: `e200_hal_speaker` reads the
  volume when the editor starts, and `level_now` only looks at it.
- `port_board_init` silences the speaker first: the Tab5 switches the
  amplifier off and the ES8388 down, the CoreS3-Lite puts the AW88298
  through its reset, and the Palmtop resets the NAU88C22. Between a crash and that, the amplifier can still be
  on, for the time the boot takes.
- `esp_restart` and deep standby silence it before they act
  (`port_speaker_quiet`).
- On the Tab5 and the Palmtop the loudness is set after the DAC, so noise from a fault
  before it is no louder than the volume allows.
- The log says at each start why the chip started (`started by: CRASH`).

Try a change to any of this at the lowest volume, with nobody wearing
headphones.

## Checks and measurements

- `tests/test_speech.c`; in the simulator `E200_SIM_SPEAKER=FILE` keeps what
  would be heard.
- `0x1D P t` plays 3 s of 1 kHz at the volume set, and `0x1D P r` on another
  board nearby logs how much of 1 kHz it hears, so a speaker can be checked
  without ears. Between a CoreS3-Lite and a Tab5 on one desk (2027-01-01),
  the Tab5 at levels 8, 3 and 0 was heard at about 2400, 270 and 0: the 20 dB
  expected between the first two came out as 19.
- The device logs an `[e200-speech ...]` line for each reading, with sizes,
  times and how often it ran dry, and one as each thread ends, with the
  memory; never the text.

One paragraph on each board over Wi-Fi, 2027-01-01, times from the key:

| | CoreS3-Lite | Tab5 |
|---|---|---|
| Text, sound | 79 bytes, 5.6 s | 117 bytes, 10.7 s |
| TLS handshake | 1.85 s | 1.06 s |
| First byte | 2.7 s | 1.9 s |
| Sound starts | 2.9 s | 2.0 s |
| Ran dry | 0 times | 0 times |
| Internal heap, lowest since start | 14 KB | 206 KB |
| Stack to spare, network and player | 3.9 KB, 5.6 KB | 4.9 KB, 5.7 KB |
