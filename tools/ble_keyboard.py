#!/usr/bin/env python3
"""A scripted Bluetooth LE keyboard for the device, on a Seeed XIAO nRF52840.

    python3 tools/ble_keyboard.py install           # once: copy the script to the XIAO
    python3 tools/ble_keyboard.py status
    python3 tools/ble_keyboard.py keys 'Ctrl+Space "nihongo" Space Enter'
    python3 tools/ble_keyboard.py latency -n 200     # key to display, over BLE
    python3 tools/ble_keyboard.py reconnect -n 5     # the keyboard drops, sleeps, restarts
    python3 tools/ble_keyboard.py forget             # the XIAO forgets its bonds

The XIAO runs CircuitPython with tools/ble_kbd/code.py, which takes 8-byte
boot reports over its second USB serial port and sends them as a BLE HID
keyboard; see that file. "install" copies it and boot.py to the XIAO's
drive; CircuitPython and the adafruit_ble library must be on it already
(see docs/dev/hardware/Dev-Keyboard-Sources.md, "Keyboard plan").

The keyboard's ZMK firmware (tools/zmk.py) in its Wireless mode works
too, when no CircuitPython XIAO is plugged in: its "r" sends the report
over BLE to the active profile, "reconnect" drops the link with "bt drop"
and has no quiet cases, and "forget" clears the active profile's bond.
While the bench bridge runs (tools/i2c_keyboard.py bridge), the XIAO is
reached through it and -p defaults to its console.

"keys" takes the simulator's key script syntax (docs/user/User-Simulator.md) and sends
each key as a press and a release on a US layout, so keys a terminal cannot
send (Ctrl+Enter, Shift+Enter, Menu) work here; Quit and Fn do not exist on
a keyboard. Kana is sent as LANG1. Wait pauses for --wait seconds. The keys
act for real on the board.

"latency" and "reconnect" read the board's log on its console as well, and
restart the board first (an unsaved note on it is lost); "latency" needs
firmware built with CONFIG_ESP200_LATENCY_TRACE and switches completion off
(Menu, then Options, Text completion) so that nothing is sent to the network. Close idf.py monitor first.

Needs pyserial.
"""
import argparse
import glob
import os
import queue
import random
import shutil
import statistics
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import board_port  # noqa: E402
from device_screenshot import ALIASES, MODS, SHIFT, CTRL, ALT, FN, ScriptError  # noqa: E402

# Modifier byte of a boot report.
R_CTRL, R_SHIFT, R_ALT = 0x01, 0x02, 0x04

NAMED = {"enter": 0x28, "esc": 0x29, "backspace": 0x2A, "tab": 0x2B, "space": 0x2C,
         "insert": 0x49, "home": 0x4A, "pgup": 0x4B, "delete": 0x4C, "end": 0x4D, "pgdn": 0x4E,
         "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52, "menu": 0x65,
         "kana": 0x90}  # LANG1, which the core takes as Kana on any layout
NAMED.update({f"f{i}": 0x3A + i - 1 for i in range(1, 11)})
# The launcher (F20) and the app keys (F13-F19); see core/include/e200/hal.h.
NAMED["apps"] = 0x6F
NAMED.update({f"app{i}": 0x68 + i - 1 for i in range(1, 8)})
NAMED["capture"] = 0x70  # F21
NAMED["memo"] = 0x71  # F22
NAMED["recon"] = 0x72  # F23
NAMED["recoff"] = 0x73  # F24

# Characters on a US layout: usage, and whether Shift is needed.
US = {" ": (0x2C, False)}
# The editor's menus: Options, Text completion, which switches completion
# on or off (F2 until 2026-11-26).
AI_TOGGLE_KEYS = ((0, NAMED["menu"]), (0, 0x13), (0, 0x06))  # Menu, p, c
for i, c in enumerate("abcdefghijklmnopqrstuvwxyz"):
    US[c] = (0x04 + i, False)
    US[c.upper()] = (0x04 + i, True)
for i, (plain, shifted) in enumerate(zip("1234567890", "!@#$%^&*()")):
    US[plain] = (0x1E + i, False)
    US[shifted] = (0x1E + i, True)
