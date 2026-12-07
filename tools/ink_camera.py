#!/usr/bin/env python3
"""Measure the e-paper panel with a camera (step E9a).

    ink_camera.py screen m                 # put a bench screen up: w k m r, 0 the editor's
    ink_camera.py calibrate                # white, black, markers: where the panel is
    ink_camera.py measure out.png          # the panel as L*, straightened, and its figures
    ink_camera.py measure --rect 40,40,80,80 --rect 410,40,80,80
    ink_camera.py check --rounds 3         # how far repeated measurements agree
    ink_camera.py shot cam.png             # the camera's picture as it is

The board (port/crowpanel579, hal_display.c) shows bench screens over its
console: the byte 0x1D, 'E', 'T' and a letter. 'w' is all white, 'k' all
black, 'm' 16-dot black squares at the points in MARKERS, 'r' the markers
with line and checkerboard blocks; each goes up with a full refresh, and '0'
brings the editor's screen back. Calibration takes a picture of each of w,
k and m: the markers give the map from panel to camera (a homography fitted
to their centres), the white and black pictures each camera pixel's own
white and black, so uneven light falls out of the figures.

A measurement averages several frames in linear light and places each camera pixel between that pixel's own black
and white pictures. Light the glass reflects (the room, the lamps, the
camera itself) is the same whatever the panel shows, so it falls out; the
panel's own black is then the least black/white ratio the calibration saw
(its 2nd percentile, where the reflections were weakest), the same all
over. L* is computed from the result, so white is 100.

Linear light needs the camera's tone curve, which a camera's picture style
makes far from sRGB. It is measured once for the camera's settings, from
the white and black screens at a series of shutter speeds one stop apart
(the person at the camera sets each, nothing else changes):

    ink_camera.py tone 200        # at 1/200; then 100, 50, 25, 13
    ink_camera.py tone --fit      # the curve from the steps recorded

and kept beside the calibration (tone.json), which is to be made again
after it. Without it the camera's output is taken as sRGB, and only
differences between areas can be trusted.

The camera is a UVC device (--camera, or ESP200_CAMERA in the environment;
/dev/video0 by default), read as 1920x1080 MJPEG. Its
exposure, white balance and focus must be fixed (manual), or pictures cannot
be compared. Its first frames after opening come out black, so --skip frames
are thrown away first (90, about 3 s).

Needs numpy, scipy, Pillow and pyserial (a venv is fine) and ffmpeg. The
calibration is kept in ~/.local/share/esp200/ink-camera unless --data says
otherwise. Close idf.py monitor first: the tool opens the board's console.
"""
import argparse
import json
import os
import subprocess
import sys
import time

try:
    import numpy as np
    from PIL import Image
except ImportError:
    sys.exit("ink_camera.py needs numpy and Pillow (pip install numpy pillow pyserial)")

PANEL_W, PANEL_H = 792, 272
# The marker centres of bench screen 'm' (hal_display.c, bench_draw): a 7 x 3
# grid and one more beside the top left one, which tells left from right.
MARKERS = [(24 + 124 * i, 24 + 112 * j) for j in range(3) for i in range(7)] + [(60, 24)]
MARKER_HALF = 8
DATA = os.path.expanduser("~/.local/share/esp200/ink-camera")


# ---- the board ----

class Board:
    def __init__(self, port):
        import serial
        self.s = serial.Serial(port, 115200, timeout=0.05)
        # The board drops input for 250 ms after a program starts reading
        # (hal_keys.c, "Echo at open").
        time.sleep(0.3)
        self.pending = b""

    def lines(self, timeout):
        end = time.time() + timeout
        while time.time() < end:
            data = self.s.read(65536)
            if data:
                self.pending += data
            while b"\n" in self.pending:
                line, self.pending = self.pending.split(b"\n", 1)
                yield line.decode("utf-8", "replace").rstrip("\r")

    def screen(self, letter, timeout=10.0):
        """Put bench screen `letter` up and wait for its full refresh."""
        self.s.reset_input_buffer()
        self.pending = b""
        self.s.write(b"\x1dET" + letter.encode())
        self.s.flush()
        # The board logs "bench screen X on the glass" once the refresh that
        # put it up is over (or at once when it was up already); any other
        # refresh under way, such as the full one at start-up, comes first.
        done = f"bench screen {letter} on the glass"
        asked, refresh = False, ""
        for line in self.lines(timeout):
            if f"bench screen {letter} asked for" in line:
                asked = True
            elif "full refresh rows" in line:
                refresh = line.split("display: ", 1)[-1]
            elif done in line:
                time.sleep(0.3)  # the glass settles a little after BUSY falls
                return refresh or f"bench screen {letter!r} was up already"
        raise SystemExit(f"bench screen {letter!r}: " + ("not on the glass" if asked else
                         "the board did not answer") + f" in {timeout:.0f} s (asleep? reset it; "
                         "or is the firmware older than E9a?)")


