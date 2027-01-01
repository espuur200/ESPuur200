#!/usr/bin/env python3
"""A scripted keyboard on I2C for the device, on a Seeed XIAO nRF52840.

    python3 tools/i2c_keyboard.py flash             # build the sketch and put it on the XIAO
    python3 tools/i2c_keyboard.py status
    python3 tools/i2c_keyboard.py wake              # wake the board from deep standby
    python3 tools/i2c_keyboard.py keys 'Ctrl+Space "nihongo" Space Enter'
    python3 tools/i2c_keyboard.py latency -n 200     # key to display, over I2C
    python3 tools/i2c_keyboard.py gone -n 3          # the keyboard goes away and comes back
    python3 tools/i2c_keyboard.py burst --gap 0.02   # 600 keys, the screen against the simulator
    python3 tools/i2c_keyboard.py --keymap latency   # ZMK: through its keymap
    python3 tools/i2c_keyboard.py circuitpython FILE # put CircuitPython back (for ble_keyboard.py)
    python3 tools/i2c_keyboard.py bridge [--log FILE] # the board's UART console through the XIAO
    python3 tools/i2c_keyboard.py flash-board       # esptool through the bridge
    python3 tools/i2c_keyboard.py run               # restart the board through the bridge

The XIAO runs tools/i2c_kbd/i2c_kbd.ino (Seeed's nRF52 Arduino core), an
I2C target at 0x6D that queues the 8-byte boot reports it takes over USB
serial, in the register frame port/components/e200port/i2c_keyboard.c polls; see
the sketch. The keyboard's ZMK firmware (tools/zmk.py) speaks the same
protocol and is found too, so every command here but "flash" and "tab5"
works with either. It is wired to the CoreS3-SE's Port A: SDA G2 to D4, SCL G1 to
D5, and ground (not the 5 V wire while the XIAO is powered from USB).

"flash" builds the sketch with arduino-cli and copies it to the XIAO's UF2
bootloader drive, getting there from CircuitPython (over its REPL), from
the sketch or from the ZMK firmware (tools/zmk.py; their "uf2" commands)
without a button. CircuitPython's files on
the XIAO's QSPI flash are kept; "circuitpython FILE" puts its firmware
back from a UF2 image (the bootloader's CURRENT.UF2, saved before the
first flash, or a download). The bootloader drive must mount without a
password prompt for either to work unattended.

"keys", "latency" and the key script are as in tools/ble_keyboard.py.
"latency", "gone" and "burst" restart the board and read its log (close
idf.py monitor first); "latency" needs CONFIG_ESP200_LATENCY_TRACE,
switches completion off (Menu, Options, Text completion) and empties the note (drawing slows as the
note grows), and prints how long reports waited on the XIAO until the
board asked for them ("i2c wait", in both firmwares).

"burst" types 30 numbered lines of 20 keys (--gap after each key, none by
default), waits for the keyboard's queue to empty and the board to go
quiet, and compares the board's screen at the end and page by page from
the top with the simulator's (build/esp200-sim, 320x240) for the same keys,
by shade, or in black and white for a board that dumps 1 bit a pixel (it
needs Pillow to read the simulator's PNG); with the ZMK firmware it also
says how many reports a full queue replaced.

--keymap (the ZMK firmware only) presses key positions through its keymap,
modifiers first ("kbd press POS"), as scanned keys would be, instead of
queueing reports past it ("r"); the positions are read from the test
shield's keymap, keyboard/zmk-e200/boards/shields/e200_test.

"bridge" is for a board with no USB data connection (current measurements):
the board built with its console on UART0 (sdkconfig.bench_uart), and on
its M5-Bus G43 (TX) to the XIAO's D7, G44 (RX) to D6, RESET to D8 and G0 to
D9. It runs until stopped, and
makes two serial ports that stand in for the XIAO's one, so that the other
tools work as they do over USB:

    $XDG_RUNTIME_DIR/esp200-console   the board's console (-p for the tools)
    $XDG_RUNTIME_DIR/esp200-kbd       the sketch (found by this tool itself)

What arrives on the console port before a program opens it is dropped
then, so a program starts with what came after. A port that nobody
reads drops what does not fit. The tools restart the board through it
(tools/board_port.py: the XIAO pulses RESET where USB would use RTS).
"--log FILE" also writes each line from the board to FILE, with the time.

"flash-board" runs esptool on the bridge's console: the XIAO holds G0 low
across a reset, which starts the ROM loader, passes bytes unchanged, and
restarts the board when done. Run it from a shell with ESP-IDF's export.sh.

Needs pyserial, and arduino-cli with the Seeeduino:nrf52 core for "flash".
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import board_port  # noqa: E402
from board_port import bridge_paths, bridge_running  # noqa: E402
from ble_keyboard import (AI_TOGGLE_KEYS, NAMED, US, R_ALT, R_CTRL, R_SHIFT, Board, Keyboard,  # noqa: E402
                          ScriptError, parse_script, press_measured, stats, type_keys)
from device_screenshot import SHADE_RGB, Screen, is_hex, parse_head  # noqa: E402

FQBN = "Seeeduino:nrf52:xiaonRF52840Sense"
UF2_FAMILY = "0xADA52840"
BOOT_LABEL = "XIAO-BOOT"
# The Keyboard Board's bootloader, and the USB name of its firmware, which
# has nothing after "ESPuur200" but the serial number.
OWN_BOOT_LABEL = "E200-BOOT"
KEYMAP = os.path.join(HERE, "..", "keyboard", "zmk-e200", "boards", "shields", "e200_test",
                      "e200_test.keymap")
SIM = os.path.join(HERE, "..", "build", "esp200-sim")

# ZMK's names for keys (dt-bindings/zmk/keys.h) as HID usages, for those the
# test keymap has.
ZMK_USAGES = {c: 0x04 + i for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZ")}
ZMK_USAGES.update({f"N{d}": 0x1E + (d - 1) % 10 for d in range(10)})
ZMK_USAGES.update({f"F{i}": 0x3A + i - 1 for i in range(1, 11)})
ZMK_USAGES.update({f"F{i}": 0x68 + i - 13 for i in range(13, 25)})  # app keys, launcher, capture keys
ZMK_USAGES.update(ENTER=0x28, ESC=0x29, BSPC=0x2A, TAB=0x2B, SPACE=0x2C, MINUS=0x2D,
                  EQUAL=0x2E, LBKT=0x2F, RBKT=0x30, BSLH=0x31, SEMI=0x33, SQT=0x34,
                  GRAVE=0x35, COMMA=0x36, DOT=0x37, FSLH=0x38, HOME=0x4A, PG_UP=0x4B,
                  DEL=0x4C, END=0x4D, PG_DN=0x4E, RIGHT=0x4F, LEFT=0x50, DOWN=0x51, UP=0x52,
                  K_APP=0x65, INT1=0x87, INT2=0x88, INT3=0x89, INT4=0x8A, INT5=0x8B,
                  LANG1=0x90, LANG2=0x91, LANG5=0x94)
ZMK_MODS = {"LSHFT": R_SHIFT, "LCTRL": R_CTRL, "LALT": R_ALT}


def read_keymap(path, layer=0):
    """The bindings of a layer of a ZMK keymap in position order, each as
    (behaviour, parameter or None); [] when there is no such layer."""
    with open(path) as f:
        text = f.read()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    layers = re.findall(r"bindings\s*=\s*<(.*?)>\s*;", text, re.S)
    if not layers:
        raise SystemExit(f"no bindings in {path}")
    if layer >= len(layers):
        return []
    out = []
    for chunk in layers[layer].split("&")[1:]:
        words = chunk.split()
        out.append((words[0], words[1] if len(words) > 1 else None))
    return out


class ThroughKeymap:
    """The ZMK firmware typing through its keymap: each key of a report is a
    press of its position ("kbd press POS"), modifiers first, as a scanned
    key would be, rather than a report queued past the keymap ("r"). The
    positions come from the test shield's keymap. Everything else is the
    Keyboard's."""

    def __init__(self, kbd, path=KEYMAP):
        if not kbd.zmk:
            raise SystemExit("--keymap needs the ZMK firmware (tools/zmk.py)")
        self.kbd = kbd
        self.key, self.mod = {}, {}
        self.fn_pos, self.fn_key = None, {}  # Fn (&mo 1) and the keys behind it
        for pos, (behaviour, param) in enumerate(read_keymap(path)):
            if behaviour == "mo" and param == "1":
                self.fn_pos = pos
            if behaviour != "kp":
                continue
            if param in ZMK_MODS:
                self.mod.setdefault(ZMK_MODS[param], pos)
            elif param in ZMK_USAGES:
                self.key.setdefault(ZMK_USAGES[param], pos)
        for pos, (behaviour, param) in enumerate(read_keymap(path, 1)):
            if behaviour == "kp" and param in ZMK_USAGES and ZMK_USAGES[param] not in self.key:
                self.fn_key.setdefault(ZMK_USAGES[param], pos)
        self.held = []

    def __getattr__(self, name):
        return getattr(self.kbd, name)

    def press(self, pos):
        r = self.kbd.command(f"kbd press {pos}")
        self.held.append(pos)
        return r

    def send(self, mods, usage):
        for bit, pos in sorted(self.mod.items()):
            if mods & bit:
                self.press(pos)
                mods &= ~bit
        if mods:
            raise SystemExit(f"no modifier 0x{mods:02x} in the keymap")
        if usage in self.fn_key and self.fn_pos is not None:
            self.press(self.fn_pos)
            return self.press(self.fn_key[usage])
        if usage not in self.key:
            raise SystemExit(f"no key for usage 0x{usage:02x} in the keymap")
        return self.press(self.key[usage])

    def release(self):
        r = None
        while self.held:
            r = self.kbd.command(f"kbd release {self.held.pop()}")
        return r


