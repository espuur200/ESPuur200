# Mozc open-source dictionary

The dictionary for Japanese input is built from the open-source dictionary
of [Mozc](https://github.com/google/mozc). The files are not checked in
here (they are about 95 MB). Download them with:

```sh
python3 tools/fetch_mozc.py
```

That fetches the files below from `src/data/dictionary_oss` of one fixed
Mozc commit and checks each against a known SHA-256 sum:

- `dictionary00.txt` to `dictionary09.txt` and `suffix.txt`: the words
  (reading, left id, right id, cost, word).
- `id.def`: the part of speech behind each id.
- `connection_single_column.txt`: the cost of each pair of ids.
- `LICENSE` and `DICTIONARY_README.txt` (Mozc's `README.txt` for the
  dictionary): the licences.

The build then turns them into `build/dict.bin` with `tools/mkdict.py`.
Without the files the project still builds, and Japanese input gives kana
only.

## Licences

Mozc is under the BSD 3-clause licence (`LICENSE`). Its dictionary is based
on IPAdic, which carries the notices of the Nara Institute of Science and
Technology and of ICOT, and on the Okinawa dictionary, which is in the
public domain; `DICTIONARY_README.txt` has the full texts.

`dict.bin` is a converted form of this data. Anyone who passes on a
`dict.bin`, or a device that holds one, must pass on those two files with
it.