# ---- the camera ----

def srgb_to_linear(v):
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def capture(args, frames=None):
    """The mean of `frames` pictures: (linear luminance, last frame as RGB)."""
    n = frames or args.frames
    w, h = (int(v) for v in args.size.split("x"))
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "v4l2",
           "-input_format", "mjpeg", "-video_size", args.size, "-i", args.camera,
           "-vf", f"select=gte(n\\,{args.skip})", "-fps_mode", "passthrough",
           "-frames:v", str(n), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    out = subprocess.run(cmd, capture_output=True, check=False)
    if out.returncode != 0 or len(out.stdout) < w * h * 3 * n:
        raise SystemExit("the camera gave no picture: " + out.stderr.decode(errors="replace").strip())
    rgb = np.frombuffer(out.stdout, np.uint8)[: w * h * 3 * n].reshape(n, h, w, 3)
    if rgb[..., 1].mean(axis=(1, 2)).min() < 12:
        raise SystemExit("a frame came out black: raise --skip")
    luts = tone_luts(args)
    y = np.zeros((h, w), np.float64)
    for ch, k in enumerate((0.2126, 0.7152, 0.0722)):
        y += k * luts[ch][rgb[..., ch]].mean(axis=0)
    return y, rgb[-1]


def tone_luts(args):
    """Linear light for each 8-bit value of R, G and B: the camera's own
    curve (tone.json) when measured, else sRGB's."""
    if not hasattr(args, "_luts"):
        try:
            with open(os.path.join(args.data, "tone.json")) as f:
                t = json.load(f)
            args._luts = [np.asarray(t[c], np.float32) / t[c][255] for c in "RGB"]
        except OSError:
            z = srgb_to_linear(np.arange(256, dtype=np.float32) / 255.0)
            args._luts = [z, z, z]
    return args._luts


def lstar(ratio):
    r = np.clip(np.asarray(ratio, dtype=np.float64), 0.0, None)
    f = np.where(r > (6 / 29) ** 3, np.cbrt(r), r / (3 * (6 / 29) ** 2) + 4 / 29)
    return 116 * f - 16


# ---- geometry ----

def fit_homography(src, dst):
    """3x3 H with dst ~ H src, least squares over all the points."""
    rows = []
    for (x, y), (u, v) in zip(src, dst):
        rows.append([x, y, 1, 0, 0, 0, -u * x, -u * y, -u])
        rows.append([0, 0, 0, x, y, 1, -v * x, -v * y, -v])
    _, _, vt = np.linalg.svd(np.asarray(rows, dtype=np.float64))
    hm = vt[-1].reshape(3, 3)
    return hm / hm[2, 2]


def apply(hm, pts):
    p = np.asarray(pts, dtype=np.float64)
    q = np.c_[p, np.ones(len(p))] @ hm.T
    return q[:, :2] / q[:, 2:3]


