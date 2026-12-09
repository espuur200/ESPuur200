# miniz (inflate only)

The inflater (`tinfl`) of [miniz](https://github.com/richgel999/miniz)
3.1.2, which the core uses to unpack the smoothed fonts' glyphs
([ADR-0007](../../docs/dev/decisions/ADR-0007-Smoothed-Fonts.md)), on the
desktop and on the boards alike.

- **Source:** the tag 3.1.2,
  `https://github.com/richgel999/miniz/archive/refs/tags/3.1.2.tar.gz`
  (SHA-256 `98468f8924934b723276680f85238b6c78bf1f8b49b4459cc9b7214a20e2e9fb`).
- **Kept, unchanged:** `miniz_tinfl.c` and the headers it includes
  (`miniz.h`, `miniz_common.h`, `miniz_tdef.h`, `miniz_tinfl.h`,
  `miniz_zip.h`), and `LICENSE`.
- **Added:** `miniz_export.h`, which upstream's CMake generates; here it
  defines `MINIZ_EXPORT` as nothing.
- **Built by** `core/src/tinfl.c`, which includes `miniz_tinfl.c` with the
  compression, zip, zlib, stdio and malloc parts switched off, and its
  functions renamed with an `e200_` prefix. The ESP32-S3's ROM has an
  older `tinfl_decompress` at a fixed address, which ESP-IDF's linker
  script defines, so the core's copy must not take that name.

The licence is MIT (`LICENSE`).
