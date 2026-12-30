# AI Editor internals

Written for people working on ESPuur200's code or hardware.

Step 14 (2026-12-01): a conversation with Hermes beside the note. Hermes,
the agent on the dev machine, answers through the Hub, which holds
Hermes's key; the device holds only its own Hub key. Hermes only reads
here: its API server has the read-only toolsets `esp200_read` (the
plugin in `server/hermes/esp200-read`: the wiki, Hermes's memory folder,
the Hub's captures, the meeting service's search), `session_search`, `todo` and
`web`, and no terminal, code or file writing.

```
Notes ─ chatpane.c ─► chat.c (worker) ── POST /v1/chat ──► Hub ── /v1/chat/completions ──► Hermes
          │  ▲              SSE: esp200.session, esp200.tool,        X-Hermes-Session-Id
          │  └── text ◄──── text chunks, ": keepalive", esp200.end/error
          ▼
     chatlog.c ─► chat/YYYY-MM-DD HHMM title.md (safefile, after each answer)
```

- `chat.c` is the client: one question at a time on a worker thread, a
  new connection each (`Connection: close`), the body cut on character
  boundaries to the Hub's limits. `e200_stream` (completion's decoder)
  reads the SSE event names. The answer's leading blank lines are left
  out; 32 KB are kept. It gives up after 120 s with nothing and 60 s of
  silence once the answer has started (the Hub's keepalive comes every
  15 s). Cancel (Esc, a newer question) hangs up, and the Hub then hangs
  up on Hermes, which stops the turn.
- `chatlog.c` keeps the transcript as Markdown turns (`**You** 10:41`,
  quotes as `> path:line` blockquotes, `**Hermes** 10:41`, a failure as
  `*(Stopped: why)*`) and saves it with the session in its frontmatter
  and a `/resume --all` line for Discord. In memory it is cut, whole
  turns already saved, past 64 KB; a save keeps the file's turns as they
  are (edits made in the editor survive) and adds the new.
- Keys: Ctrl+F7 and Ctrl+F2 borrow Filer's F7 (the other window) and F2
  (Copy) with Ctrl, since Memo's F-keys are all taken; F10 sends as in the
  capture box. Fn+5 is App5 (F17), the first app key past the apps
  listed with keys (Setup, listed fifth, has none, so that it does
  not take Fn+5), which the host gives to the app that takes it; on the Tab5
  Keyboard it is Sym+% (`tab5kbd.c`), beside Sym+& for the launcher.
  The help page is Notes' `conversation`.
- `chatpane.c` is the pane: a title row (session, state), the transcript
  (a read-only editor that follows the log as it grows), the question
  with its own input method, and quotes from the note waiting above it.
  Notes (`app_editor.c`) places it (side by side from 77 columns, else in
  the note's place), gives it the keys (Ctrl+F7, Fn+5 through the host's
  `app_key`), moves text with Ctrl+F2 (one undo step into the note), and
  asks for no completion while an answer streams.
- Offline: a question asked with the network down is refused at once
  (`Offline`, the question kept); an answer arriving is given up after
  10 s without the network, what came kept. Before deep standby the
  checkpoint stops an answer arriving (saved as stopped) and writes the
  question being typed, the conversation and the pane's place to
  `.esp200/chat-draft.txt`, which the next start takes back.

Measured on the CoreS3-Lite on the PPK2 bench (UART console through the
XIAO, Wi-Fi, the tailnet direct to the dev machine, the dictionary open),
2026-12-01; times from the question being sent:

| Case | Result |
|---|---|
| First question, new session, 3 tools | Hub connection 11 ms, session event 80 ms, first text 8.8 s, end 9.4 s |
| Continued session, about 1000 Japanese characters, no tools | first text 7.7 s, the rest streamed over 8.7 s (2962 bytes) |
| A question typed in kana, converted (0.7 s) and sent | first text 4.9 s, end 5.0 s |
| Esc while Hermes is in a tool | the device hung up at once; the Hub saw it at 19.8 s (its next keepalive) until it watched the socket, then at the same moment (4.4 s) |
| Wi-Fi off, then a question | before the change: `Hub offline` after 7.2 s; after: `Offline` at once, the question kept |
| Wi-Fi off during an answer | before: `Timed out` 60 s after the last text; after: `Offline` 10 s after the drop; text kept (1148 and 1403 bytes) |
| Deep standby with a question half typed | the pane, the conversation and the question back after the wake (editor ready 1.2 s after it) |
| Deep standby during an answer | stopped at the checkpoint (554 bytes kept, `*(Stopped)*`), shown after the wake |
| Memory | the chat worker's 8 KB stack (internal) kept 5.9-6.0 KB spare; internal heap free about 58 KB during a question, lowest since start 39.8 KB, largest block 31.7 KB; editor task 7.2 KB spare |

Hermes holds the sessions the device makes, titled by the Hub
(`ESPuur200 01a22e85: What is Opus? One sentence.`), and the owner continued
the board's conversation on Discord with `/resume --all <session>`
(2026-12-01). Resuming moves the session to Discord: Hermes's API server then
refuses it (`permission_denied`), which stranded the device's
conversation in the field the same day. The Hub now asks again in a new
session when that happens and tells the device the new ID. Hermes's own time
dominates: the device and the Hub add tens of milliseconds.
