#!/usr/bin/env python3
"""Make the smoothed fonts file (fonts.bin) for the e200 core.

The glyphs are rendered from an outline font (Noto Sans Mono CJK JP,
third_party/noto) into fixed cells, two bits a pixel, for each size and
weight asked for. The code points and their widths (one cell or two) are
Shinonome 16's, so that text takes the same cells in either font.

  make_fonts.py -o build/fonts.bin                   all sizes, the chosen weights
  make_fonts.py --sizes 16,20,24,28 -o FILE          the CrowPanel's (no 32)
  make_fonts.py --sizes 16,24 --weights regular,bold -o FILE   both weights
  make_fonts.py --text tests/data/font2/test.txt -o FILE   a test font
  make_fonts.py --check FILE                         read a file back
  make_fonts.py --preview FILE --size 24 OUT.png "text"   text drawn from it

The outline mode needs Pillow; --text and --check do not.

The file, all numbers little-endian (core/src/font.c reads it):

  header, 32 bytes
     0  magic "E2SF"
     4  u16 version (1)
     6  u16 number of faces
     8  u32 file size
    12  u32 CRC-32 of the bytes after the header
    16  u32 offset, u32 length of the notice (UTF-8: the fonts' copyright
        line, how the file was made, a blank line and the licence's text;
        a 0 byte follows it, not counted, so that the device can show it
        as it lies in flash)
    24  u32 offset of the face records
    28  u32 0
  face record, 40 bytes each
     0  u8 cell width (a half-width glyph; a full-width one is twice it),
        u8 cell height, u8 weight (0 regular, 1 bold), u8 bits a pixel (2)
     4  u8 coding (1: each glyph raw deflate), 3 bytes 0
     8  u32 half-width glyphs, u32 full-width glyphs
    16  u32 offset of the half-width code points, u32 of the full-width
        ones (u16 each, ascending)
    24  u32 offset of the index: n_half + n_full + 1 u32 offsets into the
        glyph data, the half-width glyphs first; a glyph runs to the next
    28  u32 offset, u32 length of the glyph data
    36  u32 0

Each glyph inflates to cell height rows of (cells * cell width * 2 + 7) / 8
bytes; each pixel is two bits, the leftmost in the high bits of a byte: 0
no ink, 3 full ink, as the framebuffer's shades W, L, D, K. Sections start
on 4-byte boundaries.
"""

import argparse
import hashlib
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
MAGIC = b"E2SF"
VERSION = 1
HEADER = struct.Struct("<4sHHIIIIII")
FACE = struct.Struct("<BBBBB3xIIIIIIII")
WEIGHTS = {"regular": 0, "bold": 1}
SIZES = (16, 20, 24, 28, 32)
# The weight each size is made in unless --weights names others: Bold at
# 16, where the owner found it the easier to read of the two at a glance,
# and Regular above it (ADR-0007, step E11e).
CHOSEN_BOLD = (16,)


def chosen_weight(size):
    return "bold" if size in CHOSEN_BOLD else "regular"
CODING_DEFLATE = 1

# The glyph's placement in its cell, as in the trial the owner judged
# (2026-12-09): the em at 15/16 of the cell's height, the baseline at 0.88
# of the em, so that the ideographic box and Latin descenders both fit.
EM = 15 / 16
BASELINE = 0.88

# Coverage to the four levels by the e-paper panel's reflectance of its
# shades (W 1, L .53, D .24, K .076, step E9): a pixel takes the shade
# nearest to the light that ink covering that much of it would reflect.
REFLECTANCE = (1.0, 0.53, 0.24, 0.076)


def level_of(coverage):
    y = 1.0 - coverage * (1.0 - REFLECTANCE[3])
    return min(range(4), key=lambda s: abs(REFLECTANCE[s] - y))


LEVELS = [level_of(v / 255) for v in range(256)]


def row_bytes(width):
    return (width * 2 + 7) // 8


