#!/usr/bin/env python3
"""Convert BDF bitmap fonts into a C source file for the e200 core.

One output file holds one font size. It is made in one of two ways.

From one Unicode BDF file (Misaki):

  --unicode  ISO 10646-1 font holding both widths. A glyph whose advance
             (DWIDTH) is half the font box is half-width; one that fills the
             box is full-width.

From three BDF inputs in the older encodings (Shinonome, M+):

  --latin  ISO 8859-1 half-width font (U+0020..U+00FF)
  --kana   JIS X 0201 half-width font (only the katakana half is used,
           mapped to U+FF61..U+FF9F)
  --kanji  JIS X 0208 full-width font (mapped to Unicode through EUC-JP)

--height N makes the cells N rows high when the font box is higher (M+'s
10-dot font has 11 rows): see fit_height.

Glyphs are stored as fixed-size cells, row-major, most significant bit on
the left. Half-width glyphs are cell_w pixels wide and full-width glyphs are
2 * cell_w pixels wide. Code points are stored sorted so the core can use a
binary search.
"""

import argparse
import sys

# Code points that other systems use for the same JIS X 0208 character.
# Each alias reuses the glyph of the code point Python's EUC-JP codec yields.
ALIASES = {
    0xFF5E: 0x301C,  # FULLWIDTH TILDE      <- WAVE DASH
    0x2225: 0x2016,  # PARALLEL TO          <- DOUBLE VERTICAL LINE
    0xFF0D: 0x2212,  # FULLWIDTH HYPHEN     <- MINUS SIGN
    0x2014: 0x2015,  # EM DASH              <- HORIZONTAL BAR
    0xFFE0: 0x00A2,  # FULLWIDTH CENT SIGN  <- CENT SIGN
    0xFFE1: 0x00A3,  # FULLWIDTH POUND SIGN <- POUND SIGN
    0xFFE2: 0x00AC,  # FULLWIDTH NOT SIGN   <- NOT SIGN
}


def parse_bdf(path, widths=None):
    """Return (bbox, {encoding: [row_int, ...]}) with rows fitted to the font box.

    With widths (a dict to fill), each glyph is fitted to a box as wide as its
    own advance instead, and widths[encoding] records that advance."""
    with open(path, "rb") as f:
        lines = f.read().decode("latin-1").splitlines()

    fbb = None
    glyphs = {}
    i = 0
    n = len(lines)
    while i < n:
        parts = lines[i].split()
        if not parts:
            i += 1
            continue
        if parts[0] == "FONTBOUNDINGBOX":
            fbb = tuple(int(v) for v in parts[1:5])
        elif parts[0] == "STARTCHAR":
            if fbb is None:
                raise ValueError(f"{path}: STARTCHAR before FONTBOUNDINGBOX")
            enc = None
            bbx = None
            dwidth = None
            rows = []
            i += 1
            while i < n and lines[i].strip() != "ENDCHAR":
                p = lines[i].split()
                if p and p[0] == "ENCODING":
                    enc = int(p[1])
                elif p and p[0] == "DWIDTH":
                    dwidth = int(p[1])
                elif p and p[0] == "BBX":
                    bbx = tuple(int(v) for v in p[1:5])
                elif p and p[0] == "BITMAP":
                    i += 1
                    while i < n and lines[i].strip() != "ENDCHAR":
                        rows.append(lines[i].strip())
                        i += 1
                    break
                i += 1
            if enc is not None and enc >= 0 and bbx is not None:
                box = fbb
                if widths is not None:
                    if dwidth is None:
                        raise ValueError(f"{path}: glyph {enc} has no DWIDTH")
                    widths[enc] = dwidth
                    box = (dwidth,) + fbb[1:]
                glyphs[enc] = fit_to_cell(rows, bbx, box, path, enc)
        i += 1
    if fbb is None:
        raise ValueError(f"{path}: no FONTBOUNDINGBOX")
    return fbb, glyphs


def fit_to_cell(hex_rows, bbx, fbb, path, enc):
    """Place a glyph bitmap inside the font bounding box. Returns row integers."""
    fw, fh, fx, fy = fbb
    bw, bh, bx, by = bbx
    if len(hex_rows) != bh:
        raise ValueError(f"{path}: glyph {enc} has {len(hex_rows)} rows, BBX says {bh}")
    top = (fy + fh) - (by + bh)
    left = bx - fx
    if top < 0 or left < 0 or top + bh > fh or left + bw > fw:
        raise ValueError(f"{path}: glyph {enc} does not fit the font bounding box")
    cell = [0] * fh
    for r, hx in enumerate(hex_rows):
        bits = int(hx, 16) >> (len(hx) * 4 - bw) if bw else 0
        cell[top + r] = bits << (fw - bw - left)
    return cell


def fit_height(rows, height):
    """Shorten a glyph to height rows from the bottom, keeping its baseline.

    An empty last row is dropped. A glyph that uses it has a descender or
    runs the cell's whole height: it loses a row that repeats its neighbour
    among the last three, so that no stroke is lost, or else the last but one."""
    rows = list(rows)
    while len(rows) > height:
        n = len(rows)
        cut = n - 1
        if rows[cut]:
            cut = next((i for i in (n - 2, n - 3) if rows[i] == rows[i + 1]), n - 2)
        del rows[cut]
    return rows


