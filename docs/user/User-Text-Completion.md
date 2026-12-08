# Text completion

Written for people using an ESPuur200.

Completion is on when an OpenRouter API key is set. Put it in the
[settings file](User-Getting-Started.md#settings), readable by you only
(`chmod 600`):

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

Use a key made for this purpose, with a spending limit. The other completion settings (`E200_COMPLETE`, `E200_COMPLETE_DELAY_MS`, `E200_COMPLETE_LINKS`, `E200_REASONING`, `E200_API_URL`) are in [Every setting](User-Getting-Started.md#every-setting).

When you stop typing for a moment with the cursor at the end of a line, the
text before the cursor (the last 3,000 bytes at most) is sent to OpenRouter
and the suggested continuation appears after the cursor in grey (underlined
with a font under 12 dots). It is not part of the note until you accept it. Tab
accepts all of it, Ctrl+Right the next word, and typing the same characters
keeps the rest; Esc or any other key dismisses it. Options, Text
completion in the menus turns it off and on. Nothing is sent while it is off, while there is no key, or for
keys that only move the cursor.

The start of the notes the text before the cursor links to goes with the
request, as background for the model: up to three of them, the links
nearest the cursor first, 800 bytes of each and 2,400 in all, so that
names and facts in them can be used. `E200_COMPLETE_LINKS=off` sends the
note alone.

Japanese input uses the same model to offer a whole-sentence conversion; see [Japanese input](User-Japanese-Input.md#conversion-by-the-language-model).
