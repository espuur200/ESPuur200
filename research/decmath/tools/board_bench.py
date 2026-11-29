#!/usr/bin/env python3
"""Run the benchmark and the memory checks on the ESP32-S3 firmware
(platforms/esp32s3), one backend at a time with a reset in between, so that
each backend's stack and heap high-water marks are its own.

    python3 research/decmath/tools/board_bench.py --port /dev/ttyACM0 [--backends e200 decnumber ...]
    [--fast 1000 --slow 200]

Writes results/esp32s3/bench.csv, memory.json and the raw log. Needs the
firmware flashed (idf.py -C research/decmath/platforms/esp32s3 -p PORT flash)
and pyserial (ESP-IDF's Python has it).
"""
import argparse
import json
import os
import time

import serial

sys_path = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))), "tools")
import sys  # noqa: E402
sys.path.insert(0, sys_path)
import board_port  # noqa: E402  (the repo's tools/board_port.py)

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "results", "esp32s3")
BACKENDS = ["e200", "double", "decnumber", "intel64", "intel128", "mpdec", "mapm"]


def reset(s):
    """Restart the chip: through the XIAO on the PPK2 bench's bridge, or the
    USB Serial/JTAG's RTS line."""
    if board_port.is_bridge(s.port):
        # raw: no wake bytes before each frame (they would land in the lines)
        board_port.sketch_command("raw 1")
        board_port.sketch_command("run")
        return
    s.dtr = False
    s.rts = True
    time.sleep(0.1)
    s.rts = False
    time.sleep(0.05)


def lines_until(s, done, timeout, log):
    end = time.time() + timeout
    buf = b""
    got = []
    while time.time() < end:
        c = s.readline()
        if not c:
            continue
        buf += c
        if not buf.endswith(b"\n"):
            continue
        line = buf.decode("latin-1").rstrip("\r\n")
        buf = b""
        log.write(line + "\n")
        got.append(line)
        if done(line):
            return got
    raise TimeoutError(f"timed out; last lines {got[-3:]}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--backends", nargs="*", default=BACKENDS)
    ap.add_argument("--fast", type=int, default=1000)
    ap.add_argument("--slow", type=int, default=200)
    args = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    log = open(os.path.join(OUT, "board_log.txt"), "a")
    csv_rows, header, mem = [], None, {}
    for b in args.backends:
        s = serial.Serial(args.port, 460800, timeout=0.5)
        reset(s)
        lines_until(s, lambda x: x.startswith("#READY"), 30, log)
        s.write(b"#MEM\n")
        before = [x for x in lines_until(s, lambda x: x.startswith("#MEM "), 30, log) if x.startswith("#MEM ")][-1]
        if b == args.backends[0]:
            s.write(b"#SIZES\n")
            mem["sizes"] = [x for x in lines_until(s, lambda x: x == "#SIZE END", 60, log) if x.startswith("#SIZE ")]
        s.write(b"#MEMSTART\n")
        lines_until(s, lambda x: x == "#OK", 30, log)
        t0 = time.time()
        s.write(f"#BENCH {b} - {args.fast} {args.slow}\n".encode())
        got = lines_until(s, lambda x: x.startswith("#END"), 3600, log)
        dt = time.time() - t0
        s.write(b"#MEMSTOP\n")
        local = [x for x in lines_until(s, lambda x: x.startswith("#MEMLOCAL"), 30, log)][-1]
        s.write(b"#MEM\n")
        after = [x for x in lines_until(s, lambda x: x.startswith("#MEM "), 30, log) if x.startswith("#MEM ")][-1]
        s.close()
        for x in got:
            if x.startswith("backend,"):
                header = x
            elif x and not x.startswith("#") and "," in x:
                csv_rows.append(x)
        mem[b] = {"before": before, "during_min": local, "after": after, "bench_seconds": round(dt, 1)}
        print(b, mem[b], flush=True)
    with open(os.path.join(OUT, "bench.csv"), "w") as f:
        f.write((header or "") + "\n" + "\n".join(csv_rows) + "\n")
    with open(os.path.join(OUT, "memory.json"), "w") as f:
        json.dump(mem, f, indent=1)


if __name__ == "__main__":
    main()
