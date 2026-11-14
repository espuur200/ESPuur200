# Misaki font

The 8×8-dot Japanese bitmap font "Misaki" (美咲フォント), version 2021-05-05,
by Num Kadoma. Copyright (C) 2002-2021 Num Kadoma.

## Licence

From `misaki.txt`:

> These fonts are free softwares.
> Unlimited permission is granted to use, copy, and distribute it, with or
> without modification, either commercially and noncommercially.
> THESE FONTS ARE PROVIDED "AS IS" WITHOUT WARRANTY.

## What is here

| File | Contents |
|---|---|
| `misaki_gothic_2nd.bdf` | Misaki Gothic 2nd, ISO 10646-1, unmodified |
| `misaki.txt` | The font's manual and licence (Japanese, UTF-8), unmodified |
| `readme.txt` | The BDF archive's notes (Japanese, UTF-8), unmodified |

One file holds both widths: half-width glyphs advance 4 pixels and
full-width glyphs 8. Nearly every glyph stays inside 7×7 (3×7 for
half-width), so neighbouring characters and lines do not touch.

Misaki Gothic 2nd differs from Misaki Gothic in its half-width glyphs, which
use the full 7 rows, and its full-width kana, which use the full 7 columns.
Misaki Gothic and Misaki Mincho from the same archive are not included.

## Source

`misaki_bdf_2021-05-05.zip` from https://littlelimit.net/misaki.htm :

```
sha256  a275f173cf5935890f84d3e65d05b1bf73028e4d4bf41cb3de0ef3b5ebe8e217
```

## Use in this project

`tools/bdf2c.py --unicode` converts the file to a C source during the build
(the 8-dot font, 4 × 8 pixel cells). The generated file is not checked in.
