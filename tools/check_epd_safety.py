#!/usr/bin/env python3
"""Check that the e-paper code never programs the controllers' OTP (step E9b).

    python3 tools/check_epd_safety.py

The CrowPanel's SSD1683 controllers keep their waveforms, VCOM and display
options in one-time-programmable memory. Programming it cannot be undone,
and a bad waveform in it would stay with the panel, so the firmware may set
waveforms only through the volatile LUT register (0x32), as InkBoy's own
check_safety.py insists for its SSD1681. This reads every command the
display code sends in port/crowpanel579/main, `cmd(...)` and `CMD(...)`,
and the RAM writes, whose command byte goes out by `send(false, ...)` in
write_rows; it fails if one is an OTP programming command or is not a
constant (a command byte taken from a variable could come from the
console). The bench
commands over the console (port_display_command) set numbers the code uses,
never a command byte.

Exit status 0 when the code is safe, 1 otherwise.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCES = sorted((ROOT / "port" / "crowpanel579" / "main").glob("*.c"))

# SSD1683 datasheet, command table: the commands that write the OTP.
FORBIDDEN = {
    0x2A: "program VCOM OTP",
    0x30: "program WS OTP (the waveform)",
    0x36: "program OTP selection (display option, user ID)",
    0x39: "OTP program mode",
}
# Bit 7 of a command picks the slave controller of the cascaded pair; the
# side is or-ed in from these names only.
SIDE_NAMES = {"s", "sides[i]", "side"}

CALL = re.compile(r"\b(cmd|CMD)\(\s*([^,)]*)")
# Command bytes sent straight to the bus are allowed only in these, the
# RAM writes passing their RAM on to write_rows; the RAMs are 0x24 and 0x26.
RAW_SENDERS = {"cmd", "write_rows"}
RAM_WRITERS = re.compile(r"\b(write_rows|write_changed)\(\s*([^,)]*)")
RAMS = {"0x24", "0x26"}
FUNCTION = re.compile(r"^static [^\n(]*\b(\w+)\(", re.M)


def enclosing(text, pos):
    name = None
    for m in FUNCTION.finditer(text, 0, pos):
        name = m.group(1)
    return name


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    bad = []
    seen = 0
    for path in SOURCES:
        text = strip_comments(path.read_text())
        for m in CALL.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            where = f"{path.relative_to(ROOT)}:{line}"
            arg = m.group(2).strip()
            # The definitions of cmd() and of the CMD macro.
            if arg in ("uint8_t c", "c", "(c"):
                continue
            parts = [p.strip() for p in arg.split("|")]
            code, sides = parts[0], parts[1:]
            if not re.fullmatch(r"0x[0-9A-Fa-f]{2}u?", code):
                bad.append(f"{where}: command byte {arg!r} is not a constant")
                continue
            if any(sd not in SIDE_NAMES for sd in sides):
                bad.append(f"{where}: {arg!r} or-s in something other than the controller's side")
            value = int(code.rstrip("u"), 16) & 0x7F
            seen += 1
            if value in FORBIDDEN:
                bad.append(f"{where}: command 0x{value:02X}, {FORBIDDEN[value]}")
        for m in re.finditer(r"\bsend\(\s*false\b", text):
            line = text.count("\n", 0, m.start()) + 1
            fn = enclosing(text, m.start())
            if fn not in RAW_SENDERS:
                bad.append(f"{path.relative_to(ROOT)}:{line}: a command byte sent from {fn}()")
        for m in RAM_WRITERS.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            arg = m.group(2).strip()
            fn = enclosing(text, m.start())
            if arg.startswith("uint8_t "):
                continue   # the definition
            if arg in RAMS or (arg == "ram" and fn in ("write_rows", "write_changed")):
                seen += 1
                continue
            bad.append(f"{path.relative_to(ROOT)}:{line}: {m.group(1)}() to {arg!r}, not 0x24 or 0x26")
    if not seen:
        bad.append("no commands found: has the display code moved?")
    for b in bad:
        print(b)
    if bad:
        return 1
    print(f"{seen} commands in {len(SOURCES)} files: none programs the OTP")
    return 0


if __name__ == "__main__":
    sys.exit(main())