for usage, plain, shifted in ((0x2D, "-", "_"), (0x2E, "=", "+"), (0x2F, "[", "{"),
                              (0x30, "]", "}"), (0x31, "\\", "|"), (0x33, ";", ":"),
                              (0x34, "'", '"'), (0x35, "`", "~"), (0x36, ",", "<"),
                              (0x37, ".", ">"), (0x38, "/", "?")):
    US[plain] = (usage, False)
    US[shifted] = (usage, True)

WAIT = ("wait",)


def key(name, mods, ch=None):
    """One key as (modifier byte, usage, label)."""
    if mods & FN:
        raise ScriptError("there is no Fn key on a keyboard")
    m = (R_CTRL if mods & CTRL else 0) | (R_ALT if mods & ALT else 0)
    m |= R_SHIFT if mods & SHIFT else 0
    if ch is not None:
        if ch not in US:
            raise ScriptError(f"'{ch}' is not on a US keyboard")
        usage, shift = US[ch]
        if shift:
            m |= R_SHIFT
        return (m, usage, ch)
    if name not in NAMED:
        raise ScriptError(f"there is no {name.capitalize()} key on a keyboard")
    return (m, NAMED[name], name)


def parse_word(word):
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
        return [WAIT] * times
    name = ALIASES.get(low, low)
    if len(word) == 1 and word >= " ":
        step = key(None, mods, word)
    else:
        step = key(name, mods)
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
            steps.extend(key(None, 0, c) for c in script[i + 1:end])
            i = end + 1
            continue
        j = i
        while j < n and script[j] not in " \t\n":
            j += 1
        steps.extend(parse_word(script[i:j]))
        i = j
    return steps


def report(mods, usage):
    return bytes((mods, 0, usage, 0, 0, 0, 0, 0)).hex()


RELEASE = report(0, 0)


class Lines:
    """Lines from a serial port, each with the time it arrived, read on a
    thread so that the times are right while the main thread waits."""

    def __init__(self, path, name):
        import serial  # only needed when talking to boards

        self.path = path
        self.name = name
        self.s = serial.Serial(path, 115200, timeout=0.05)
        self.q = queue.Queue()
        self.stop = False
        self.t = threading.Thread(target=self.run, daemon=True)
        self.t.start()

    def run(self):
        buf = b""
        while not self.stop:
            try:
                # As soon as anything arrives: read(4096) would wait out the
                # timeout for more, and the times would be late.
                data = self.s.read(max(1, self.s.in_waiting))
            except Exception:  # the port went away (the XIAO restarting)
                self.q.put((time.monotonic(), None))
                return
            now = time.monotonic()
            buf += data
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                self.q.put((now, line.decode("utf-8", "replace").rstrip("\r")))

    def get(self, timeout):
        """(time, line), or (None, None) after timeout seconds."""
        try:
            return self.q.get(timeout=timeout)
        except queue.Empty:
            return None, None

    def write(self, text):
        self.s.write(text.encode())
        self.s.flush()
        return time.monotonic()

    def close(self):
        self.stop = True
        self.t.join()
        self.s.close()


def find_kbd_port():
    """CircuitPython's data port, else the ZMK firmware's command port (through
    the bridge while one runs)."""
    ports = sorted(glob.glob("/dev/serial/by-id/*XIAO_nRF52840*-if02"))
    if ports:
        return ports[0]
    bridged = board_port.bridge_running()
    if bridged:
        return bridged
    zmk = sorted(glob.glob("/dev/serial/by-id/usb-*ESP*200*-if0[1-9]"))
    if zmk:
        return zmk[0]
    raise SystemExit("no XIAO data port (CircuitPython with code.py's boot.py, after a reset,"
                     " or the ZMK firmware)")


