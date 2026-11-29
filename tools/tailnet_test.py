#!/usr/bin/env python3
"""Bench checks of the tailnet through MicroLink (steps 13i and 12).

    python3 tools/tailnet_test.py serve
    python3 tools/tailnet_test.py watch --reset --seconds 300

`serve` runs the test service on this machine: an HTTP server on its
tailnet address (from `tailscale ip -4`), port 8000 by default, answering
every GET with a small text body. The board's settings then name it:

    E200_TAILNET=on
    E200_TAILNET_AUTH_KEY=tskey-auth-...   (only to join; or leave it out
                                            and open the URL in the log)
    E200_TAILNET_TEST=<this machine's tailnet name>:8000
    E200_TAILNET_TEST_EVERY=10             (seconds between fetches)
    E200_TAILNET_TEST_RELAY=on             (only to check the relayed path:
                                            the board then never goes direct)

copied in a file of their own beside the usual settings:
`tools/device_settings.py ~/.config/esp200/settings.env tailnet.env`. The
firmware is the CoreS3-SE build (or the bench build, sdkconfig.bench_uart).

`watch` reads the board's log (restarting it first with --reset) and prints
the tailnet lines as they come: the time to join after Wi-Fi, each probe of
the test service and the internal heap. At the end (after --seconds, or
Ctrl+C) it sums the probes up by path, direct or relayed: count, failures,
and the median, 90th percentile and worst of the connect, first-byte and
whole-fetch times, with the lowest internal heap seen.

The log line with the login URL, when the board has no auth key, adds the
board to the tailnet for whoever opens it: it is printed only here.

Needs pyserial for `watch`. Close idf.py monitor first.
"""
import argparse
import http.server
import os
import re
import signal
import socketserver
import statistics
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

PROBE = re.compile(r"tailnet: probe (\d+) (?:ok, (\w[\w ]*?), connect (-?\d+) ms, first byte "
                   r"(-?\d+) ms, all (\d+) ms, (\d+) B|failed \(([^)]*)\) after (\d+) ms, "
                   r"(\w[\w ]*?));.*internal free (\d+) min (\d+)")
MIN_HEAP = re.compile(r"internal free \d+ min (\d+)")


def tailnet_ip():
    try:
        out = subprocess.run(["tailscale", "ip", "-4"], capture_output=True, text=True,
                             timeout=10)
    except (OSError, subprocess.TimeoutExpired) as e:
        raise SystemExit(f"tailscale ip -4: {e}")
    ip = out.stdout.strip().splitlines()
    if out.returncode != 0 or not ip:
        raise SystemExit("this machine has no tailnet address (is `tailscale up` done?)")
    return ip[0]


def serve(args):
    body = (b"esp200 tailnet test\n" + b"." * max(0, args.size - 20))[:max(args.size, 1)]

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, fmt, *a):
            print(time.strftime("%H:%M:%S"), self.client_address[0], fmt % a, flush=True)

    bind = args.bind or tailnet_ip()
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.ThreadingTCPServer((bind, args.port), Handler) as srv:
        print(f"serving {len(body)} B on {bind}:{args.port}; Ctrl+C stops", flush=True)
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass


def pct(values, p):
    v = sorted(values)
    return v[min(len(v) - 1, int(round(p / 100 * (len(v) - 1))))]


def summary(probes, low):
    print()
    if not probes:
        print("no probes")
    for path in sorted({p["path"] for p in probes}):
        rows = [p for p in probes if p["path"] == path]
        ok = [p for p in rows if p["ok"]]
        print(f"{path}: {len(rows)} probes, {len(rows) - len(ok)} failed")
        for key in ("connect", "first", "all"):
            vals = [p[key] for p in ok if p[key] >= 0]
            if vals:
                print(f"  {key:8} median {statistics.median(vals):.0f} ms, "
                      f"p90 {pct(vals, 90)} ms, worst {max(vals)} ms")
        fails = {}
        for p in rows:
            if not p["ok"]:
                fails[p["why"]] = fails.get(p["why"], 0) + 1
        for why, n in sorted(fails.items()):
            print(f"  failed: {why} x{n}")
    if low is not None:
        print(f"lowest internal heap seen: {low} B")


def watch(args):
    from device_screenshot import Board

    board = Board(args.port, False)
    if args.reset:
        import board_port
        board_port.restart(board.s)
    probes, low = [], None
    end = time.time() + args.seconds if args.seconds else None
    stop = []
    signal.signal(signal.SIGINT, lambda *a: stop.append(1))
    while not stop and (end is None or time.time() < end):
        for line in board.lines(1):
            if args.verbose:
                print(line, flush=True)
            elif ("tailnet:" in line or "ml_" in line and (" E (" in line or line.startswith("E ")
                  or " W (" in line or line.startswith("W ")) or "esp200:" in line
                  or "net: " in line):
                print(line, flush=True)
            m = MIN_HEAP.search(line)
            if m:
                low = int(m.group(1)) if low is None else min(low, int(m.group(1)))
            m = PROBE.search(line)
            if m:
                if m.group(2):
                    probes.append({"ok": True, "path": m.group(2), "connect": int(m.group(3)),
                                   "first": int(m.group(4)), "all": int(m.group(5))})
                else:
                    probes.append({"ok": False, "path": m.group(9), "why": m.group(7)})
            if stop or (end is not None and time.time() >= end):
                break
    summary(probes, low)


def main():
    ap = argparse.ArgumentParser(description="Bench checks of the tailnet (step 13i).")
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve", help="run the test service on this machine's tailnet address")
    s.add_argument("--port", type=int, default=8000)
    s.add_argument("--bind", help="address to listen on (default: `tailscale ip -4`)")
    s.add_argument("--size", type=int, default=64, help="body size in bytes (default 64)")
    w = sub.add_parser("watch", help="read the board's log and sum up the probes")
    w.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    w.add_argument("--reset", action="store_true", help="restart the board first")
    w.add_argument("--seconds", type=float, help="stop after this long (default: Ctrl+C)")
    w.add_argument("-v", "--verbose", action="store_true", help="print every log line")
    args = ap.parse_args()
    serve(args) if args.cmd == "serve" else watch(args)


if __name__ == "__main__":
    main()
