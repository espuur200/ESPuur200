# M+ bitmap font, 10 dots

The 10-dot Japanese bitmap font of M+ BITMAP FONTS, version 2.2.4.
Copyright 2002-2005 COZ.

## Licence

From `LICENSE_E`:

> These fonts are free softwares.
> Unlimited permission is granted to use, copy, and distribute it, with
> or without modification, either commercially and noncommercially.
> THESE FONTS ARE PROVIDED "AS IS" WITHOUT WARRANTY.

## What is here

| File | Contents |
|---|---|
| `mplus_j10r.bdf` | 10×11 JIS X 0208: all its 6879 characters, kanji to level 2; unmodified |
| `mplus_j10r-iso.bdf` | 5×11 ISO 8859-1, with the wide `W` and `w` (below) |
| `mplus_j10r-jisx0201.bdf` | 5×11 JIS X 0201 (used for half-width katakana) |
| `LICENSE_E`, `LICENSE_J`, `README_E`, `README_J` | Upstream documents (English, and Japanese in EUC-JP), unmodified |

The archive keeps the two half-width files as one BDF file and patches; its
installer makes them. Here they were made the same way, from the archive's
`fonts_j` folder:

```sh
patch -o mplus_j10r-iso.bdf mplus_j10r-iso-W4 mplus_j10r-iso-W5.diff
patch -o mplus_j10r-jisx0201.bdf mplus_j10r-iso.bdf mplus_j10r-jisx0201.diff
```

`W5` is upstream's choice of a `W` and `w` five dots wide. In `W4`, its
default, they are four dots wide, and `w` reads as a Cyrillic `н`.

The archive's 12-dot, bold and proportional fonts are not included.

## Source

`xfonts-mplus_2.2.4.orig.tar.xz` from Debian's archive,
https://deb.debian.org/debian/pool/main/x/xfonts-mplus/ :

```
sha256  4c973ef85e3e17cb3894a6193b85256ca75aab94d01919175d308a76fa420b94
```

## Use in this project

`tools/bdf2c.py --height 10` converts the three files to a C source during
the build (the 10-dot font, 5 × 10 pixel cells). The generated file is not
checked in.

The fonts' box is 11 rows high. Only letters with descenders, and brackets
and ruled lines that run the whole height, use its last row, and no kanji
does; `--height 10` takes one row out of those glyphs, above the last, and
leaves the baseline where it is.
