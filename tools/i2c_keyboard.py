#!/usr/bin/env python3
"""A scripted keyboard on I2C for the device, on a Seeed XIAO nRF52840.

    python3 tools/i2c_keyboard.py flash             # build the sketch and put it on the XIAO
    python3 tools/i2c_keyboard.py status
    python3 tools/i2c_keyboard.py keys 'F9 "nihongo" Space Enter'
    python3 tools/i2c_keyboard.py latency -n 200     # key to display, over I2C
    python3 tools/i2c_keyboard.py gone -n 3          # the keyboard goes away and comes back
    python3 tools/i2c_keyboard.py circuitpython FILE # put CircuitPython back (for ble_keyboard.py)

The XIAO runs tools/i2c_kbd/i2c_kbd.ino (Seeed's nRF52 Arduino core), an
I2C target at 0x6D that queues the 8-byte boot reports it takes over USB
serial, in the register frame port/cores3/main/i2c_keyboard.c polls; see
the sketch. It is wired to the CoreS3-SE's Port A: SDA G2 to D4, SCL G1 to
D5, and ground (not the 5 V wire while the XIAO is powered from USB).

"flash" builds the sketch with arduino-cli and copies it to the XIAO's UF2
bootloader drive, getting there from CircuitPython (over its REPL) or from
the sketch (its "uf2" command) without a button. CircuitPython's files on
the XIAO's QSPI flash are kept; "circuitpython FILE" puts its firmware
back from a UF2 image (the bootloader's CURRENT.UF2, saved before the
first flash, or a download). The bootloader drive must mount without a
password prompt for either to work unattended.

"keys", "latency" and the key script are as in tools/ble_keyboard.py.
"latency" and "gone" restart the board and read its log (close idf.py
monitor first); "latency" needs CONFIG_ESP200_LATENCY_TRACE and switches
completion off with F1.

Needs pyserial, and arduino-cli with the Seeeduino:nrf52 core for "flash".
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ble_keyboard import (NAMED, US, R_SHIFT, Board, Keyboard, ScriptError,  # noqa: E402
                          parse_script, press_measured, stats, type_keys)

FQBN = "Seeeduino:nrf52:xiaonRF52840Sense"
UF2_FAMILY = "0xADA52840"
BOOT_LABEL = "XIAO-BOOT"


def xiao_ports():
    return sorted(glob.glob("/dev/serial/by-id/*XIAO_nRF52840*-if00"))


def ask(path, text, wait=0.5):
    """Send a line to a serial port and return what comes back."""
    import serial
    with serial.Serial(path, 115200, timeout=0.2) as s:
        s.write(text)
        time.sleep(wait)
        return s.read(4096).decode("utf-8", "replace")


def find_sketch_port():
    for p in xiao_ports():
        try:
            if "ok i2c" in ask(p, b"\nst\n"):
                return p
        except Exception:
            pass
    raise SystemExit("no XIAO running the I2C sketch (run 'flash' first)")


def boot_drive(timeout=30):
    """The mounted bootloader drive, waiting for it to appear. The desktop
    usually mounts it; if it has not a few seconds after the device came,
    mount it through udisks."""
    end = time.monotonic() + timeout
    dev = f"/dev/disk/by-label/{BOOT_LABEL}"
    seen = None
    while time.monotonic() < end:
        for d in glob.glob(f"/media/{os.environ.get('USER', '*')}/{BOOT_LABEL}*"):
            if os.path.exists(os.path.join(d, "INFO_UF2.TXT")):
                return d
        if os.path.exists(dev):
            seen = seen or time.monotonic()
            if time.monotonic() - seen > 3:
                subprocess.run(["udisksctl", "mount", "--no-user-interaction", "-b", dev],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                seen = time.monotonic()
        time.sleep(0.5)
    raise SystemExit(f"no {BOOT_LABEL} drive mounted (a password prompt on the desktop?)")


def to_bootloader():
    """Restart the XIAO into its UF2 bootloader from whatever it runs."""
    if glob.glob(f"/dev/disk/by-label/{BOOT_LABEL}"):
        return boot_drive()  # there already
    for p in xiao_ports():
        try:
            sketch = "ok i2c" in ask(p, b"\nst\n")
        except Exception:
            continue
        if sketch:
            try:
                ask(p, b"uf2\n")
            except Exception:
                pass  # the port goes away as it restarts
            return boot_drive()
    for p in xiao_ports():  # CircuitPython's REPL
        try:
            ask(p, b"\x03\x03\r", 0.8)
            ask(p, b"import microcontroller; microcontroller.on_next_reset("
                   b"microcontroller.RunMode.UF2); microcontroller.reset()\r")
        except Exception:
            pass  # the port goes away as it restarts
        return boot_drive()
    raise SystemExit("no XIAO found on USB")


def copy_uf2(path):
    drive = to_bootloader()
    with open(os.path.join(drive, "INFO_UF2.TXT")) as f:
        info = f.read()
    if "SoftDevice: S140 7.3.0" not in info:
        raise SystemExit(f"unexpected bootloader:\n{info}")
    # copyfile, not copy: the bootloader restarts once the data is in, and
    # setting the mode afterwards would fail on a file that has gone.
    shutil.copyfile(path, os.path.join(drive, os.path.basename(path)))
    os.sync()
    print(f"copied {os.path.basename(path)}; the XIAO restarts")


def cmd_flash(args):
    cli = shutil.which("arduino-cli") or os.path.expanduser("~/.local/bin/arduino-cli")
    core = os.path.expanduser("~/.arduino15/packages/Seeeduino/hardware/nrf52")
    versions = sorted(os.listdir(core)) if os.path.isdir(core) else []
    if not versions:
        raise SystemExit("the Seeeduino:nrf52 core is not installed")
    uf2conv = os.path.join(core, versions[-1], "tools", "uf2conv", "uf2conv.py")
    with tempfile.TemporaryDirectory() as tmp:
        # The core's build calls "python", and adafruit-nrfutil for a DFU
        # package that a UF2 copy does not need.
        os.symlink(sys.executable, os.path.join(tmp, "python"))
        env = dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"])
        out = os.path.join(tmp, "out")
        subprocess.run([cli, "compile", "-b", FQBN, "--warnings", "all",
                        "--build-property", "recipe.objcopy.zip.pattern=true",
                        "--output-dir", out, os.path.join(HERE, "i2c_kbd")],
                       check=True, env=env)
        uf2 = os.path.join(tmp, "i2c_kbd.uf2")
        subprocess.run([sys.executable, uf2conv, "-f", UF2_FAMILY, "-c", "-o", uf2,
                        os.path.join(out, "i2c_kbd.ino.hex")], check=True,
                       stdout=subprocess.DEVNULL)
        copy_uf2(uf2)
    end = time.monotonic() + 20
    while time.monotonic() < end:
        try:
            print(f"running: {find_sketch_port()}")
            return
        except SystemExit:
            time.sleep(1)
    raise SystemExit("the sketch did not come up")


def start_with_keyboard(board):
    """Restart the board; returns when the editor is up with the keyboard
    found (which is logged before the editor's first flush)."""
    s = board.port.s
    s.dtr = False
    s.rts = True
    time.sleep(0.1)
    s.rts = False
    t, _ = board.wait_for("i2c-kbd: keyboard at", 20)
    if t is None:
        raise SystemExit("the board did not find the keyboard on Port A")
    if board.wait_for("first flush", 20)[0] is None:
        raise SystemExit("the board did not start the editor")


def cmd_latency(args, board, kbd):
    start_with_keyboard(board)
    time.sleep(2)
    press_measured(board, kbd, 0, NAMED["f1"])  # completion off
    total, on_board, ack = [], [], []
    text = "the quick brown fox jumps over the lazy dog "
    import random
    for i in range(args.n):
        ch = text[i % len(text)]
        usage, shift = US[ch]
        a, b, c = press_measured(board, kbd, R_SHIFT if shift else 0, usage)
        total.append(a)
        on_board.append(b)
        ack.append(c)
        time.sleep(random.uniform(0.05, 0.15))
    rest = [a - b for a, b in zip(total, on_board)]
    print("key to display, measured on this machine:", stats(total))
    print("  report in to end of flush, on the board: ", stats(on_board))
    print("  the rest (USB both ways, the XIAO, I2C): ", stats(rest))
    print("  the XIAO's answer to a report (USB):     ", stats(ack))
    if board.completions:
        print(f"warning: {board.completions} completion requests were made", file=sys.stderr)


def cmd_gone(args, board, kbd):
    """Hold a key, take the keyboard away: the board must log it gone and
    stop the key's repeat; then it must find the keyboard again."""
    start_with_keyboard(board)
    time.sleep(2)
    for i in range(args.n):
        kbd.send(0, US["x"][0])  # held: repeats after 500 ms
        time.sleep(0.8)
        since = time.monotonic()
        kbd.command("gone %g" % args.secs, timeout=3)
        t_gone, _ = board.wait_for("i2c-kbd: keyboard gone", 3)
        if t_gone is None:
            raise SystemExit("the board did not see the keyboard go")
        t_back = kbd.wait_event("back", args.secs + 5, since)
        t_found, _ = board.wait_for("i2c-kbd: keyboard at", 5)
        if t_found is None or t_back is None:
            raise SystemExit("the board did not find the keyboard again")
        kbd.release()
        print(f"gone seen after {(t_gone - since) * 1000:5.0f} ms;"
              f" found again {(t_found - t_back) * 1000:5.0f} ms after it came back")
    # The held x repeated until the keyboard went: select back to the start
    # of the line and delete what it typed.
    kbd.send(R_SHIFT, NAMED["home"])
    kbd.release()
    kbd.send(0, NAMED["backspace"])
    kbd.release()


def main():
    ap = argparse.ArgumentParser(description="A scripted I2C keyboard on a XIAO nRF52840.",
                                 epilog="The keys act for real on the board.")
    ap.add_argument("--kbd", help="the XIAO's serial port (default: found by asking)")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="the board's console")
    ap.add_argument("-v", "--verbose", action="store_true", help="show both logs")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("flash", help="build the sketch and copy it to the XIAO")
    p = sub.add_parser("circuitpython", help="put a CircuitPython UF2 image back")
    p.add_argument("image")
    sub.add_parser("status", help="what the XIAO says")
    p = sub.add_parser("keys", help="type a key script")
    p.add_argument("script")
    p.add_argument("--wait", type=float, default=2.0, help="seconds a Wait pauses")
    p.add_argument("--gap", type=float, default=0.03, help="seconds between reports")
    p = sub.add_parser("latency", help="key to display over I2C (restarts the board)")
    p.add_argument("-n", type=int, default=100, help="keys to time (default %(default)s)")
    p = sub.add_parser("gone", help="the keyboard goes away with a key held (restarts the board)")
    p.add_argument("-n", type=int, default=3, help="times (default %(default)s)")
    p.add_argument("--secs", type=float, default=2.0, help="seconds away (default 2)")
    args = ap.parse_args()

    if args.cmd == "flash":
        cmd_flash(args)
        return
    if args.cmd == "circuitpython":
        copy_uf2(args.image)
        return
    if args.cmd == "keys":
        try:
            steps = parse_script(args.script)
        except ScriptError as e:
            raise SystemExit(f"key script: {e}")
    kbd = Keyboard(args.kbd or find_sketch_port(), args.verbose)
    try:
        if args.cmd == "status":
            print(kbd.command("st")[2][3:])
        elif args.cmd == "keys":
            type_keys(kbd, steps, args.wait, args.gap)
        else:
            board = Board(args.port, args.verbose)
            try:
                {"latency": cmd_latency, "gone": cmd_gone}[args.cmd](args, board, kbd)
            finally:
                board.port.close()
    finally:
        kbd.port.close()


if __name__ == "__main__":
    main()
