# Naga10 font

The 10-dot Japanese bitmap font "Naga10" (ナガ10), version 1.1 (1999-05-30),
by NAGAO Sadakazu. Copyright 1998, 1999 (c) NAGAO, Sadakazu. All rights
reserved.

**ESPuur200 uses Naga10 (ナガ10を使用しました).**

## Licence

This font is free software under its own terms, which are **not** the MIT
terms of the rest of this project. They are set out in sections 6 and 7 of
`knj10-1.1/README` (Japanese, EUC-JP), which is the authority. In summary:

- No warranty; the author accepts no responsibility for problems.
- Use of the font data in non-commercial software and distributions is
  unrestricted.
- Commercial use is permitted, but the author asks to be consulted first.
- The archive may be redistributed freely as long as its file set is not
  changed. Distributing the font files on their own is not allowed.
- The font may be distributed converted to another format if the original
  README is included, the same conditions of use and distribution apply to
  the new package, and its recipients are told so.

What follows for this project:

- `knj10-1.1/` is the complete upstream archive, unmodified. Do not remove or
  change files in it.
- A firmware image or other binary built from this project contains the font
  in a converted form. Anyone distributing such a binary must include
  `knj10-1.1/README` and pass these conditions on, and must consult the
  author before commercial use.

## What is here

`knj10-1.1/`, exactly as unpacked from the upstream archive:

| File | Contents |
|---|---|
| `README`, `INSTALL` | Upstream documents (Japanese, EUC-JP) |
| `5x10a.bdf` | 5×10 ISO 8859-1 (used) |
| `5x10rk.bdf` | 5×10 JIS X 0201 (used for half-width katakana) |
| `knj10.bdf` | 10×10 JIS X 0208 (used) |
| `5x10B.bdf`, `knj10B.bdf` | Bold variants (not used) |
| `maru10.bdf.diff`, `min10.bdf.diff` | Kana variants as patches (not used) |

Most glyphs stay inside 9×9, so neighbouring characters and lines do not
touch.

## Source

`knj10-1.1.tar.gz`, from the Internet Archive's 2017-02-25 copy of the
author's page at `http://hp.vector.co.jp/authors/VA013391/fonts/`:

```
sha256  6b656887d22533ac8c6356cc3fba4411e8ff42e2dbb508bb16c09f7e091e0da5
```

## Use in this project

`tools/bdf2c.py` converts the three files marked "used" to a C source during
the build (the 10-dot font, 5 × 10 pixel cells). The generated file is not
checked in.
