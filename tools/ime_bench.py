#!/usr/bin/env python3
"""Measure Japanese input on the device: conversion time and the time from
a key to the end of its screen update, on a fixed set of sentences.

    python3 tools/ime_bench.py
    python3 tools/ime_bench.py --passes 3 --json out.json
    python3 tools/ime_bench.py --font 12      # the editor at 12 dots

Needs firmware built with CONFIG_ESP200_LATENCY_TRACE (one [e200-lat] line
per key) and the dictionary on the card (tools/device_dict.py). The board
is restarted first, so that the first pass starts with nothing cached;
an unsaved note on it is lost.

Completion is switched off first (the menus: Options, Text completion), so nothing is sent to the
network; the tool checks that no [e200-complete] line appears. For each
sentence it types the romaji one key at a time, waiting for each key's
screen update, then presses

    Space   convert                      ("convert")
    Space   the candidates of the first phrase ("candidates")
    Esc     back to the kana
    Space   convert the same kana again   ("again")
    Enter   accept it unchanged (nothing is learned), then Enter for a new line

Every pass types the same sentences; the first pass after the restart is
cold, the later ones show what the dictionary's small caches keep. The
note fills up as it goes, as it would while writing.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import json
import os
import re
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_port  # noqa: E402
from device_screenshot import AI_TOGGLE, Board, encode_key  # noqa: E402

# Hepburn romaji as the core's table takes it; "nn" for ん before a vowel.
SENTENCES = [
    "kyouhaiitenkidesune.",
    "nihongo",
    "ashitanokaigihajuujikarahajimarimasu.",
    "watashihanihongonobunshouwokaiteimasu.",
    "kishanokishagakishadekishashita.",
    "densyanonakadehonwoyomu.",
    "kinounoyoruhaamegafutteita.",
    "konshuunoshuumatsuhakazokutoryokouniikimasu.",
    "toukyouekimadearuitejuppunkakarimasu.",
    "shiryouwoyondekarahenjishimasu.",
    "henkan",
    "konopuroguramuhamemoriwosukunakutsukaimasu.",
]

# Character Size's choices, in its order (app_editor.c, size_px).
SIZES = (16, 14, 12, 10, 8)

LAT = re.compile(r"\[e200-lat\] (.*?): (\d+) us to the end of the flush; flush (\d+) us, (\d+) rows")
# The e-paper board's display task: one line per refresh with how long its
# keys took to reach the glass (port/crowpanel579/main/hal_display.c).
INK = re.compile(r"\[e200-ink\] (\d+) keys: (\d+) to (\d+) us key to ink; (\w+) refresh (\d+) us")
KKC = re.compile(r"\[e200-kkc\] (\w+) (\d+) bytes: (\d+) us, (\d+) words; blocks (\d+) read (\d+) "
                 r"cached, rows (\d+) read (\d+) cached, (\d+) bytes in (\d+) us, (\d+) failed")


class Bench:
    def __init__(self, board):
        self.board = board
        self.pending = b""
        self.completions = 0
        self.records = []
        self.ink = []  # (pass, newest key to ink, oldest key to ink, refresh) per refresh
        self.pass_no = 0

    def line(self, timeout):
        """The next line from the board, or None after timeout seconds."""
        end = time.time() + timeout
        s = self.board.s
        while b"\n" not in self.pending:
            left = end - time.time()
            if left <= 0:
                return None
            s.timeout = min(left, 0.2)
            self.pending += s.read(max(1, s.in_waiting))
        line, self.pending = self.pending.split(b"\n", 1)
        text = line.decode("utf-8", "replace").rstrip("\r")
        if "[e200-complete]" in text:
            self.completions += 1
        m = INK.search(text)
        if m:
            self.ink.append((self.pass_no, int(m.group(2)), int(m.group(3)), int(m.group(5))))
        return text

    def press(self, data, kind, pass_no, sentence):
        """Send one key and wait for its screen update. Returns the record."""
        self.board.s.write(data.encode())
        self.board.s.flush()
        kkc = []
        while True:
            text = self.line(10)
            if text is None:
                raise SystemExit(f"no screen update after {kind} (is CONFIG_ESP200_LATENCY_TRACE on?)")
            m = KKC.search(text)
            if m:
                kkc.append({"what": m.group(1), "bytes": int(m.group(2)), "us": int(m.group(3)),
                            "words": int(m.group(4)), "block_reads": int(m.group(5)),
                            "block_hits": int(m.group(6)), "row_reads": int(m.group(7)),
                            "row_hits": int(m.group(8)), "read_bytes": int(m.group(9)),
                            "read_us": int(m.group(10)), "failed": int(m.group(11))})
                continue
            m = LAT.search(text)
            if m:
                rec = {"pass": pass_no, "sentence": sentence, "kind": kind, "key": m.group(1),
                       "latency_us": int(m.group(2)), "flush_us": int(m.group(3)),
                       "rows": int(m.group(4)), "kkc": kkc}
                self.records.append(rec)
                return rec
            self.board.log(text)

    def restart(self):
        b = self.board
        board_port.restart(b.s)
        opened = None
        while True:
            text = self.line(20)
            if text is None:
                raise SystemExit("the board did not start the editor")
            if "[e200-dict] opened" in text:
                opened = text.split("] ", 1)[1]
            b.log(text)
            if "first flush" in text:
                break
        # Let start-up settle (Wi-Fi joins in the background).
        end = time.time() + 2
        while time.time() < end:
            text = self.line(0.2)
            if text:
                b.log(text)
        return opened


def stats(values):
    if not values:
        return None
    v = sorted(values)

    def pct(p):
        return v[min(len(v) - 1, int(round(p / 100 * (len(v) - 1))))]
    return {"n": len(v), "median": statistics.median(v), "p90": pct(90), "p99": pct(99),
            "max": v[-1]}


def ms(us):
    return f"{us / 1000:7.1f}"


def main():
    ap = argparse.ArgumentParser(description="Measure Japanese input on the device.")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--passes", type=int, default=2, help="times through the sentences (default 2)")
    ap.add_argument("--json", help="write every measurement to this file")
    ap.add_argument("--font", type=int, choices=SIZES,
                    help="the editor's font in dots, set through the menus (View, Character "
                         "Size) after the restart; the board's default otherwise")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    bench = Bench(Board(args.port, args.verbose))
    opened = bench.restart()
    if not opened:
        raise SystemExit("the board opened no dictionary (copy it with tools/device_dict.py)")
    print("dictionary", opened)
    def setup(key):
        """A key that is not measured, with time for the board to take it:
        sent as soon as the last screen update came, a menu key was seen to
        be lost after a restart, and a key just after Esc is read as Alt
        and that key."""
        bench.board.s.write(key.encode())
        bench.board.s.flush()
        end = time.time() + 0.6
        while time.time() < end:
            text = bench.line(0.1)
            if text:
                bench.board.log(text)

    # The font first: without an API key on the board Text completion is
    # greyed out and the menu stays open after the toggle below, until the
    # two Escs after it (the first closes the menu, the second the menu bar;
    # in the editor an Esc only dismisses a suggestion).
    if args.font:  # Menu, View, Character Size, the size's number, OK
        for k in ("menu", "v", "z", str(SIZES.index(args.font) + 1), "enter"):
            setup(encode_key(k, 0) if k in ("menu", "enter") else encode_key(None, 0, k))
    for k in AI_TOGGLE:  # completion off
        setup(encode_key(k, 0) if k == "menu" else encode_key(None, 0, k))
    setup(encode_key("esc", 0))
    setup(encode_key("esc", 0))
    setup(encode_key("kana", 0))  # Japanese input on
    space, enter, esc = encode_key(None, 0, " "), encode_key("enter", 0), encode_key("esc", 0)

    for p in range(1, args.passes + 1):
        bench.pass_no = p
        for i, romaji in enumerate(SENTENCES):
            for ch in romaji:
                bench.press(encode_key(None, 0, ch), "type", p, i)
            bench.press(space, "convert", p, i)
            bench.press(space, "candidates", p, i)
            bench.press(esc, "back", p, i)
            bench.press(space, "again", p, i)
            bench.press(enter, "accept", p, i)
            bench.press(enter, "newline", p, i)
        print(f"pass {p} done")

    if bench.completions:
        print(f"warning: {bench.completions} completion requests were made", file=sys.stderr)

    def show(title, recs, field):
        vals = [field(r) for r in recs]
        vals = [x for x in vals if x is not None]
        s = stats(vals)
        if s:
            print(f"  {title:34} n={s['n']:4}  median {ms(s['median'])}  p90 {ms(s['p90'])}"
                  f"  p99 {ms(s['p99'])}  max {ms(s['max'])} ms")

    def kkc_field(what, key):
        def f(r):
            k = [x for x in r["kkc"] if x["what"] == what]
            return k[0][key] if k else None
        return f

    recs = bench.records
    for p in range(1, args.passes + 1):
        rp = [r for r in recs if r["pass"] == p]
        print(f"pass {p}{' (cold)' if p == 1 else ''}:")
        show("key while composing, to display", [r for r in rp if r["kind"] == "type"],
             lambda r: r["latency_us"])
        for kind, what in (("convert", "convert"), ("candidates", "candidates"),
                           ("again", "convert")):
            sel = [r for r in rp if r["kind"] == kind]
            show(f"{kind}: conversion", sel, kkc_field(what, "us"))
            show(f"{kind}: dictionary reads", sel, kkc_field(what, "read_us"))
            show(f"{kind}: Space to display", sel, lambda r: r["latency_us"])
        show("Enter (accept), to display", [r for r in rp if r["kind"] == "accept"],
             lambda r: r["latency_us"])
        show("flush (all keys)", rp, lambda r: r["flush_us"])
        ink = [x for x in bench.ink if x[0] == p]
        if ink:  # e-paper: the keys' way to the glass, refresh by refresh
            for title, i in (("e-paper: newest key to the glass", 1),
                             ("e-paper: oldest key to the glass", 2), ("e-paper: refresh", 3)):
                s = stats([x[i] for x in ink])
                print(f"  {title:34} n={s['n']:4}  median {ms(s['median'])}  p90 {ms(s['p90'])}"
                      f"  p99 {ms(s['p99'])}  max {ms(s['max'])} ms")
        blocks = [x for r in rp for x in r["kkc"]]
        if blocks:
            br = sum(x["block_reads"] for x in blocks)
            bh = sum(x["block_hits"] for x in blocks)
            rr = sum(x["row_reads"] for x in blocks)
            rh = sum(x["row_hits"] for x in blocks)
            nb = sum(x["read_bytes"] for x in blocks)
            nus = sum(x["read_us"] for x in blocks)
            fails = sum(x["failed"] for x in blocks)
            print(f"  dictionary: {br} blocks read, {bh} cached; {rr} rows read, {rh} cached;"
                  f" {nb // 1024} KB in {nus / 1000:.0f} ms"
                  f" ({nb / max(nus, 1) * 1e6 / 1024:.0f} KB/s); {fails} failed reads")
    if args.json:
        with open(args.json, "w") as f:
            json.dump({"dictionary": opened, "sentences": SENTENCES, "records": recs}, f, indent=1)
        print("written to", args.json)


if __name__ == "__main__":
    main()
