# Noto Sans Mono CJK JP

The smoothed glyphs (16 dots and up) are rendered from Noto Sans Mono CJK
JP, Regular and Bold, of the [Noto CJK](https://github.com/notofonts/noto-cjk)
project. The fonts are not checked in here (about 33 MB). Download them
with:

```sh
python3 tools/fetch_fonts.py
```

That fetches `11_NotoSansMonoCJKjp.zip` from the noto-cjk release
`Sans2.004`, checks it and the two fonts in it against known SHA-256 sums,
and puts here:

- `NotoSansMonoCJKjp-Regular.otf` and `NotoSansMonoCJKjp-Bold.otf`;
- `LICENSE`: the SIL Open Font License 1.1, as the release ships it.

The desktop build then renders them with `tools/make_fonts.py` into
`build/fonts.bin`: each glyph in fixed cells, two bits a pixel, for the
sizes and weights given. It needs Pillow. Without the fonts or Pillow the
project still builds, with only the bitmap fonts.
`tools/device_fonts.py` copies a fonts file to a board's `fonts` partition.

## Licence

The fonts are © 2014-2021 Adobe (http://www.adobe.com/), as their name
tables say, under the SIL Open Font License, Version 1.1 (`LICENSE`, also
at https://openfontlicense.org); the noto-cjk repository's own licence
file adds the Reserved Font Name 'Source'. `build/fonts.bin` is a
Modified Version under that licence: it is distributed under the same
licence and is not named with a reserved name. Its notice carries the
fonts' copyright line, the Reserved Font Name and the licence's whole text
(this folder's `LICENSE`, each paragraph on one line, so that the device
can wrap it), so every copy of the file has them; `make_fonts.py --check`
prints the notice, and on the device Help's About (Notes, Calc, Filer)
leads to Fonts Licence, which shows it.
