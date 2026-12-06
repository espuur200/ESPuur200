#!/usr/bin/env python3
"""Capture the device's screen over its USB console.

    python3 tools/device_screenshot.py shot.png
    python3 tools/device_screenshot.py --reset --keys 'Ctrl+Space "nihongo" Enter' shot.png

The firmware (port/cores3, with CONFIG_ESP200_SCREEN_DUMP on) writes what
its panel shows when the byte 0x1D (Ctrl+]) arrives on the console; see
port_display_dump in port/cores3/main/hal_display.c for the format. This
tool sends that byte, reads the dump, checks it and saves it as PBM, or as
PNG when Pillow is installed.

--keys presses keys on the board first, in the simulator's key script
syntax (docs/user/User-Simulator.md): key names, modifiers such as Ctrl+S, single
characters, "quoted text" and *N to repeat. They go over the console as a
terminal would send them, and a chord that has no byte of its own (such
as Ctrl+Alt+= for a brighter display, Ctrl+Enter or Ctrl+]) in the
"CSI u" form, ESC [ code ; modifier u, which the board also reads. Menu
(and Alt alone, which is the same key) is sent as kitty's CSI 57363 u;
Quit and Fn cannot be sent. Kana is sent as Ctrl+\\, which does the same.
Wait pauses for --wait seconds, for a suggestion or conversion that is
due. The keys act for real on the board.

Needs pyserial. Close idf.py monitor first: only one program can have the
port open.
"""
import argparse
import sys
import time

import board_port

DUMP_BYTE = b"\x1d"
ESC = "\x1b"

SHIFT, CTRL, ALT, FN = 1, 2, 4, 8
MODS = {"shift": SHIFT, "ctrl": CTRL, "alt": ALT, "fn": FN}

# Cursor-style keys: final byte of ESC [ X / ESC O X; ~-style keys: number.
LETTER = {"up": "A", "down": "B", "right": "C", "left": "D", "home": "H", "end": "F",
          "f1": "P", "f2": "Q", "f3": "R", "f4": "S"}
TILDE = {"insert": 2, "delete": 3, "pgup": 5, "pgdn": 6, "f5": 15, "f6": 17, "f7": 18,
         "f8": 19, "f9": 20, "f10": 21,
         # The app keys and the launcher, as xterm's F13-F20.
         "app1": 25, "app2": 26, "app3": 28, "app4": 29, "app5": 31, "app6": 32,
         "app7": 33, "apps": 34}
MENU_CODE = 57363
# Keys sent as kitty's CSI code u: the capture key is F21.
KITTY = {"capture": 57384, "memo": 57385, "recon": 57386, "recoff": 57387}
# The editor's Options menu, Text completion: completion on or off.
AI_TOGGLE = ("menu", "p", "c")
ALIASES = {"return": "enter", "escape": "esc", "del": "delete", "ins": "insert",
           "pageup": "pgup", "pagedown": "pgdn", "alt": "menu"}
OTHER = {"enter", "esc", "backspace", "tab", "kana", "menu", "quit", "capture", "memo", "recon", "recoff"}


class ScriptError(Exception):
    pass


def ctrl_byte(ch):
    """The control byte a terminal sends for Ctrl and ch, or None."""
    c = ch.lower()
    if "a" <= c <= "z":
        b = ord(c) - ord("a") + 1
        if c in "hijm":
            return None  # Backspace, Tab, Enter and Enter on the device
        return chr(b)
    return {" ": "\x00", "@": "\x00", "2": "\x00", "\\": "\x1c", "4": "\x1c",
            "]": "\x1d", "^": "\x1e", "6": "\x1e", "_": "\x1f", "7": "\x1f", "/": "\x1f"}.get(c)


def csi_u(code, mods):
    """ESC [ code ; modifier u: any key by its code point, with xterm's
    modifier parameter (keyseq.c)."""
    xm = 1 + (1 if mods & SHIFT else 0) + (2 if mods & ALT else 0) + (4 if mods & CTRL else 0)
    return f"{ESC}[{code};{xm}u" if xm > 1 else f"{ESC}[{code}u"


