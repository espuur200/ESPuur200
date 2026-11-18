"""The board's console port, over USB or through the XIAO's bridge.

The bridge (tools/i2c_keyboard.py bridge) stands in for the board's USB
serial port with a pty, which has no RTS or DTR: restart() asks the XIAO to
pulse the board's RESET instead.
"""
import os
import tempfile
import time


def bridge_paths():
    """(console, kbd, pid file) of the bridge."""
    base = os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir()
    return tuple(os.path.join(base, n) for n in ("esp200-console", "esp200-kbd",
                                                  "esp200-bridge.pid"))


def bridge_running():
    """The bridge's kbd port if a bridge runs, else None."""
    _, kbd, pidfile = bridge_paths()
    try:
        with open(pidfile) as f:
            os.kill(int(f.read()), 0)
    except (OSError, ValueError):
        return None
    return kbd if os.path.exists(kbd) else None


def is_bridge(port):
    console = bridge_paths()[0]
    return os.path.exists(console) and os.path.realpath(port) == os.path.realpath(console)


def sketch_command(text, timeout=3):
    """Send one line to the XIAO through the bridge; returns its answer."""
    import serial
    kbd = bridge_running()
    if not kbd:
        raise SystemExit("the bridge does not run")
    with serial.Serial(kbd, 115200, timeout=0.05) as s:
        time.sleep(0.05)
        s.write(("\n" + text + "\n").encode())
        end = time.monotonic() + timeout
        got = b""
        while time.monotonic() < end:
            got += s.read(4096)
            for line in got.split(b"\n"):
                line = line.decode("utf-8", "replace").strip()
                if line.startswith("ok") or line.startswith("err"):
                    if line.startswith("err"):
                        raise SystemExit(f"the XIAO said: {line}")
                    return line
    raise SystemExit(f"the XIAO did not answer '{text}'")


def restart(s):
    """Restart the board on the open serial port s: RTS over USB, or the
    XIAO's RESET line through the bridge."""
    if is_bridge(s.port):
        sketch_command("run")
        return
    s.dtr = False
    s.rts = True
    time.sleep(0.1)
    s.rts = False