def locate(white, black, marks):
    """The homography from panel to camera (both in continuous coordinates, a
    dot or pixel i spanning i to i + 1), the markers found and their error
    in dots. The panel may be partly out of view; the top left pair of
    markers must be in it, and the camera neither mirrored nor turned by
    45 degrees or more."""
    from scipy import ndimage

    span = white - black
    if np.percentile(span, 99.5) <= 0:
        raise SystemExit("white and black pictures do not differ: is the panel in view?")
    # Where the markers' picture is dark, as a share of white against black.
    share = np.where(span > 0.2 * np.percentile(span, 99.5),
                     (white - marks) / np.maximum(span, 1e-6), 0.0)
    mask = share > 0.5
    labels, n = ndimage.label(mask)
    if n == 0:
        raise SystemExit("no markers in the picture")
    idx = np.arange(1, n + 1)
    areas = ndimage.sum(mask, labels, idx)
    big = areas >= max(50.0, 0.3 * np.percentile(areas, 90))
    blobs = np.asarray(ndimage.center_of_mass(np.clip(share, 0, 1), labels, idx[big])) + 0.5
    blobs = blobs[:, ::-1]  # (x, y)
    if len(blobs) < 4:
        raise SystemExit(f"only {len(blobs)} markers in the picture")
    # The closest pair is (24, 24) and (60, 24), 36 dots apart; every other
    # pair is 88 or more.
    d = np.hypot(*(blobs[:, None, :] - blobs[None, :, :]).transpose(2, 0, 1))
    np.fill_diagonal(d, np.inf)
    a, b = np.unravel_index(d.argmin(), d.shape)
    if blobs[a, 0] > blobs[b, 0]:
        a, b = b, a
    vec = blobs[b] - blobs[a]
    scale = float(np.hypot(*vec)) / 36.0
    c, s = vec / np.hypot(*vec)
    rot = np.array([[c, -s], [s, c]]) * scale
    origin = blobs[a] - rot @ np.array([24.0, 24.0])
    hm = np.eye(3)
    hm[:2, :2], hm[:2, 2] = rot, origin
    for _ in range(3):
        found_p, found_c = [], []
        for p, q in zip(MARKERS, apply(hm, MARKERS)):
            dist = np.hypot(*(blobs - q).T)
            j = dist.argmin()
            if dist[j] < 20 * scale:
                found_p.append(p)
                found_c.append(blobs[j])
        if len(found_p) < 4:
            raise SystemExit(f"only {len(found_p)} markers matched the layout")
        hm = fit_homography(found_p, found_c)
    back = apply(np.linalg.inv(hm), found_c)
    err = np.hypot(*(back - np.asarray(found_p, dtype=float)).T)
    return hm, len(found_p), float(np.sqrt((err ** 2).mean())), float(err.max())


def dots_to_pixels(hm):
    """Camera pixels to a panel dot, at the panel's middle."""
    a = apply(hm, [(PANEL_W / 2, PANEL_H / 2), (PANEL_W / 2 + 1, PANEL_H / 2),
                   (PANEL_W / 2, PANEL_H / 2 + 1)])
    (ax, ay), (bx, by) = a[1] - a[0], a[2] - a[0]
    return float(np.sqrt(abs(ax * by - ay * bx)))


def straighten(img, hm, per_dot):
    """The camera picture `img` resampled on the panel's dots, per_dot samples
    a dot each way (bilinear); NaN where the panel is out of view."""
    n_w, n_h = PANEL_W * per_dot, PANEL_H * per_dot
    gx, gy = np.meshgrid((np.arange(n_w) + 0.5) / per_dot, (np.arange(n_h) + 0.5) / per_dot)
    cam = apply(hm, np.c_[gx.ravel(), gy.ravel()])
    u, v = cam[:, 0] - 0.5, cam[:, 1] - 0.5
    h, w = img.shape
    seen = (u >= 0) & (u <= w - 1) & (v >= 0) & (v <= h - 1)
    u0 = np.clip(np.floor(u).astype(int), 0, w - 2)
    v0 = np.clip(np.floor(v).astype(int), 0, h - 2)
    fu, fv = np.clip(u - u0, 0, 1), np.clip(v - v0, 0, 1)
    out = (img[v0, u0] * (1 - fu) * (1 - fv) + img[v0, u0 + 1] * fu * (1 - fv)
           + img[v0 + 1, u0] * (1 - fu) * fv + img[v0 + 1, u0 + 1] * fu * fv)
    return np.where(seen, out, np.nan).reshape(n_h, n_w)


# ---- the calibration on disk ----

def load(args):
    path = os.path.join(args.data, "calibration.json")
    try:
        with open(path) as f:
            cal = json.load(f)
        refs = np.load(os.path.join(args.data, "references.npz"))
    except OSError:
        raise SystemExit(f"no calibration in {args.data}: run 'ink_camera.py calibrate' first")
    if "black_floor" not in cal:
        raise SystemExit("the calibration is from an older ink_camera.py: run 'calibrate' again")
    return np.asarray(cal["homography"]), refs["white"], refs["black"], cal


# ---- the commands ----

def cmd_screen(args):
    print(Board(args.port).screen(args.letter))


def cmd_shot(args):
    _, rgb = capture(args, 1)
    Image.fromarray(rgb).save(args.out)
    print(f"wrote {args.out} ({rgb.shape[1]}x{rgb.shape[0]})")