def jis_to_unicode(jis):
    hi, lo = jis >> 8, jis & 0xFF
    try:
        s = bytes([hi | 0x80, lo | 0x80]).decode("euc_jp")
    except UnicodeDecodeError:
        return None
    return ord(s) if len(s) == 1 else None


def emit_table(out, name, cps, glyphs, width, height):
    stride = (width + 7) // 8
    pad = stride * 8 - width
    out.write(f"static const uint16_t {name}_cp[{len(cps)}] = {{\n")
    for i in range(0, len(cps), 12):
        out.write("    " + ", ".join(f"0x{c:04X}" for c in cps[i:i + 12]) + ",\n")
    out.write("};\n\n")
    out.write(f"static const uint8_t {name}_bits[{len(cps) * stride * height}] = {{\n")
    for c in cps:
        data = []
        for row in glyphs[c]:
            data.extend((row << pad).to_bytes(stride, "big"))
        out.write("    " + ",".join(f"0x{b:02X}" for b in data) + ",\n")
    out.write("};\n\n")


def load_unicode(path):
    """Return (cell_w, cell_h, half, full) from one ISO 10646-1 BDF file."""
    widths = {}
    bb, glyphs = parse_bdf(path, widths)
    if bb[0] % 2:
        sys.exit("error: the font box is not an even number of pixels wide")
    cell_w, cell_h = bb[0] // 2, bb[1]
    half, full = {}, {}
    for cp, rows in glyphs.items():
        if cp < 0x20 or cp > 0xFFFF:
            continue
        if widths[cp] == cell_w:
            half[cp] = rows
        elif widths[cp] == cell_w * 2:
            full[cp] = rows
        else:
            sys.exit(f"error: glyph U+{cp:04X} is {widths[cp]} pixels wide")
    for alias, source in ALIASES.items():
        if source in full and alias not in half and alias not in full:
            full[alias] = full[source]
    return cell_w, cell_h, half, full


def load_legacy(args):
    latin_bb, latin = parse_bdf(args.latin)
    kana_bb, kana = parse_bdf(args.kana)
    kanji_bb, kanji = parse_bdf(args.kanji)

    cell_w, cell_h = latin_bb[0], latin_bb[1]
    if kana_bb[:2] != (cell_w, cell_h):
        sys.exit("error: latin and kana fonts differ in cell size")
    if kanji_bb[:2] != (cell_w * 2, cell_h):
        sys.exit("error: kanji font is not exactly twice the half-width cell")

    half = {}
    for enc, rows in latin.items():
        if 0x20 <= enc <= 0x7E or 0xA0 <= enc <= 0xFF:
            half[enc] = rows
    for enc, rows in kana.items():
        if 0xA1 <= enc <= 0xDF:
            half[0xFF61 + (enc - 0xA1)] = rows

    by_unicode = {}
    for enc, rows in kanji.items():
        cp = jis_to_unicode(enc)
        if cp is not None and cp <= 0xFFFF:
            by_unicode[cp] = rows

    # Characters that exist in both sets keep their half-width form at the
    # shared code point. Their full-width form stays reachable by alias.
    full = {cp: rows for cp, rows in by_unicode.items() if cp not in half}
    for alias, source in ALIASES.items():
        if source in by_unicode and alias not in half and alias not in full:
            full[alias] = by_unicode[source]

    return cell_w, cell_h, half, full


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--unicode")
    ap.add_argument("--latin")
    ap.add_argument("--kana")
    ap.add_argument("--kanji")
    ap.add_argument("--height", type=int, help="rows of a cell, if fewer than the font box's")
    ap.add_argument("--name", required=True, help="C identifier of the font object")
    ap.add_argument("--output", required=True)
    args = ap.parse_args()

    if args.unicode:
        if args.latin or args.kana or args.kanji:
            ap.error("--unicode cannot be combined with --latin, --kana or --kanji")
        cell_w, cell_h, half, full = load_unicode(args.unicode)
    elif args.latin and args.kana and args.kanji:
        cell_w, cell_h, half, full = load_legacy(args)
    else:
        ap.error("give --unicode, or all of --latin, --kana and --kanji")

    if args.height:
        if not 3 <= args.height <= cell_h:
            ap.error(f"--height must be from 3 to the font box's {cell_h}")
        half = {cp: fit_height(rows, args.height) for cp, rows in half.items()}
        full = {cp: fit_height(rows, args.height) for cp, rows in full.items()}
        cell_h = args.height

    half_cps = sorted(half)
    full_cps = sorted(full)

    with open(args.output, "w", encoding="ascii", newline="\n") as out:
        out.write("/* Generated by tools/bdf2c.py from a font in third_party.\n")
        out.write(" * Do not edit. Change the tool or its inputs and rebuild. */\n\n")
        out.write('#include "e200/font.h"\n\n')
        emit_table(out, f"{args.name}_half", half_cps, half, cell_w, cell_h)
        emit_table(out, f"{args.name}_full", full_cps, full, cell_w * 2, cell_h)
        out.write(f"const e200_font {args.name} = {{\n")
        out.write(f"    .cell_w = {cell_w},\n    .cell_h = {cell_h},\n")
        out.write(f"    .n_half = {len(half_cps)},\n    .n_full = {len(full_cps)},\n")
        out.write(f"    .half_cp = {args.name}_half_cp,\n    .half_bits = {args.name}_half_bits,\n")
        out.write(f"    .full_cp = {args.name}_full_cp,\n    .full_bits = {args.name}_full_bits,\n")
        out.write("};\n")


if __name__ == "__main__":
    main()
