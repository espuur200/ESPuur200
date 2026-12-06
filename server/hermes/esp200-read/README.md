# esp200-read

A Hermes plugin with three read-only tools, so that the ESPuur200's
conversations (step 14, through the Hub's `POST /v1/chat`) can find the
owner's own material while Hermes's API server has no terminal, code
execution or file writing:

- `notes_search`: words in the LLM Wiki, Hermes's memory folder (daily
  logs with the filed captures, brain dumps) and the Hub's captures (texts
  and transcribed memos), newest first, a few matching lines each.
- `notes_read`: one of those files, in parts; nothing outside the three
  folders, nothing hidden.
- `myvault_search`: the meeting service's `/api/search/` (semantic or
  filtered), with summaries, decisions, action items and the transcript's
  start. Participants' addresses are left out.

They are the toolset `esp200_read`. `tools.py` uses only the standard
library; `test_esp200_read.py` tests it without Hermes (`ctest -R
hermes_read`).

## Installing

```sh
mkdir -p ~/.hermes/plugins/esp200-read
cp plugin.yaml __init__.py tools.py ~/.hermes/plugins/esp200-read/
```

In `~/.hermes/config.yaml`, enable it and give the API server read-only
toolsets only:

```yaml
plugins:
  enabled:
    - esp200-read
platform_toolsets:
  api_server:
    - esp200_read
    - session_search
    - todo
    - web
```

In `~/.hermes/.env`, the meeting service's search endpoint (the key is read from
`~/.hermes/secrets/myvault_api_key`, or `ESP200_READ_MYVAULT_KEY_FILE`):

```
ESP200_READ_MYVAULT_URL=https://meetings.example/api/search/
```

The folders default to `~/.openclaw/workspace/wiki`,
`~/.openclaw/workspace/memory` and `~/.local/share/esp200-hub/captures`
(`ESP200_READ_WIKI`, `_MEMORY`, `_CAPTURES` to change them). Then
`systemctl --user restart hermes-gateway`, and check what the API server
has: `GET /v1/toolsets` with its key lists the enabled ones.

Platforms without a saved list of plugin toolsets get `esp200_read` too
(Discord, for one); it only reads.
