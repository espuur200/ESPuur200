#!/usr/bin/env python3
"""Time the calculator's functions on the board and check its digits.

    python3 tools/calc_bench.py                     # /dev/ttyACM0
    python3 tools/calc_bench.py -p $XDG_RUNTIME_DIR/esp200-console   # the bench

The firmware must be built with CONFIG_ESP200_CALC_BENCH (calc_bench.c in
port/components/e200port). The board is restarted and its [e200-calc]
lines read; each case is run through build/dec_oracle (the desktop build)
too, and the results must be the same digits. Prints a table of the time
of one run of each case on the board, and exits with 1 if any result
differs.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import re
import subprocess
import sys
import time

import board_port

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINE = re.compile(r"e200-calc: (\S+) (.+?) -> (\S+) (.*) us=(\d+)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-p", "--port", default="/dev/ttyACM0")
    ap.add_argument("--timeout", type=float, default=60)
    ap.add_argument("--oracle", default=os.path.join(ROOT, "build", "dec_oracle"))
    args = ap.parse_args()

    import serial

    s = serial.Serial(args.port, 115200, timeout=0.05)
    board_port.restart(s)
    buf, rows, end = b"", [], time.time() + args.timeout
    done = False
    while time.time() < end and not done:
        buf += s.read(4096)
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("utf-8", "replace").rstrip("\r")
            m = LINE.search(line)
            if m:
                rows.append(m.groups())
            elif "e200-calc: done" in line:
                done = True
    s.close()
    if not done:
        sys.exit("no 'done' from the board: is it built with CONFIG_ESP200_CALC_BENCH?")

    inp = "".join(f"{op} {argv}\n" for op, argv, *_ in rows)
    desk = subprocess.run([args.oracle], input=inp, capture_output=True, text=True,
                          check=True).stdout.splitlines()
    differ = 0
    print(f"{'case':40} {'us':>7}  result")
    for (op, argv, st, val, us), want in zip(rows, desk):
        got = f"{st} {val}".strip()
        mark = "" if got == want.strip() else f"   DIFFERS: desktop {want}"
        differ += bool(mark)
        print(f"{op + ' ' + argv:40} {int(us):7}  {got}{mark}")
    print(f"{len(rows)} cases, {differ} differ from the desktop")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