def cmd_calibrate(args):
    os.makedirs(args.data, exist_ok=True)
    raw = os.path.join(args.data, "pictures.npz")
    if args.again:
        pics = dict(np.load(raw))
    else:
        board = Board(args.port)
        pics = {}
        for letter in "wkm":
            board.screen(letter)
            pics[letter], _ = capture(args)
        if not args.keep:
            board.screen("0")
        np.savez_compressed(raw, **{k: v.astype(np.float32) for k, v in pics.items()})
    hm, n, rms, worst = locate(pics["w"], pics["k"], pics["m"])
    scale = dots_to_pixels(hm)
    np.savez_compressed(os.path.join(args.data, "references.npz"),
                        white=pics["w"].astype(np.float32), black=pics["k"].astype(np.float32))
    white_l = straighten(pics["w"], hm, 1)
    black_r = straighten(pics["k"], hm, 1) / np.maximum(white_l, 1e-6)
    floor = float(np.nanpercentile(black_r, 2))
    if np.nanpercentile(black_r, 95) > 0.5:
        raise SystemExit("white and black do not differ over part of the panel: a picture "
                         "was taken before its screen was up (just after a restart?); run again")
    cal = {"homography": hm.tolist(), "markers": n, "rms_dots": rms, "worst_dots": worst,
           "pixels_per_dot": scale, "camera": args.camera, "size": args.size,
           "black_floor": floor, "black_lstar": float(lstar(floor)), "time": time.strftime("%Y-%m-%d %H:%M:%S")}
    with open(os.path.join(args.data, "calibration.json"), "w") as f:
        json.dump(cal, f, indent=1)
    # How even the light is: the white picture's level across the panel.
    q = np.nanpercentile(white_l, [5, 50, 95])
    cols = np.nonzero(~np.isnan(white_l).all(axis=0))[0]
    rows = np.nonzero(~np.isnan(white_l).all(axis=1))[0]
    print(f"markers {n}/{len(MARKERS)}, error rms {rms:.2f} dots, worst {worst:.2f}; "
          f"{scale:.2f} camera pixels a dot")
    print(f"white light across the panel: 5%-95% {q[0] / q[1]:.3f}-{q[2] / q[1]:.3f} of the median; "
          f"black L* {cal['black_lstar']:.1f} against white 100")
    q = np.nanpercentile(black_r, [5, 50, 95])
    print(f"black against white across the panel: {q[0]:.3f}, {q[1]:.3f}, {q[2]:.3f} (5%, 50%, 95%); "
          "more than the least is light the glass reflects")
    print(f"in view: dots x {cols[0]}-{cols[-1]}, y {rows[0]}-{rows[-1]} of {PANEL_W}x{PANEL_H}")
    print(f"saved in {args.data}")


def measure_once(args, cal):
    """The panel's light against its white (1) and its black (cal's floor),
    each camera pixel against its own references, straightened."""
    hm, white, black, c = cal
    y, _ = capture(args)
    r = (y - black) / np.maximum(white - black, 1e-6)
    floor = c["black_floor"]
    return straighten(floor + (1 - floor) * r, hm, args.per_dot)


def rect_stats(ratio, rect, per_dot, inset):
    """A rectangle's L*: of its mean light (light adds up, so a pattern of
    dots reads as the eye sees it from afar), then the spread of its samples'
    L* (sd, 2% and 98%)."""
    x, y, w, h = rect
    a = ratio[(y + inset) * per_dot:(y + h - inset) * per_dot, (x + inset) * per_dot:(x + w - inset) * per_dot]
    if np.isnan(a).all():
        raise SystemExit(f"rectangle {rect} is out of the camera's view")
    la = lstar(a)
    return (float(lstar(np.nanmean(a))), float(np.nanstd(la)), float(np.nanpercentile(la, 2)),
            float(np.nanpercentile(la, 98)))


def parse_rect(text):
    v = [int(t) for t in text.split(",")]
    if len(v) != 4:
        raise argparse.ArgumentTypeError("a rectangle is x,y,w,h in panel dots")
    return tuple(v)


def cmd_measure(args):
    cal = load(args)
    if args.screen:
        Board(args.port).screen(args.screen)
    ratio = measure_once(args, cal)
    if args.out:
        lmap = np.nan_to_num(lstar(ratio))
        Image.fromarray(np.clip(lmap * 2.55, 0, 255).astype(np.uint8)).save(args.out)
        print(f"wrote {args.out} ({lmap.shape[1]}x{lmap.shape[0]}, L* 0-100 as 0-255)")
    rects = args.rect or [(0, 0, PANEL_W, PANEL_H)]
    result = []
    for r in rects:
        mean, sd, lo, hi = rect_stats(ratio, r, args.per_dot, args.inset)
        result.append({"rect": r, "mean": mean, "sd": sd, "p2": lo, "p98": hi})
        print(f"{r[0]},{r[1]},{r[2]},{r[3]}: L* {mean:.2f} (sd {sd:.2f}, 2%-98% {lo:.1f}-{hi:.1f})")
    if args.json:
        with open(args.json, "w") as f:
            json.dump(result, f, indent=1)


