#!/usr/bin/env python3
"""Build the kana-kanji conversion dictionary from Mozc-format source files.

Input, all in one folder (see tools/fetch_mozc.py):

  dictionary*.txt               reading <TAB> left id <TAB> right id <TAB> cost <TAB> word
  suffix.txt                    the same columns (optional)
  id.def                        "id part-of-speech" per line
  connection_single_column.txt  the number of ids, then the cost of every
                                (right id of a word, left id of the next) pair

Output: one binary file, read by core/src/dict.c. All numbers are little
endian.

  header (48 bytes)
     0  "E2DC"
     4  u16 version (1)
     6  u16 number of ids
     8  u16 connection scale: a connection cost is a stored byte times this
    10  u16 id used for words that are not in the dictionary (a plain noun)
    12  u32 number of blocks
    16  u32 offset of the id flags, one byte per id
    20  u32 offset of the connection table: ids * ids bytes; row `left id`
        holds the cost of following each right id
    24  u32 offset of the index
    28  u32 length of the index
    32  u32 offset of the first block
    36  u32 size of the largest block
    40  u32 stamp (CRC-32 of everything after the header)
    44  u32 number of entries
  id flags
  connection table
  index: u32 offset of each block from the first, and one more for the end;
         then the first reading of each block as a length byte and the bytes
  blocks: records sorted by reading (as bytes), never split across blocks
     u8 bytes shared with the previous reading of the block (0 for the first)
     u8 bytes that follow
     the rest of the reading
     u8 number of entries, cheapest first
     entries:
       u16 left id, bit 12 set if a right id follows (it differs),
           bits 13-14 the word: 0 spelled out, 1 the reading itself,
           2 the reading in katakana
       u16 right id (only with bit 12)
       u16 cost
       u8 length and the bytes of the word (only when spelled out)
     A reading with more entries than fit one record continues in further
     records with an empty rest.
"""

import argparse
import glob
import os
import struct
import sys
import zlib

VERSION = 1
BLOCK_TARGET = 4096
RECORD_ENTRIES = 32
READING_MAX = 255
WORD_MAX = 255

FLAG_FUNCTION = 1  # attaches to the word before it
FLAG_PREFIX = 2    # attaches to the word after it
FLAG_SAHEN = 4     # a noun that takes "suru"
FLAG_SURU = 8      # a form of the verb "suru"
FLAG_NUMBER = 16

FUNCTION_POS = (
    "助詞,", "助動詞,", "動詞,非自立", "動詞,接尾", "形容詞,非自立", "形容詞,接尾",
    "名詞,接尾", "名詞,非自立", "記号,句点", "記号,読点", "記号,括弧閉",
)
PREFIX_POS = ("接頭詞,", "記号,括弧開")


def id_flags(pos):
    flags = 0
    if pos.startswith(FUNCTION_POS):
        flags |= FLAG_FUNCTION
    if pos.startswith(PREFIX_POS):
        flags |= FLAG_PREFIX
    if pos.startswith("名詞,サ変接続"):
        flags |= FLAG_SAHEN
    if pos.startswith("動詞,自立,*,*,サ変・スル"):
        flags |= FLAG_SURU
    if pos.startswith("名詞,数"):
        flags |= FLAG_NUMBER
    return flags


def to_katakana(text):
    return "".join(chr(ord(c) + 0x60) if 0x3041 <= ord(c) <= 0x3096 else c for c in text)


def read_ids(path):
    flags = {}
    noun = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            num, pos = line.split(None, 1)
            flags[int(num)] = id_flags(pos)
            if noun is None and pos == "名詞,一般,*,*,*,*,*":
                noun = int(num)
    count = max(flags) + 1
    if noun is None:
        sys.exit("id.def has no plain noun (名詞,一般,*,*,*,*,*)")
    return bytes(flags.get(i, 0) for i in range(count)), noun