def xiao_ports():
    return sorted(glob.glob("/dev/serial/by-id/*XIAO_nRF52840*-if00"))


def ask(path, text, wait=0.5):
    """Send a line to a serial port and return what comes back."""
    import serial
    with serial.Serial(path, 115200, timeout=0.2) as s:
        s.write(text)
        time.sleep(wait)
        return s.read(4096).decode("utf-8", "replace")


def zmk_ports():
    """The ZMK firmware's command port (tools/zmk.py): a CDC interface of a
    device named ESPuur200; -if00 is its Zephyr console."""
    return sorted(glob.glob("/dev/serial/by-id/usb-*ESP*200*-if0[1-9]"))


def is_own_board(path):
    """Whether a port of zmk_ports() is the Keyboard Board's (ESPuur200), not
    a XIAO's (ESPuur200 test, ESPuur200 LXM5x5)."""
    return re.search(r"_ESPuur200_[0-9A-F]+-if", os.path.basename(path)) is not None


def find_sketch_port():
    """The port of the XIAO's keyboard firmware: the sketch, or the ZMK
    firmware, which speaks the sketch's protocol (keyboard/zmk-e200,
    src/bench.c) apart from the Tab5 Keyboard."""
    bridged = bridge_running()
    if bridged:
        return bridged
    for p in xiao_ports():
        try:
            if "ok i2c" in ask(p, b"\nst\n"):
                return p
        except Exception:
            pass
    for p in zmk_ports():
        try:
            if "ok zmk" in ask(p, b"\nst\n"):
                return p
        except Exception:
            pass
    raise SystemExit("no XIAO running the I2C sketch or the ZMK firmware (run 'flash' first)")