TONE_KNOTS = np.arange(0, 257, 8, dtype=float)


def exposure(denominator):
    """A shutter speed 1/N as cameras mark it: the true time is on the
    third-stop series (1/13 is 2^-11/3 s)."""
    return 2.0 ** (round(3 * np.log2(1.0 / denominator)) / 3)


def tone_raw(args):
    """The camera's 8-bit values averaged over --frames, as they are."""
    w, h = (int(v) for v in args.size.split("x"))
    n = args.frames
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "v4l2", "-input_format", "mjpeg",
           "-video_size", args.size, "-i", args.camera, "-vf", f"select=gte(n\\,{args.skip})",
           "-fps_mode", "passthrough", "-frames:v", str(n), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    out = subprocess.run(cmd, capture_output=True, check=False)
    if out.returncode != 0 or len(out.stdout) < w * h * 3 * n:
        raise SystemExit("the camera gave no picture: " + out.stderr.decode(errors="replace").strip())
    return np.frombuffer(out.stdout, np.uint8)[: w * h * 3 * n].reshape(n, h, w, 3).mean(axis=0)


def tone_basis(z):
    z = np.clip(np.asarray(z, dtype=float), 0, 255.999)
    i = np.floor(z / 8).astype(int)
    f = z / 8 - i
    b = np.zeros((len(z), len(TONE_KNOTS)))
    b[np.arange(len(z)), i] = 1 - f
    b[np.arange(len(z)), i + 1] = f
    return b