class Keyboard:
    def __init__(self, path, verbose):
        self.path = path or find_kbd_port()
        self.verbose = verbose
        self.events = []  # (time, line) of lines it sent by itself
        self.port = Lines(self.path, "kbd")
        self.flush()
        # The ZMK firmware (tools/zmk.py) in its Wireless mode sends "r"
        # reports over BLE as CircuitPython does; its other commands differ.
        self.st = self.command("st")[2]
        self.zmk = self.st.startswith("ok zmk")

    def flush(self):
        """End any part line the XIAO holds from before, and drop what it
        says about it."""
        self.port.write("\n")
        time.sleep(0.2)
        while self.port.get(0)[0] is not None:
            pass

    def command(self, text, timeout=3):
        """Send a command; returns (time sent, time answered, answer)."""
        t0 = self.port.write(text + "\n")
        end = time.monotonic() + timeout
        while True:
            t, line = self.port.get(max(0.0, end - time.monotonic()))
            if line is None:
                raise SystemExit(f"the XIAO did not answer '{text}'")
            if line.startswith("ok") or line.startswith("err"):
                if line.startswith("err"):
                    raise SystemExit(f"the XIAO said: {line}")
                return t0, t, line
            self.event(t, line)

    def event(self, t, line):
        self.events.append((t, line))
        if self.verbose:
            print(f"kbd: {line}", file=sys.stderr)

    def wait_event(self, word, timeout, since):
        """The time of the first line starting with word that came after
        since (a time.monotonic() value), or None."""
        for t, line in self.events:
            if t >= since and line.split()[0] == word:
                return t
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            t, line = self.port.get(0.1)
            if line is not None:
                self.event(t, line)
                if line.split()[0] == word:
                    return t
        return None

    def send(self, mods, usage):
        return self.command("r " + report(mods, usage))

    def release(self):
        return self.command("r " + RELEASE)


