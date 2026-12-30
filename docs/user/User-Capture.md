# Capture

Written for people using an ESPuur200.

Fn+9 (Sym+C on the Tab5 Keyboard, F21 on any other keyboard, Ctrl+Alt+9
in the simulator) opens the capture box over whatever app is in front:
write something down without choosing a note, a folder or a name. The
first row shows where it was made (`Notes: ideas.md:12`). Typing is as in a
note, Japanese input included. Fn+9 again, F10 or Ctrl+Enter keeps it and
goes back to the app; Esc or F9 goes back too, and asks first whether to
throw away text already typed.

Each capture is a small JSON file in the card's hidden folder
`.esp200/captures/pending`, with the time the box opened, the app and the
note and line it was made over. Saving never needs the network. When Wi-Fi
is up and `E200_HUB_URL` is set, captures are sent to the Hub in the
background, oldest first, and moved to `.esp200/captures/sent` once the Hub
has stored them (the newest 200 are kept there). The capture box's status
shows how many wait, or why the last send failed (`Hub: no connection`),
and failed sends are tried again with a growing pause. Text left in an
open box is kept in `.esp200/captures/draft.txt` after a pause in typing,
and the next Fn+9 after a restart finds it there.

Fn+0 (Sym+V on the Tab5 Keyboard, F22 on any other keyboard, Ctrl+Alt+0
in the simulator, which records from the desktop's default microphone)
records a voice memo over whatever app is in front, which stays in front;
press it again to stop. A badge in the top right corner shows `● 0:12`
and a level meter of five blocks (12 dB each) meanwhile, and `Memo 0:12
saved` after. The memo button planned for the device sends the key when
pressed and again when let go, so a memo lasts while it is held. A memo
is at most 5 minutes, 16 kHz mono WAV (`ID.wav` beside its capture in
`.esp200/captures`), and is sent like a text capture, its audio first; it
has no text until the Hub transcribes it (step 20g). A memo cut short by a
power cut keeps what reached the card, up to the last 2 seconds, and is
finished and queued at the next start. The CoreS3-Lite records from its two
microphones (the ES7210); the Waveshare board has none.

Fn+- (Sym+R on the Tab5 Keyboard, F23 on any other keyboard, Ctrl+Alt+[
in the simulator) starts a long recording, for a meeting or a
conversation, over whatever app is in front, and Fn+= (Sym+T, F24,
Ctrl+Alt+]) stops it: the two positions of the slide switch planned for
the device. Start a recording only once everyone present has agreed to
it. While it runs the badge shows `● REC 0:12:34`, the bookmarks and the
level, and the memo key sets a bookmark (`◆ Bookmark 3`) instead of
recording a memo: a moment to come back to. It is Ogg Opus at 16 kbit/s
(about 7 MB an hour) in files of ten minutes, up to 12 hours; a power cut
loses at most the last page (about a second), and the recording is
finished at the next start. It goes to the Hub like a memo, which passes
it on to a meeting transcription service (with speakers) when one is
set up, and then to the agent with its bookmarks. While it records the
device stays at full speed and out of standby, which costs battery.

In a note, Ctrl+D dictates: it records as a memo does, and Ctrl+D again
stops it (`Transcribing` in the key bar). The memo goes to the Hub at once,
which transcribes it, and the text goes in at the cursor as one step that
Ctrl+Z takes back (`Dictated`; `Nothing heard` for silence). If you have
moved to another note meanwhile, the text goes to the clipboard instead
(`Dictation: clip`). Without a network or a Hub that transcribes, it says
`Not dictated`, and the memo stays a capture like any other, transcribed
and handed on later.

The Hub (`server/hub`, its README has the details) stores each capture
and writes it as a Markdown file into a folder the agent on the server
reads (Hermes; the skill is `server/hermes/esp200-inbox`).

Setting up a Hub of your own is described in [Running the Hub](User-Hub-Setup.md).