def pack_rows(levels, width, height):
    """Levels (one a pixel, row-major) as 2-bit rows, leftmost high."""
    out = bytearray()
    pad = (-width) % 4
    for y in range(height):
        row = list(levels[y * width:(y + 1) * width]) + [0] * pad
        out.extend((a << 6) | (b << 4) | (c << 2) | d
                   for a, b, c, d in zip(row[0::4], row[1::4], row[2::4], row[3::4]))
    return bytes(out)


def unpack_rows(data, width, height):
    stride = row_bytes(width)
    levels = []
    for y in range(height):
        row = data[y * stride:(y + 1) * stride]
        px = []
        for b in row:
            px.extend(((b >> 6) & 3, (b >> 4) & 3, (b >> 2) & 3, b & 3))
        levels.extend(px[:width])
    return levels


def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def inflate(data):
    return zlib.decompress(data, -15)


# ---- Code points from Shinonome ---------------------------------------------

def shinonome_glyphs(bdf_dir):
    """(half, full): Shinonome 16's glyphs of each width, {code point: rows}
    with each row an int, leftmost pixel in the high bit."""
    sys.path.insert(0, HERE)
    import bdf2c

    args = argparse.Namespace(latin=os.path.join(bdf_dir, "shnm8x16a.bdf"),
                              kana=os.path.join(bdf_dir, "shnm8x16r.bdf"),
                              kanji=os.path.join(bdf_dir, "shnmk16.bdf"))
    _, _, half, full = bdf2c.load_legacy(args)
    return half, full


# ---- Rendering an outline font ----------------------------------------------

def otf_copyright(path):
    """The font's copyright line (name ID 0), read from its name table."""
    with open(path, "rb") as f:
        data = f.read()
    n = struct.unpack(">H", data[4:6])[0]
    for i in range(n):
        tag, _, off, _ = struct.unpack(">4sIII", data[12 + 16 * i:28 + 16 * i])
        if tag != b"name":
            continue
        _, count, strings = struct.unpack(">HHH", data[off:off + 6])
        for j in range(count):
            plat, enc, lang, nid, length, soff = struct.unpack(
                ">HHHHHH", data[off + 6 + 12 * j:off + 18 + 12 * j])
            if nid == 0 and plat == 3 and enc == 1 and lang == 0x409:
                s = data[off + strings + soff:off + strings + soff + length]
                return s.decode("utf-16-be")
    return ""


def from_bitmap(rows, src_w, width, size):
    """A Shinonome 16 glyph scaled to the cell, for a character the outline
    font lacks."""
    from PIL import Image

    im = Image.new("L", (src_w, 16), 0)
    for y, row in enumerate(rows):
        for x in range(src_w):
            if row >> (src_w - 1 - x) & 1:
                im.putpixel((x, y), 255)
    return im.resize((width, size), Image.LANCZOS) if (src_w, 16) != (width, size) else im


