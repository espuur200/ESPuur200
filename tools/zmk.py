#!/usr/bin/env python3
"""The keyboard firmware: ZMK with ESPuur200's module, on a XIAO nRF52840 or
the Keyboard Board.

    python3 tools/zmk.py setup          # west workspace in keyboard/, patches applied
    python3 tools/zmk.py build          # keyboard/build/zephyr/zmk.uf2
    python3 tools/zmk.py flash          # build, then copy it to the XIAO's UF2 bootloader
    python3 tools/zmk.py bootloader     # the Keyboard Board's UF2 bootloader
    python3 tools/zmk.py st             # what the firmware says over its command port
    python3 tools/zmk.py cmd 'LINE'     # one command line, its answer printed
    python3 tools/zmk.py tap POS [POS ...]   # press and release key positions

"setup" makes a venv with west (~/.local/share/esp200/zmk-venv) if there is
none, runs `west init -l keyboard/config` once and `west update`, installs
Zephyr's Python requirements into the venv, and applies keyboard/patches/
over the pinned ZMK commit, and keyboard/patches/zephyr/ over ZMK's Zephyr,
as commits of their own (a later `setup` drops them, goes back to the pins
and applies them again). The toolchain is
Zephyr SDK 0.16.9 with only the ARM toolchain, in
~/.local/share/esp200/zephyr-sdk-0.16.9 (its minimal tarball, then
`./setup.sh -h -c -t arm-zephyr-eabi`).

"build" builds for xiao_ble/nrf52840/zmk with the shield in
keyboard/zmk-e200/boards/shields (e200_test by default, or `--shield
lxm5x5` for the LXMechKey5x5 Xiao prototype) and the module
keyboard/zmk-e200, in keyboard/build (keyboard/build-SHIELD for a shield
other than e200_test); `--pristine` starts the build directory over.
`--board` builds for the project's own Keyboard Board instead
(e200_keyboard/nrf52840/zmk, no shield), in keyboard/build-e200_keyboard.

"flash" gets the XIAO into its UF2 bootloader from whatever it runs (this
firmware's "uf2" command, the I2C sketch's, or CircuitPython's REPL, as
tools/i2c_keyboard.py does) and copies the image. `i2c_keyboard.py flash`
puts the sketch back the same way. `flash --board` goes only to a device
named plain "ESPuur200", and without it never to one: every nRF52840's
bootloader takes the other's image. A new Keyboard Board needs its
bootloader put in over SWD first (docs/dev/hardware/Dev-Keyboard-Firmware.md).

"bootloader" builds that one: the Adafruit nRF52 UF2 bootloader with the
board definition in keyboard/bootloader/e200_keyboard, into
keyboard/build-bootloader. Its source is not in this repository; the command
says how to get it when it is missing. It writes nothing to a board.

The firmware's command port is a USB serial port beside its HID keyboard:
lines in, one line out starting with "ok" or "err" (the I2C sketch's
convention and commands, so tools/i2c_keyboard.py drives it as it drives the
sketch, its bridge included). While that bridge runs, the commands here go
through its pty. "tap" presses positions through ZMK's keymap, so the keys go
wherever ZMK sends them: over I2C to the board in I2C mode, otherwise over
BLE (the bench build drops what would go over USB, so keys never reach the
computer the XIAO is plugged into).
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
WS = os.path.join(ROOT, "keyboard")
sys.path.insert(0, HERE)

DATA = os.path.expanduser("~/.local/share/esp200")
VENV = os.path.join(DATA, "zmk-venv")
SDK = os.path.join(DATA, "zephyr-sdk-0.16.9")
BOARD = "xiao_ble/nrf52840/zmk"
OWN_BOARD = "e200_keyboard"
BUILD = os.path.join(WS, "build")
BOOTLOADER_TAG = "0.11.0"
BOOTLOADER_URL = "https://github.com/adafruit/Adafruit_nRF52_Bootloader.git"
BOOTLOADER_SRC = os.path.join(DATA, "nrf52-bootloader", "src")


def target(args):
    """What to build: a shield for the XIAO, or the Keyboard Board."""
    return OWN_BOARD if args.board else args.shield


def build_dir(shield):
    """keyboard/build for the bench's e200_test, keyboard/build-SHIELD for
    the others, so that building one does not throw away another."""
    return BUILD if shield == "e200_test" else f"{BUILD}-{shield}"


def uf2_path(shield):
    return os.path.join(build_dir(shield), "zephyr", "zmk.uf2")
# Identity for the patch commits, which stay in the git-ignored checkout.
GIT_ID = ["-c", "user.name=esp200", "-c", "user.email=esp200@invalid"]


def west(*args, **kw):
    exe = os.path.join(VENV, "bin", "west")
    env = dict(os.environ, ZEPHYR_SDK_INSTALL_DIR=SDK,
               PATH=os.path.join(VENV, "bin") + os.pathsep + os.environ["PATH"])
    env.pop("ZEPHYR_BASE", None)
    return subprocess.run([exe, *args], cwd=WS, env=env, check=True, **kw)


def manifest_revision():
    out = west("list", "-f", "{revision}", "zmk", stdout=subprocess.PIPE, text=True)
    return out.stdout.strip()


def apply_patches(project, folder):
    """keyboard/patches/FOLDER/*.patch over the project's checkout; the
    number applied."""
    patches = sorted(glob.glob(os.path.join(WS, "patches", folder, "*.patch")))
    if patches:
        subprocess.run(["git", *GIT_ID, "-C", os.path.join(WS, project), "am", "-q",
                        "--keep-cr", *patches], check=True)
    return len(patches)


def cmd_setup(args):
    if not os.path.exists(os.path.join(VENV, "bin", "west")):
        subprocess.run([sys.executable, "-m", "venv", VENV], check=True)
        subprocess.run([os.path.join(VENV, "bin", "pip"), "-q", "install", "west"], check=True)
    if not os.path.isdir(os.path.join(SDK, "arm-zephyr-eabi")):
        raise SystemExit(f"no Zephyr SDK with the ARM toolchain in {SDK} (see --help)")
    if not os.path.isdir(os.path.join(WS, ".west")):
        west("init", "-l", "config")
    zmk = os.path.join(WS, "zmk")
    if os.path.isdir(zmk):
        # Back to the pin, without the patch commits, before west looks.
        subprocess.run(["git", "-C", zmk, "checkout", "-q", "--detach",
                        manifest_revision()], check=True)
    zephyr = os.path.join(WS, "zephyr")
    if os.path.isdir(zephyr):
        # Its pin is a branch, which west keeps as manifest-rev.
        subprocess.run(["git", "-C", zephyr, "checkout", "-q", "--detach",
                        "manifest-rev"], check=True)
    west("update", "--fetch-opt=--filter=tree:0")
    req = os.path.join(WS, "zephyr", "scripts", "requirements-base.txt")
    subprocess.run([os.path.join(VENV, "bin", "pip"), "-q", "install", "-r", req], check=True)
    west("zephyr-export", stdout=subprocess.DEVNULL)
    n = apply_patches("zmk", "")
    nz = apply_patches("zephyr", "zephyr")
    print(f"zmk at {manifest_revision()[:10]}, {n} patch(es) applied; "
          f"zephyr {nz} patch(es)")


def cmd_build(args):
    if not os.path.isdir(os.path.join(WS, "zmk")):
        raise SystemExit("no workspace: run 'setup' first")
    what = target(args)
    west("build", *(["-p", "always"] if args.pristine else []),
         "-s", "zmk/app", "-d", build_dir(what),
         "-b", f"{OWN_BOARD}/nrf52840/zmk" if args.board else BOARD, "--",
         *([] if args.board else [f"-DSHIELD={args.shield}"]),
         f"-DZMK_EXTRA_MODULES={os.path.join(WS, 'zmk-e200')}",
         f"-DZMK_CONFIG={os.path.join(WS, 'config')}")
    uf2 = uf2_path(what)
    print(f"built {os.path.relpath(uf2, ROOT)} ({os.path.getsize(uf2)} B)")


def ports():
    """The firmware's command ports: CDC interfaces of a device named ESPuur200."""
    return sorted(glob.glob("/dev/serial/by-id/usb-*ESP*200*-if0[1-9]"))


def ask(path, line, wait=0.3):
    """Send a command line and return the answer, or None. After "uf2",
    "reset" and "mode ..." (which restart the XIAO) the port can go away
    before the answer is read; that is None too, not an error."""
    import serial
    with serial.Serial(path, 115200, timeout=0.1) as s:
        s.reset_input_buffer()
        s.write(b"\n" + line.encode() + b"\n")
        end = time.monotonic() + wait + 1
        seen = b""
        while time.monotonic() < end:
            try:
                seen += s.read(256)
            except serial.SerialException:
                if line in ("uf2", "reset") or line.startswith("mode "):
                    return None
                raise
            for raw in seen.split(b"\n"):
                text = raw.decode("utf-8", "replace").strip()
                if text.startswith(("ok", "err")):
                    return text
        return None


def find_port(wanted=lambda p: True):
    # While tools/i2c_keyboard.py bridge holds the port, its pty is the way in.
    from board_port import bridge_running
    bridged = bridge_running()
    if bridged:
        return bridged
    for p in filter(wanted, ports()):
        try:
            if (ask(p, "st") or "").startswith("ok zmk"):
                return p
        except Exception:
            pass
    raise SystemExit("no keyboard running the ZMK firmware found")


def cmd_flash(args):
    from i2c_keyboard import copy_uf2, is_own_board
    cmd_build(args)
    copy_uf2(uf2_path(target(args)), own_board=args.board)
    end = time.monotonic() + 20
    while time.monotonic() < end:
        try:
            p = find_port(lambda p: is_own_board(p) == args.board)
            print(f"running: {p}: {ask(p, 'st')}")
            return
        except SystemExit:
            time.sleep(1)
    raise SystemExit("the firmware did not come up")


def cmd_bootloader(args):
    src = args.source
    if not os.path.exists(os.path.join(src, "Makefile")):
        raise SystemExit(f"no bootloader source in {src}; get it with\n  git clone --depth 1 "
                         f"--branch {BOOTLOADER_TAG} --recurse-submodules --shallow-submodules "
                         f"{BOOTLOADER_URL} {src}")
    git = ["git", "-C", src, "describe", "--always", "--tags", "--dirty"]
    version = subprocess.run(git, check=True, stdout=subprocess.PIPE, text=True).stdout.strip()
    if version != BOOTLOADER_TAG:
        raise SystemExit(f"the source in {src} is {version}, not {BOOTLOADER_TAG}")
    shutil.copytree(os.path.join(WS, "bootloader", OWN_BOARD),
                    os.path.join(src, "src", "boards", OWN_BOARD), dirs_exist_ok=True)
    name = f"{OWN_BOARD}_bootloader-{version}"
    # The whole image for SWD, and the bootloader alone as its own update.
    images = [f"{name}_s140_7.3.0.hex", f"update-{name}_nosd.uf2"]
    made = os.path.join("_build", f"build-{OWN_BOARD}")
    shutil.rmtree(os.path.join(src, made), ignore_errors=True)
    subprocess.run(["make", "-C", src, f"-j{os.cpu_count()}", f"BOARD={OWN_BOARD}",
                    f"PYTHON={os.path.join(VENV, 'bin', 'python')}",
                    f"CROSS_COMPILE={os.path.join(SDK, 'arm-zephyr-eabi', 'bin')}/arm-zephyr-eabi-",
                    *(os.path.join(made, i) for i in images)], check=True)
    out = f"{BUILD}-bootloader"
    os.makedirs(out, exist_ok=True)
    for i in images:
        shutil.copyfile(os.path.join(src, made, i), os.path.join(out, i))
        print(os.path.relpath(os.path.join(out, i), ROOT))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("setup", help="west workspace, Python requirements, patches")
    for name in ("build", "flash"):
        p = sub.add_parser(name, help="build" if name == "build" else "build and flash")
        p.add_argument("--shield", default="e200_test", help="for a XIAO (e200_test)")
        p.add_argument("--board", action="store_true",
                       help="for the Keyboard Board instead of a XIAO")
        p.add_argument("--pristine", action="store_true")
    p = sub.add_parser("bootloader", help="build the Keyboard Board's UF2 bootloader")
    p.add_argument("--source", default=BOOTLOADER_SRC,
                   help="the Adafruit nRF52 bootloader's checkout (%(default)s)")
    sub.add_parser("st", help="what the firmware says")
    p = sub.add_parser("cmd", help="send one command line")
    p.add_argument("line")
    p = sub.add_parser("tap", help="press and release key positions")
    p.add_argument("pos", nargs="+", type=int)
    p.add_argument("--hold", type=float, default=0.03, help="seconds held (0.03)")
    args = ap.parse_args()
    if args.cmd == "setup":
        cmd_setup(args)
    elif args.cmd == "build":
        cmd_build(args)
    elif args.cmd == "flash":
        cmd_flash(args)
    elif args.cmd == "bootloader":
        cmd_bootloader(args)
    else:
        port = find_port()
        if args.cmd == "st":
            print(ask(port, "st"))
        elif args.cmd == "cmd":
            print(ask(port, args.line))
        else:
            for pos in args.pos:
                for line in (f"kbd press {pos}", f"kbd release {pos}"):
                    answer = ask(port, line)
                    if not (answer or "").startswith("ok"):
                        raise SystemExit(f"{line}: {answer}")
                    time.sleep(args.hold)


if __name__ == "__main__":
    main()
