# Japanese input internals

Written for people working on ESPuur200's code or hardware.

Typed romaji becomes kana; Space converts the kana into phrases of kanji
and kana; the user steps through candidates for each phrase and can change
where a phrase ends. Everything runs on the device, with no network.

```
ime.c      keys, the text being composed, what to hand to the document
romaji.c   romaji to kana
kkc.c      conversion: phrases, candidates, learning
dict.c     the dictionary file
llmconv.c  conversion by the language model: the request, reading the answer
```

## Input method

`e200_ime_key` takes a key event and says whether it used it; text that is
settled is handed back for the caller to insert. It has three states: idle,
composing (kana) and converting (phrases). It does no drawing and needs no
hardware layer; the app asks it for the text being composed, the range in
focus and the candidate list.

- The text being composed is not part of the document. As with ghost text,
  the app inserts it into the buffer for the length of a draw (underlined,
  the phrase in focus inverse, the cursor after it) and takes it out again.
  Accepting it is one insert and one undo step.
- The candidate list is one row below the cursor line (above it on the last
  row), as many candidates as fit, nine at most. Because the row depends on
  the screen width, the app, not the input method, maps the digits and
  PgUp/PgDn to candidates.
- While idle, only lower-case letters and the signs that have a Japanese
  form start a composition. Space, digits, capitals and other signs go to
  the document as typed, so Markdown can be written with the mode on,
  except for `-`, `[`, `]`, `.`, `,`, `/`, `~`, `!` and `?`.
- While composing or converting, keys the input method does not use are
  swallowed. Ctrl and Alt chords, and closing the window, accept the text
  first and are then handled as usual.
- The same input method serves the note, the new-note field and the quick
  switcher. Questions (Y/N) and the file browser's own keys bypass it.
- No completion is requested while a composition is open.

## Dictionary

The data is the open-source dictionary of Mozc: 1.29 million entries
(reading, word, cost, and a left and a right part-of-speech id), and a
table with the cost of each pair of ids (2,672 × 2,672). Its licences (BSD
3-clause, with the IPAdic notices) allow use and redistribution with the
notices attached. The sources are downloaded by `tools/fetch_mozc.py` from
a fixed commit and checked by SHA-256; they are not in the repository.

`tools/mkdict.py` turns them into one file, 31 MB, laid out so that it can
stay on an SD card or in flash and be read a little at a time:

- Entries are sorted by reading and packed into blocks of about 4 KB.
  Readings are stored as the difference from the one before; a word that is
  its own reading, or the reading in katakana, is stored as a flag. An
  index of each block's first reading is loaded into memory (140 KB).
- The cost table is one byte per pair (the cost divided by 60), stored so
  that one row holds the cost of following every possible earlier word.
  Rows are read as needed.
- One flag byte per id says how a word joins its neighbours: particles,
  endings and closing signs attach to the word before, prefixes to the word
  after, a "suru" verb to its noun, a number to a number.

A lookup finds every word whose reading begins at one place in the kana:
for each longer beginning it searches the index, reads one block and stops
once no reading continues that way.

Blocks and rows that have been read are kept in memory, the least recently
used dropped first; the target says how many of each
(`e200_hal_dict_cache`), and the memory is taken in one allocation when the
dictionary is opened, so that on the ESP32-S3 all of it goes to PSRAM. The
simulator and the CoreS3-SE keep 384 blocks and 640 rows (3.2 MB);
`e200_dict_open` alone keeps 8 and 48. One conversion of a sentence reads
around 100 rows and 30 blocks, and later sentences share many of them, so
on an SD card the cache is what makes conversion fast (see the CoreS3-SE
measurements below). The file is read without a stream buffer, as every
read is a seek and a whole block or row.

The file stays open. When a read fails, as it does after an SD card is
taken out and put back (FatFs mounts the volume afresh and the old handle
is dead), the file is opened again by its path and used if its header is
byte for byte the same; the caches stay valid. While it cannot be opened,
lookups find nothing and joins cost nothing, so conversion gives kana, and
it is tried again at most about once a second, since looking for a missing
card can itself take seconds. A different dictionary put at the path is
never mixed in: the ids and the index in memory are the old one's, so it
is used from the next start.

## Conversion

- All words that fit anywhere in the reading are collected (at most 48 per
  reading and place, 6,000 in all), plus stand-ins so that any text can be
  converted: each character by itself at a high cost, and a run of letters
  and digits as one word.
