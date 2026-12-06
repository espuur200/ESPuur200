# Running the Hub

Written for people using an ESPuur200.

The Hub (`server/hub`, its README has the details) stores each capture
and writes it as a Markdown file into a folder the agent on the server
reads (Hermes; the skill is `server/hermes/esp200-inbox`).

The Hub is a single Python program with no dependencies outside the standard library, meant to run on a machine of your own on the same tailnet as the device. In short:

```sh
python3 server/hub/esp200_hub.py add-key esp200      # prints E200_HUB_KEY=..., once
python3 server/hub/esp200_hub.py serve --listen 100.x.y.z:8200
```

then put `E200_HUB_URL` and `E200_HUB_KEY` in the device's settings ([Every setting](User-Getting-Started.md#every-setting)). Listen on the machine's tailnet address only. Running it as a service, transcription of voice memos, long recordings and conversations with Hermes are described in the Hub's own [README](../../server/hub/README.md), which is also the contract between the device, the Hub and the agent.