def tone_fit(steps, args):
    """Debevec and Malik's fit, g(z) = ln E + ln t with g piecewise linear
    in z and smooth, from pixels spread over the values of the middle step.
    Returns the linear light of each value 0-255 for R, G and B."""
    rng = np.random.default_rng(1)
    names = sorted(steps, key=lambda d: -d)  # shortest exposure first
    lnt = np.log([exposure(d) for d in names])
    mid = steps[names[len(names) // 2]]
    nk = len(TONE_KNOTS)
    curves = {}
    for ch, cname in enumerate("RGB"):
        picks = []
        for screen in ("white", "black"):
            m = mid[screen][..., ch]
            ys = rng.integers(0, m.shape[0], 20000)
            xs = rng.integers(0, m.shape[1], 20000)
            v = m[ys, xs]
            for lo in range(0, 256, 8):
                for k in np.nonzero((v >= lo) & (v < lo + 8))[0][:25]:
                    picks.append((screen, ys[k], xs[k]))
        rows, rhs = [], []
        for j, (screen, y, x) in enumerate(picks):
            z = np.array([steps[d][screen][y, x, ch] for d in names])
            wt = np.clip(np.minimum(z - 2, 252 - z), 0, None) / 125.0
            b = tone_basis(z)
            for k in range(len(names)):
                if wt[k] > 0:
                    r = np.zeros(nk + len(picks))
                    r[:nk] = wt[k] * b[k]
                    r[nk + j] = -wt[k]
                    rows.append(r)
                    rhs.append(wt[k] * lnt[k])
        r = np.zeros(nk + len(picks))
        r[16] = 1  # g(128) = 0
        rows.append(r)
        rhs.append(0.0)
        for k in range(1, nk - 1):  # smooth
            r = np.zeros(nk + len(picks))
            r[k - 1], r[k], r[k + 1] = 30.0, -60.0, 30.0
            rows.append(r)
            rhs.append(0.0)
        a, bv = np.asarray(rows), np.asarray(rhs)
        sol = np.linalg.lstsq(a, bv, rcond=None)[0]
        fit = a[: -(nk - 1)] @ sol - bv[: -(nk - 1)]
        print(f"{cname}: {len(picks)} pixels, error rms {np.sqrt((fit ** 2).mean()):.3f} (log units)")
        curves[cname] = np.exp(tone_basis(np.arange(256)) @ sol[:nk])
    return curves


def cmd_tone(args):
    os.makedirs(args.data, exist_ok=True)
    if args.fit:
        steps = {}
        for f in sorted(os.listdir(args.data)):
            if f.startswith("tone-") and f.endswith(".npz"):
                with np.load(os.path.join(args.data, f)) as z:
                    steps[int(f[5:-4])] = {k: z[k] for k in ("white", "black")}
        if len(steps) < 3:
            raise SystemExit(f"{len(steps)} shutter steps recorded: three or more are needed")
        curves = tone_fit(steps, args)
        with open(os.path.join(args.data, "tone.json"), "w") as f:
            json.dump({c: [float(v) for v in curves[c]] for c in "RGB"}, f)
        g = curves["G"]
        print("light against value (green, 200 = 1): "
              + ", ".join(f"{v} {g[v] / g[200]:.3f}" for v in (16, 32, 64, 128, 200, 250)))
        print("saved tone.json: run 'calibrate' again")
        return
    if args.step is None:
        raise SystemExit("give the shutter step (200 for 1/200), or --fit")
    board = Board(args.port)
    pics = {}
    for letter, name in (("w", "white"), ("k", "black")):
        board.screen(letter)
        pics[name] = tone_raw(args).astype(np.float32)
    board.screen("0")
    np.savez_compressed(os.path.join(args.data, f"tone-{args.step}.npz"), **pics)
    g = pics["white"][..., 1]
    clipped = 100 * (pics["white"].max(axis=2) >= 254.5).mean()
    print(f"1/{args.step}: white's green 50% {np.percentile(g, 50):.0f}, 99.5% "
          f"{np.percentile(g, 99.5):.0f}; {clipped:.2f}% of pixels at 255")


def cmd_check(args):
    """White and black in turn, each measured: how far the figures move."""
    cal = load(args)
    board = Board(args.port)
    seen = {"w": [], "k": []}
    for i in range(args.rounds):
        for letter in "wk":
            board.screen(letter)
            ratio = measure_once(args, cal)
            mean = rect_stats(ratio, (8, 8, PANEL_W - 16, PANEL_H - 16), args.per_dot, 0)[0]
            seen[letter].append(mean)
            print(f"round {i + 1} {letter}: L* {mean:.2f}", flush=True)
    board.screen("0")
    for letter, name in (("w", "white"), ("k", "black")):
        v = np.asarray(seen[letter])
        print(f"{name}: mean {v.mean():.2f}, spread {v.max() - v.min():.2f} L*")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("-p", "--port", default="/dev/ttyUSB0", help="the board's console")
    p.add_argument("--camera", default=os.environ.get("ESP200_CAMERA", "/dev/video0"))
    p.add_argument("--size", default="1920x1080")
    p.add_argument("--skip", type=int, default=90, help="frames thrown away after opening")
    p.add_argument("--frames", type=int, default=8, help="frames averaged in a measurement")
    p.add_argument("--data", default=DATA, help="where the calibration is kept")
    p.add_argument("--per-dot", type=int, default=2, help="samples a panel dot, each way")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("screen", help="put a bench screen up")
    s.add_argument("letter", choices=list("wkmr0"))
    s.set_defaults(fn=cmd_screen)
    s = sub.add_parser("shot", help="the camera's picture as it is")
    s.add_argument("out")
    s.set_defaults(fn=cmd_shot)
    s = sub.add_parser("calibrate", help="white, black and markers: where the panel is")
    s.add_argument("--keep", action="store_true", help="leave the markers up")
    s.add_argument("--again", action="store_true",
                   help="fit again from the last calibration's pictures, without the board")
    s.set_defaults(fn=cmd_calibrate)
    s = sub.add_parser("measure", help="the panel as L*")
    s.add_argument("out", nargs="?", help="the straightened L* picture (PNG)")
    s.add_argument("--rect", type=parse_rect, action="append", help="x,y,w,h in panel dots")
    s.add_argument("--inset", type=int, default=2, help="dots left out at each rectangle's edge")
    s.add_argument("--screen", choices=list("wkmr0"), help="put this bench screen up first")
    s.add_argument("--json", help="the figures as JSON")
    s.set_defaults(fn=cmd_measure)
    s = sub.add_parser("tone", help="the camera's tone curve from shutter steps")
    s.add_argument("step", nargs="?", type=int, help="the shutter step on the camera: 200 for 1/200")
    s.add_argument("--fit", action="store_true", help="fit the curve from the steps recorded")
    s.set_defaults(fn=cmd_tone, frames=16)
    s = sub.add_parser("check", help="repeatability of white and black")
    s.add_argument("--rounds", type=int, default=3)
    s.set_defaults(fn=cmd_check)
    args = p.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
