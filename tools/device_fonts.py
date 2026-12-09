#!/usr/bin/env python3
"""Copy the smoothed fonts to a board's "fonts" flash partition.

    python3 tools/device_fonts.py                        # build/fonts.bin
    python3 tools/device_fonts.py -p /dev/ttyUSB0 crowpanel-fonts.bin

The board must run firmware whose partition table has "fonts" (from step
E11d on: the CoreS3-SE, the Tab5 and the CrowPanel); `idf.py flash` puts
that table on it, leaving the other partitions where they were. The file is
checked first (header, size, CRC) and against the partition's size: the
whole build/fonts.bin is about 3.8 MB, which fits the CoreS3-SE's and the
Tab5's 8 MB, while the CrowPanel's 3008 KB takes a smaller file made with
`make_fonts.py --sizes 16,20,24,28` (no 32).

The board is reset into its bootloader through the serial port's RTS and
DTR, as `idf.py flash` does, the file is written at the partition's offset
(only the sectors it needs are erased, and esptool checks what it wrote),
and the board restarts with it, as after any reset: the session brings
back unsaved text it had kept. Writing the 3.8 MB file takes about 20 seconds
over the CoreS3-SE's or the Tab5's USB.

Run it from a shell with ESP-IDF's environment (`. ~/esp/esp-idf/export.sh`),
which has esptool and parttool. Close idf.py monitor first. Not through
the XIAO's bridge: the board must be on its own USB or serial port.
"""
import argparse
import os
import struct
import subprocess
import sys
import zlib

HEADER = struct.Struct("<4sHHIIIIII")


def check_file(data):
    """The file's faces, after checking what the board will check first."""
    if len(data) < HEADER.size:
        raise SystemExit("not a fonts file: shorter than its header")
    magic, version, faces, size, crc = HEADER.unpack_from(data)[:5]
    if magic != b"E2SF" or version != 1:
        raise SystemExit("not a fonts file of version 1 (make it with tools/make_fonts.py)")
    if size != len(data):
        raise SystemExit(f"the file is {len(data)} bytes but its header says {size}")
    if zlib.crc32(data[HEADER.size:]) & 0xFFFFFFFF != crc:
        raise SystemExit("the file is damaged: its CRC does not match")
    return faces


def tool(name):
    idf = os.environ.get("IDF_PATH")
    if name == "parttool":
        if not idf:
            raise SystemExit("IDF_PATH is not set: run . ~/esp/esp-idf/export.sh first")
        return [sys.executable, os.path.join(idf, "components", "partition_table", "parttool.py")]
    return [sys.executable, "-m", "esptool"]


def partition(port):
    """(offset, size) of the board's "fonts" partition, from its own table."""
    cmd = tool("parttool") + ["-q", "-p", port, "get_partition_info", "--partition-name",
                              "fonts", "--info", "offset", "size"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    # esptool's own lines come first; the answer is the last line.
    lines = [line for line in r.stdout.splitlines() if line.strip()]
    words = lines[-1].split() if lines else []
    if r.returncode != 0 or len(words) != 2:
        msg = (r.stderr or r.stdout).strip().splitlines()
        raise SystemExit("the board has no \"fonts\" partition (flash firmware from step E11d "
                         "on first, with idf.py flash)" +
                         (f"\n  parttool: {msg[-1]}" if msg else ""))
    return int(words[0], 0), int(words[1], 0)


def main():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description="Copy the smoothed fonts to a board's flash.")
    ap.add_argument("file", nargs="?", default=os.path.join(here, "build", "fonts.bin"),
                    help="fonts file (default: build/fonts.bin)")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("-b", "--baud", default="921600", help="esptool's speed (default %(default)s)")
    args = ap.parse_args()

    with open(args.file, "rb") as f:
        data = f.read()
    faces = check_file(data)
    offset, size = partition(args.port)
    print(f"{args.file}: {len(data)} bytes, {faces} faces; the board's fonts partition: "
          f"{size} bytes at 0x{offset:x}")
    if len(data) > size:
        raise SystemExit(f"too large for the partition by {len(data) - size} bytes: make a "
                         "smaller one with tools/make_fonts.py --sizes/--weights")
    cmd = tool("esptool") + ["-p", args.port, "-b", args.baud, "write-flash", hex(offset),
                             args.file]
    if subprocess.run(cmd).returncode != 0:
        raise SystemExit("esptool failed; the board's fonts may be incomplete until it is run "
                         "again (the board then refuses them and keeps the bitmap fonts)")
    print("done: the board restarts with the fonts")


if __name__ == "__main__":
    main()