def render_face(job):
    """One face: (weight, size, font path, half, full) -> face dict, half and
    full being Shinonome 16's glyphs."""
    weight, size, path, half, full = job
    from PIL import Image, ImageDraw, ImageFont

    em = size * EM
    base = round(em * BASELINE)
    font = ImageFont.truetype(path, em)
    missing_mask = font.getmask(chr(0x10FFFD))
    missing = (missing_mask.size, bytes(missing_mask))
    cell_w = size // 2
    glyphs = {}
    filled, narrowed = [], []
    for cells, table in ((1, half), (2, full)):
        width = cells * cell_w
        for cp in sorted(table):
            ch = chr(cp)
            mask = font.getmask(ch)
            if cp != 0x20 and (mask.size, bytes(mask)) == missing:
                im = from_bitmap(table[cp], 8 * cells, width, size)
                filled.append(cp)
            elif font.getlength(ch) <= width + 0.01:
                adv = font.getlength(ch)
                im = Image.new("L", (width, size), 0)
                ImageDraw.Draw(im).text(((width - adv) / 2, base), ch, font=font,
                                        fill=255, anchor="ls")
            else:
                # Wider than its cells: Latin-1 letters and signs, which this
                # Japanese font draws wider than half the em while Shinonome
                # has them half-width. The ink is centred in the cells, and
                # narrowed only if it is wider than they are.
                wide = 2 * size
                big = Image.new("L", (wide, size), 0)
                ImageDraw.Draw(big).text((size / 2, base), ch, font=font, fill=255, anchor="ls")
                box = big.getbbox()
                im = Image.new("L", (width, size), 0)
                if box:
                    ink = big.crop((box[0], 0, box[2], size))
                    if ink.width > width:
                        ink = ink.resize((width, size), Image.BOX)
                        narrowed.append(cp)
                    im.paste(ink, ((width - ink.width) // 2, 0))
            levels = bytes(LEVELS[v] for v in im.tobytes())
            glyphs[cp] = (cells, pack_rows(levels, width, size))
    return {
        "weight": WEIGHTS[weight], "cell_w": cell_w, "cell_h": size,
        "half": {cp: g for cp, g in glyphs.items() if g[0] == 1},
        "full": {cp: g for cp, g in glyphs.items() if g[0] == 2},
        "filled": filled, "narrowed": narrowed, "name": "%s %d" % (weight, size),
    }


# ---- A test font from text --------------------------------------------------

TEXT_LEVELS = {".": 0, "+": 1, "*": 2, "#": 3}


def read_text_font(path):
    """Faces from a text file:

      face WEIGHT CELL_W CELL_H     starts a face (regular or bold)
      glyph U+XXXX                  then CELL_H rows of . + * # (levels 0-3),
                                    CELL_W of them for a half-width glyph,
                                    twice that for a full-width one
    Lines starting with # outside a glyph are comments."""
    faces, face = [], None
    with open(path, encoding="utf-8") as f:
        lines = [l.rstrip("\n") for l in f]
    i = 0
    while i < len(lines):
        parts = lines[i].split()
        i += 1
        if not parts or parts[0].startswith("#"):
            continue
        if parts[0] == "face":
            face = {"weight": WEIGHTS[parts[1]], "cell_w": int(parts[2]),
                    "cell_h": int(parts[3]), "half": {}, "full": {},
                    "filled": [], "narrowed": [], "name": " ".join(parts[1:])}
            faces.append(face)
        elif parts[0] == "glyph":
            if face is None:
                sys.exit("%s:%d: a glyph before any face" % (path, i))
            cp = int(parts[1][2:], 16)
            rows = lines[i:i + face["cell_h"]]
            i += face["cell_h"]
            width = len(rows[0]) if rows else 0
            if width not in (face["cell_w"], 2 * face["cell_w"]) or \
                    any(len(r) != width for r in rows) or len(rows) != face["cell_h"]:
                sys.exit("%s: U+%04X: rows must be %d or %d wide, %d of them"
                         % (path, cp, face["cell_w"], 2 * face["cell_w"], face["cell_h"]))
            try:
                levels = [TEXT_LEVELS[c] for r in rows for c in r]
            except KeyError as e:
                sys.exit("%s: U+%04X: %s is not one of . + * #" % (path, cp, e))
            cells = width // face["cell_w"]
            face["half" if cells == 1 else "full"][cp] = (cells, pack_rows(levels, width, face["cell_h"]))
        else:
            sys.exit("%s:%d: expected face or glyph" % (path, i))
    return faces


# ---- The file ---------------------------------------------------------------

def align(buf):
    buf.extend(b"\0" * ((-len(buf)) % 4))


def write_file(faces, notice):
    body = bytearray(b"\0" * HEADER.size)
    notice_b = notice.encode("utf-8")
    if b"\0" in notice_b or b"{" in notice_b:
        raise ValueError("a notice holds no 0 byte and no '{' (Help's cross-references)")
    notice_off = len(body)
    body.extend(notice_b + b"\0")
    align(body)
    faces_off = len(body)
    body.extend(b"\0" * (FACE.size * len(faces)))
    records = []
    for face in faces:
        half_cps, full_cps = sorted(face["half"]), sorted(face["full"])
        align(body)
        half_off = len(body)
        body.extend(struct.pack("<%dH" % len(half_cps), *half_cps))
        align(body)
        full_off = len(body)
        body.extend(struct.pack("<%dH" % len(full_cps), *full_cps))
        data = bytearray()
        index = []
        for cps, table in ((half_cps, face["half"]), (full_cps, face["full"])):
            for cp in cps:
                index.append(len(data))
                data.extend(deflate(table[cp][1]))
        index.append(len(data))
        align(body)
        index_off = len(body)
        body.extend(struct.pack("<%dI" % len(index), *index))
        align(body)
        data_off = len(body)
        body.extend(data)
        records.append(FACE.pack(face["cell_w"], face["cell_h"], face["weight"], 2,
                                 CODING_DEFLATE, len(half_cps), len(full_cps),
                                 half_off, full_off, index_off, data_off, len(data), 0))
    align(body)
    body[faces_off:faces_off + FACE.size * len(faces)] = b"".join(records)
    crc = zlib.crc32(bytes(body[HEADER.size:])) & 0xFFFFFFFF
    body[:HEADER.size] = HEADER.pack(MAGIC, VERSION, len(faces), len(body), crc,
                                     notice_off, len(notice_b), faces_off, 0)
    return bytes(body)


def read_file(data):
    """(notice, [face dicts with glyph levels]) after checking every part."""
    if len(data) < HEADER.size:
        raise ValueError("shorter than the header")
    magic, version, n_faces, size, crc, notice_off, notice_len, faces_off, _ = \
        HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION:
        raise ValueError("not a fonts file of version %d" % VERSION)
    if size != len(data):
        raise ValueError("file is %d bytes, header says %d" % (len(data), size))
    if zlib.crc32(data[HEADER.size:]) & 0xFFFFFFFF != crc:
        raise ValueError("CRC does not match")
    notice = data[notice_off:notice_off + notice_len].decode("utf-8")
    faces = []
    for i in range(n_faces):
        (cell_w, cell_h, weight, bpp, coding, n_half, n_full, half_off, full_off,
         index_off, data_off, data_len, _) = FACE.unpack_from(data, faces_off + FACE.size * i)
        if bpp != 2 or coding != CODING_DEFLATE:
            raise ValueError("face %d: %d bits, coding %d" % (i, bpp, coding))
        half = struct.unpack_from("<%dH" % n_half, data, half_off)
        full = struct.unpack_from("<%dH" % n_full, data, full_off)
        if list(half) != sorted(set(half)) or list(full) != sorted(set(full)):
            raise ValueError("face %d: code points not ascending" % i)
        index = struct.unpack_from("<%dI" % (n_half + n_full + 1), data, index_off)
        if index[0] != 0 or index[-1] != data_len or any(a > b for a, b in zip(index, index[1:])):
            raise ValueError("face %d: index out of order" % i)
        glyphs = {}
        for k, cp in enumerate(list(half) + list(full)):
            cells = 1 if k < n_half else 2
            raw = inflate(data[data_off + index[k]:data_off + index[k + 1]])
            if len(raw) != row_bytes(cells * cell_w) * cell_h:
                raise ValueError("face %d: U+%04X inflates to %d bytes" % (i, cp, len(raw)))
            glyphs[cp] = (cells, raw)
        faces.append({"cell_w": cell_w, "cell_h": cell_h, "weight": weight,
                      "glyphs": glyphs, "bytes": data_len + 4 * len(index) + 2 * (n_half + n_full)})
    return notice, faces


# ---- Commands ---------------------------------------------------------------

def licence_text(path):
    """The licence file's text with each paragraph on one line, for the
    device's Help to wrap to its window; a line with no lower-case letter
    (a heading, a rule of dashes) stays a line of its own. The words are
    as the file has them."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    paras = []
    for p in text.split("\n\n"):
        lines, run = [], []
        for l in (l.strip() for l in p.splitlines()):
            if not l:
                continue
            if any(c.islower() for c in l):
                run.append(l)
                continue
            if run:
                lines.append(" ".join(run))
                run = []
            lines.append(l)
        if run:
            lines.append(" ".join(run))
        if lines:
            paras.append("\n".join(lines))
    return "\n\n".join(paras) + "\n"


def make_outline(args):
    try:
        import PIL
        from PIL import features
    except ImportError:
        sys.exit("make_fonts.py: the outline fonts need Pillow (pip install pillow)")
    sizes = [int(s) for s in args.sizes.split(",")]
    for s in sizes:
        if s % 2 or not 8 <= s <= 64:
            sys.exit("a size must be even, 8 to 64: %d" % s)
    if args.weights == "chosen":
        pairs = [(chosen_weight(s), s) for s in sizes]
    else:
        pairs = [(w, s) for w in args.weights.split(",") for s in sizes]
    weights = list(dict.fromkeys(w for w, _ in pairs))
    for w in weights:
        if w not in WEIGHTS:
            sys.exit("a weight is regular, bold or chosen: %s" % w)
    paths = {w: os.path.join(args.fonts, "NotoSansMonoCJKjp-%s.otf" % w.capitalize())
             for w in weights}
    for p in paths.values():
        if not os.path.exists(p):
            sys.exit("%s is missing: python3 tools/fetch_fonts.py" % p)
    half, full = shinonome_glyphs(args.shinonome)
    jobs = [(w, s, paths[w], half, full) for w, s in pairs]
    if args.jobs == 1:
        faces = [render_face(j) for j in jobs]
    else:
        import multiprocessing
        with multiprocessing.Pool(args.jobs or None) as pool:
            faces = pool.map(render_face, jobs)
    sources = []
    for w in weights:
        h = hashlib.sha256(open(paths[w], "rb").read()).hexdigest()[:16]
        sources.append("%s (sha256 %s...)" % (os.path.basename(paths[w]), h))
    copyright_line = otf_copyright(paths[weights[0]])
    notice = (
        "Noto Sans Mono CJK JP, rendered into 2-bit cells. %s "
        "Licensed under the SIL Open Font License, Version 1.1 "
        "(https://openfontlicense.org), the noto-cjk project naming 'Source' a "
        "Reserved Font Name; this file is a Modified Version under it.\nMade by tools/make_fonts.py from %s with Pillow %s, "
        "FreeType %s; faces %s.\n\n%s"
        % (copyright_line, ", ".join(sources), PIL.__version__,
           features.version("freetype2"), ", ".join("%s %d" % p for p in pairs),
           licence_text(os.path.join(args.fonts, "LICENSE"))))
    return faces, notice


def report(faces, data):
    for f in faces:
        extra = ""
        if f["filled"]:
            extra += "; from Shinonome: " + " ".join("U+%04X" % c for c in f["filled"])
        if f["narrowed"]:
            extra += "; narrowed: " + "".join(chr(c) for c in f["narrowed"])
        print("  %-12s %2dx%-2d %4d half %5d full%s"
              % (f["name"], f["cell_w"], f["cell_h"], len(f["half"]), len(f["full"]), extra))
    print("  %d bytes (%.2f MB)" % (len(data), len(data) / 1e6))


def check(path):
    data = open(path, "rb").read()
    try:
        notice, faces = read_file(data)
    except (ValueError, struct.error, zlib.error) as e:
        sys.exit("%s: %s" % (path, e))
    head, _, licence = notice.partition("\n\n")
    print(head.rstrip())
    if licence:
        print("  and the licence's text, %d bytes" % len(licence.encode("utf-8")))
    for f in faces:
        n_half = sum(1 for g in f["glyphs"].values() if g[0] == 1)
        print("  %s %2dx%-2d %4d half %5d full, %.2f MB"
              % ("bold   " if f["weight"] else "regular", f["cell_w"], f["cell_h"], n_half,
                 len(f["glyphs"]) - n_half, f["bytes"] / 1e6))
    print("  %d bytes; every glyph inflates to its cells" % len(data))


def preview(path, size, weight, out, text, scale):
    from PIL import Image

    _, faces = read_file(open(path, "rb").read())
    face = next((f for f in faces if f["cell_h"] == size and f["weight"] == weight), None)
    if not face:
        sys.exit("%s has no %s face of %d dots" % (path, "bold" if weight else "regular", size))
    shades = (255, 193, 134, 0)
    lines = text.split("\\n")
    cols = max(sum(face["glyphs"].get(ord(c), (1,))[0] for c in l) for l in lines)
    im = Image.new("L", (cols * face["cell_w"], len(lines) * size), 255)
    for r, line in enumerate(lines):
        x = 0
        for c in line:
            cells, raw = face["glyphs"].get(ord(c), (1, None))
            w = cells * face["cell_w"]
            if raw:
                for i, lv in enumerate(unpack_rows(raw, w, size)):
                    if lv:
                        im.putpixel((x + i % w, r * size + i // w), shades[lv])
            x += w
    if scale > 1:
        im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
    im.save(out)
    print("wrote", out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\nThe file,")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", "--output", help="the fonts file to write")
    ap.add_argument("--sizes", default=",".join(map(str, SIZES)),
                    help="cell heights, comma-separated (default %(default)s)")
    ap.add_argument("--weights", default="chosen",
                    help="regular, bold or both for every size, or chosen: Bold at 16 and "
                         "Regular above (default %(default)s)")
    ap.add_argument("--fonts", default=os.path.join(ROOT, "third_party", "noto"),
                    help="folder with the outline fonts (tools/fetch_fonts.py)")
    ap.add_argument("--shinonome", default=os.path.join(ROOT, "third_party", "shinonome", "bdf"),
                    help="folder with Shinonome's BDF files, for the code points")
    ap.add_argument("--text", help="make a test font from this text file instead")
    ap.add_argument("-j", "--jobs", type=int, default=0, help="processes (default: one a CPU)")
    ap.add_argument("--check", metavar="FILE", help="read a fonts file back and describe it")
    ap.add_argument("--preview", metavar="FILE", help="draw text from a fonts file into a PNG")
    ap.add_argument("--size", type=int, default=16, help="with --preview: the face's size")
    ap.add_argument("--bold", action="store_true", help="with --preview: the bold face")
    ap.add_argument("--scale", type=int, default=2, help="with --preview: enlarge by this")
    ap.add_argument("rest", nargs="*", help="with --preview: OUT.png TEXT (\\n between lines)")
    args = ap.parse_args()

    if args.check:
        check(args.check)
        return
    if args.preview:
        if len(args.rest) != 2:
            ap.error("--preview FILE takes OUT.png and TEXT")
        preview(args.preview, args.size, 1 if args.bold else 0, args.rest[0], args.rest[1],
                args.scale)
        return
    if not args.output:
        ap.error("give -o FILE, --check FILE or --preview FILE")
    if args.text:
        faces = read_text_font(args.text)
        notice = "A test font from %s.\n" % os.path.basename(args.text)
    else:
        faces, notice = make_outline(args)
    data = write_file(faces, notice)
    read_file(data)  # what was written reads back
    tmp = args.output + ".part"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, args.output)
    print("make_fonts.py: wrote " + args.output)
    report(faces, data)


if __name__ == "__main__":
    main()
