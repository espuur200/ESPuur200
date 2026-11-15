#!/usr/bin/env python3
"""Run the board's storage checks and read their results.

    python3 tools/storage_test.py               # the checks
    python3 tools/storage_test.py --loop 50     # resets during saves
    python3 tools/storage_test.py --watch       # power cuts by hand

The firmware must be built with CONFIG_ESP200_STORAGE_TEST (and, for
--loop and --watch, CONFIG_ESP200_STORAGE_TEST_LOOP); see storage_test.c in
port/cores3/main. Every file the checks write is in an "e200test" folder.

Without options the board is restarted and the log read until the checks
report how many failed.

--loop N restarts the board N times, each at a random moment while it is
saving e200test/power.md over and over. After each restart the board
reports the version it finds; it must be whole, and either the last
version reported saved or the one after it (the save under way when the
reset came).

--watch does not reset the board: it follows the log while someone cuts
the power (unplug the USB cable) and restores it, as many times as they
like, and checks each start the same way. Stop it with Ctrl+C.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import random
import re
import sys
import time

FOUND = re.compile(r"storage-test: loop found (version (-?\d+)|BROKEN)")
SAVED = re.compile(r"storage-test: loop saved (\d+) \((\d+) bytes, (\d+) ms\)")
DONE = re.compile(r"storage-test: done: (\d+) failures")


class Board:
    def __init__(self, port):
        import serial

        self.port = port
        self.s = serial.Serial(port, 115200, timeout=0.05)
        self.buf = b""

    def reset(self):
        self.s.dtr = False
        self.s.rts = True
        time.sleep(0.05)
        self.s.rts = False

    def lines(self, seconds):
        """Yield log lines for up to `seconds`, and "" whenever nothing
        arrived for a moment, so that callers can keep time."""
        end = time.time() + seconds
        while time.time() < end:
            try:
                chunk = self.s.read(4096)
            except Exception:  # the port goes away while the power is off
                self.reopen()
                continue
            if not chunk:
                yield ""
                continue
            self.buf += chunk
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                yield line.decode("utf-8", "replace").rstrip("\r")

    def reopen(self):
        import serial

        try:
            self.s.close()
        except Exception:
            pass
        while True:
            try:
                self.s = serial.Serial(self.port, 115200, timeout=0.05)
                self.buf = b""
                return
            except Exception:
                time.sleep(0.2)


def judge(found, last_saved):
    """Check a version found at start against the last one logged saved."""
    if found is None:
        return False, "BROKEN note"
    if last_saved is None:
        return True, f"found {found}"
    if found in (last_saved, last_saved + 1):
        return True, f"found {found} (last saved {last_saved})"
    if found == last_saved + 2:
        # The log line of the last save may not have left the board.
        return True, f"found {found} (last saved {last_saved}; a log line was lost)"
    return False, f"found {found}, but the last saved was {last_saved}"


def run_checks(board, verbose):
    board.reset()
    for line in board.lines(600):
        if verbose or "storage-test" in line or "storage:" in line:
            print(line)
        m = DONE.search(line)
        if m:
            return 0 if m.group(1) == "0" else 1
    print("no result within 600 s")
    return 1


def run_loop(board, count, verbose):
    bad = 0
    last_saved = None
    times = []
    board.reset()
    for i in range(count + 1):
        found_seen = False
        saves = 0
        # Reset after a random number of saves and a random fraction of
        # the next one.
        target = random.randint(1, 4)
        deadline = None
        for line in board.lines(60):
            if verbose:
                print(line)
            m = FOUND.search(line)
            if m:
                found = None if m.group(1) == "BROKEN" else int(m.group(2))
                if found == -1:
                    ok, what = last_saved is None, "no note yet"
                else:
                    ok, what = judge(found, last_saved)
                print(f"start {i}: {what}{'' if ok else '  <-- FAIL'}")
                bad += not ok
                found_seen = True
                last_saved = None
            m = SAVED.search(line)
            if m and found_seen:
                last_saved = int(m.group(1))
                times.append(int(m.group(3)))
                saves += 1
                if saves == target:
                    # Land the reset somewhere inside the next save.
                    typical = sorted(times)[len(times) // 2] / 1000.0
                    deadline = time.time() + random.uniform(0, typical * 1.2)
            if deadline and time.time() >= deadline:
                break
        if i == count:
            break
        board.reset()
    if times:
        times.sort()
        print(f"save times: median {times[len(times) // 2]} ms, max {times[-1]} ms")
    print(f"{count} resets, {bad} failures")
    return 1 if bad else 0


def run_watch(board, verbose):
    bad = 0
    last_saved = None
    starts = 0
    print("cut and restore the power when you like; Ctrl+C to stop")
    try:
        while True:
            for line in board.lines(3600):
                if verbose:
                    print(line)
                m = FOUND.search(line)
                if m:
                    found = None if m.group(1) == "BROKEN" else int(m.group(2))
                    if found == -1:
                        print("start: no note yet")
                    else:
                        ok, what = judge(found, last_saved)
                        print(f"start {starts}: {what}{'' if ok else '  <-- FAIL'}")
                        bad += not ok
                    starts += 1
                    last_saved = None
                m = SAVED.search(line)
                if m:
                    last_saved = int(m.group(1))
    except KeyboardInterrupt:
        pass
    print(f"{starts} starts, {bad} failures")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-p", "--port", default="/dev/ttyACM0")
    ap.add_argument("--loop", type=int, metavar="N", help="reset N times during saves")
    ap.add_argument("--watch", action="store_true", help="check starts after power cuts")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the whole log")
    a = ap.parse_args()
    board = Board(a.port)
    if a.loop:
        return run_loop(board, a.loop, a.verbose)
    if a.watch:
        return run_watch(board, a.verbose)
    return run_checks(board, a.verbose)


if __name__ == "__main__":
    sys.exit(main())