def boot_drive(timeout=30, label=BOOT_LABEL):
    """The mounted bootloader drive, waiting for it to appear. The desktop
    usually mounts it; if it has not a few seconds after the device came,
    mount it through udisks."""
    end = time.monotonic() + timeout
    dev = f"/dev/disk/by-label/{label}"
    seen = None
    while time.monotonic() < end:
        for d in glob.glob(f"/media/{os.environ.get('USER', '*')}/{label}*"):
            if os.path.exists(os.path.join(d, "INFO_UF2.TXT")):
                return d
        if os.path.exists(dev):
            seen = seen or time.monotonic()
            if time.monotonic() - seen > 3:
                subprocess.run(["udisksctl", "mount", "--no-user-interaction", "-b", dev],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                seen = time.monotonic()
        time.sleep(0.5)
    raise SystemExit(f"no {label} drive mounted (a password prompt on the desktop?)")


def own_board_to_bootloader():
    """Restart the Keyboard Board into its UF2 bootloader."""
    if glob.glob(f"/dev/disk/by-label/{OWN_BOOT_LABEL}"):
        return boot_drive(label=OWN_BOOT_LABEL)  # there already
    for p in filter(is_own_board, zmk_ports()):
        try:
            if "ok zmk" not in ask(p, b"\nst\n"):
                continue
        except Exception:
            continue
        try:
            ask(p, b"uf2\n")
        except Exception:
            pass  # the port goes away as it restarts
        return boot_drive(label=OWN_BOOT_LABEL)
    raise SystemExit("no Keyboard Board found on USB")


def to_bootloader():
    """Restart the XIAO into its UF2 bootloader from whatever it runs."""
    if bridge_running():
        raise SystemExit("stop the bridge first")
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
    # The ZMK firmware (tools/zmk.py): its command port is named ESPuur200.
    for p in zmk_ports():
        if is_own_board(p):
            continue
        try:
            zmk = "ok zmk" in ask(p, b"\nst\n")
        except Exception:
            continue
        if zmk:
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


def copy_uf2(path, own_board=False):
    if own_board and bridge_running():
        raise SystemExit("stop the bridge first")
    drive = own_board_to_bootloader() if own_board else to_bootloader()
    with open(os.path.join(drive, "INFO_UF2.TXT")) as f:
        info = f.read()
    if "SoftDevice: S140 7.3.0" not in info:
        raise SystemExit(f"unexpected bootloader:\n{info}")
    # copyfile, not copy: the bootloader restarts once the data is in, and
    # setting the mode afterwards would fail on a file that has gone.
    shutil.copyfile(path, os.path.join(drive, os.path.basename(path)))
    os.sync()
    print(f"copied {os.path.basename(path)}; the keyboard restarts")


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
        # Serial1's receive buffer holds the board's console for 90 ms at
        # the bridge's 460800 baud rather than 1.4 ms.
        big = "-DSERIAL_BUFFER_SIZE=4096"
        subprocess.run([cli, "compile", "-b", FQBN, "--warnings", "all",
                        "--build-property", "recipe.objcopy.zip.pattern=true",
                        "--build-property", f"compiler.c.extra_flags={big}",
                        "--build-property", f"compiler.cpp.extra_flags={big}",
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


IN_OPEN = 0x20


class Pty:
    """One of the bridge's ports: a pty whose other end a tool opens."""

    def __init__(self, link, libc, ino):
        import pty
        import tty
        self.master, self.slave = pty.openpty()
        # Raw, and held open here: a program that opens it next gets no
        # echo (it would send the board's log back as keys) and no EIO.
        tty.setraw(self.slave)
        os.set_blocking(self.master, False)
        self.name = os.ttyname(self.slave)
        self.link = link
        if os.path.lexists(link):
            os.unlink(link)
        os.symlink(self.name, link)
        self.wd = libc.inotify_add_watch(ino, self.name.encode(), IN_OPEN)
        self.dropped = 0

    def write(self, data):
        try:
            os.write(self.master, data)
        except BlockingIOError:
            self.dropped += len(data)  # nobody reads it

    def opened(self):
        """A program opened it: what waited for a reader is old."""
        import termios
        termios.tcflush(self.slave, termios.TCIFLUSH)

    def close(self):
        if os.path.islink(self.link) and os.readlink(self.link) == self.name:
            os.unlink(self.link)
        os.close(self.master)
        os.close(self.slave)


def open_bridged(path):
    """The XIAO's port with the bridge switched on in the sketch."""
    import serial
    s = serial.Serial(path, 115200, timeout=0)
    s.write(b"\nbridge 1\n")
    end = time.monotonic() + 2
    seen = b""
    while time.monotonic() < end:
        seen += s.read(4096)
        if b"\x1eok bridge 1" in seen:
            return s
        time.sleep(0.02)
    s.close()
    raise SystemExit("the sketch did not switch the bridge on (run 'flash' for the new one)")


def cmd_bridge(args):
    import ctypes
    import select
    import signal
    import serial
    if bridge_running():
        raise SystemExit("a bridge runs already")
    console_link, kbd_link, pidfile = bridge_paths()
    path = args.kbd or find_sketch_port()
    s = open_bridged(path)
    libc = ctypes.CDLL(None, use_errno=True)
    ino = libc.inotify_init1(os.O_NONBLOCK)
    console = Pty(console_link, libc, ino)
    kbd = Pty(kbd_link, libc, ino)
    with open(pidfile, "w") as f:
        f.write(str(os.getpid()))
    log = open(args.log, "a", buffering=1) if args.log else None
    print(f"board console: {console_link}\nsketch:        {kbd_link}", flush=True)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    in_line, escape, line, board_line = False, False, b"", b""
    try:
        while True:
            fds = [console.master, kbd.master, ino] + ([s.fileno()] if s else [])
            ready, _, _ = select.select(fds, [], [], 1.0)
            if s is None:  # the XIAO went (a reset): wait for it to come back
                try:
                    s = open_bridged(path)
                    print("the XIAO is back", file=sys.stderr)
                except (OSError, serial.SerialException, SystemExit):
                    pass
                continue
            if ino in ready:
                buf = os.read(ino, 4096)
                while len(buf) >= 16:
                    wd = int.from_bytes(buf[0:4], "little")
                    n = int.from_bytes(buf[12:16], "little")
                    buf = buf[16 + n:]
                    for p in (console, kbd):
                        if p.wd == wd:
                            p.opened()
            try:
                if s.fileno() in ready:
                    data = s.read(s.in_waiting or 1)
                    board = bytearray()
                    for b in data:
                        if escape:  # 0x1E twice is the board's; once, a line of the sketch's
                            escape = False
                            if b == 0x1E:
                                board.append(b)
                                continue
                            in_line = True
                        if in_line:
                            line += bytes([b])
                            if b == 0x0A:
                                kbd.write(line)
                                in_line, line = False, b""
                        elif b == 0x1E:
                            escape = True
                        else:
                            board.append(b)
                    if board:
                        console.write(bytes(board))
                        if log:
                            board_line += bytes(board)
                            while b"\n" in board_line:
                                one, board_line = board_line.split(b"\n", 1)
                                text = one.decode("utf-8", "replace").rstrip("\r")
                                log.write(time.strftime("%H:%M:%S ") + text + "\n")
                if console.master in ready:
                    try:
                        data = os.read(console.master, 4096)
                    except BlockingIOError:
                        data = b""
                    for i in range(0, len(data), 255):
                        part = data[i:i + 255]
                        s.write(bytes([0x1F, len(part)]) + part)
                if kbd.master in ready:
                    try:
                        s.write(os.read(kbd.master, 4096))
                    except BlockingIOError:
                        pass
            except (OSError, serial.SerialException):
                print("the XIAO went away; waiting for it", file=sys.stderr)
                try:
                    s.close()
                except Exception:
                    pass
                s, in_line, escape, line = None, False, False, b""
    except KeyboardInterrupt:
        pass
    finally:
        if s:
            try:
                s.write(b"\nbridge 0\n")
                s.close()
            except Exception:
                pass
        console.close()
        kbd.close()
        if os.path.exists(pidfile):
            os.unlink(pidfile)
        for p in (console, kbd):
            if p.dropped:
                print(f"{p.link}: {p.dropped} bytes dropped with nobody reading",
                      file=sys.stderr)


def cmd_flash_board(args):
    """esptool through the bridge: the board into its ROM loader by G0 and
    RESET, the bridge's bytes passed as they are, then a restart."""
    console = bridge_paths()[0]
    if not bridge_running():
        raise SystemExit("start the bridge first")
    build = os.path.abspath(args.build)
    if not os.path.exists(os.path.join(build, "flash_args")):
        raise SystemExit(f"no flash_args in {build} (build it first)")
    env_py = os.path.join(os.environ.get("IDF_PYTHON_ENV_PATH", ""), "bin", "python")
    esptool = [env_py, "-m", "esptool"] if os.path.exists(env_py) else ["esptool.py"]
    rates = [args.baud] + ([115200] if args.baud != 115200 else [])
    try:
        board_port.sketch_command("raw 1")
        for rate in rates:
            board_port.sketch_command(f"baud {rate}")
            board_port.sketch_command("boot")
            time.sleep(0.3)
            # The ROM finds the baud rate from esptool's first packets; -b
            # is what the pty is set to, which the XIAO does not see.
            r = subprocess.run(esptool + ["--chip", "esp32s3", "-p", console, "-b", str(rate),
                                          "--before", "no-reset", "--after", "no-reset",
                                          "write-flash", "@flash_args"], cwd=build)
            if r.returncode == 0:
                break
            print(f"esptool failed at {rate} baud", file=sys.stderr)
        else:
            raise SystemExit("flashing through the bridge failed")
    finally:
        # Right after esptool the XIAO has once answered the first command
        # with an error and garbled text (2026-11-19); the same command then
        # worked, so it is tried once more.
        try:
            board_port.sketch_command("raw 0")
        except SystemExit as e:
            print(f"{e}; trying again", file=sys.stderr)
            time.sleep(0.5)
            board_port.sketch_command("raw 0")
        board_port.sketch_command("baud 460800")
        board_port.sketch_command("run")
    print("flashed; the board restarts")


def start_with_keyboard(board, kbd):
    """Restart the board; returns when the editor is up with the keyboard
    found. The keyboard is usually logged before the editor's first flush,
    but after it when the first probe misses and the next, a second later,
    finds it."""
    if board_port.is_bridge(board.port.s.port):
        # Through kbd, whose reader would take the answer from another
        # opener of the bridge's port.
        kbd.command("run")
    else:
        board_port.restart(board.port.s)
    want = {"i2c-kbd: keyboard at": "the board did not find the keyboard on Port A",
            "first flush": "the board did not start the editor"}
    end = time.monotonic() + 20
    while want and time.monotonic() < end:
        _, line = board.line(0.1)
        for text in [t for t in want if line is not None and t in line]:
            del want[text]
    if want:
        raise SystemExit(next(iter(want.values())))


def cmd_latency(args, board, kbd):
    start_with_keyboard(board, kbd)
    time.sleep(2)
    for k in AI_TOGGLE_KEYS:  # completion off
        press_measured(board, kbd, *k)
    # The note emptied: drawing takes longer the more text the note holds,
    # and each run would add to what the last left.
    for mods, usage in ((R_CTRL, US["a"][0]), (0, NAMED["backspace"])):
        kbd.send(mods, usage)
        kbd.release()
    time.sleep(0.5)
    while board.line(0)[0] is not None:
        pass
    kbd.command("i2c wait")  # its count starts here (both firmwares)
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
    # Reports (presses and releases) from queued to asked for at 0x70.
    print("  queued to read by the board, on the XIAO:", kbd.command("i2c wait")[2][3:])
    if board.completions:
        print(f"warning: {board.completions} completion requests were made", file=sys.stderr)


def cmd_gone(args, board, kbd):
    """Hold a key, take the keyboard away: the board must log it gone and
    stop the key's repeat; then it must find the keyboard again."""
    start_with_keyboard(board, kbd)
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


def link_counts(kbd):
    """The ZMK firmware's I2C link counts ("i2c st"): queued now, reports
    queued in all, replaced in all (a full queue's newest)."""
    if not kbd.zmk:
        return None
    text = kbd.command("i2c st")[2]
    return {k: int(v) for k, v in re.findall(r"\b(queued|reports|replaced)=(\d+)", text)}


def dump_screen(board, timeout=10):
    """The board's screen (CONFIG_ESP200_SCREEN_DUMP) over the console that
    board reads already, as a device_screenshot.Screen."""
    while board.line(0)[0] is not None:
        pass
    board.port.write("\x1d")
    head, rows = None, []
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        _, line = board.port.get(0.2)
        if line is None:
            continue
        if head is None:
            if line.startswith("[e200-screen ") and not line.startswith("[e200-screen end"):
                if line.startswith("[e200-screen none"):
                    raise SystemExit(f"no screen: {line}")
                head = parse_head(line)
            continue
        if line.startswith("[e200-screen end fnv1a="):
            return Screen.checked(head, rows, int(line[23:-1], 16))
        if is_hex(line):
            rows.append(bytes.fromhex(line))
    raise ValueError("no screen dump")


def sim_screen(script, tmp):
    """The simulator's screen for the same panel after a key script, as a
    2-bit Screen (its PNG is in the four shades)."""
    from PIL import Image

    out = os.path.join(tmp, "sim.png")
    subprocess.run([SIM, "--display", "320x240", "--no-config", "--no-dict", "--no-session",
                    "--root", tmp, "--screenshot", out, "--keys", script], check=True,
                   stdout=subprocess.DEVNULL)
    img = Image.open(out).convert("RGB")
    w, h = img.size
    shade = {c: i for i, c in enumerate(SHADE_RGB)}
    px = list(img.getdata())
    rows = []
    for y in range(h):
        row = bytearray((w + 3) // 4)
        for x in range(w):
            row[x >> 2] |= shade[px[y * w + x]] << (6 - 2 * (x & 3))
        rows.append(bytes(row))
    return Screen(w, h, 2, rows)


def same_row(board, sim, y):
    """Whether row y looks the same on the board and in the simulator: in
    black and white for a 1-bit board, by shade otherwise."""
    if board.bits == 1:
        return board.mono_row(y) == sim.mono_row(y)
    return board.shade_row(y) == sim.shade_row(y)


def burst_lines(n):
    """n lines of 19 characters, each with its number, a capital and a comma;
    with Enter, 20 keys a line."""
    alpha = "abcdefghijklmnopqrstuvwxyz"
    lines = []
    for i in range(n):
        word = (alpha[i % 26:] + alpha)[:15]
        lines.append(f"{i + 1:02d} {word[0].upper()}{word[1:]},")
    return lines


def cmd_burst(args, board, kbd):
    """Type n lines as fast as the keyboard takes them, then compare the
    board's screen, page by page, with the simulator's for the same keys."""
    if not os.path.exists(SIM):
        raise SystemExit(f"no simulator at {SIM} (cmake --build build)")
    start_with_keyboard(board, kbd)
    time.sleep(2)
    # Completion off, and the note emptied.
    for mods, usage in AI_TOGGLE_KEYS + ((R_CTRL, US["a"][0]), (0, NAMED["backspace"])):
        kbd.send(mods, usage)
        kbd.release()
    time.sleep(0.5)
    lines = burst_lines(args.lines)
    keys = []
    for line in lines:
        keys += [(R_SHIFT if US[c][1] else 0, US[c][0]) for c in line]
        keys.append((0, NAMED["enter"]))
    before = link_counts(kbd)
    t0 = time.monotonic()
    for mods, usage in keys:
        kbd.send(mods, usage)
        kbd.release()
        if args.gap:
            time.sleep(args.gap)
    sent = time.monotonic() - t0
    # Until the keyboard's queue is empty and the board has gone quiet.
    end = time.monotonic() + 60
    while before is not None and link_counts(kbd)["queued"] and time.monotonic() < end:
        time.sleep(0.1)
    last = time.monotonic()
    while time.monotonic() - last < 1.0 and time.monotonic() < end:
        if board.line(0.1)[0] is not None:
            last = time.monotonic()
    done = time.monotonic() - t0
    print(f"{len(keys)} keys sent in {sent:.2f} s ({len(keys) / sent:.0f} a second);"
          f" the board quiet {done - sent:.2f} s after the last")
    # Past the recovery copy of the unsaved text, written 2 s after the
    # last change: keys wait while it is written (up to 0.9 s for these
    # lines), and a page key in that time would miss its screen dump.
    time.sleep(2.5)
    if before is not None:
        after = link_counts(kbd)
        print(f"keyboard: {after['reports'] - before['reports']} reports queued,"
              f" {after['replaced'] - before['replaced']} replaced in a full queue")
    # The same keys in the simulator; then pages from the start.
    text = " ".join(f'"{line}" Enter' for line in lines)
    views = [("end", "")] + [(f"page {i + 1}", "Ctrl+Home" + " PgDn" * i)
                             for i in range((args.lines + 9) // 10)]
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, nav in views:
            if nav:
                for word in nav.split():
                    mods, usage = (R_CTRL, NAMED["home"]) if word == "Ctrl+Home" else \
                        (0, NAMED["pgdn"])
                    kbd.send(mods, usage)
                    kbd.release()
                time.sleep(0.3)
            for attempt in range(3):
                try:
                    got = dump_screen(board)
                    break
                except ValueError as e:
                    print(f"screen dump: {e}; asking again", file=sys.stderr)
            else:
                raise SystemExit("no good screen dump in three tries")
            # The simulator has no completion to switch off.
            want = sim_screen(f"{text} {nav}", tmp)
            # The title bar says "Recovered" and the like on the board; the
            # rows below it are the text.
            differ = [y for y in range(args.skip_top, got.h) if not same_row(got, want, y)]
            if args.save:
                from device_screenshot import save
                for who, screen in (("board", got), ("sim", want)):
                    save(f"{args.save}-{name.replace(' ', '')}-{who}.png", screen)
            if differ:
                bad += 1
                print(f"{name}: rows {differ[0]}-{differ[-1]} differ from the simulator's")
            else:
                print(f"{name}: the same as the simulator's")
    if bad:
        raise SystemExit(f"{bad} of {len(views)} screens differ")


def cmd_tab5(args, kbd):
    """Play the Tab5 Keyboard: 'on' or 'off', or key events as ROW.COL (a
    press and release), +ROW.COL (press) and -ROW.COL (release), rows 0-4
    and columns 0-13 of its matrix (Sym 3.0, Aa 3.1, Ctrl 4.0, Alt 4.1)."""
    for item in args.events:
        if item in ("on", "off"):
            kbd.command("tab5 %d" % (item == "on"))
            continue
        m = re.fullmatch(r"([+-]?)([0-4])\.(\d{1,2})", item)
        if not m or int(m.group(3)) > 13:
            raise SystemExit(f"not a key event: {item}")
        code = int(m.group(2)) << 4 | int(m.group(3))
        for down in ((True, False) if not m.group(1) else (m.group(1) == "+",)):
            kbd.command("k %02X" % (code | (0x80 if down else 0)))
            time.sleep(args.gap)


def main():
    ap = argparse.ArgumentParser(description="A scripted I2C keyboard on a XIAO nRF52840.",
                                 epilog="The keys act for real on the board.")
    ap.add_argument("--kbd", help="the XIAO's serial port (default: found by asking)")
    # With a bridge running, /dev/ttyACM0 may well be the PPK2 powering the
    # board, which cuts its output when a port is toggled on it.
    ap.add_argument("-p", "--port", default=bridge_paths()[0] if bridge_running()
                    else "/dev/ttyACM0",
                    help="the board's console (default: the bridge's while one runs, "
                         "else /dev/ttyACM0)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show both logs")
    ap.add_argument("--keymap", action="store_true",
                    help="with the ZMK firmware: press key positions through its keymap"
                         " (the test shield's) rather than queue reports past it")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("flash", help="build the sketch and copy it to the XIAO")
    p = sub.add_parser("circuitpython", help="put a CircuitPython UF2 image back")
    p.add_argument("image")
    sub.add_parser("status", help="what the XIAO says")
    sub.add_parser("wake", help="pull the interrupt line low: the board wakes from deep standby")
    p = sub.add_parser("keys", help="type a key script")
    p.add_argument("script")
    p.add_argument("--wait", type=float, default=2.0, help="seconds a Wait pauses")
    p.add_argument("--gap", type=float, default=0.03, help="seconds between reports")
    p = sub.add_parser("latency", help="key to display over I2C (restarts the board)")
    p.add_argument("-n", type=int, default=100, help="keys to time (default %(default)s)")
    p = sub.add_parser("bridge", help="the board's UART console through the XIAO (runs until stopped)")
    p.add_argument("--log", help="also write the board's lines to this file, with the time")
    p = sub.add_parser("flash-board", help="flash the board through the bridge (esptool)")
    p.add_argument("--build", default=os.path.join(HERE, "..", "port", "cores3", "build-uart"),
                   help="the build directory (default: port/cores3/build-uart)")
    p.add_argument("--baud", type=int, default=460800,
                   help="tried first, then 115200 (default %(default)s)")
    sub.add_parser("run", help="restart the board through the bridge (its RESET)")
    p = sub.add_parser("tab5", help="play the Tab5 Keyboard: on, off, or key events ROW.COL, +ROW.COL, -ROW.COL")
    p.add_argument("events", nargs="+")
    p.add_argument("--gap", type=float, default=0.03, help="seconds between events")
    p = sub.add_parser("gone", help="the keyboard goes away with a key held (restarts the board)")
    p.add_argument("-n", type=int, default=3, help="times (default %(default)s)")
    p.add_argument("--secs", type=float, default=2.0, help="seconds away (default 2)")
    p = sub.add_parser("burst", help="type lines as fast as the keyboard takes them and compare"
                                     " the screen with the simulator's (restarts the board)")
    p.add_argument("--lines", type=int, default=30, help="lines of 20 keys (default %(default)s)")
    p.add_argument("--gap", type=float, default=0.0, help="seconds after each key (default 0)")
    p.add_argument("--skip-top", type=int, default=20,
                   help="rows of the title bar left out of the comparison (default %(default)s)")
    p.add_argument("--save", metavar="PREFIX", help="save each screen, board's and simulator's")
    args = ap.parse_args()

    if args.cmd == "flash":
        cmd_flash(args)
        return
    if args.cmd == "circuitpython":
        copy_uf2(args.image)
        return
    if args.cmd == "bridge":
        cmd_bridge(args)
        return
    if args.cmd == "flash-board":
        cmd_flash_board(args)
        return
    if args.cmd == "run":
        board_port.sketch_command("run")
        return
    if args.cmd == "keys":
        try:
            steps = parse_script(args.script)
        except ScriptError as e:
            raise SystemExit(f"key script: {e}")
    kbd = Keyboard(args.kbd or find_sketch_port(), args.verbose)
    if args.keymap:
        kbd = ThroughKeymap(kbd)
    try:
        if args.cmd == "status":
            print(kbd.command("st")[2][3:])
        elif args.cmd == "wake":
            kbd.command("wake")
        elif args.cmd == "keys":
            type_keys(kbd, steps, args.wait, args.gap)
        elif args.cmd == "tab5":
            cmd_tab5(args, kbd)
        else:
            board = Board(args.port, args.verbose)
            try:
                {"latency": cmd_latency, "gone": cmd_gone,
                 "burst": cmd_burst}[args.cmd](args, board, kbd)
            finally:
                board.port.close()
    finally:
        kbd.port.close()


if __name__ == "__main__":
    main()
