#!/usr/bin/env python3
"""Copy the conversion dictionary to the device's SD card over its USB console.

    python3 tools/device_dict.py                 # build/dict.bin
    python3 tools/device_dict.py other/dict.bin

The board (port/cores3, CONFIG_ESP200_DICT_UPLOAD; the protocol is in
port/components/e200port/dict_upload.c) saves it on the card as .esp200/dict.bin,
reads it back to check it, and restarts with it; an unsaved note on it is
lost then. It refuses when the card would be left with less than 32 MB
free. The 31 MB dictionary takes about 90 s.

Instead, the file can be copied onto the card with a card reader, as
.esp200/dict.bin at the top of the card.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_screenshot import Board, fnv1a  # noqa: E402

COMMAND = b"\x1dD"
PIECE = 1024
WINDOW = 2  # pieces sent but not answered; the board's ring holds 4 KB


class Lines:
    """Lines from the board, read without blocking."""

    def __init__(self, board):
        self.board = board
        self.pending = b""

    def poll(self, wait):
        s = self.board.s
        s.timeout = wait
        data = s.read(max(1, s.in_waiting))
        self.pending += data
        out = []
        while b"\n" in self.pending:
            line, self.pending = self.pending.split(b"\n", 1)
            out.append(line.decode("utf-8", "replace").rstrip("\r"))
        return out


def answer(line):
    if line.startswith("[e200-dict ") and line.endswith("]"):
        return line[len("[e200-dict "):-1]
    return None


def wait_for(lines, board, timeout, want):
    end = time.time() + timeout
    while time.time() < end:
        for line in lines.poll(0.2):
            a = answer(line)
            if a is None:
                board.log(line)
            elif a.startswith("error"):
                raise SystemExit(f"the board said: {a}")
            elif a == want:
                return
    raise SystemExit(f"no '{want}' from the board (is CONFIG_ESP200_DICT_UPLOAD on?)")


def main():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description="Copy the dictionary to the device's SD card.")
    ap.add_argument("file", nargs="?", default=os.path.join(here, "build", "dict.bin"),
                    help="dictionary file (default: build/dict.bin)")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    with open(args.file, "rb") as f:
        data = f.read()
    if data[:4] != b"E2DC":
        raise SystemExit(f"{args.file} is not a dictionary made by tools/mkdict.py")
    print(f"sending {args.file}: {len(data)} bytes")

    board = Board(args.port, args.verbose)
    board.s.reset_input_buffer()
    lines = Lines(board)
    board.s.write(COMMAND + b"%d %08x\n" % (len(data), fnv1a(data)))
    board.s.flush()
    # Finding the card's free space can mean reading its whole FAT.
    wait_for(lines, board, 60, "ready")

    pieces = (len(data) + PIECE - 1) // PIECE
    sent = acked = 0
    t0 = last_report = time.time()
    last_ack = t0
    while acked < pieces:
        while sent < pieces and sent - acked < WINDOW:
            board.s.write(data[sent * PIECE:(sent + 1) * PIECE])
            sent += 1
        for line in lines.poll(0.05):
            a = answer(line)
            if a is None:
                board.log(line)
            elif a.startswith("got "):
                acked = max(acked, int(a[4:]))
                last_ack = time.time()
            elif a.startswith("error"):
                raise SystemExit(f"the board said: {a}")
        now = time.time()
        if now - last_ack > 10:
            raise SystemExit(f"the board stopped answering after {acked} of {pieces} pieces")
        if now - last_report >= 5:
            rate = acked * PIECE / (now - t0) / 1024
            print(f"  {acked * 100 // pieces}% ({rate:.0f} KB/s)", flush=True)
            last_report = now
    t1 = time.time()
    print(f"sent in {t1 - t0:.0f} s ({len(data) / (t1 - t0) / 1024:.0f} KB/s); the board is checking it")
    wait_for(lines, board, 300, "ok")
    print(f"saved and checked on the board ({time.time() - t1:.0f} s to read it back)")
    for line in board.lines(20):
        board.log(line)
        if "[e200-dict] opened" in line:
            print("the board has started again and opened it:", line.split("] ", 1)[1])
            break
    else:
        print("the board did not report opening the dictionary after its restart", file=sys.stderr)


if __name__ == "__main__":
    main()
