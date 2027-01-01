# Editor

Written for people using an ESPuur200.

Notes (Fn+1, or N in Applications) is the editor, where the writing happens: plain Markdown, soft wrapping for English and Japanese, undo, and saving that never leaves half a file. Notes, links and the vault are in [Notes and links](User-Notes-and-Links.md); Japanese input in [Japanese input](User-Japanese-Input.md).

## Keys

| Keys | Action |
|---|---|
| Arrows, PgUp, PgDn | Move. Hold Shift to select. |
| Home, End | Start and end of the paragraph |
| Ctrl+Home, Ctrl+End | Start and end of the document |
| F1 | Help, after Memo's: topics with cross-references (underlined). Tab and Shift+Tab choose one, Enter follows it, F8 or Backspace goes back, F1 is the index, F3 how to use help, Esc or F9 closes. The Help menu has Index, Keys, How to Use Help and About. |
| Alt (pressed and let go alone) or Menu | The menus, after Memo's: File, Edit, View, Format, Search, Links, Options, Quit, Help. Left and Right move along the bar, Down or Enter opens a menu, Up and Down move in it, Enter or F10 chooses, a menu's or an item's underlined letter goes straight to it, Esc or F9 goes back. Items that cannot be used now are dimmed; a check mark shows a setting that is on. `Alt` alone in a key script. |
| Alt and a letter | That menu, opened (Alt+F: File) |
| F2, F3 | Bold, underline: in Markdown `**` and `_` around the selection, removed again if they are there; with nothing selected, a pair to type between, and pressed again at its end, out of it (Memo's "starts or stops bold"). Also Format in the menus. |
| F4, Shift+F4 | Find (a dialog: Search for, Case sensitive, Prev F3, Next F4; Enter is Next), and find the same again without the dialog. The match is selected and its line goes to the top. Nothing found: an Error box, OK closes it. Searches do not wrap round. |
| F5 | Find and Replace: a dialog at the foot of the screen with Search for, Replace with, Case sensitive; Find Next (F4 or Enter), Replace (F5, the match found, then the next), Replace All (F6, from the cursor to the end, one undo step). |
| Search, Goto Line Number in the menus | Go to a line |
| Ctrl+Shift+O | Goto Heading (Search in the menus): the note's headings, indented by level, with the one the cursor is under chosen; Enter goes there, Esc or F9 closes the list |
| Ctrl+Shift+F | Search Notes (Search in the menus): a text in every note of the vault, ASCII letter case aside unless Case sensitive is ticked (the selection is offered). The list shows each note found in bold and its matching lines under it, the match underlined; Enter goes there with the match selected (on a note's row, to its first match), Esc stops a search still running and then closes the list. Search, Search Results reopens the last list where it was left. |
| Shift+F6 | Backlinks (Links in the menus): the notes that link to this one, in the same list: `[[wiki links]]` that F6 would follow here and `[text](path.md)` links whose path leads here, outside code, the note's own links left out |
| Ctrl+L | Toggle Checkbox (Format in the menus): `- [ ]` becomes `- [x]` and back; a list item gets a box and any other line becomes a task. Every line of a selection, as one undo step. |
| Ins | Typeover on or off: `REPLACE` in the status row (`R` before the line number on a short screen). Typing replaces the character at the cursor, Enter goes to the next line, Backspace steps back, Ctrl+Enter breaks the line. |
| Ctrl+Left, Ctrl+Right | A word left, right (with Shift, selecting); punctuation is passed over and a line end is a stop |
| F7, F8 | Promote, demote: a heading gets one `#` fewer or more (levels 1-6), a list item one level of indent (a tab) less or more; every line of a selection, as one undo step. Also Edit in the menus. |
| Ctrl+Z, Ctrl+Y | Undo, redo |
| Ctrl+X, Ctrl+C, Ctrl+V | Cut, copy, paste |
| Ctrl+A | Select all |
| Tab | Accept the suggestion shown after the cursor (otherwise a tab) |
| Ctrl+Right | Accept the next word of the suggestion |
| Esc | Dismiss the suggestion. Any other key does too. |
| View in the menus | Character Size (the font, 16 to 8 dot, with the columns and rows each gives; with the smoothed fonts also 20 to 32 dot, which only the note's text takes, the bars, menus, dialogs and Japanese input's candidates staying at the size of the other apps; kept across a restart), Ctrl Characters (a pilcrow at each line end), Ruler, Status (the status row on or off) |
| Format, Margins in the menus | The right margin: lines wrap at that many cells (0, the default, is the window's width; `E200_WRAP_COLUMN` in the settings sets it at start) |
| Shift+F9 | Insert another note's text at the cursor (the quick switcher picks it) |
| Shift+F10 | Save As: the note under another name in the vault, then edited there; a name in use asks first |
| File, Files in the menus | File browser. Enter or F10 opens, Backspace or F7 goes up a folder, F9 or Esc closes, N or F2 makes a new note; a name like `trip/Day 1` puts it in a folder, created after a Y/N question if it is missing. File, New goes straight to the new note's name; the last two notes visited are at the foot of File, chosen with 1 and 2. |
| Options in the menus | Text completion on or off; Japanese input on or off |
| Ctrl+R | Read the marked text aloud, or the paragraph at the cursor; again, or Esc, stops ([below](#reading-aloud); Edit, Read Aloud in the menus). With text marked, F6 does the same |
| Ctrl+Enter or F6 | Follow the link under the cursor (Links in the menus); with text marked, or while something is read aloud, F6 is Read or Stop instead; in typeover Ctrl+Enter breaks the line instead, as in Memo |
| Alt+Left, Alt+Right | Back and forward through the notes you visited (Links in the menus) |
| Ctrl+Q | Close: back to Applications (the launcher; see [Keys](User-Keys.md#applications)); also Quit on the menu bar and File, Exit. Asks first if there are unsaved changes, in Memo's box: Yes (F3 or Y) saves, No (F6 or N) leaves without saving, Cancel (F9 or Esc) stays; changes you choose not to save are dropped, and the note opens as last saved next time. |
| Ctrl+O or F9 | Quick switcher: type part of a note's name, Enter or F10 opens it |
| Ctrl+S or F10 | Save |
| Ctrl+Space or Ctrl+\ | Japanese input on or off (see [Japanese input](User-Japanese-Input.md)) |
| Ctrl+D | Dictate: speak, Ctrl+D again, and the text goes in at the cursor once the Hub has transcribed it (Edit, Dictate in the menus; see [Capture](User-Capture.md)) |
| Ctrl+F7 (Ctrl+Sym+7 on the Tab5 Keyboard) | The conversation with Hermes beside the note, and back (View, Conversation in the menus; see [Asking Hermes](User-AI-Editor.md)) |
| Ctrl+F2 (Ctrl+Sym+2) | The marked text, or the paragraph at the cursor, to the conversation as a quote; in the conversation, the marked text or the answer at the cursor into the note (see [Asking Hermes](User-AI-Editor.md)) |
| Ctrl+F10 | The app used last (from the editor, usually the SSH terminal; see [SSH terminal](User-Terminal.md)) |

The keys that work in every app are in [Keys](User-Keys.md).

## Reading aloud

On a device with a speaker (the CoreS3-Lite and the Tab5; on the Tab5
through headphones when they are plugged in) and in the simulator, Ctrl+R
reads the marked text aloud, or with nothing marked the paragraph at the
cursor. While text is marked the key bar's F6 says Read and does the same;
while something is read it says Stop. Ctrl+R again, F6 or Esc stops. You can go
on writing meanwhile. Dictating, a voice memo, a long recording, the lock
and closing the note stop it too.

The text is sent to OpenRouter for a speech model, with the API key that
[text completion](User-Text-Completion.md) uses, so it needs the network
and each reading is paid for. Markdown's marks are left out, a link is read
by its text, and an address on the web by its host. The sound starts after
some 2 to 3 seconds; a long text is asked for in pieces while it is read,
and only what has been asked for is paid when you stop.

Ctrl+Alt+Up and Ctrl+Alt+Down change the volume in any app. Setup's Sound
part has the volume, the model (`E200_TTS_MODEL`, Gemini 3.8 Flash Lite TTS
by default, which reads Japanese and English mixed) and the voice
(`E200_TTS_VOICE`, `Kore`); a new model or voice is used after a restart.

If it cannot read, the status row says why:

| Message | Meaning |
|---|---|
| No API key | `OPENROUTER_API_KEY` is not set |
| Key refused, No credit left | The key or its account, at OpenRouter |
| No connection, Broke off | The network, before the sound came or during it |
| Not read (400), or another number | The server's answer: often a model or a voice it does not know |
| No sound came | The server's answer was empty, twice |
| Not PCM sound | The model answers in another format, such as MP3, which the device does not play: choose another `E200_TTS_MODEL` |
| Bad TTS URL | `E200_TTS_URL` is not an address it can use |
| Nothing to read | The text has no words in it, only marks or blank lines |
| Speaker busy | The microphone is in use |
| Still stopping | The readings before have not ended yet: try again in a moment |
| No speaker | The device has none |

## Saving and the recovery copy

A file that does not exist yet is created when you first save.

A save never leaves a half-written note: it writes `NAME.e200new`, then
puts it in place of the note (on FAT by way of `NAME.e200old`). If power
fails part way, the leftovers are sorted out the next time the note is
opened or its folder listed. Leftover names are never shown.

The editor starts where it was left: the last note, at the cursor, with
Japanese input on or off as it was. While a
note has unsaved changes, a recovery copy of it is written after each pause
in typing of 2 seconds (at the latest every 30 seconds), apart from the note
itself. After a crash, a reset or a power cut the editor opens that note
with the unsaved text back in place, still unsaved, and shows `Recovered`;
Ctrl+Z once goes back to the note as it was saved. Quitting without saving
throws the copy away. If the copy cannot be written, `Backup failed` shows.
The device keeps it in its flash partition (`session.txt`). The
simulator keeps one per vault in `~/.local/share/esp200`; `--session FILE`
names another file, and `--no-session` keeps none and starts at the note
given. A `--screenshot` run keeps none. A note given on the command line is
opened instead of the last one, unless there is unsaved text to bring back.
The app that was in front (the editor or the terminal) comes back too, kept
beside the session (`front.txt` on the device, `session-…-front.txt` in the
simulator), unless a note was given.

The clipboard is the editor's own and is not shared with the desktop.
