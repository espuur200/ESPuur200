#!/usr/bin/env python3
"""Measure the e-paper panel with a camera (step E9a).

    ink_camera.py screen m                 # put a bench screen up: w k m r, 0 the editor's
    ink_camera.py calibrate                # white, black, markers: where the panel is
    ink_camera.py measure out.png          # the panel as L*, straightened, and its figures
    ink_camera.py measure --rect 40,40,80,80 --rect 410,40,80,80
    ink_camera.py check --rounds 3         # how far repeated measurements agree
    ink_camera.py shot cam.png             # the camera's picture as it is
    ink_camera.py grid --json g.json       # the grey transition grid, measured (E9b, E9c)
    ink_camera.py grid --set W>L=3 --start k
    ink_camera.py cycle --rounds 10        # the panel through K L D W, measured each time
    ink_camera.py tune --rounds 2          # the frame table fitted by sweeps (E9c)
    ink_camera.py grey t                   # a grey screen: the editor's text in D

The board (port/crowpanel579, hal_display.c) shows bench screens over its
console: the byte 0x1D, 'E', 'T' and a letter. 'w' is all white, 'k' all
black, 'm' 16-dot black squares at the points in MARKERS, 'r' the markers
with line and checkerboard blocks; each goes up with a full refresh, and '0'
brings the editor's screen back; 'h' is the left half black. Calibration takes a picture of each of w,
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

Grey screens (E9b) go up by pushes of a number of frames towards black or
white rather than a full refresh: 0x1D, 'E', 'G' and a letter. 'W' enters
grey mode by a full refresh to white, 'w' turns the panel white by
pushes, 'k', 'd' and 'l' turn it one shade, 's'
draws stripes K D L W on each half, 'a' and 'b' the transition grid's two
phases, 't', 'u' and 'v' the editor's text in D, L or K, 'x' the grid's
cells in random shades (the seed by 0x1D 'E' 'x'), and '0' leaves grey
mode by a full refresh. 0x1D 'E' 'i' N and 'd' F set entry N (before * 16
+ from * 4 + to, shades K D L W) of the frame table to F frames (0-63),
'R' grey mode's frame rate byte and 'z' its frames of 0 V after each push
(E9e). Arguments go as single bytes below 0xF8, which the CrowPanel's
console drops.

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
        return self.ask(b"\x1dET" + letter.encode(), f"bench screen {letter}", timeout)

    def grey(self, letter, timeout=20.0):
        """Put grey screen `letter` up (E9b) and wait until it is done."""
        return self.ask(b"\x1dEG" + letter.encode(), f"grey {letter}", timeout)

    def ask(self, payload, what, timeout):
        # The board logs "WHAT asked for", then "WHAT on the glass" once the
        # refresh that put it up is over (or at once when it was up
        # already); any other refresh under way, such as the full one at
        # start-up, comes first.
        self.s.reset_input_buffer()
        self.pending = b""
        self.s.write(payload)
        self.s.flush()
        asked, refresh = False, ""
        for line in self.lines(timeout):
            if f"{what} asked for" in line:
                asked = True
            elif "full refresh rows" in line:
                refresh = line.split("display: ", 1)[-1]
            elif f"{what} on the glass" in line:
                time.sleep(0.3)  # the glass settles a little after BUSY falls
                return line.split("display: ", 1)[-1] if "grey" in what else (
                    refresh or f"{what} was up already")
        raise SystemExit(f"{what}: " + ("not on the glass" if asked else
                         "the board did not answer") + f" in {timeout:.0f} s (asleep? reset it; "
                         "or is the firmware older than E9b?)")

    def send(self, payload):
        self.s.write(payload)
        self.s.flush()
        time.sleep(0.05)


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


# The transition grid (hal_display.c, grey_shade_at): cells by the shade
# they come from (row, phase 'a') and go to (column, phase 'b'), one grid on
# each controller's half.
SHADES = "KDLW"


def cell_rect(half, r, c, inset):
    x, y = half * 396 + 8 + c * 96, 8 + r * 66
    return (x + inset, y + inset, 88 - 2 * inset, 58 - 2 * inset)


def entry_index(prev, frm, to):
    return prev * 16 + frm * 4 + to


def entry_valid(index):
    """The board's table (hal_display.c, gframes) is indexed by the shade a
    pixel had before, the shade it has and the one it goes to; the shade
    before equals the shade it has only for W after a full refresh."""
    prev, frm, to = index >> 4, index >> 2 & 3, index & 3
    return to != frm and (prev != frm or frm == 3)


def parse_frames(text):
    """'WL>D=15' to [(table index, frames)]: L reached from W, to D; 'W>K=52'
    is W after a full refresh; 'L>D=15' sets L to D whatever came before."""
    try:
        pair, n = text.split("=")
        a, b = pair.upper().split(">")
        if len(b) != 1 or len(a) not in (1, 2) or a[-1] == b:
            raise ValueError
        frm, to = SHADES.index(a[-1]), SHADES.index(b)
        if len(a) == 2:
            prevs = [SHADES.index(a[0])]
        elif frm == 3:
            prevs = [3]
        else:
            prevs = [q for q in range(4) if q != frm]
        out = [(entry_index(q, frm, to), int(n)) for q in prevs]
        if not all(entry_valid(i) for i, _ in out) or not 0 <= int(n) <= 63:
            raise ValueError
        return out
    except ValueError:
        raise argparse.ArgumentTypeError(
            "an entry is [BEFORE]FROM>TO=FRAMES, shades K D L W and 0-63 frames: WL>D=15 for L "
            "reached from W going to D, L>D=15 for L to D whatever came before, W>K=52 for W "
            "after a full refresh")


def entry_name(index):
    prev, frm, to = index >> 4, index >> 2 & 3, index & 3
    return f"{SHADES[prev] if prev != frm else ' '}{SHADES[frm]}>{SHADES[to]}"


def set_rate(board, args):
    """Grey mode's frame rate byte (E9e), when one is given."""
    if args.rate is not None:
        board.send(b"\x1dER" + bytes([args.rate]))


