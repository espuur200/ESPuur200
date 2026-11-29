"""Where the drivers send protocol lines: the host's build/dm_run, or the
ESP32-S3 firmware over its USB Serial/JTAG console (--serial PORT).

Every protocol command answers exactly one line ("L" answers lines up to
"."), so a batch is written while a reader collects the answers.
"""
import os
import subprocess
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUNNER = os.path.join(ROOT, "build", "dm_run")
SERIAL = os.environ.get("DM_SERIAL")  # set by --serial in the drivers


def use_serial(port):
    global SERIAL
    SERIAL = port


class Board:
    _inst = None

    def __init__(self, port):
        import serial  # pyserial (ESP-IDF's Python has it)
        import sys
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(ROOT)), "tools"))
        import board_port  # the repo's tools/board_port.py
        if board_port.is_bridge(port):
            # the PPK2 bench's XIAO bridge: raw, or wake bytes precede each frame
            board_port.sketch_command("raw 1")
        self.s = serial.Serial(port, 460800, timeout=0.2)
        time.sleep(0.3)
        self.s.reset_input_buffer()
        self.sync()

    @classmethod
    def get(cls, port):
        if cls._inst is None:
            cls._inst = Board(port)
        return cls._inst

    def readline(self, timeout=120.0):
        end = time.time() + timeout
        buf = b""
        while time.time() < end:
            c = self.s.readline()
            if c:
                buf += c
                if buf.endswith(b"\n"):
                    return buf.decode("latin-1").rstrip("\r\n")
        raise TimeoutError(f"no answer from the board (partial {buf[:80]!r})")

    def sync(self):
        """Discard whatever is pending until a marker comes back."""
        self.s.write(b"#MEM\n")
        for _ in range(200):
            line = self.readline(10)
            if line.startswith("#MEM "):
                return line
        raise RuntimeError("board did not answer #MEM")

    def command(self, line, timeout=600.0):
        self.s.write((line + "\n").encode())
        return self.readline(timeout)

    def batch(self, lines, chunk=64):
        """Answers for lines (each answering one line, except L)."""
        out = []
        expect = []
        for ln in lines:
            expect.append(ln.split(" ", 1)[0] == "L")
        errors = []

        def reader():
            try:
                for is_list in expect:
                    if is_list:
                        while True:
                            x = self.readline()
                            out.append(x)
                            if x == ".":
                                break
                    else:
                        out.append(self.readline())
            except Exception as e:  # noqa: BLE001
                errors.append(e)
        t = threading.Thread(target=reader)
        t.start()
        # A window of a few lines in flight: the XIAO bridge on the PPK2
        # bench drops bytes when more is queued.
        window = 8
        for i, ln in enumerate(lines):
            while i - len(out) >= window and t.is_alive():
                time.sleep(0.0005)
            self.s.write((ln + "\n").encode())
        t.join()
        if errors:
            raise errors[0]
        return out


def run(lines):
    """Answers for a batch of protocol lines."""
    if SERIAL:
        return Board.get(SERIAL).batch(lines)
    r = subprocess.run([RUNNER], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=3600)
    if r.returncode != 0:
        raise RuntimeError(f"dm_run exited {r.returncode}: {r.stderr[-400:]}")
    return r.stdout.splitlines()
