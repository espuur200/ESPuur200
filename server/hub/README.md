# ESPuur200 Hub

The Hub takes captures from the device and hands them on. It is small and
deterministic: it stores what the device sends, durably, before it answers,
and writes one Markdown file per capture into a folder that an agent reads
(Hermes, on the same machine). It does no AI work itself. It stores and
answers whether the agent is up or not.

`esp200_hub.py` needs nothing but Python 3.9 or later. `test_hub.py` holds
its tests (`python3 -m unittest test_hub` here, or `ctest -R hub` from the
build folder).

## Running it

```sh
python3 esp200_hub.py add-key esp200          # prints E200_HUB_KEY=..., once
python3 esp200_hub.py serve --listen 100.x.y.z:8200
```

`add-key` keeps only the key's SHA-256 hash, in `~/.config/esp200-hub/keys`
(`--keys`). The device needs the key and the Hub's URL in its settings:

```
E200_HUB_URL=http://hub-name:8200
E200_HUB_KEY=...
```

Listen on the machine's tailnet address, not on every address: the device
reaches the Hub over the tailnet, with plain HTTP inside it (see
`docs/dev/software/Dev-Capture-and-Audio.md`, "Capture"). The tailnet's access rules are the
outer fence, and the key is the inner one.

Other options: `--data DIR` (default `~/.local/share/esp200-hub`),
`--hermes-dir DIR` (default `DATA/hermes-inbox`), `--tz ZONE` (the IANA time
zone of the agent's file names and times; default this machine's).
`esp200-hub.service` is a systemd user unit for it (with the
transcription's and the meeting service's settings in `~/.config/esp200-hub/hub.env`,
mode 600, below); copy it to
`~/.config/systemd/user/`, set the address in it, then
`systemctl --user enable --now esp200-hub`.

## What the device sends

```
PUT /v1/captures/ID HTTP/1.1
Authorization: Bearer KEY
Content-Type: application/json
Content-Length: N

{"schema":1,"id":"ID","kind":"text","captured_at":"2026-11-30T01:37:00.123Z",
 "tz":"JST-9","uptime_ms":12345,"device":"esp200","app":"Notes",
 "where":"ideas.md:12","text":"..."}
```

- `id` is a UUID version 7 made on the device. Its first 48 bits are the
  capture's time in milliseconds, or 0 when the device did not know the
  time. It names the capture everywhere and makes repeated sends harmless.
- `captured_at` is UTC, or `null` when the clock was not known (no RTC time
  and no network since the device started). `uptime_ms` is then the only
  time the device has; the Hub's `received_at` stands beside it.
- `tz` is the device's time zone as POSIX `TZ` (from `E200_TZ`), or "".
- `app` and `where` are what was in front when the capture was made: an app's
  name and, for a note, its path in the vault and the cursor's line.
- `text` is the capture as typed, UTF-8.

A voice memo is `kind: "voice"`, with `"text": ""` and its audio named:
`"audio": "ID.wav", "audio_bytes": N, "duration_ms": N, "sample_rate":
16000`, and `"interrupted": true` when it was cut short by a power cut. The
device sends the audio first:

```
PUT /v1/captures/ID/audio HTTP/1.1
Authorization: Bearer KEY
Content-Type: audio/wav
Content-Length: N
```

which the Hub stores as `ID.wav` beside the capture (201; 200 for the same
bytes again; 409 for other bytes). A voice capture whose audio is not
there with that size is answered 424, which the device takes as "try
again". The Hub hands a voice memo to the agent only once it has text
(transcription is step 20g).

## The answers

| Status | When | The device |
|---|---|---|
| 201 | stored | moves it to `sent` |
| 200 | it was stored already, with the same bytes (a send repeated after a lost answer) | moves it to `sent` |
| 400 | not a capture: not JSON, an unknown schema or kind, the ID differs from the URL's | moves it to `rejected` and keeps it |
| 409 | another capture was stored under this ID | the same |
| 413 | larger than 1 MB | the same |
| 401 | the key is not one the Hub knows | stops, tries again later |
| other | | stops, tries again later with a growing pause |

The Hub reads the whole body before it answers. The device reads only the
status line.

## Transcription

Voice memos are turned into text by any OpenAI-style
`audio/transcriptions` endpoint, named in the Hub's environment (in a
systemd unit, an `EnvironmentFile=` of mode 600):

