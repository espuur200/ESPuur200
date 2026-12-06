# The Hub and Hermes

Written for people working on ESPuur200's code or hardware.

The device does no AI work of its own beyond text completion and LLM
conversion, which go straight to OpenRouter. Everything else that needs a
server goes through the Hub, a small program on a machine of the owner's
on the tailnet:

- **Captures.** Text captures, voice memos and long recordings go from the
  card's `.esp200/captures/pending` to the Hub, which stores each durably
  before it answers, transcribes memos (any OpenAI-style transcription
  endpoint), hands long recordings to a meeting transcription service, and
  writes one Markdown file per capture into a folder the agent reads.
  Device side: [Capture and audio](Dev-Capture-and-Audio.md).
- **Dictation.** A memo sent at once, whose transcript comes back to the
  note being edited. Same page.
- **Conversations.** The AI Editor's questions go to the Hub's
  `POST /v1/chat`, which passes them to the agent's API server and streams
  the answer back. Device side: [AI Editor internals](Dev-AI-Editor.md).

The agent is Hermes. Two parts of it live in this repository:

- [`server/hermes/esp200-inbox`](../../../server/hermes/esp200-inbox/SKILL.md),
  the skill that processes the Hub's folder: files each capture into the
  agent's notes and proposes tasks.
- [`server/hermes/esp200-read`](../../../server/hermes/esp200-read/README.md),
  the read-only plugin that conversations from the device use: search and
  read the wiki, the agent's memory folder, the captures and recorded
  meetings, and nothing else.

The contract between the device, the Hub and Hermes is the Hub's
[README](../../../server/hub/README.md): what the device sends, the answers,
transcription, long recordings, conversations, and what the Hub keeps. A
change to one side changes that README and the other sides in the same
commit (`core/include/e200/capture.h`, `upload.h`, `chat.h`, and the skill).

Running a Hub of your own: [Running the Hub](../../user/User-Hub-Setup.md).
The tests are `ctest -R hub` and `ctest -R hermes_read`
([Building and testing](../Dev-Building-and-Testing.md)).
