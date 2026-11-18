#!/usr/bin/env python3
"""The Power Profiler Kit II as the board's 5 V supply (step 13j).

    python3 tools/ppk2.py hold [--mv 5000] [--every 1] [--log FILE]
    python3 tools/ppk2.py cycle      # output off for --off seconds, then on: a restart
    python3 tools/ppk2.py stop       # output off, and the holder exits

Run with a Python that has the `ppk2-api` package (pip), for example a venv.
`cycle` and `stop` only send a signal to the holder, so they need no package.

The PPK2 keeps its output on only while a program holds its serial port:
when the port closes it drops off the USB bus and comes back with the output
off. So `hold` stays running (start it in the background): it puts the PPK2
in source meter mode at --mv, turns the output on, and prints the mean and
the peak current every --every seconds until it gets SIGTERM, which turns
the output off. SIGUSR1 (`cycle`) turns the output off and on again. Its
PID is in $XDG_RUNTIME_DIR/esp200-ppk2.pid.

The PPK2 is found by its USB name (/dev/serial/by-id/*PPK2*), so it does
not matter which /dev/ttyACM* it is.
"""
import argparse
import glob
import os
import signal
import sys
import tempfile
import time


def pidfile():
    base = os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir()
    return os.path.join(base, "esp200-ppk2.pid")


def holder_pid():
    try:
        with open(pidfile()) as f:
            pid = int(f.read())
        os.kill(pid, 0)
        return pid
    except (OSError, ValueError):
        return None


def find_port():
    ports = glob.glob("/dev/serial/by-id/*PPK2*")
    if len(ports) != 1:
        raise SystemExit(f"want one PPK2 in /dev/serial/by-id, found {len(ports)}")
    return ports[0]


def cmd_hold(args):
    from ppk2_api.ppk2_api import PPK2_API
    if holder_pid():
        raise SystemExit("a holder runs already")
    log = open(args.log, "a", buffering=1) if args.log else None

    def say(text):
        line = time.strftime("%H:%M:%S ") + text
        print(line, flush=True)
        if log:
            log.write(line + "\n")

    p = PPK2_API(find_port(), timeout=1, write_timeout=1, exclusive=True)
    p.get_modifiers()
    p.use_source_meter()
    p.set_source_voltage(args.mv)
    p.toggle_DUT_power("ON")
    with open(pidfile(), "w") as f:
        f.write(str(os.getpid()))
    say(f"on at {args.mv} mV")

    state = {"cycle": False, "stop": False}
    signal.signal(signal.SIGUSR1, lambda *_: state.__setitem__("cycle", True))
    signal.signal(signal.SIGTERM, lambda *_: state.__setitem__("stop", True))
    signal.signal(signal.SIGINT, lambda *_: state.__setitem__("stop", True))
    try:
        p.start_measuring()
        samples, t0 = [], time.monotonic()
        while not state["stop"]:
            if state["cycle"]:
                state["cycle"] = False
                p.toggle_DUT_power("OFF")
                say("off")
                time.sleep(args.off)
                p.toggle_DUT_power("ON")
                say("on")
            data = p.get_data()
            if data:
                samples += p.get_samples(data)[0]
            if time.monotonic() - t0 >= args.every and samples:
                say(f"mean {sum(samples) / len(samples) / 1000:.2f} mA, "
                    f"peak {max(samples) / 1000:.1f} mA")
                samples, t0 = [], time.monotonic()
            time.sleep(0.02)
    finally:
        p.stop_measuring()
        p.toggle_DUT_power("OFF")
        say("off; done")
        os.unlink(pidfile())


def signal_holder(sig):
    pid = holder_pid()
    if not pid:
        raise SystemExit("no holder runs (tools/ppk2.py hold)")
    os.kill(pid, sig)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("hold", help="output on, print the current (runs until stopped)")
    p.add_argument("--mv", type=int, default=5000, help="source voltage (default 5000)")
    p.add_argument("--every", type=float, default=1.0, help="seconds per line (default 1)")
    p.add_argument("--off", type=float, default=1.0, help="seconds off in a cycle (default 1)")
    p.add_argument("--log", help="also write the lines to this file")
    sub.add_parser("cycle", help="output off and on again (the board restarts)")
    sub.add_parser("stop", help="output off; the holder exits")
    args = ap.parse_args()
    if args.cmd == "hold":
        cmd_hold(args)
    elif args.cmd == "cycle":
        signal_holder(signal.SIGUSR1)
    else:
        signal_holder(signal.SIGTERM)


if __name__ == "__main__":
    sys.exit(main())