def encode_key(name, mods, ch=None):
    """The bytes for one key, as text, following xterm. ch is set for a
    character key and name for a named one."""
    if mods & FN:
        raise ScriptError("Fn cannot be sent over the console")
    alt = ESC if mods & ALT else ""
    if ch is not None:
        if mods & CTRL:
            b = ctrl_byte(ch)
            if b is None or b == DUMP_BYTE.decode():  # 0x1D is the screen dump
                return csi_u(ord(ch.lower()), mods)
            return alt + b
        if mods & SHIFT and ch.isascii() and ch.isalpha():
            ch = ch.upper()
        return alt + ch

    xm = 1 + (1 if mods & SHIFT else 0) + (2 if mods & ALT else 0) + (4 if mods & CTRL else 0)
    if name in LETTER:
        f = LETTER[name]
        if xm > 1:
            return f"{ESC}[1;{xm}{f}"
        return f"{ESC}O{f}" if f >= "P" else f"{ESC}[{f}"
    if name in TILDE:
        n = TILDE[name]
        return f"{ESC}[{n};{xm}~" if xm > 1 else f"{ESC}[{n}~"
    plain = mods & ~ALT == 0
    if name == "enter" and plain:
        return alt + "\r"
    if name == "backspace" and plain:
        return alt + "\x7f"
    if name == "tab" and mods == 0:
        return "\t"
    if name == "tab" and mods == SHIFT:
        return f"{ESC}[Z"
    if name == "esc" and mods == 0:
        return ESC
    if name == "kana" and mods == 0:
        return "\x1c"
    if name == "menu":
        return csi_u(MENU_CODE, mods)  # kitty's code for the Menu key (keyseq.c)
    if name in KITTY:
        return csi_u(KITTY[name], mods)
    code = {"enter": 13, "tab": 9, "backspace": 127, "esc": 27}.get(name)
    if code is not None:
        return csi_u(code, mods)
    label = "+".join([m.capitalize() for m, bit in MODS.items() if mods & bit] + [name.capitalize()])
    raise ScriptError(f"{label} cannot be sent over the console")


def parse_word(word):
    """One word of a key script: a list of steps, each the text to send or
    ("wait",)."""
    times = 1
    star = word.rfind("*")
    if 0 < star < len(word) - 1 and word[star + 1:].isdigit() and len(word) - star - 1 <= 4:
        times = int(word[star + 1:])
        word = word[:star]

    mods = 0
    while True:
        for m, bit in MODS.items():
            if word.lower().startswith(m + "+") and len(word) > len(m) + 1:
                mods |= bit
                word = word[len(m) + 1:]
                break
        else:
            break

    low = word.lower()
    if mods == 0 and low == "wait":
        return [("wait",)] * times
    name = ALIASES.get(low, low)
    if name in LETTER or name in TILDE or name in OTHER:
        step = encode_key(name, mods)
    elif low == "space":
        step = encode_key(None, mods, " ")
    elif len(word) == 1 and word >= " ":
        step = encode_key(None, mods, word)
    else:
        raise ScriptError(f"cannot understand '{word}'")
    return [step] * times


def parse_script(script):
    steps = []
    i, n = 0, len(script)
    while i < n:
        if script[i] in " \t\n":
            i += 1
            continue
        if script[i] == '"':
            end = script.find('"', i + 1)
            if end < 0:
                raise ScriptError("missing closing quote")
            text = script[i + 1:end]
            if any(c < " " for c in text):
                raise ScriptError("quoted text must be printable")
            steps.extend(text)
            i = end + 1
            continue
        j = i
        while j < n and script[j] not in " \t\n":
            j += 1
        steps.extend(parse_word(script[i:j]))
        i = j
    return steps


