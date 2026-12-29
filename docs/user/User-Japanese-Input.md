# Japanese input

Written for people using an ESPuur200.

Ctrl+Space or Ctrl+\ switches Japanese input on and off. The
Hankaku/Zenkaku key and `Kana` in a key script do the same. A desktop
input method usually takes Ctrl+Space first, so in the simulator use
Ctrl+\. While it is on, `あ`
shows beside the line number. Leave the host's own input method off while
typing into the simulator.

Type romaji and it becomes kana, underlined at the cursor. It is not part of
the note until you accept it.

| Keys | While typing kana | After Space (converting) |
|---|---|---|
| Space | Convert into phrases | Next candidate for the phrase in focus; the list opens |
| Down, Up, Shift+Space | | Next and previous candidate |
| 1 to 9 | (typed into the text) | Pick from the row of candidates showing |
| PgDn, PgUp | | Next and previous row of candidates |
| Left, Right | | Move the focus to another phrase |
| Shift+Left, Shift+Right | | Make the phrase shorter or longer; what follows is converted again |
| Tab | | Take the sentence offered by the LLM, when one is showing |
| Enter | Accept the kana as it is | Accept everything as shown |
| F6, F7 | Accept as hiragana, as katakana | Show the phrase as hiragana, as katakana |
| Esc | Drop the kana | Back to the kana |
| Backspace | Delete one kana | Back to the kana |
| Other letters | | Accept everything and start the next text |

- Romaji follows the usual rules: `nn` or `n'` for ん (a single `n` is enough
  before a consonant or at the end), a doubled consonant for っ, `x` or `l`
  before a kana for its small form (`xtu` is っ).
- `-` `,` `.` `[` `]` `/` `~` `!` `?` give ー 、 。 「 」 ・ 〜 ！ ？. Digits,
  capitals and other signs are typed as they are, and so is a space when
  nothing is being composed. For half-width signs, switch Japanese input off.
- Ctrl chords (such as Ctrl+S) accept the text being composed and then act
  as usual. Other keys do nothing until the text is accepted or dropped.
- A candidate you pick comes first the next time, for that phrase and for
  the same word in other phrases. So does katakana chosen with F7. The
  choices are saved when the note is saved and when the editor closes.
- The same input works in the new-note and quick-switcher fields.
- No completion is asked for while kana is waiting to be converted.

## Conversion by the language model

When completion is set up and on (Options in the menus), Space also sends the kana, with the
last 1,000 bytes of the note before the cursor, to the same model. About a
second later its version of the whole sentence appears on the row below,
after `Tab`, if it differs from what is showing. Tab puts it in place of
the phrases, which can then be changed as usual; Enter accepts it. Phrases
taken this way that differ from the device's own are remembered like a
chosen candidate. The offer is only shown when the model's readings give
back exactly the kana you typed. Nothing is sent while completion is off,
when the network is down, or for 30 seconds after a failed request, and
moving between candidates sends nothing more. In a key script, `Wait` after
the Space waits for the offer (a real request).

## The dictionary

On the device:

The dictionary can be [downloaded](User-Firmware.md#the-japanese-dictionary)
ready for the card. Built from the source, it is `build/dict.bin`, the same file the simulator uses,
copied onto the card as `.esp200/dict.bin` (the vault does not list
names starting with a dot). Copy it with a card reader, or close the
monitor and send it over the USB console:

```sh
python3 tools/device_dict.py               # build/dict.bin; about 90 s
```

The board restarts to make room, writes the file to the card before Wi-Fi and
Bluetooth start, reads it back to check it and restarts again (unsaved text
comes back both times). The screen shows no note meanwhile. It refuses when the card would be left with
less than 32 MB free; `CONFIG_ESP200_DICT_UPLOAD` switches the upload off.
A conversion takes about 50 ms once what it needs has been read, and
0.1-0.6 s when it first needs words and rows from the card; the board keeps
3.2 MB of the dictionary in memory.

In the simulator:

The simulator looks for the dictionary at `~/.local/share/esp200/dict.bin`
and then at `build/dict.bin`; `--dict FILE` names another and `--no-dict`
uses none. Chosen conversions are kept in
`~/.local/share/esp200/learn.tsv`; `--learn FILE` names another file and
`--no-learn` keeps them only until the simulator exits. A `--screenshot` run
keeps none unless `--learn` is given.

`tools/mkdict.py --max-cost N` makes a smaller dictionary by leaving out
rare words (`--max-cost 7000` gives 16 MB).