- The cheapest sequence is found by working backwards from the end, adding
  each word's cost and the cost of each join. This is the usual
  lowest-cost-path method.
- The sequence is cut into phrases with the id flags above.
- The candidates for a phrase are: what shows now; earlier choices for that
  reading; each word that can begin the phrase followed by the cheapest way
  to finish it, ordered by cost with the neighbouring phrases taken into
  account; every dictionary word with exactly that reading; hiragana;
  katakana. At most 100.
- Changing a phrase's length converts again from that phrase on, with no
  word allowed across the new boundary. Earlier phrases keep their text.

On a PC a sentence converts in about 1 ms. The converter takes about
250 KB when created and nothing afterwards.

## Learning

When a conversion is accepted, each phrase whose candidate or length the
user chose is remembered: the phrase as a whole, and the words in it apart
from particles, endings and single kana. Phrases accepted as they came
teach nothing.

- A remembered entry takes part in later conversions as a word with 2,500
  taken off its cost, so the choice carries over to other sentences. Only
  the newest entry for a reading gets this.
- A phrase whose reading matches a remembered entry exactly shows that
  entry first, whatever the costs say.
- Kana accepted as katakana with F7 is remembered the same way.
- At most 1,000 entries are kept, oldest dropped first. They are saved as
  text (`reading`, `word`, ids, cost per line) when a note is saved and
  when the app closes, the way notes are saved (see Text buffer). The file
  records which dictionary its ids belong to; with another dictionary the
  entries are kept and their ids replaced by a plain noun's.

## Conversion by the language model

The device's conversion shows at once. When completion is set up, switched
on and the network is up, the same conversion is also sent to the
completion model, and its version of the whole sentence is offered next to
the device's own. It does not replace what is showing by itself: text that
changed under the user's eyes a second after Space could be accepted by an
Enter meant for the other.

- The request is made once, in the tick after Space starts a conversion in
  the note, through the completion client, so it shares the worker thread
  and the kept connection. It carries the kana and the last 1,000 bytes of
  the note before the cursor, which lets the model choose between words
  that sound alike. 400 tokens at most, reasoning effort as for completion.
  It is not made for the name fields, while completion is off,
  offline, or in the 30 seconds after a failure; a conversion that could
  not be asked about when it started is not asked about later.
- Candidate keys and phrase resizing send nothing more. Going back to the
  kana and converting the same kana again reuses the answer. A request
  whose kana changes, or whose text is settled or dropped, is cancelled.
- The model answers with one phrase per line, `written|reading`, taught by
  a system prompt and four worked examples. The answer is used only if the
  readings, joined, give back exactly the kana that was typed (katakana and
  full-width forms compared as hiragana and ASCII), so an offer always has
  the user's sounds. More than 24 phrases join the last one.
- The offer is drawn on the candidates' row, after `Tab`, while the list is
  closed and the offer differs from what is showing. Tab replaces the
  phrases with the model's (`e200_kkc_use_sentence`). Each phrase is then
  matched to words of the conversion's lattice where its text can be
  spelled with them, so it keeps its candidates (its own text first) and
  its part-of-speech ids, and can be resized as usual.
- A phrase that differs from what the converter had for the same stretch
  counts as chosen, so accepting it teaches the converter: the next offline
  conversion of that reading writes it the model's way.

Measured on the simulator with `openai/gpt-6-luna`: an answer arrives
1 to 1.5 seconds after Space. Of seven test sentences, six came back in
form and read well (including 貴社の記者が汽車で帰社した); one carried
stray characters in a reading and was rightly not offered.

## Known limits

- Quality is that of the dictionary and costs alone. Mozc's own rewriting
  steps (numbers, dates, symbols, emoticons) and its phrase-boundary rules
  are not reproduced; the boundary rules here are a short list.
- A changed phrase length is remembered only as a word. The same sentence
  may be cut the old way next time.
- Candidates vary the first word of a phrase and take the cheapest ending
  for it; they are not every possible combination.
- A composition holds 64 kana. The cursor cannot move inside the kana;
  Backspace deletes from the end.
- No half-width katakana and no full-width letters. No conversion of
  English words or of text already in the note (reconversion).
- Japanese line-breaking rules are still not applied by the editor.
- Lookup and cost-table reads have not been measured on an SD card. A
  30-kana sentence needs a few hundred block and row reads when nothing is
  cached.
- The Kana key mapping for a Japanese keyboard in the simulator is
  untested; Ctrl+Space is the tested switch.
