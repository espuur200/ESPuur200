#!/usr/bin/env python3
"""Measure how long the editor takes to draw a page in each font.

    python3 tools/font_bench.py -p /dev/ttyUSB0 --file-sizes 20,24,32
    python3 tools/font_bench.py --sizes 16,16s,24 --keys 10 --passes 3

Needs firmware built with CONFIG_ESP200_LATENCY_TRACE (one [e200-lat] line
per key) and the editor open on a note of several pages, best of Japanese
text, which has the most glyphs to draw. For each size it sets Character
Size through the menus (View, Character Size: 16 to 8 dot are its first
five choices, then the fonts file's sizes above 16 from the smallest up,
which --file-sizes names), goes to the top of the note and presses PgDn
--keys times, then PgUp as many, each a redraw of the whole text, and
reads each key's time from its arrival to the end of the screen's flush.
"16s" is 16 dots in the smoothed face, switched for this run only by the
bench command 0x1D P g, so that Setup does not write the settings; it is
switched back afterwards. The first pass draws glyphs the caches have not
seen; the later ones show what they keep.

Only the cursor moves and Character Size changes (kept in the session):
nothing is typed or saved. The size goes back to 16 at the end.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import re
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_screenshot import Board, parse_script  # noqa: E402

BITMAP = (16, 14, 12, 10, 8)
LAT = re.compile(r"\[e200-lat\] (\S+): (\d+) us to the end of the flush; flush (\d+) us")


def keys(board, script, wait=0.4):
    board.send(parse_script(script), wait)
    for line in board.lines(wait):
        board.log(line)


def set_size(board, px, file_sizes):
    choices = list(BITMAP) + sorted(file_sizes)
    if px not in choices:
        raise SystemExit(f"{px} dot is not among Character Size's choices {choices}")
    n = choices.index(px) + 1
    keys(board, f"Alt+V z {n % 10} Enter", 1.0)


def page(board, key, timeout=10):
    """Press one key; (total, flush) in microseconds from its trace line."""
    board.send(parse_script(key), 0)
    end = time.time() + timeout
    while time.time() < end:
        for line in board.lines(0.2):
            m = LAT.search(line)
            if m:
                return int(m.group(2)), int(m.group(3))
            board.log(line)
    raise SystemExit(f"no [e200-lat] line after {key} (is CONFIG_ESP200_LATENCY_TRACE on?)")


def main():
    ap = argparse.ArgumentParser(description="Time a page's redraw in each font.")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--sizes", default="16,16s,20,24,32",
                    help="sizes to measure; 16s is the smoothed 16 (default %(default)s)")
    ap.add_argument("--file-sizes", default="20,24,28,32",
                    help="the sizes above 16 in the board's fonts file (default %(default)s)")
    ap.add_argument("--keys", type=int, default=8, help="PgDn presses a pass (default 8)")
    ap.add_argument("--passes", type=int, default=2, help="passes a size (default 2)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()
    file_sizes = [int(s) for s in args.file_sizes.split(",") if s]

    board = Board(args.port, args.verbose)
    results = []
    try:
        for spec in args.sizes.split(","):
            smooth = spec.endswith("s")
            px = int(spec.rstrip("s"))
            if smooth:
                board.s.write(b"\x1dPg")
            set_size(board, px, file_sizes)
            # The session is written 2 s after the size changes, which
            # holds the editor up for a moment: not part of a redraw.
            keys(board, "Ctrl+Home", 3.5)
            for p in range(args.passes):
                times = [page(board, "PgDn") for _ in range(args.keys)]
                times += [page(board, "PgUp") for _ in range(args.keys)]
                total = statistics.median(t for t, _ in times)
                draw = statistics.median(t - f for t, f in times)
                worst = max(t for t, _ in times)
                results.append((spec, p + 1, total, draw, worst))
                print(f"{spec:>4} pass {p + 1}: key to flush median {total / 1000:6.1f} ms, "
                      f"without the flush {draw / 1000:6.1f} ms, slowest {worst / 1000:6.1f} ms",
                      flush=True)
            if smooth:
                board.s.write(b"\x1dPg")
                time.sleep(0.3)
    finally:
        set_size(board, 16, file_sizes)


if __name__ == "__main__":
    main()