def set_frames(board, entries):
    # --set gives lists of entries
    flat = [e for x in entries for e in (x if isinstance(x, list) else [x])]
    for index, n in flat:
        board.send(b"\x1dEi" + bytes([index]))
        board.send(b"\x1dEd" + bytes([n]))


def grid_once(args, cal, board):
    """Both phases of the grid; L* of each cell after each, per half."""
    out = {}
    for phase in "ab":
        print(board.grey(phase), flush=True)
        ratio = measure_once(args, cal)
        out[phase] = [[[rect_stats(ratio, cell_rect(h, r, c, args.inset), args.per_dot, 0)[0]
                        for c in range(4)] for r in range(4)] for h in range(2)]
    return out


def print_grid(res):
    for h, name in enumerate(("left", "right")):
        a, b = np.asarray(res["a"][h]), np.asarray(res["b"][h])
        print(f"{name} half: after phase a, the rows: "
              + "  ".join(f"{SHADES[r]} {a[r].mean():6.2f}" for r in range(4)))
        print(f"{name} half: after phase b, from (rows) to (columns):")
        print("        " + "".join(f"{'to ' + SHADES[c]:>9}" for c in range(4)))
        for r in range(4):
            print(f"  from {SHADES[r]}" + "".join(f"{b[r, c]:9.2f}" for c in range(4)))
        print("  spread" + "".join(f"{b[:, c].max() - b[:, c].min():9.2f}" for c in range(4)))


def cmd_grey(args):
    board = Board(args.port)
    set_rate(board, args)
    set_frames(board, args.set or [])
    print(board.grey(args.letter))


def cmd_grid(args):
    cal = load(args)
    board = Board(args.port)
    set_rate(board, args)
    set_frames(board, args.set or [])
    print(board.grey("W"))
    if args.start != "w":
        print(board.grey(args.start))   # phase a then reaches the rows from this shade
    res = grid_once(args, cal, board)
    if not args.stay:
        print(board.grey("0"))
    print_grid(res)
    if args.json:
        with open(args.json, "w") as f:
            json.dump(res, f, indent=1)