- The model's sentence is offered whole. Its text for one phrase is not
  added to that phrase's candidate list when the two cut the sentence
  differently, and an answer with a wrong reading is dropped, not repaired.
- The model and its settings are those of completion; conversion cannot be
  switched off on its own.

## On the device

With the CPU at 240 MHz and `-O2` (from 160 MHz and `-Og`, which took
19-34 ms), a key takes 12 ms from arrival to the end of the flush on a short
note, rising about 3 ms per 500 characters in the note (38 ms at 3,000);
almost all of it is drawing the screen, not the flush.

The dictionary (13g) is the full 31 MB file on the SD card, at
`/sdcard/.esp200/dict.bin`; the vault does not list names that start with a
dot. A card reader can put it there, or `tools/device_dict.py` sends it over
the console (`dict_upload.c`, `CONFIG_ESP200_DICT_UPLOAD`): after 0x1D `D`
and a header line with the length and FNV-1a checksum, the board saves the
session and restarts, and before the radios start it asks for the same line
again (`port_keys_take_dict`; after 10 s without it the start goes on as
usual). With Wi-Fi, the tailnet and a BLE keyboard connected the CoreS3-SE's
largest free block of internal memory was 15.5 KB, less than the 16 KB
buffer, and an upload that did get its buffer lost bytes on the console at
37%. Then the file comes in
1 KB pieces, each answered by the board, with at most two unanswered,
because the USB Serial/JTAG driver drops what arrives while its receive ring
(4 KB) is full. The board writes it through `safefile.c`, refuses if the
card would keep less than 32 MB free, reads the file back against the
checksum and restarts: the editor still holds the previous dictionary open,
and its clusters are free once it has been replaced. The 31 MB took 68 s
(440 KB/s) and 20 s to read back. Without a card when the editor starts
there is no dictionary until it starts again (F8).

FatFs fast seek is on (`CONFIG_FATFS_USE_FASTSEEK`): a file opened for
reading gets a map of its clusters (64 words, enough for about 30
fragments), so a seek does not follow the cluster chain through the FAT.
The bench card (512 MB) does not take the 40 MHz high-speed mode and runs
at 20 MHz.

Measured with `tools/ime_bench.py` (firmware with
`CONFIG_ESP200_LATENCY_TRACE`, Wi-Fi joined, completion off): twelve
sentences of 4 to 26 kana typed key by key, each converted (Space), its
first phrase's candidates listed (Space), converted again after Esc, and
accepted, three passes after a restart. The core logs each conversion and
candidate list with the dictionary's reads (`E200_KKC_TRACE`), and the
port the time from reading a key's bytes to the end of its flush.

| Space to the end of the flush | median | p90 | worst |
|---|---|---|---|
| Conversion, first pass after a restart (cold) | 232 ms | 464 ms | 548 ms |
| Conversion, later passes and the same kana again (warm) | 45-48 ms | 64-67 ms | 72 ms |
| Candidate list | 19-23 ms | 22-24 ms | 29 ms |
| A key while composing (not converting) | 10-14 ms | 14-15 ms | 40 ms |

A warm conversion takes 30 ms of CPU (median; 54 ms worst) and reads
nothing. A cold one is mostly reading: 175 ms median of its 216 ms, with
the slowest the first sentence after the restart (107 rows and 24 blocks,
0.54-0.6 s). The first pass read 362 rows and 256 blocks, 1.96 MB at
about 800 KB/s, a few KB at a time, each a seek and an SD command. With
the old cache (8 blocks, 48 rows) conversions took 0.8-1.3 s in every pass,
as the cache was too small to keep anything between them (3,190 rows read
per pass); with the cache and no fast seek, 274 ms median cold and 590
KB/s. The dictionary opens in 134 ms (the index and the id flags).

The LCD and the card share SPI2 but are driven from the editor's one task,
one transaction at a time, so they only meet when a conversion's first
read waits for the tail of the previous flush (at most one 12.8 KB strip,
about 2.6 ms). A key's flush takes 0.6 ms median and 27 ms worst (a full
redraw), so sharing the bus does not slow typing or conversion noticeably.

Memory with the dictionary open, after the first flush: internal heap free
152,667 B (minimum 120,636, largest block 79,872), PSRAM 4,350,092 of
8,388,608 B free (the cache 3.2 MB of it), main-task stack margin 7,840 of
16,384 B. Image 1.9 MB of 4 MB.
