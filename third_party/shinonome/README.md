# Shinonome fonts

Bitmap fonts from the Shinonome (東雲) font family, version 0.9.11, by the
Electronic Font Open Laboratory (/efont/).

## Licence

Public domain. The upstream licence text is in `LICENSE.upstream`. In
summary, it says that all font data, documents and scripts in the archive are
provided as public domain, that the authors listed in `AUTHORS.upstream`
declare they will not exercise their rights, that modification, conversion,
embedding and redistribution are all permitted, and that there is no warranty.

## What is here

Nine of the upstream BDF files, unmodified, in `bdf/`:

| Size | ISO 8859-1 | JIS X 0201 | JIS X 0208 |
|---|---|---|---|
| 12-dot | `shnm6x12a.bdf` | `shnm6x12r.bdf` | `shnmk12.bdf` |
| 14-dot | `shnm7x14a.bdf` | `shnm7x14r.bdf` | `shnmk14.bdf` |
| 16-dot | `shnm8x16a.bdf` | `shnm8x16r.bdf` | `shnmk16.bdf` |

The upstream `LICENSE`, `AUTHORS`, `README` and `THANKS` files are included
unmodified with an `.upstream` suffix. They are Japanese text in the
upstream's original encodings (EUC-JP and ISO-2022-JP).

The bold, italic, Mincho and 18-dot variants of the family are not included.

## Source

Taken from the Debian/Ubuntu source package `xfonts-shinonome`, file
`xfonts-shinonome_0.9.11.orig.tar.gz`:

```
sha256  b5527bbd77a4d8df66c938015c3c85f75da488cfd4d3d9366f6563b090b32895
```

Upstream project page: http://openlab.ring.gr.jp/efont/shinonome/

## Use in this project

`tools/bdf2c.py` converts these files to C sources during the build. The
generated files are not checked in.