def read_connection(path, ids):
    with open(path) as f:
        count = int(f.readline())
        values = [int(v) for v in f.read().split()]
    if count != ids or len(values) != ids * ids:
        sys.exit("connection file does not match id.def: %d ids, %d costs" % (count, len(values)))
    scale = max(1, -(-max(values) // 255))
    # The file is ordered by the right id of the earlier word, then the left
    # id of the later one. Stored the other way round, so that one row serves
    # every word that may precede a given word.
    table = bytearray(ids * ids)
    for rid in range(ids):
        row = values[rid * ids:(rid + 1) * ids]
        for lid, cost in enumerate(row):
            table[lid * ids + rid] = min(255, (max(cost, 0) + scale // 2) // scale)
    return bytes(table), scale


def read_entries(paths, ids, max_cost):
    readings = {}
    total = skipped = 0
    for path in paths:
        with open(path, encoding="utf-8") as f:
            for line in f:
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 5 or not parts[0]:
                    continue
                reading, word = parts[0], parts[4]
                lid, rid, cost = int(parts[1]), int(parts[2]), int(parts[3])
                key = reading.encode("utf-8")
                if (len(key) > READING_MAX or len(word.encode("utf-8")) > WORD_MAX or
                        lid >= ids or rid >= ids or lid >= 4096 or
                        (max_cost is not None and cost > max_cost)):
                    skipped += 1
                    continue
                cost = min(max(cost, 0), 65535)
                readings.setdefault(key, set()).add((cost, lid, rid, word))
                total += 1
    return readings, total, skipped


def encode_entry(reading, cost, lid, rid, word):
    if word == reading:
        kind = 1
    elif word == to_katakana(reading):
        kind = 2
    else:
        kind = 0
    head = lid | (0x1000 if rid != lid else 0) | (kind << 13)
    out = struct.pack("<H", head)
    if rid != lid:
        out += struct.pack("<H", rid)
    out += struct.pack("<H", cost)
    if kind == 0:
        data = word.encode("utf-8")
        out += bytes([len(data)]) + data
    return out


def build_blocks(readings, block_target):
    blocks = []      # (first reading, bytes)
    current = bytearray()
    first = None
    prev = b""
    entries = 0
    for key in sorted(readings):
        text = key.decode("utf-8")
        items = sorted(readings[key])
        entries += len(items)
        for at in range(0, len(items), RECORD_ENTRIES):
            part = items[at:at + RECORD_ENTRIES]
            body = b"".join(encode_entry(text, *item) for item in part)

            def record(previous):
                shared = 0
                limit = min(len(previous), len(key), 255)
                while shared < limit and previous[shared] == key[shared]:
                    shared += 1
                rest = key[shared:]
                return bytes([shared, len(rest)]) + rest + bytes([len(part)]) + body

            rec = record(prev if current else b"")
            if current and len(current) + len(rec) > block_target:
                blocks.append((first, bytes(current)))
                current = bytearray()
                rec = record(b"")
            if not current:
                first = key
            current += rec
            prev = key
    if current:
        blocks.append((first, bytes(current)))
    return blocks, entries


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--source", required=True, help="folder with the Mozc-format files")
    ap.add_argument("--output", required=True)
    ap.add_argument("--max-cost", type=int, default=None,
                    help="leave out words with a cost above this, for a smaller file")
    ap.add_argument("--block-size", type=int, default=BLOCK_TARGET,
                    help="bytes a block is filled to (default %d)" % BLOCK_TARGET)
    args = ap.parse_args()

    flags, noun = read_ids(os.path.join(args.source, "id.def"))
    ids = len(flags)
    table, scale = read_connection(os.path.join(args.source, "connection_single_column.txt"), ids)
    paths = sorted(glob.glob(os.path.join(args.source, "dictionary*.txt")))
    suffix = os.path.join(args.source, "suffix.txt")
    if os.path.exists(suffix):
        paths.append(suffix)
    if not paths:
        sys.exit("no dictionary*.txt in " + args.source)
    readings, total, skipped = read_entries(paths, ids, args.max_cost)
    blocks, entries = build_blocks(readings, args.block_size)

    offsets = [0]
    for _, data in blocks:
        offsets.append(offsets[-1] + len(data))
    index = struct.pack("<%dI" % len(offsets), *offsets)
    index += b"".join(bytes([len(key)]) + key for key, _ in blocks)

    header_len = 48
    flags_off = header_len
    conn_off = flags_off + len(flags)
    index_off = conn_off + len(table)
    blocks_off = index_off + len(index)
    body = flags + table + index + b"".join(data for _, data in blocks)
    header = b"E2DC" + struct.pack(
        "<HHHHIIIIIIIII", VERSION, ids, scale, noun, len(blocks), flags_off, conn_off,
        index_off, len(index), blocks_off, max((len(d) for _, d in blocks), default=0),
        zlib.crc32(body), entries)
    assert len(header) == header_len

    tmp = args.output + ".tmp"
    with open(tmp, "wb") as f:
        f.write(header)
        f.write(body)
    os.replace(tmp, args.output)
    print("%s: %d entries (%d read, %d left out), %d readings, %d blocks, %.1f MB" % (
        args.output, entries, total, skipped, len(readings), len(blocks),
        (header_len + len(body)) / 1e6))


if __name__ == "__main__":
    main()