def cmd_cycle(args):
    """The whole panel through a sequence of shades, round after round:
    how far a shade reached by pushes drifts (E9d)."""
    cal = load(args)
    board = Board(args.port)
    set_rate(board, args)
    set_frames(board, args.set or [])
    print(board.grey("W"))
    seen = {c: [] for c in args.order}
    area = (40, 20, PANEL_W - 80, PANEL_H - 40)
    for i in range(args.rounds):
        line = []
        for c in args.order:
            board.grey(c)
            v = rect_stats(measure_once(args, cal), area, args.per_dot, 0)[0]
            seen[c].append(v)
            line.append(f"{c.upper()} {v:6.2f}")
        print(f"round {i + 1:3d}: " + "  ".join(line), flush=True)
    if not args.stay:
        print(board.grey("0"))
    for c, v in seen.items():
        v = np.asarray(v)
        print(f"{c.upper()}: first {v[0]:.2f}, last {v[-1]:.2f}, range {v.min():.2f}-{v.max():.2f}")
    if args.json:
        with open(args.json, "w") as f:
            json.dump(seen, f, indent=1)


def random_shade(seed, cell):
    """The shade grey screen 'x' gives a cell (hal_display.c, grey_random_shade)."""
    m = 0xFFFFFFFF
    h = (seed * 0x9E3779B1 + cell * 0x85EBCA6B) & m
    h ^= h >> 15
    h = (h * 0x2C1B3C6D) & m
    h ^= h >> 12
    h = (h * 0x297A2D39) & m
    h ^= h >> 15
    return h & 3


def print_table(table):
    print("the table (hal_display.c, gframes), now on the board until it restarts:")
    for prev in range(4):
        for frm in range(4):
            note = ("(unused)" if prev == frm and frm != 3 else "W after a full refresh"
                    if prev == frm else f"{SHADES[frm]} reached from {SHADES[prev]}")
            print("    " + ", ".join(f"{table[entry_index(prev, frm, to)]:2d}" for to in range(4))
                  + f", /* {note} */")


