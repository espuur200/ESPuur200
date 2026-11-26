#!/usr/bin/env python3
"""Combined-load check on the device: Japanese input while completion,
an SSH session behind the editor and a Wi-Fi drop with the tailnet
joining again all run (step 13, "Before expanding apps").

    python3 tools/load_bench.py
    python3 tools/load_bench.py --json out.json --completions 3

Needs firmware built with CONFIG_ESP200_LATENCY_TRACE and the dictionary
on the card, like tools/ime_bench.py, whose sentences and measurements it
reuses. Unlike that tool it does not restart the board, so that a shell
opened by hand stays open. Before running it:

  1. open a scratch note in the editor (the sentences are typed into it);
  2. optionally, open the terminal (F10), connect, start something that
     keeps writing (for example `top -d 0.5`) and go back to the editor
     with Ctrl+F10;
  3. leave completion on (it is on after a start) and Japanese input off.

Phases, each one pass through the sentences unless said otherwise:

  base      completion off
  complete  completion on: --completions English lines, each followed
            by a pause long enough for a suggestion, then two sentences
            converted with a pause for the LLM conversion (real, paid
            requests; about --completions + 2 of them)
  netdrop   completion off; Wi-Fi off after the third sentence and on
            again after the fourth (0x1D 'P' 'n' / 'N'), typing all the way
            through, then a wait for the tailnet to connect again

A memory report (0x1D 'P' 'm') follows each phase; its minimum is the
lowest internal heap since the start. The limits below are checked at the
end and the run exits non-zero if one is missed.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import json
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_screenshot import AI_TOGGLE, Board, encode_key  # noqa: E402
from ime_bench import SENTENCES, Bench, stats  # noqa: E402

# Acceptance limits (milliseconds and bytes), against 13g/13h/13i figures:
# a key while composing 10-16 ms median; warm conversion 45-48 ms median,
# worst 74; internal heap 23.5 KB at worst with SSH (2026-11-25).
LIMITS = {
    "key_median_ms": 25,
    "key_p99_ms": 100,
    "key_max_ms": 250,
    "convert_warm_median_ms": 80,
    "convert_max_ms": 800,
    "heap_min_bytes": 16 * 1024,
    "heap_largest_bytes": 8 * 1024,
}

MEM = re.compile(r"bench: internal free (\d+) min (\d+) largest (\d+); psram free (\d+)")
TAILNET_UP = re.compile(r"tailnet: connected (\d+) ms after Wi-Fi")
WIFI_UP = re.compile(r"up in (\d+) ms on network")


class Load(Bench):
    def __init__(self, board):
        super().__init__(board)
        self.events = []
        self.mem = []

    def watch(self, text):
        """Note the lines of interest that arrive between keys."""
        for name, rx in (("wifi_up", WIFI_UP), ("tailnet_up", TAILNET_UP)):
            m = rx.search(text)
            if m:
                self.events.append({"t": time.time(), "what": name, "ms": int(m.group(1))})
        if "Wi-Fi off" in text or "Wi-Fi on again" in text or "ssh:" in text or "alloc" in text.lower():
            self.events.append({"t": time.time(), "what": "log", "text": text})

    def line(self, timeout):
        text = super().line(timeout)
        if text is not None:
            self.watch(text)
        return text

    def drain(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            text = self.line(min(0.2, max(0.01, end - time.time())))
            if text:
                self.board.log(text)

    def bench_cmd(self, letter):
        self.board.s.write(b"\x1dP" + letter.encode())
        self.board.s.flush()

    def memory(self, phase):
        self.bench_cmd("m")
        end = time.time() + 5
        while time.time() < end:
            text = self.line(0.5)
            if text is None:
                continue
            m = MEM.search(text)
            if m:
                rec = {"phase": phase, "free": int(m.group(1)), "min": int(m.group(2)),
                       "largest": int(m.group(3)), "psram_free": int(m.group(4))}
                self.mem.append(rec)
                print(f"  memory after {phase}: internal free {rec['free']} min {rec['min']}"
                      f" largest {rec['largest']}; psram free {rec['psram_free']}")
                return rec
            self.board.log(text)
        print("  no memory report (firmware without the 'm' bench command?)", file=sys.stderr)
        return None

    def sentence(self, phase, i, romaji, pause_after_convert=0.0):
        space, enter, esc = encode_key(None, 0, " "), encode_key("enter", 0), encode_key("esc", 0)
        for ch in romaji:
            self.press(encode_key(None, 0, ch), "type", phase, i)
        self.press(space, "convert", phase, i)
        if pause_after_convert:
            self.drain(pause_after_convert)
        self.press(space, "candidates", phase, i)
        self.press(esc, "back", phase, i)
        self.press(space, "again", phase, i)
        self.press(enter, "accept", phase, i)
        self.press(enter, "newline", phase, i)


def main():
    ap = argparse.ArgumentParser(description="Combined-load check on the device.")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--completions", type=int, default=3,
                    help="English lines waiting for a suggestion (paid requests; default %(default)s)")
    ap.add_argument("--json", help="write every measurement to this file")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    load = Load(Board(args.port, args.verbose))
    load.drain(0.5)
    kana, enter, esc = encode_key("kana", 0), encode_key("enter", 0), encode_key("esc", 0)

    def toggle_ai(case):
        """Completion on or off, through the editor's menus."""
        for k in AI_TOGGLE:
            load.press(encode_key(k, 0) if k == "menu" else encode_key(None, 0, k), "setup",
                       case, None)
    load.memory("start")

    # base: completion off, Japanese on.
    toggle_ai("base")
    load.press(kana, "setup", "base", None)
    for i, romaji in enumerate(SENTENCES):
        load.sentence("base", i, romaji)
    print("base done")
    load.memory("base")

    # complete: completion on.
    load.press(kana, "setup", "complete", None)  # English
    toggle_ai("complete")  # completion on
    before = load.completions
    for n in range(args.completions):
        for ch in "Thank you for the notes from":
            load.press(encode_key(None, 0, ch), "type_en", "complete", n)
        load.drain(5)
        load.press(esc, "dismiss", "complete", n)
        load.press(enter, "newline", "complete", n)
    load.press(kana, "setup", "complete", None)  # Japanese
    for i, romaji in enumerate(SENTENCES[2:4]):
        load.sentence("complete", i, romaji, pause_after_convert=3)
    load.drain(2)
    print(f"complete done ({load.completions - before} completion requests)")
    load.memory("complete")

    # netdrop: completion off, Wi-Fi off and on while typing.
    toggle_ai("netdrop")
    t_off = None
    for i, romaji in enumerate(SENTENCES):
        if i == 3:
            load.bench_cmd("n")
            t_off = time.time()
        if i == 4:
            load.bench_cmd("N")
            t_on = time.time()
        load.sentence("netdrop", i, romaji)
    end = time.time() + 40
    while time.time() < end and not any(e["what"] == "tailnet_up" and e["t"] > t_on for e in load.events):
        load.drain(0.5)
    up = [e for e in load.events if e["what"] in ("wifi_up", "tailnet_up") and e["t"] > t_on]
    for e in up:
        print(f"  {e['what']}: {e['ms']} ms (log), {e['t'] - t_on:.1f} s after Wi-Fi on")
    if not any(e["what"] == "tailnet_up" for e in up):
        print("  the tailnet did not report connected within 40 s of Wi-Fi on")
    print("netdrop done")
    load.memory("netdrop")
    load.press(kana, "setup", "end", None)  # leave Japanese input off

    recs = load.records
    failed = []

    def show(title, sel, warn=None):
        s = stats([r["latency_us"] / 1000 for r in sel])
        if s:
            print(f"  {title:30} n={s['n']:4}  median {s['median']:6.1f}  p90 {s['p90']:6.1f}"
                  f"  p99 {s['p99']:6.1f}  max {s['max']:6.1f} ms")
        return s

    for phase in ("base", "complete", "netdrop"):
        rp = [r for r in recs if r["pass"] == phase]
        print(f"{phase}:")
        k = show("key while composing", [r for r in rp if r["kind"] == "type"])
        show("English key", [r for r in rp if r["kind"] == "type_en"])
        c = show("Space (convert)", [r for r in rp if r["kind"] == "convert"])
        a = show("Space (again, warm)", [r for r in rp if r["kind"] == "again"])
        show("candidates", [r for r in rp if r["kind"] == "candidates"])
        show("all keys", rp)
        if k:
            if k["median"] > LIMITS["key_median_ms"]:
                failed.append(f"{phase}: key median {k['median']:.1f} ms")
            if k["p99"] > LIMITS["key_p99_ms"]:
                failed.append(f"{phase}: key p99 {k['p99']:.1f} ms")
        if a and a["median"] > LIMITS["convert_warm_median_ms"]:
            failed.append(f"{phase}: warm conversion median {a['median']:.1f} ms")
        if c and c["max"] > LIMITS["convert_max_ms"]:
            failed.append(f"{phase}: conversion worst {c['max']:.1f} ms")
    worst_key = max((r["latency_us"] / 1000 for r in recs if r["kind"] in ("type", "type_en")), default=0)
    if worst_key > LIMITS["key_max_ms"]:
        failed.append(f"key worst {worst_key:.1f} ms")
    if load.mem:
        low = min(m["min"] for m in load.mem)
        largest = min(m["largest"] for m in load.mem)
        print(f"internal heap: lowest {low} B since the start; smallest largest block {largest} B")
        if low < LIMITS["heap_min_bytes"]:
            failed.append(f"heap minimum {low} B")
        if largest < LIMITS["heap_largest_bytes"]:
            failed.append(f"largest block {largest} B")
    for e in load.events:
        if e["what"] == "log":
            print("  log:", e["text"])

    if args.json:
        with open(args.json, "w") as f:
            json.dump({"limits": LIMITS, "records": recs, "memory": load.mem, "events": load.events},
                      f, indent=1)
        print("written to", args.json)
    if failed:
        print("limits missed:", *failed, sep="\n  ")
        sys.exit(1)
    print("all limits met")


if __name__ == "__main__":
    main()
