#!/usr/bin/env python3
"""Copy a settings file to the device over its USB console.

    python3 tools/device_settings.py
    python3 tools/device_settings.py ~/.config/esp200/settings.env wifi.env

The files (by default ~/.config/esp200/settings.env, the simulator's) are
joined in the order given, so a later file's value for a name wins, and
sent to the board, which saves them as its settings file in the flash
partition (port/cores3, CONFIG_ESP200_SETTINGS_UPLOAD; the protocol is in
port/components/e200port/settings_upload.c). The board reads its settings when it
starts, so it is restarted afterwards unless --no-reset is given; an
unsaved note on it is lost then.

The settings hold the API key and the Wi-Fi password: this tool prints
only the names it sends, never a value, and the board never sends the file
back.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_screenshot import Board, fnv1a  # noqa: E402

COMMAND = b"\x1dS"
MAX_LEN = 4096


def main():
    ap = argparse.ArgumentParser(description="Copy a settings file to the device.")
    ap.add_argument("files", nargs="*",
                    default=[os.path.expanduser("~/.config/esp200/settings.env")],
                    help="settings files, joined in order (default: the simulator's)")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--no-reset", action="store_true",
                    help="do not restart the board (the settings apply at its next start)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    data = b""
    for path in args.files:
        with open(path, "rb") as f:
            part = f.read()
        if part and not part.endswith(b"\n"):
            part += b"\n"
        data += part
    if len(data) > MAX_LEN:
        raise SystemExit(f"the settings are {len(data)} bytes; the board takes {MAX_LEN} at most")
    names = sorted({m.group(1).decode() for m in
                    re.finditer(rb"^\s*(?:export\s+)?([A-Za-z_][A-Za-z_0-9]*)\s*=", data, re.M)})
    print("sending:", ", ".join(names) if names else "(no settings)")
    if not any(n.startswith("E200_WIFI_SSID") for n in names):
        print("note: no E200_WIFI_SSID, so the board will stay offline", file=sys.stderr)

    board = Board(args.port, args.verbose)
    board.s.reset_input_buffer()
    board.s.write(COMMAND + b"%d %08x\n" % (len(data), fnv1a(data)) + data)
    board.s.flush()
    for line in board.lines(5):
        if line.startswith("[e200-settings "):
            result = line[len("[e200-settings "):-1]
            if result != "ok":
                raise SystemExit(f"the board said: {result}")
            print("saved on the board")
            break
        board.log(line)
    else:
        raise SystemExit("no answer from the board (is CONFIG_ESP200_SETTINGS_UPLOAD on?)")
    if not args.no_reset:
        board.reset()
        print("the board has started again with them")


if __name__ == "__main__":
    main()