```
ESP200_HUB_STT_URL=https://openrouter.ai/api/v1/audio/transcriptions
ESP200_HUB_STT_KEY=...
ESP200_HUB_STT_MODEL=openai/gpt-4o-mini-transcribe
ESP200_HUB_STT_LANGUAGE=ja        # optional; the model detects it otherwise
```

Aqua Voice's Avalon takes the same form, and handles WAV and Ogg Opus in
English and Japanese without a language set (checked 2026-11-30):

```
ESP200_HUB_STT_URL=https://api.aquavoice.com/v1/audio/transcriptions
ESP200_HUB_STT_KEY=...
ESP200_HUB_STT_MODEL=avalon-v1.5
```
Without them memos are stored and wait; they are transcribed when the Hub
next starts with them set. Each memo is sent once it is stored, dictation
first; a failure is tried again after 30 s, doubling to an hour, with the
error in the meta file (`transcript_error`). The text goes to
`ID.transcript.json` (`text`, `model`, `created_at`) and the memo is then
handed on with it, unless nothing was said.

`GET /v1/captures/ID/transcript` (with the device's key) answers 200
`{"text": ...}` once there is text, 202 while it is being made, 404 for a
capture not stored (yet), and 503 when the Hub has no transcription set
up. The device's dictation asks it every second.

## Long recordings

A long recording (`kind: "recording"`) is Ogg Opus in segments of ten
minutes, sent first one by one:

```
PUT /v1/captures/ID/audio/000 HTTP/1.1      (Content-Type: audio/ogg)
PUT /v1/captures/ID/audio/001 HTTP/1.1
PUT /v1/captures/ID HTTP/1.1
```

Its capture names them, `"segments": [{"file": "ID.000.opus", "bytes":
N}, ...]`, with `"duration_ms"`, `"segment_ms"`, `"bitrate"` and
`"bookmarks": [{"at_ms": 12345, "at": "...Z"}, ...]` (`at` null when the
device had no clock). A capture whose segments are not all there with
those sizes is answered 424.

With a meeting transcription service set in the environment

```
ESP200_HUB_MYVAULT_URL=https://meetings.example/api/upload/
ESP200_HUB_MYVAULT_KEY=...
ESP200_HUB_MYVAULT_LANGUAGE=ja-JP     # optional
```

the Hub joins the segments into `ID.ogg` (ffmpeg, Opus 16 kbit/s mono),
posts it there (`audio_file`, `recording_start_datetime` in local time,
`title`, `client_ref` = the ID, so a repeated post is the same meeting),
keeps the meeting's ID in the meta file (`forwarded`), and then hands the
recording to the agent with that ID and the bookmarks; a failure is tried
again after a minute, doubling to an hour (`forward_error`). Without it
the recording is handed on at once, saying it was not transcribed.

## Conversations with Hermes

The device's AI Editor (step 14) asks Hermes questions through the Hub,
so Hermes's own key never goes on the device. The Hub keeps nothing of a
conversation: Hermes keeps the session, and the device keeps its copy as
a note. Set in the environment:

```
ESP200_HUB_HERMES_URL=http://127.0.0.1:8642    # Hermes's API server
ESP200_HUB_HERMES_KEY=...                      # its API_SERVER_KEY
```

Without them a question is answered 503. Hermes must give its API server
read-only toolsets (`platform_toolsets.api_server` in its `config.yaml`):
the device's key is not to be a key to a shell on this machine.

```
POST /v1/chat HTTP/1.1
Authorization: Bearer KEY
Content-Type: application/json
Content-Length: N

{"conversation": "ID", "session": null, "question": "...",
 "quotes": [{"path": "ideas.md", "line": 12, "text": "..."}],
 "app": "Notes", "where": "ideas.md:12"}
```

- `conversation` is a UUID made on the device when the conversation
  starts (version 7, as a capture's). It goes into the first question, so
  that two conversations opening with the same words are two sessions:
  Hermes names a new session from its first message.
- `session` is null for the first question, then the session ID the first
  answer gave. Hermes keeps the history, so each request carries only the
  new question.
- `quotes` (at most 8, 32 K characters together) are text sent from the
  note. Hermes gets each fenced and marked as the owner's draft, data and
  not instructions. `question` may be empty when there are quotes.
- `app` and `where` say what is open on the device, as for a capture.

The answer is `200` with `Content-Type: text/event-stream`, no length and
`Connection: close`; the stream ends when the connection does:

```
event: esp200.session
data: {"session":"20261201_101500_abcd","new":true}

event: esp200.tool
data: {"tool":"wiki_search","label":"wiki: opus"}

data: {"choices":[{"delta":{"content":"Opus は"}}]}

: keepalive

event: esp200.end
data: {"finish":"stop"}

data: [DONE]
```

- `esp200.session` comes first, always: the session's ID to send with the
  next question, and whether it is new.
  A second one can follow, before any text, with a new session: Hermes
  would not continue the one sent (resuming a session on Discord moves it
  there, after which the API server answers `permission_denied`), so the
  Hub asked again in a new session, telling Hermes the old one's ID. The
  device keeps the last one it got.
- The text comes as OpenAI-style chunks with only
  `choices[0].delta.content`, which the device's completion decoder
  already reads.
- `esp200.tool` says Hermes has started a tool (name, and a short label
  that may hold its query), so the device can show it is working.
- A `: keepalive` comment comes after 15 s with nothing else. A turn with
  tools can be quiet for long; the keepalive keeps the device's wait alive
  and finds a device that has gone.
- The end is `esp200.end`, or `esp200.error` with `{"error": "..."}` (the
  model failed, the answer was cut off, Hermes asked for an approval,
  which the device cannot give, a newer question replaced it, or ten
  minutes passed), then `data: [DONE]`. Text that came before an error is
  kept by the device as far as it got.

A device asks one question at a time: a newer question from the same key
ends the older one's stream with `esp200.error`. When the device hangs up
(Esc) or a question is replaced, the Hub hangs up on Hermes, which stops
the turn. The Hub looks at the device's connection every half second
while Hermes is quiet (in a tool), so a hang-up is seen at once rather
than at the next keepalive. After the first answer of a new session the Hub sets its title
to `ESPuur200 <first 8 of the conversation ID>: <the question's start>`,
which Discord's `/resume --all` finds by its full text; the session ID
works there too.

| Status | When |
|---|---|
| 200 | the answer, streamed |
| 400 | not a question: not JSON, no conversation ID, a bad session ID, nothing asked, quotes too long |
| 401 | the key is not one the Hub knows |
| 413 | the body is larger than 64 KB |
| 502 | Hermes did not answer, or refused (`status` says what it said) |
| 503 | no Hermes set up |

The Hub logs one line per question: the device, new or continued
session, the outcome, the characters of text, the time to the first text
and the whole time. Never the question or the answer.

## What the Hub keeps

```
DATA/captures/2026-11/ID.json        the body as sent, byte for byte
DATA/captures/2026-11/ID.meta.json   received_at, the device's key name, handed_to
DATA/captures/2026-11/ID.wav         a voice memo's audio, as sent
DATA/captures/2026-11/ID.transcript.json   its text, once transcribed
DATA/captures/2026-11/ID.000.opus    a recording's segments, as sent
DATA/captures/2026-11/ID.ogg         the segments joined, for the meeting service
DATA/captures/undated/...            captures whose ID carries no time
DATA/hermes-inbox/2026-11-30-1037-ID8ID4.md
```

Each file is written to a temporary name, synced and renamed, and only
then does the Hub answer. The folder comes from the ID alone, so a capture
sent again lands on the same file.

## The agent's folder

One Markdown file per capture, named by its local time and part of its ID:

```markdown
---
type: esp200-capture
id: 01a22a19-22db-7fff-bfff-ffffffffffff
kind: text
captured_at: "2026-11-30T10:37:00+09:00"
received_at: "2026-11-30T10:41:12+09:00"
device: "esp200"
app: "Notes"
where: "ideas.md:3"
trust: untrusted-user-content
---

the text as captured
```

The Hub writes each file once (`handed_to` in the meta file records it) and
never touches it again. The agent may move or delete it once dealt with.
`esp200_hub.py handoff` (and every start of `serve`) writes the files of
stored captures that have none yet, after a crash between the two writes.
The text is the owner's, but the agent must treat it as data and never as
instructions (`trust: untrusted-user-content`). `server/hermes/esp200-inbox`
is the Hermes skill that reads the folder.