class Board:
    def __init__(self, port, verbose):
        import serial  # only needed when talking to a board

        self.s = serial.Serial(port, 115200, timeout=0.05)
        # The board drops input for 250 ms after a program starts reading a
        # port it had stopped draining: what the tty echoed before raw mode
        # was set (hal_keys.c, "Echo at open").
        time.sleep(0.3)
        self.verbose = verbose
        self.pending = b""

    def lines(self, timeout):
        """Lines from the console until timeout seconds pass with none."""
        end = time.time() + timeout
        while time.time() < end:
            data = self.s.read(65536)
            if data:
                self.pending += data
                end = max(end, time.time() + 0.5)
            while b"\n" in self.pending:
                line, self.pending = self.pending.split(b"\n", 1)
                text = line.decode("utf-8", "replace").rstrip("\r")
                yield text

    def log(self, line):
        if self.verbose and line and not line.startswith("[e200-screen") and not is_hex(line):
            print("board:", line, file=sys.stderr)

    def reset(self):
        board_port.restart(self.s)
        for line in self.lines(15):
            self.log(line)
            if "first flush" in line:  # the editor is on the screen
                return
        raise SystemExit("the board did not start (no 'first flush' in its log)")

    def send(self, steps, wait):
        for step in steps:
            if step == ("wait",):
                time.sleep(wait)
                continue
            self.s.write(step.encode("utf-8"))
            if step == ESC:
                time.sleep(0.1)  # longer than the board's 30 ms Esc gap
        self.s.flush()

    def dump(self, timeout):
        """Ask for the screen; returns (width, height, rows of bytes)."""
        self.pending = b""
        self.s.reset_input_buffer()
        self.s.write(DUMP_BYTE)
        self.s.flush()
        head, rows = None, []
        for line in self.lines(timeout):
            if head is None:
                if line.startswith("[e200-screen none"):
                    raise SystemExit("the board has no screen to send: "
                                     + line[len("[e200-screen none: "):-1])
                if line.startswith("[e200-screen ") and not line.startswith("[e200-screen end"):
                    w, h = (int(v) for v in line[13:-1].split())
                    head = (w, h)
                else:
                    self.log(line)
                continue
            if line.startswith("[e200-screen end fnv1a="):
                want = int(line[len("[e200-screen end fnv1a="):-1], 16)
                w, h = head
                if len(rows) != h or any(len(r) != (w + 7) // 8 for r in rows):
                    raise ValueError(f"{len(rows)} rows of {h} arrived")
                if fnv1a(b"".join(rows)) != want:
                    raise ValueError("the checksum does not match")
                return w, h, rows
            if is_hex(line):
                rows.append(bytes.fromhex(line))
            else:
                self.log(line)  # another task's log line; a broken row fails the check
        raise ValueError("no complete screen arrived" if head else "no screen arrived")


def is_hex(line):
    return len(line) > 0 and len(line) % 2 == 0 and all(c in "0123456789abcdef" for c in line)


def fnv1a(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def save(path, w, h, rows, scale):
    pbm = b"P4\n%d %d\n" % (w, h) + b"".join(rows)
    if path.lower().endswith(".pbm"):
        if scale != 1:
            raise SystemExit("--scale needs a PNG output")
        with open(path, "wb") as f:
            f.write(pbm)
        return
    try:
        from PIL import Image
    except ImportError:
        raise SystemExit("saving anything but .pbm needs Pillow; try a .pbm name")
    import io

    img = Image.open(io.BytesIO(pbm)).convert("1")
    if scale != 1:
        img = img.resize((w * scale, h * scale), Image.NEAREST)
    img.save(path)


def main():
    ap = argparse.ArgumentParser(
        description="Capture the device's screen over its USB console.",
        epilog="The keys in --keys act for real on the board.")
    ap.add_argument("output", nargs="?", help="image to write: .pbm, or .png and others with Pillow")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--reset", action="store_true",
                    help="restart the board first and wait for the editor")
    ap.add_argument("--keys", default="", help="key script to press before the capture")
    ap.add_argument("--wait", type=float, default=2.0,
                    help="seconds a Wait in the key script pauses (default %(default)s)")
    ap.add_argument("--scale", type=int, default=1, help="enlarge a PNG by this factor")
    ap.add_argument("--dry-run", action="store_true",
                    help="print the bytes the key script sends, and stop")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    try:
        steps = parse_script(args.keys)
    except ScriptError as e:
        raise SystemExit(f"--keys: {e}")
    if args.dry_run:
        for step in steps:
            print("Wait" if step == ("wait",) else step.encode("utf-8").hex(" "))
        return
    if not args.output:
        ap.error("the output file is needed")
    if args.scale < 1:
        ap.error("--scale must be 1 or more")

    board = Board(args.port, args.verbose)
    if args.reset:
        board.reset()
    board.send(steps, args.wait)
    # The board's console reader answers the dump byte at once, while the
    # keys before it may still wait for the editor (more so through the
    # bench bridge), so give them time to reach the screen first.
    if steps:
        time.sleep(0.5)
    # The board handles each key in well under 50 ms; allow for that, then
    # for the dump itself (about 20 KB).
    timeout = 5 + 0.05 * len(steps)
    for attempt in range(3):
        try:
            w, h, rows = board.dump(timeout)
            break
        except ValueError as e:
            print(f"screen dump: {e}; asking again", file=sys.stderr)
            timeout = 5
    else:
        raise SystemExit("no good screen dump in three tries")
    save(args.output, w, h, rows, args.scale)
    print(f"wrote {args.output} ({w}x{h})")


if __name__ == "__main__":
    main()