class Board:
    def __init__(self, path, verbose):
        self.port = Lines(path, "board")
        self.verbose = verbose
        self.completions = 0

    def line(self, timeout):
        t, line = self.port.get(timeout)
        if line is not None:
            if "[e200-complete]" in line:
                self.completions += 1
            if self.verbose and not line.startswith("[e200-lat]"):
                print(f"board: {line}", file=sys.stderr)
        return t, line

    def wait_for(self, text, timeout):
        """(time, line) of the next line containing text, or (None, None)."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            t, line = self.line(0.1)
            if line is not None and text in line:
                return t, line
        return None, None

    def restart(self, kbd=None):
        if kbd is not None and board_port.is_bridge(self.port.s.port):
            # Through the bridge's keyboard port that kbd holds open: a second
            # opener would lose the answer to kbd's reader.
            kbd.command("run")
        else:
            board_port.restart(self.port.s)
        t0 = time.monotonic()
        t, _ = self.wait_for("first flush", 20)
        if t is None:
            raise SystemExit("the board did not start the editor")
        return t0, t


def type_keys(kbd, steps, wait, gap):
    for step in steps:
        if step == WAIT:
            time.sleep(wait)
            continue
        mods, usage, _ = step
        kbd.send(mods, usage)
        time.sleep(gap)
        kbd.release()
        time.sleep(gap)


def stats(values):
    v = sorted(values)

    def pct(p):
        return v[min(len(v) - 1, int(round(p / 100 * (len(v) - 1))))]
    return (f"n={len(v):3}  median {statistics.median(v):6.1f}  p90 {pct(90):6.1f}"
            f"  max {v[-1]:6.1f} ms")


def start_with_keyboard(board, kbd, quiet=False):
    """Restart the board and wait for the keyboard to connect. Returns the
    times: editor up, keyboard connected."""
    _, up = board.restart(kbd)
    t, line = board.wait_for("ble-kbd: keyboard \"", 30)
    if t is None:
        raise SystemExit("the keyboard did not connect within 30 s of the start")
    if not quiet:
        print(f"keyboard connected {t - up:.2f} s after the editor came up")
    return up, t


def press_measured(board, kbd, mods, usage):
    """Press and release one key; returns (total ms, board ms, ack ms), the
    total from the command leaving this machine to the board's line about
    the end of the flush arriving back."""
    t0, t_ack, _ = kbd.send(mods, usage)
    t, line = board.wait_for("[e200-lat]", 5)
    if t is None:
        raise SystemExit("no [e200-lat] line (is CONFIG_ESP200_LATENCY_TRACE on?)")
    on_board = int(line.split(": ", 1)[1].split(" us", 1)[0]) / 1000
    kbd.release()
    return (t - t0) * 1000, on_board, (t_ack - t0) * 1000


def cmd_latency(args, board, kbd):
    start_with_keyboard(board, kbd)
    time.sleep(2)  # let Wi-Fi and the rest of start-up settle
    for k in AI_TOGGLE_KEYS:  # completion off
        press_measured(board, kbd, *k)
    total, on_board, ack = [], [], []
    text = "the quick brown fox jumps over the lazy dog "
    for i in range(args.n):
        ch = text[i % len(text)]
        usage, shift = US[ch]
        a, b, c = press_measured(board, kbd, R_SHIFT if shift else 0, usage)
        total.append(a)
        on_board.append(b)
        ack.append(c)
        # A random gap, so that keys land anywhere in the connection interval.
        time.sleep(random.uniform(0.05, 0.15))
    rest = [a - b for a, b in zip(total, on_board)]
    print("key to display, measured on this machine:", stats(total))
    print("  report in to end of flush, on the board: ", stats(on_board))
    print("  the rest (USB both ways, the XIAO, BLE): ", stats(rest))
    print("  the XIAO's answer to a report (USB, sending):", stats(ack))
    if board.completions:
        print(f"warning: {board.completions} completion requests were made", file=sys.stderr)


def cmd_reconnect(args, board, kbd):
    up, conn = start_with_keyboard(board, kbd)
    time.sleep(2)
    for k in AI_TOGGLE_KEYS:  # completion off, if latency trace is on
        press_measured(board, kbd, *k)
    sleeps = args.sleep
    if kbd.zmk and sleeps:
        # ZMK cannot be told to stay quiet for a while.
        print("(the ZMK firmware: no quiet cases)")
        sleeps = []
    cases = [("drop", 0)] + [("sleep", s) for s in sleeps] + [("restart", 0)]
    for kind, secs in cases:
        for i in range(args.n):
            since = time.monotonic()
            if kind == "drop" and kbd.zmk:
                kbd.command("bt drop")
            elif kind == "drop":
                kbd.command("drop")
            elif kind == "sleep":
                kbd.command("adv 0")
                kbd.command("drop")
                time.sleep(secs)
                kbd.command("adv 1")
            else:
                restart_xiao(kbd)
            if kind == "restart" or kbd.zmk:
                # It advertises before its USB port is back, so count from
                # the reset: this includes its start-up. ZMK does not say
                # when it advertises; it does so as soon as the link is down.
                t_adv = since
            else:
                t_adv = kbd.wait_event("adv", 15, since)
                if t_adv is None:
                    raise SystemExit("the XIAO did not advertise again")
            t_found, _ = board.wait_for("keyboard (..:", 30)
            t_conn, line = board.wait_for("ble-kbd: keyboard \"", 30)
            if t_conn is None:
                raise SystemExit("the keyboard did not connect again")
            # The first key after connecting.
            total, _, _ = press_measured(board, kbd, 0, US["x"][0])
            press_measured(board, kbd, 0, NAMED["backspace"])
            label = {"drop": "drop", "sleep": f"quiet {secs:g} s",
                     "restart": "restart"}[kind]
            start = "reset" if kind == "restart" else "advertising"
            print(f"{label:10} {start:>11} to found {t_found - t_adv:5.2f} s,"
                  f" to connected {t_conn - t_adv:5.2f} s; first key {total:5.1f} ms")


def restart_xiao(kbd):
    """Restart the XIAO (as a keyboard switched off and on would); its USB
    ports go away and come back."""
    kbd.command("reset")
    if kbd.path == board_port.bridge_running():
        # The bridge's pty stays; the bridge opens the XIAO again when it is
        # back, and until then nothing answers.
        end = time.monotonic() + 20
        time.sleep(0.5)
        while time.monotonic() < end:
            kbd.port.write("\nst\n")
            t, line = kbd.port.get(0.5)
            while line is not None and not line.startswith("ok"):
                t, line = kbd.port.get(0.2)
            if line is not None:
                return
        raise SystemExit("the XIAO did not come back after its restart")
    kbd.port.close()
    end = time.monotonic() + 20
    while os.path.exists(kbd.path) and time.monotonic() < end:
        time.sleep(0.05)
    while time.monotonic() < end:
        try:
            kbd.port = Lines(kbd.path, "kbd")
            kbd.flush()
            return
        except Exception:
            time.sleep(0.2)
    raise SystemExit("the XIAO did not come back after its restart")


def cmd_install(args):
    drive = args.drive
    if not drive:
        found = [d for d in glob.glob(f"/media/{os.environ.get('USER', '*')}/*")
                 if os.path.exists(os.path.join(d, "boot_out.txt"))]
        if len(found) != 1:
            raise SystemExit("cannot tell which drive is the XIAO's; give --drive")
        drive = found[0]
    with open(os.path.join(drive, "boot_out.txt")) as f:
        head = f.read()
    if "XIAO nRF52840" not in head:
        raise SystemExit(f"{drive} is not a XIAO nRF52840 running CircuitPython")
    if not os.path.isdir(os.path.join(drive, "lib", "adafruit_ble")):
        raise SystemExit(f"{drive}/lib/adafruit_ble is missing: copy it from the library bundle")
    for name in ("boot.py", "code.py"):
        shutil.copy(os.path.join(HERE, "ble_kbd", name), os.path.join(drive, name))
    os.sync()
    print(f"copied to {drive}; reset the XIAO (boot.py runs only after a reset)")


def main():
    ap = argparse.ArgumentParser(description="A scripted BLE keyboard on a XIAO nRF52840.",
                                 epilog="The keys act for real on the board.")
    ap.add_argument("--kbd", help="the XIAO's data port (default: found by its name)")
    # With a bridge running, /dev/ttyACM0 may well be the PPK2 powering the
    # board, which cuts its output when a port is toggled on it.
    ap.add_argument("-p", "--port", default=board_port.bridge_paths()[0]
                    if board_port.bridge_running() else "/dev/ttyACM0",
                    help="the board's console (default: the bridge's while one runs, "
                         "else /dev/ttyACM0)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show both logs")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("install", help="copy the script to the XIAO's drive")
    p.add_argument("--drive", help="the XIAO's drive (default: found under /media)")
    sub.add_parser("status", help="what the XIAO says about its connection")
    sub.add_parser("forget", help="the XIAO drops the connection and erases its bonds")
    p = sub.add_parser("keys", help="type a key script")
    p.add_argument("script")
    p.add_argument("--wait", type=float, default=2.0, help="seconds a Wait pauses")
    p.add_argument("--gap", type=float, default=0.03, help="seconds between reports")
    p = sub.add_parser("latency", help="key to display over BLE (restarts the board)")
    p.add_argument("-n", type=int, default=100, help="keys to time (default %(default)s)")
    p = sub.add_parser("reconnect", help="time reconnections (restarts the board)")
    p.add_argument("-n", type=int, default=3, help="times each (default %(default)s)")
    p.add_argument("--sleep", type=float, nargs="*", default=[5, 30],
                   help="seconds the keyboard is quiet, not advertising (default 5 30)")
    args = ap.parse_args()

    if args.cmd == "install":
        cmd_install(args)
        return
    if args.cmd == "keys":
        try:
            steps = parse_script(args.script)
        except ScriptError as e:
            raise SystemExit(f"key script: {e}")
    kbd = Keyboard(args.kbd, args.verbose)
    if kbd.zmk and "mode=wireless" not in kbd.st and args.cmd != "status":
        raise SystemExit("the ZMK firmware is in its I2C mode: tools/zmk.py cmd 'mode wireless'")
    if args.cmd == "status":
        print(kbd.command("st")[2][3:])
    elif args.cmd == "forget":
        # ZMK forgets the active profile's bond only.
        kbd.command("bt clear" if kbd.zmk else "forget")
        print("the XIAO has no bonds now; the board still has its half"
              " (erase its nvs partition, or let it pair again within its pairing window)")
    elif args.cmd == "keys":
        type_keys(kbd, steps, args.wait, args.gap)
    else:
        board = Board(args.port, args.verbose)
        try:
            {"latency": cmd_latency, "reconnect": cmd_reconnect}[args.cmd](args, board, kbd)
        finally:
            board.port.close()
    kbd.port.close()


if __name__ == "__main__":
    main()