def walk_steps(args, cal, board, seed0, count, show=True):
    """`count` random screens from a full refresh to white, each measured."""
    print(board.grey("W"))
    steps = []
    for i in range(count):
        seed = (seed0 + i) % 0xF8  # the UART console drops bytes from 0xF8 up (hal_keys.c)
        board.send(b"\x1dEx" + bytes([seed]))
        board.grey("x")
        ratio = measure_once(args, cal)
        got = [rect_stats(ratio, cell_rect(c // 16, c % 16 // 4, c % 4, args.inset),
                          args.per_dot, 0)[0] for c in range(32)]
        want = [SHADES[random_shade(seed, c)] for c in range(32)]
        steps.append({"seed": seed, "want": want, "lstar": got})
        by = {s: [v for v, w in zip(got, want) if w == s] for s in SHADES}
        if show:
            print(f"step {i + 1:3d}: " + "  ".join(
                f"{s} {min(v):5.1f}-{max(v):5.1f}" if v else f"{s}      -    "
                for s, v in by.items()), flush=True)
    return steps


def walk_entries(steps):
    """Each move of a walk, by the table entry that made it: L* reached."""
    out = {}
    for c in range(32):
        prev, cur = 3, 3
        for st in steps:
            to = SHADES.index(st["want"][c])
            if to != cur:
                out.setdefault(entry_index(prev, cur, to), []).append(st["lstar"][c])
                prev, cur = cur, to
    return out


def cmd_walk(args):
    """The grid's 32 cells along random paths of shades, one screen after
    another, each measured (E9d): how close a shade stays to itself whatever
    path led to it, and whether that drifts the longer grey mode lasts."""
    cal = load(args)
    board = Board(args.port)
    set_rate(board, args)
    set_frames(board, args.set or [])
    steps = walk_steps(args, cal, board, args.seed, args.steps)
    if not args.stay:
        print(board.grey("0"))
    summarize_walk(steps)
    if args.json:
        with open(args.json, "w") as f:
            json.dump(steps, f, indent=1)


def summarize_walk(steps):
    for s in SHADES:
        v = np.asarray([x for st in steps for x, w in zip(st["lstar"], st["want"]) if w == s])
        if len(v):
            near = np.mean(np.abs(v - TARGETS[s]) <= 3) * 100
            print(f"{s}: {len(v)} cells, mean {v.mean():.2f}, sd {v.std():.2f}, "
                  f"range {v.min():.2f}-{v.max():.2f}, {near:.0f}% within 3 of {TARGETS[s]}")


def cmd_fit(args):
    """The frame table fitted on random walks (E9d): each entry moved along
    the response curve by how far the moves it made missed their target,
    round after round. The curves are measured first: a sweep towards black
    from white and one towards white from black."""
    cal = load(args)
    board = Board(args.port)
    set_rate(board, args)
    table = list(args.table or BOARD_FRAMES)
    for i, n in [e for x in (args.set or []) for e in x]:
        table[i] = n
    curves = {"n": sweep(args, cal, board, "", "n"), "N": sweep(args, cal, board, "k", "N")}
    log = {"curves": curves, "rounds": []}
    for rnd in range(args.rounds):
        set_frames(board, [(i, table[i]) for i in range(64) if entry_valid(i)])
        steps = walk_steps(args, cal, board, args.seed + rnd * args.steps, args.steps, show=False)
        print(f"round {rnd + 1}:")
        summarize_walk(steps)
        moves = walk_entries(steps)
        for i in sorted(moves):
            v = np.asarray(moves[i])
            frm, to = i >> 2 & 3, i & 3
            aim = TARGETS[SHADES[to]] + PAST.get(SHADES[to], 0.0)
            curve = curves["N" if to > frm else "n"]
            n = table[i]
            if len(v) < 3:
                continue
            want = curve[n] + (aim - v.mean())
            new = min(range(1, 64), key=lambda k: abs(curve[k] - want))
            new = max(n - args.step, min(n + args.step, new))
            print(f"    {entry_name(i)} {len(v):3d} moves, L* {v.mean():5.1f} sd {v.std():4.1f} "
                  f"(aim {aim:4.1f}): {n:2d} -> {new:2d} frames", flush=True)
            table[i] = new
        log["rounds"].append({"table": list(table), "steps": steps})
        if args.json:
            with open(args.json, "w") as f:
                json.dump(log, f, indent=1)
    set_frames(board, [(i, table[i]) for i in range(64) if entry_valid(i)])
    if not args.stay:
        print(board.grey("0"))
    print_table(table)


# E9c: the shades' L* aimed at (K what the panel reaches; D and L evenly
# between K and W).
TARGETS = {"K": 35.5, "D": 55.0, "L": 77.0, "W": 98.5}
# K and W are aimed past those: where the curves flatten, a pixel ends at
# the same shade whether it was refreshed a moment ago or has rested.
PAST = {"K": -1.5, "W": 1.0}
# The board's frame table as built (hal_display.c, gframes).
BOARD_FRAMES = [0, 0, 0, 0, 29, 0, 8, 56, 37, 8, 0, 41, 62, 17, 9, 0,
                0, 8, 16, 63, 0, 0, 0, 0, 46, 12, 0, 37, 63, 19, 11, 0,
                0, 8, 16, 63, 36, 0, 7, 45, 0, 0, 0, 0, 63, 19, 11, 0,
                0, 8, 16, 63, 41, 0, 7, 39, 57, 15, 0, 19, 63, 19, 8, 0]


# The starting shades a sweep is made from: the grey screens that put the
# whole panel there after a full refresh to white, and for each direction
# ('n' towards black, 'N' towards white) the table entries it measures.
ORIGINS = [
    ("WK", "k", {"N": [49, 50, 51]}),
    ("WD", "d", {"n": [52], "N": [54, 55]}),
    ("WL", "l", {"n": [56, 57], "N": [59]}),
    ("W", "", {"n": [60, 61, 62]}),
    ("KD", "kd", {"n": [4], "N": [6, 7]}),
    ("KL", "kl", {"n": [8, 9], "N": [11]}),
    ("KW", "kw", {"n": [12, 13, 14]}),
]


def sweep(args, cal, board, prep, direction):
    """L* after 0 to 63 frames, in two sweeps: the grid's cell i pushed
    base + i frames, base 0 and then 32."""
    out = []
    for base in (0, 32):
        print(board.grey("W"))
        for c in prep:
            print(board.grey(c))
        time.sleep(args.rest)
        board.send(b"\x1dEb" + bytes([base]))
        print(board.grey(direction))
        board.send(b"\x1dEb\x00")
        ratio = measure_once(args, cal)
        for i in range(32):
            h, r, c = i // 16, i % 16 // 4, i % 4
            out.append(rect_stats(ratio, cell_rect(h, r, c, args.inset), args.per_dot, 0)[0])
    return out


def choose(curve, target, shade):
    """The frames whose L* is nearest the target; for K and W, the fewest
    that reach it (or the furthest the curve goes)."""
    n = list(range(1, len(curve)))
    if shade in "KW":
        far = min(n, key=lambda i: curve[i]) if shade == "K" else max(n, key=lambda i: curve[i])
        ok = [i for i in n if (curve[i] <= target + 0.5 if shade == "K" else curve[i] >= target - 0.5)]
        return ok[0] if ok else far
    # D and L: nearest
    return min(n, key=lambda i: abs(curve[i] - target))


def cmd_tune(args):
    """Sweeps from every starting shade, each entry set to the frames that
    come nearest its target, again for the rounds asked (E9c): the starting
    shades are put up with the table of the round before."""
    cal = load(args)
    board = Board(args.port)
    set_rate(board, args)
    table = list(args.table or BOARD_FRAMES)
    for index, n in args.set or []:
        table[index] = n
    log = []
    for rnd in range(args.rounds):
        set_frames(board, [(i, table[i]) for i in range(64) if entry_valid(i)])
        curves = {}
        print(f"round {rnd + 1}:")
        for name, prep, dirs in ORIGINS:
            for direction, entries in dirs.items():
                curve = sweep(args, cal, board, prep, direction)
                curves[f"{name} {direction}"] = curve
                print(f"  from {name:2s} towards {'black' if direction == 'n' else 'white'}: "
                      f"start {curve[0]:5.1f}; " + " ".join(f"{v:.0f}" for v in curve[1:]),
                      flush=True)
                for i in entries:
                    to = SHADES[i % 4]
                    n = choose(curve, TARGETS[to] + PAST.get(to, 0.0), to)
                    if i >> 2 & 3 == 0:   # from K: the same whatever came before
                        for q in (1, 2, 3):
                            table[entry_index(q, 0, i & 3)] = n
                    print(f"    {entry_name(i):5s} {table[i]:2d} -> {n:2d} frames "
                          f"(L* {curve[table[i]]:5.1f} -> {curve[n]:5.1f}, aim {TARGETS[to]})")
                    table[i] = n
        log.append({"table": list(table), "curves": curves})
    set_frames(board, [(i, table[i]) for i in range(64) if entry_valid(i)])
    if not args.stay:
        print(board.grey("0"))
    print_table(table)
    if args.json:
        with open(args.json, "w") as f:
            json.dump(log, f, indent=1)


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
    s.add_argument("letter", choices=list("wkmrh0"))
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
    s.add_argument("--screen", choices=list("wkmrh0"), help="put this bench screen up first")
    s.add_argument("--json", help="the figures as JSON")
    s.set_defaults(fn=cmd_measure)
    s = sub.add_parser("tone", help="the camera's tone curve from shutter steps")
    s.add_argument("step", nargs="?", type=int, help="the shutter step on the camera: 200 for 1/200")
    s.add_argument("--fit", action="store_true", help="fit the curve from the steps recorded")
    s.set_defaults(fn=cmd_tone, frames=16)
    for name, fn, hlp in (("grey", cmd_grey, "put a grey screen up (E9b)"),
                          ("grid", cmd_grid, "the transition grid, measured"),
                          ("cycle", cmd_cycle, "the panel through shades again and again"),
                          ("tune", cmd_tune, "the frame table fitted by sweeps (E9c)"),
                          ("walk", cmd_walk, "the grid's cells along random paths of shades (E9d)"),
                          ("fit", cmd_fit, "the frame table fitted on random walks (E9d)")):
        s = sub.add_parser(name, help=hlp)
        if name == "grey":
            s.add_argument("letter", choices=list("wWabskdltuvnN0"))
        elif name == "fit":
            s.add_argument("--rounds", type=int, default=3, help="walks, each followed by a fit")
            s.add_argument("--steps", type=int, default=40, help="screens a walk")
            s.add_argument("--seed", type=int, default=100, help="the first screen's seed")
            s.add_argument("--step", type=int, default=6, help="most frames an entry moves a round")
            s.add_argument("--table", type=lambda t: [int(v) for v in t.split(",")],
                           help="the 64 entries to start from, comma-separated")
            s.add_argument("--rest", type=float, default=5.0,
                           help="seconds a starting shade rests before its sweep")
            s.add_argument("--inset", type=int, default=8, help="dots left out at each cell's edge")
            s.add_argument("--json", help="every round's table and walk as JSON")
            s.add_argument("--stay", action="store_true", help="stay in grey mode afterwards")
        elif name == "walk":
            s.add_argument("--steps", type=int, default=20, help="screens one after another")
            s.add_argument("--seed", type=int, default=1, help="the first screen's seed (0-255)")
            s.add_argument("--inset", type=int, default=8, help="dots left out at each cell's edge")
            s.add_argument("--json", help="every step's shades and figures as JSON")
            s.add_argument("--stay", action="store_true", help="stay in grey mode afterwards")
        elif name == "tune":
            s.add_argument("--rounds", type=int, default=2, help="rounds of sweeps")
            s.add_argument("--table", type=lambda t: [int(v) for v in t.split(",")],
                           help="the 64 entries to start from, comma-separated")
            s.add_argument("--rest", type=float, default=5.0,
                           help="seconds a starting shade rests before its sweep")
            s.add_argument("--inset", type=int, default=8, help="dots left out at each cell's edge")
            s.add_argument("--json", help="every round's table and figures as JSON")
            s.add_argument("--stay", action="store_true", help="stay in grey mode afterwards")
        elif name == "cycle":
            s.add_argument("--rounds", type=int, default=5)
            s.add_argument("--order", default="kldw", help="the shades of a round, of k d l w")
            s.add_argument("--json", help="the figures as JSON")
            s.add_argument("--stay", action="store_true", help="stay in grey mode afterwards")
        else:
            s.add_argument("--inset", type=int, default=8, help="dots left out at each cell's edge")
            s.add_argument("--json", help="the figures as JSON")
            s.add_argument("--stay", action="store_true", help="stay in grey mode afterwards")
            s.add_argument("--start", choices=list("kdlw"), default="w",
                           help="the shade the whole panel takes before phase a")
        s.add_argument("--rate", type=lambda v: int(v, 16),
                       help="grey mode's frame rate byte in hex, such as 77 (until the board restarts)")
        s.add_argument("--set", type=parse_frames, action="append",
                       help="[BEFORE]FROM>TO=FRAMES, such as WL>D=15 (L reached from W, to "
                            "D), L>D=15 (L to D whatever came before), W>K=63 (W after a full "
                            "refresh)")
        s.set_defaults(fn=fn)
    s = sub.add_parser("check", help="repeatability of white and black")
    s.add_argument("--rounds", type=int, default=3)
    s.set_defaults(fn=cmd_check)
    args = p.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
