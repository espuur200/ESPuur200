# Asking Hermes

Written for people using an ESPuur200.

Ctrl+F7 in a note (or Fn+5 from any app) opens a conversation with
Hermes, the agent on the home server, through the Hub (`E200_HUB_URL`
and `E200_HUB_KEY`, as for captures). Hermes only reads and answers here:
it searches the wiki, the filed captures and the meetings, and runs or
changes nothing (`server/hermes/esp200-read`). On a screen of 77 columns
or more the note and the conversation are side by side; on a narrower one
Ctrl+F7 shows one, then the other.

The pane is the session and its state on its top row (Thinking,
Searching, Answering, or why it stopped: `Offline`, `Hub offline`, `Hub
refused`, `No Hermes`, `Timed out`, `Hermes failed`, `Cut off`), the
conversation, and the question at its foot. Type the question (Japanese input works; Enter is
a new line) and send it with F10 or Ctrl+Enter, with the note's name and
the cursor's line; the answer streams in. Esc or F9 stops an answer that
is arriving, and Esc otherwise goes back to the note. Up from the
question goes into the conversation, to move through it and mark text as
in a note (Ctrl+C copies, and Ctrl+V pastes it in the note); typing
there types into the question. No text completion is asked for while an
answer arrives.

Without the network a question is not sent (`Offline`) and stays in the
pane; an answer that loses the network is given up after ten seconds,
with what came of it kept. The question being typed, the conversation and
where the pane was come back after deep standby or a restart (from
`.esp200/chat-draft.txt` on the card); an answer still arriving when the
device goes to sleep is stopped and kept as far as it got. On a Tab5
Keyboard, F10 is Sym+0 and Esc is its own key.

Ctrl+F2 moves text between the two, as Filer's Copy moves a file between
its windows, and the keys go with it. In the note it sends the marked
text, or else the paragraph at the cursor, to the question as a quote
(`Quote: ideas.md:12` above the question; Backspace in an empty question
drops the last one; up to eight). Hermes gets each quote marked as your
draft, to read and not to obey. In the conversation it puts the marked
text, or else the answer at the cursor (the last answer, from the
question), into the note at its cursor or over its marked text, as one
step Ctrl+Z takes back. Nothing else the conversation does changes the
note.

After each answer the conversation is saved as a note in `chat/`, named
by its start and first question (`chat/2026-12-01 1041 What is Opus.md`),
with the session in its frontmatter and a `/resume --all` line that
continues it on Discord. View, Continue Conversation in such a note takes
it up again; View, New Conversation starts another.

The simulator asks the Hub with the settings' `E200_HUB_URL` and
`E200_HUB_KEY`; in a `--screenshot` run only when the key script has a
`Wait`, which then waits for the answer too:

```sh
./build/esp200-sim --display 800x480 --screenshot out.png \
    --keys 'Ctrl+F7 "What did I write about the keyboard?" F10 Wait' notes.md
```
