# Text completion internals

Written for people working on ESPuur200's code or hardware.

After a pause in typing, the editor asks a chat model for the words that
come next and shows them after the cursor as ghost text.

## When a suggestion is asked for

- Only after a key that changed the text, once 400 ms
  (`E200_COMPLETE_DELAY_MS`, 0 to 60000) have passed without another key.
  Moving the cursor, undo and redo ask for nothing.
- Only with the cursor at the end of a line and nothing selected. The model
  is shown the text before the cursor, not what follows it.
- Not while completion is switched off (Options in the menus; `E200_COMPLETE=off` starts
  with it off), there is no API key, the network is down, or for
  30 seconds after a request failed. A failure shows once in the info
  field (`AI offline`, `AI key refused`, `AI no credit` and so on).
- Any key cancels a request in flight.

## Ghost text

The suggestion is not part of the document. To draw it, the app inserts it
into the text buffer at the cursor, draws, and takes it out again; the undo
history and the modified flag never see it. This makes it wrap, and push
later lines down, exactly as it will once accepted. It is drawn dimmed and
without Markdown styling: dark grey from the 12-dot font up, where it
used to be underlined while dimming meant leaving out pixels. Below 12 dots
dimmed text is drawn plain (grid.c), so there the suggestion is underlined
instead. The character under the cursor
block is drawn plain.

- Tab accepts the whole suggestion as one undo step, and the next one is
  asked for after the usual pause.
- Ctrl+Right accepts the next word. Japanese has no spaces, so there a word
  is a run of kanji or katakana with the hiragana that follow it, up to a
  closing sign.
- Typing the characters of the suggestion keeps the rest of it.
- Esc dismisses it, and so does any other key. Tab and Esc go back to their
  usual meaning when no suggestion is showing.
- A suggestion that is still arriving can be accepted as far as it has
  come; the rest keeps coming.

## Request

The request goes to OpenRouter's chat completions endpoint (any OpenAI-style
endpoint works; the URL is `E200_API_URL`) for the model `E200_MODEL`
(`openai/gpt-6-luna`), with `stream` set, 80 tokens at most, and the last
3,000 bytes before the cursor as the user message.

**Linked notes** (step 11, `E200_COMPLETE_LINKS`, on by default): the
start of the notes that the text sent links to goes after the system
prompt, as background the model is told not to continue: up to three
notes, the links nearest the cursor first (a line's links from its last),
each as `### path` and its first 800 bytes with trailing blanks taken off,
2,400 bytes in all (`E200_COMPLETE_LINKED_MAX`). Wiki links resolve as F6
resolves them; inline links by their path; web links, missing notes and
the note itself add nothing. The text is worked out when a request is
made and kept with a hash of the note's path and the links; while those
stay the same nothing is read again, so a pause does not walk the vault
each time. A linked note changed since then is sent as it was until the
links before the cursor change. The text goes in the system prompt rather
than the user message, which stays the note itself, so the repeated last
word and the clean-up below are unchanged. Reasoning effort
(`E200_REASONING`) is `none` unless set: a reasoning model otherwise spends
the token limit on thinking, and the suggestion arrives late and cut
short. `E200_REASONING=off` leaves the field out, for an endpoint that
refuses it. The key is `OPENROUTER_API_KEY`, whatever the endpoint.

A chat model does not reliably say whether a space belongs between the note
and its reply. So the prompt, and four worked examples sent as earlier
turns, ask it to begin by repeating the last word of the note. The device
takes the repeat off, and what remains is spaced as the model wrote it:
after `is`, the reply `is that...` gives ` that...`; after `resched`, the
reply `rescheduled` gives `uled`. If the model repeats nothing, a space is
put between two words that would otherwise run together. A reply that only
repeats the end of the note is not shown. Only the first line of the reply
is used; a reply that starts on a new line, or starts a new list item while
the cursor is on one, means the line is complete and nothing is offered.

## Client

All network work happens on one worker thread (POSIX threads, which ESP-IDF
provides), because connecting, the TLS handshake and name lookup block. The
app only starts a request, polls for the text so far and cancels; a tick
function called from the main loop does the timing, so key handling and
drawing still need no hardware layer and no clock of their own.

- One connection is kept open and reused. A TLS handshake takes about a
  second on an ESP32, so it must not happen for every suggestion. If the
  server has closed an idle connection, the request is retried once on a
  new one.
- A cancelled answer is read to its end, so that the connection stays
  usable. If a newer request has waited a second for that, the connection
  is dropped instead.
- The response is decoded as it arrives: HTTP/1.1 with chunked transfer
  encoding, then server-sent events, then the `choices[0].delta.content`
  string of each event. Lines over 64 KB (reasoning data) are skipped.
- An answer has 20 seconds to arrive.

Measured on the simulator with `openai/gpt-6-luna`: a suggestion is complete
about 1 to 1.5 seconds after the pause ends, including a new connection.
On the CoreS3-Lite (step 13f, home Wi-Fi): a new connection takes about 1.9 s
(1.57 s of it the TLS handshake), so the first suggestion is complete about
3.1 s after the pause; on the kept connection 1.0 to 1.5 s, and an LLM
conversion is offered 1.15 to 1.8 s after Space (1.45 s at most in four of
five). The worker's stack peaks
at about 4.3 KB, in the handshake.

With `E200_COMPLETE_TRACE` defined (the device build defines it), the worker
writes one line per request to stderr: the time the request waited for the
worker, the time to open a connection or "kept", and the times to the first
text and the whole text, counted from when the request was queued (the end
of the pause, or Space for a conversion). Never the text or the key.

## Known limits

- The text after the cursor is not sent, so nothing is suggested in the
  middle of a line.
- Whether the linked notes make suggestions better has not been measured;
  they make each request up to 2.4 KB larger.
- A suggestion that runs past the bottom of the window is cut off there.
- The model may still answer the note instead of continuing it. What it
  sends is shown as it is, apart from the clean-up above.
- A model that does not repeat the last word and stops inside a word gets a
  space it should not have.
- On the device the first request after start-up, or after the server
  has closed the connection, waits for a full TLS handshake (about 1.6 s).
