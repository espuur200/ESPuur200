#!/usr/bin/env python3
"""Put the device into one of its power states over its USB console (step 13j).

    python3 tools/device_power.py idle              # short idle now: screen off
    python3 tools/device_power.py standby --wake a  # deep standby, then woken by the I2C stand-in
    python3 tools/device_power.py button            # as a press of the power key

The board takes the bytes 0x1D 'P' and a letter (port/components/e200port/power.c):
'i' short idle as if the last key had come a minute ago, 's' deep standby
as after 15 minutes without a key, 'b' what a short press of the power key
does (the AXP2101 off). The idle timers are not shortened; this only starts
the state at once.

Deep standby and the power key take the board off the USB bus. With
--wake SCRIPT, the tool then types SCRIPT on the I2C stand-in
(tools/i2c_keyboard.py keys), whose interrupt line wakes the board, waits
for the console to come back and prints the start's log: the wake cause,
the session coming back and when the editor first drew (the log's
timestamps count from the chip's start, so that is the wake-to-edit time).
--net waits for Wi-Fi as well. Without --wake, it waits --wait seconds for
the board to come back by itself (the power key or the reset button,
pressed by hand).

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from device_screenshot import Board  # noqa: E402

LETTERS = {"idle": b"i", "standby": b"s", "button": b"b"}
STAMP = re.compile(r"[IWE] \((\d+)\) ([\w-]+): ")
SHOWN = ("power", "esp200", "net", "session", "i2c-kbd", "keyboard")


def entries(line):
    """(ms, tag, text) for each log entry in a line; a component that
    leaves its line unfinished (BLE's start-up) glues the next one to it."""
    found = list(STAMP.finditer(line))
    for i, m in enumerate(found):
        end = found[i + 1].start() if i + 1 < len(found) else len(line)
        yield int(m.group(1)), m.group(2), line[m.end():end].strip()


def show(line):
    for ms, tag, text in entries(line):
        if tag in SHOWN:
            print(f"  {ms:6d} ms  {tag}: {text}")


def gone(port, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if not os.path.exists(port):
            return True
        time.sleep(0.05)
    return False


def back(port, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if os.path.exists(port):
            return True
        time.sleep(0.05)
    return False


def follow_start(port, verbose, want_net, timeout):
    """Read the log of a start, ask when the editor was ready, and wait for
    Wi-Fi if asked."""
    for _ in range(40):  # the device node appears before it can be opened
        try:
            board = Board(port, verbose)
            break
        except Exception:
            time.sleep(0.05)
    else:
        raise SystemExit(f"cannot open {port}")
    ready = net = None
    end = time.time() + timeout
    while time.time() < end and (ready is None or (want_net and net is None)):
        if ready is None:
            # The start was over before the port opened: ask for it, again
            # until the board answers (bytes sent as the port opens can go).
            board.s.write(b"\x1dPw")
            board.s.flush()
        for line in board.lines(0.5):
            board.log(line)
            show(line)
            m = re.search(r"\[e200-power wake=(.*) ready=(\d+)\]", line)
            if m and int(m.group(2)) and ready is None:
                ready = int(m.group(2))
                print(f"  {ready:6d} ms  the editor is ready (woken by: {m.group(1)})")
            for ms, tag, text in entries(line):
                if tag == "net" and text.startswith("up in"):
                    net = ms
    if ready is None:
        print("the board did not say when the editor was ready")
    if want_net and net is None:
        print("Wi-Fi was not up yet")
    return ready, net


def main():
    ap = argparse.ArgumentParser(description="Put the device into a power state.")
    ap.add_argument("state", choices=sorted(LETTERS))
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--wake", metavar="SCRIPT",
                    help="after standby, type this key script on the I2C stand-in to wake the board")
    ap.add_argument("--after", type=float, default=3.0,
                    help="seconds in standby before --wake (default %(default)s)")
    ap.add_argument("--wait", type=float, default=60.0,
                    help="without --wake, seconds to wait for the board to come back (default %(default)s)")
    ap.add_argument("--net", action="store_true", help="after the start, wait for Wi-Fi too")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's whole log")
    args = ap.parse_args()

    board = Board(args.port, args.verbose)
    board.s.reset_input_buffer()
    board.s.write(b"\x1dP" + LETTERS[args.state])
    board.s.flush()
    if args.state == "idle":
        for line in board.lines(1.5):
            board.log(line)
            show(line)
        return

    try:
        for line in board.lines(1.5):
            board.log(line)
            show(line)
    except Exception:
        pass  # the port went while it was read
    try:
        board.s.close()
    except Exception:
        pass
    if not gone(args.port, 5):
        raise SystemExit("the board is still on the USB bus (it stayed on; see its log with -v)")
    print("the board left the USB bus")

    if args.wake:
        time.sleep(args.after)
        print(f"waking it with {args.wake!r} on the I2C stand-in")
        subprocess.run([sys.executable, os.path.join(HERE, "i2c_keyboard.py"), "keys", args.wake],
                       check=True)
        wait = 10
    else:
        wait = args.wait
    if not back(args.port, wait):
        raise SystemExit(f"the board did not come back within {wait:.0f} s")
    print("the board is back")
    follow_start(args.port, args.verbose, args.net, 20)


if __name__ == "__main__":
    main()
