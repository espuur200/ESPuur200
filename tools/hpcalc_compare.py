#!/usr/bin/env python3
"""Compare Calc's answers with HP Calc's, run in DOSBox (step 9k).

    python3 tools/hpcalc_compare.py                 # every case
    python3 tools/hpcalc_compare.py tvm date        # the cases whose names start so
    python3 tools/hpcalc_compare.py --list

Each case is one key script, typed into HP Calc (the HP 200LX's, from the
Connectivity Pack) in DOSBox and into Calc's applications through
build/calc_oracle; the X each leaves is compared. An answer agrees when
the two differ by less than one unit of the 10th significant digit: HP
Calc works in 16 decimal digits (ties to even) and Calc in 12 (ties away
from zero), so their last digits can differ (docs/dev/software/Dev-Calculator.md, "HP Calc
compared"). A case may name
the reason it is known to differ further; it is then reported, not failed.

HP Calc's screen is read from the DOSBox window: Number Format is set to
Scientific 11, and the calc line's large font (16 pixels a character) is
matched against glyphs learned from known numbers at the start.

Needs Xvfb, xwd, xwininfo, dosbox, libXtst and Pillow, and the Connectivity
Pack in --cpack (default ~/dos/CPACK200), which is copied to a temporary
folder first, as HP Calc writes its settings there. The keys go to DOSBox
through XTEST on a private display, so nothing else sees them.
"""
import argparse
import ctypes
import os
import re
import shlex
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
from decimal import Decimal

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---- The cases ---------------------------------------------------------------
#
# (name, script, known): the script in calc_oracle's syntax (tests/calc_oracle.c);
# `known` is None, or why HP Calc's answer is known to differ beyond the 10th
# digit. Lower-case letters are Calc's keys (l changes the sign, z the square
# root), as HP Calc reads them; each case sets what it uses.

CASES = []


def case(name, script, known=None, hp=None, one_var=False):
    """`hp`: HP Calc's own script, where its keys differ (its dates are in
    the Setup's D.MMYYYY here, Calc's YYYY.MMDD; its lists are CASH and
    STAT). `one_var`: List Stat is put in 1-Var first in HP Calc, as a
    fresh Calc is, so that F4 makes both 2-Var."""
    CASES.append((name, script, known, hp or script, one_var))


# Arithmetic
case("div", 'Ctrl+a "2" Enter "3" "/"')
case("third", 'Ctrl+a "1" Enter "3" "/" "3" "*"')
case("tenths", 'Ctrl+a "0.1" Enter "0.2" "+"')
case("cancel", 'Ctrl+a "1.00000000001" Enter "1" "-"')
case("product", 'Ctrl+a "123456789012" Enter "987654321098" "*"')
case("sqrt", 'Ctrl+a "2" z')
case("recip", 'Ctrl+a "7" x')
case("pow", 'Ctrl+a "2" Enter "0.5" "^"')
case("pow-big", 'Ctrl+a "1.0001" Enter "10000" "^"')
case("percent", 'Ctrl+a "85.3" Enter "27" "%"')

# Math (each case leaves Math on page 1, as HP Calc keeps the page)
case("m-ln", 'Ctrl+m "2" F6')
case("m-ln-tiny", 'Ctrl+m "1.00000000001" F6')
case("m-exp", 'Ctrl+m "1" F7')
case("m-exp-neg", 'Ctrl+m "50" l F7')
case("m-log", 'Ctrl+m "2" F8')
case("m-alog", 'Ctrl+m "2.5" F9')
case("m-ip", 'Ctrl+m "3.7" l F3')
case("m-fp", 'Ctrl+m "3.7" l F4')
case("m-pi", 'Ctrl+m F10 F2 F10 F10 F10')
case("m-sin30", 'Ctrl+m F10 "30" F3 F10 F10 F10')
case("m-sin1", 'Ctrl+m F10 "1" F3 F10 F10 F10')
case("m-cos", 'Ctrl+m F10 "89.9" F4 F10 F10 F10')
case("m-tan45", 'Ctrl+m F10 "45" F5 F10 F10 F10')
case("m-tan-steep", 'Ctrl+m F10 "89.99" F5 F10 F10 F10')
case("m-asin", 'Ctrl+m F10 "0.5" F6 F10 F10 F10')
case("m-acos", 'Ctrl+m F10 "0.1" F7 F10 F10 F10')
case("m-atan", 'Ctrl+m F10 "100000" F8 F10 F10 F10')
case("m-todeg", 'Ctrl+m F10 F10 "1" F2 F10 F10')
case("m-torad", 'Ctrl+m F10 F10 "180" F3 F10 F10')
case("m-tohr", 'Ctrl+m F10 F10 "2.453" F4 F10 F10')
case("m-tohms", 'Ctrl+m F10 F10 "2.758333333" F5 F10 F10')
case("m-xcoord", 'Ctrl+m F10 F10 "5" F8 "53.13" F9 F6 F10 F10')
case("m-radius", 'Ctrl+m F10 F10 "3" F6 "4" F7 F8 F10 F10')
case("m-fact", 'Ctrl+m F10 F10 F10 "20" F6 F10')
case("m-fact69", 'Ctrl+m F10 F10 F10 "69" F6 F10')
case("m-comb", 'Ctrl+m F10 F10 F10 "52" F2 "5" F3 F4 F10')
case("m-perm", 'Ctrl+m F10 F10 F10 "10" F2 "4" F3 F5 F10')

# Business% (page 1, then page 2 and back)
case("b-chg", 'Ctrl+b "100" F3 "120" F4 F5')
case("b-total", 'Ctrl+b "500" F7 "125" F8 F9')
case("b-markup", 'Ctrl+b F10 "49" F6 "98" F7 F8 F10')
case("b-margin", 'Ctrl+b F10 "49" F6 "98" F7 F9 F10')

# TVM (End mode, as both start)
case("t-pmt", 'Ctrl+t "12" F5 "360" F6 "6.5" F7 "200000" F8 "0" F10 F9')
case("t-rate", 'Ctrl+t "12" F5 "360" F6 "200000" F8 "1500" l F9 "0" F10 F7')
case("t-n", 'Ctrl+t "12" F5 "6.5" F7 "200000" F8 "1500" l F9 "0" F10 F6')
case("t-fv", 'Ctrl+t "12" F5 "120" F6 "5" F7 "0" F8 "100" l F9 F10')
case("t-pv", 'Ctrl+t "1" F5 "10" F6 "8" F7 "1000" l F9 "0" F10 F8')

# Date Arithmetic: HP Calc takes dates as D.MMYYYY here
case("d-ddays", 'Ctrl+d "1996.0704" F3 "2026.1128" F4 F5',
     hp='Ctrl+d "4.071996" F3 "28.112026" F4 F5')
case("d-360", 'Ctrl+d "1996.0704" F3 "2026.1128" F4 F7',
     hp='Ctrl+d "4.071996" F3 "28.112026" F4 F7')
case("d-365-leap", 'Ctrl+d "1992.0229" F3 "1993.0612" F4 F8',
     hp='Ctrl+d "29.021992" F3 "12.061993" F4 F8')
case("d-365-feb", 'Ctrl+d "1992.0228" F3 "1992.0229" F4 F8',
     hp='Ctrl+d "28.021992" F3 "29.021992" F4 F8')
case("d-365-mar", 'Ctrl+d "1992.0229" F3 "1992.0301" F4 F8',
     hp='Ctrl+d "29.021992" F3 "1.031992" F4 F8')

# Cash Flows: the Guide's list, then its values
CF = ('Ctrl+f Alt c d F10 "80000" l Enter "5000" Enter "4500" Enter "5500" Enter "4000" Enter '
      '"115000" Enter "1" F9')
case("cf-irr", CF + ' F4')
case("cf-npv", 'Ctrl+f "1" F9 "10.5" F8 F5')
case("cf-nus", 'Ctrl+f "1" F9 "10.5" F8 F6')
case("cf-nfv", 'Ctrl+f "1" F9 "10.5" F8 F7')

# List Stat: the Guide's 2-Var list, then its statistics
ST = ('Ctrl+l Alt c d F10 F4 "2" Enter "1400" Enter "1" Enter "920" Enter "3" Enter "1100" '
      'Enter "5" Enter "2265" Enter "5" Enter "2890" Enter "4" Enter "2200" Enter')
case("st-mean", ST + ' Up F9 F2 F10', one_var=True)
# A fresh Calc is in 1-Var; HP Calc stays in 2-Var from the case above.
for name, keys in (("st-stdev", 'Up F9 F3 F10'), ("st-wmean", 'Up F9 F7 F10'),
                   ("st-corr", 'F8 F4 F10'), ("st-slope", 'F8 F5 F10'),
                   ("st-yvalue", 'F8 "6" F2 F3 F10')):
    case(name, 'Ctrl+l F4 ' + keys, hp='Ctrl+l ' + keys)

# Conversions: a number and a unit, then RCL and another unit
case("cv-km", 'Ctrl+o l Enter "1" F2 m F6 Esc Esc')
case("cv-acre", 'Ctrl+o a Enter "1" F2 m F3 Esc Esc')
case("cv-gal", 'Ctrl+o v Enter "1" F2 m F3 Esc Esc')
case("cv-temp", 'Ctrl+o t Enter "100" F3 m F2 Esc Esc')

# The Solver: an equation typed into the catalog, F10 OK, F9 Calc
case("s-carpet", 'Ctrl+s "COST=PPSY*L*W/9" F10 F9 "8" F3 "12" F4 "15" F5 F2')
case("s-cubic", 'Ctrl+s "CX^3-2*CX-5=0" F10 F9 "2" F2 F2')
case("s-bonus", 'Ctrl+s "BONUS=IF(SALES>3000,.02*SALES,.01*SALES)" F10 F9 "4000" F3 F2')
case("s-sigma", 'Ctrl+s "THESUM=SIGMA(I,1,6,1,I*SX)" F10 F9 "3" F3 F2')
case("s-sigma-x", 'Ctrl+s "THESUM2=SIGMA(I,1,6,1,I*SY)" F10 F9 "63" F2 F3')
# A key alone stores X when it was just typed or worked out: the second press solves.
case("s-pmt", 'Ctrl+s "MPMT=PMT(360,6.5,200000,0,12,0)" F10 F9 F2 F2')
case("s-lease", 'Ctrl+s "PMT=(-PV-FV*(SPPV(I%YR/12,N)))/(USPV(I%YR/12,N-#ADV)+#ADV)" F10 F9 '
     '"750" F3 "0" F4 "10" F5 "12" F6 "3" F7 F2')
case("s-lease-rate", 'Ctrl+s "PMT2=(-PV2-FV2*(SPPV(I2/12,N2)))/(USPV(I2/12,N2-#ADV2)+#ADV2)" '
     'F10 F9 "64.4541534500" l F2 "750" F3 "0" F4 "12" F6 "3" F7 F5')
case("s-debt", 'Ctrl+s "DEBT=LOAN+LOAN*IR/100*DDAYS(DT1,DT2,1)/365" F10 F9 '
     '"1200" F3 "8" F4 "1992.0326" F5 "1993.0612" F6 F2',
     hp='Ctrl+s "DEBT=LOAN+LOAN*IR/100*DDAYS(DT1,DT2,1)/365" F10 F9 '
     '"1200" F3 "8" F4 "26.031992" F5 "12.061993" F6 F2')
case("s-flow", 'Ctrl+s "NPVF=SIGMA(J,0,SIZEC(cashflow),1,FLOW(cashflow,J)*SPPV(RATE,J))" '
     'F10 F9 "0" F2 F3',
     hp='Ctrl+s "NPVF=SIGMA(J,0,SIZEC(CASH),1,FLOW(CASH,J)*SPPV(RATE,J))" F10 F9 "0" F2 F3')

# ---- DOSBox ------------------------------------------------------------------

class Dosbox:
    NAMES = {"Enter": "Return", "Esc": "Escape", "Del": "Delete", "Ins": "Insert",
             "PgUp": "Prior", "PgDn": "Next", "Backspace": "BackSpace", "Ctrl": "Control_L",
             "Shift": "Shift_L", "Alt": "Alt_L", "Space": "space"}
    CHARS = {"\\": "backslash", " ": "space", ".": "period", "+": "plus", "-": "minus",
             "*": "asterisk", "/": "slash", "=": "equal", "%": "percent", ",": "comma",
             "(": "parenleft", ")": "parenright", "^": "asciicircum", ":": "colon",
             ";": "semicolon", "!": "exclam", "<": "less", ">": "greater", "#": "numbersign"}
    # The US layout's shifted characters; DOSBox reads the keys, not the text.
    SHIFTED = set('+*%()^:!<>#') | set("ABCDEFGHIJKLMNOPQRSTUVWXYZ")
    # HP Calc reads ( ) and # as their unshifted keys' scan codes with Shift.
    BASE = {"(": "9", ")": "0", "#": "3", "+": "equal", "*": "8", "%": "5", "^": "6",
            "!": "1", "<": "comma", ">": "period", ":": "semicolon"}

    def __init__(self, cpack, display):
        self.display = display
        self.dir = tempfile.mkdtemp(prefix="hpcalc-")
        shutil.copytree(cpack, os.path.join(self.dir, "CPACK200"))
        self.xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1024x768x24", "-nolisten",
                                      "tcp"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
        env = dict(os.environ, DISPLAY=display, SDL_VIDEODRIVER="x11")
        self.dosbox = subprocess.Popen(
            ["dosbox", "-c", f"mount c {self.dir}", "-c", "c:", "-c", "cd CPACK200", "-c", "app200"],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.x11 = ctypes.CDLL("libX11.so.6")
        self.xt = ctypes.CDLL("libXtst.so.6")
        x11, xt = self.x11, self.xt
        x11.XOpenDisplay.restype = ctypes.c_void_p
        x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
        x11.XStringToKeysym.restype = ctypes.c_ulong
        x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
        x11.XKeysymToKeycode.restype = ctypes.c_ubyte
        x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        x11.XFlush.argtypes = [ctypes.c_void_p]
        x11.XSetInputFocus.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
        xt.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        xt.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                            ctypes.c_ulong]
        self.dpy = x11.XOpenDisplay(display.encode())
        if not self.dpy:
            raise SystemExit(f"cannot open X display {display}")
        for _ in range(50):  # the window comes up
            if self.window():
                break
            time.sleep(0.2)
        else:
            raise SystemExit("DOSBox did not open a window")
        wid, (x, y, w, h) = self.window()
        xt.XTestFakeMotionEvent(self.dpy, -1, x + w // 2, y + h // 2, 0)
        x11.XSetInputFocus(self.dpy, wid, 2, 0)
        x11.XFlush(self.dpy)

    def close(self):
        for p in (self.dosbox, self.xvfb):
            try:
                p.send_signal(signal.SIGTERM)
                p.wait(5)
            except Exception:
                p.kill()
        shutil.rmtree(self.dir, ignore_errors=True)

    def window(self):
        out = subprocess.run(["xwininfo", "-root", "-tree", "-display", self.display],
                             capture_output=True, text=True).stdout
        m = re.search(r'(0x[0-9a-f]+) "DOSBox.*?(\d+)x(\d+)\+(-?\d+)\+(-?\d+)', out)
        if not m:
            return None
        return int(m.group(1), 16), tuple(int(m.group(i)) for i in (4, 5, 2, 3))

    def code(self, name):
        ks = self.x11.XStringToKeysym(self.NAMES.get(name, name).encode())
        if not ks:
            raise SystemExit(f"no key {name!r}")
        return self.x11.XKeysymToKeycode(self.dpy, ks)

    def tap(self, codes):
        for c in codes:
            self.xt.XTestFakeKeyEvent(self.dpy, c, 1, 0)
            self.x11.XFlush(self.dpy)
            time.sleep(0.03)
        for c in reversed(codes):
            self.xt.XTestFakeKeyEvent(self.dpy, c, 0, 0)
            self.x11.XFlush(self.dpy)
            time.sleep(0.03)
        time.sleep(0.07)

    def keys(self, script):
        lex = shlex.shlex(script, posix=False)
        lex.whitespace_split = True
        for tok in lex:
            if tok.startswith("Wait"):
                time.sleep(float(tok.split("=")[1]) if "=" in tok else 1.0)
            elif tok.startswith('"'):
                for ch in tok[1:-1]:
                    name = self.CHARS.get(ch, ch.lower() if ch.isalpha() else ch)
                    if ch in self.SHIFTED:
                        name = self.BASE.get(ch, name)
                        self.tap([self.code("Shift"), self.code(name)])
                    else:
                        self.tap([self.code(name)])
            else:
                parts = tok.split("+")
                # Ctrl+m, Shift+n: the letter's key
                self.tap([self.code(p if len(p) > 1 else p.lower()) for p in parts])
                # HP Calc reads a file when it opens an application (the
                # catalog, the lists), and checks an equation at F10 and F9:
                # keys typed meanwhile are lost or go elsewhere.
                if parts[0] == "Ctrl":
                    time.sleep(1.5)
                elif tok in ("F9", "F10", "Alt"):
                    time.sleep(0.5)
                elif tok.startswith("F"):  # a redraw can lose the next key
                    time.sleep(0.25)

    def screen(self):
        from PIL import Image
        raw = subprocess.run(["xwd", "-root", "-display", self.display, "-silent"],
                             capture_output=True, check=True).stdout
        hs = struct.unpack(">I", raw[:4])[0]
        f = struct.unpack(">25I", raw[:100])
        w, h, bpl, ncolors, bpp = f[4], f[5], f[12], f[19], f[11]
        off = hs + ncolors * 12
        mode, rawmode = ("RGBX", "BGRX") if bpp == 32 else ("RGB", "BGR")
        img = Image.frombytes(mode, (w, h), raw[off:off + bpl * h], "raw", rawmode, bpl)
        _, (x, y, w, h) = self.window()
        return img.convert("RGB").crop((x, y, x + w, y + h))


# ---- Reading the calc line -----------------------------------------------------

CELL = 16          # the large font's cell width in the 640x350 window
LINE_TOP, LINE_BOTTOM = 198, 214   # its rows, the glyphs in 202-211
RIGHT_CELL = 38    # the rightmost character's cell (608-623)


def cells(img):
    """The calc line's cells, right to left, as bit strings ("" when blank)."""
    out = []
    for c in range(RIGHT_CELL, -1, -1):
        bits = []
        for y in range(LINE_TOP, LINE_BOTTOM):
            for x in range(c * CELL, c * CELL + CELL):
                r, g, b = img.getpixel((x, y))
                bits.append("1" if r > 180 and g > 180 and b > 180 else "0")
        s = "".join(bits)
        out.append("" if "1" not in s else s)
    return out


class Reader:
    def __init__(self):
        self.glyphs = {}

    def learn(self, img, text):
        cs = cells(img)
        for i, ch in enumerate(reversed(text)):
            if not cs[i]:
                raise SystemExit(f"calibration: no glyph for {ch!r} in {text!r}")
            self.glyphs[cs[i]] = ch
        if cs[len(text)]:
            raise SystemExit(f"calibration: more on the calc line than {text!r}")

    def read(self, img):
        """The number at the calc line's right end, or None. Date
        Arithmetic's thousands separators are left out."""
        text = []
        for s in cells(img):
            if not s:
                break
            ch = self.glyphs.get(s)
            if ch is None:
                return None  # not a number on the calc line
            text.append(ch)
        text = "".join(reversed(text)).replace(",", "")
        return text if re.fullmatch(r"-?\d+(\.\d*)?(e-?\d+)?", text) else None


def two_var(img):
    """List Stat in 2-Var: F8 is Frcast (blank in 1-Var)."""
    for y in range(223, 233):
        for x in range(452, 506):
            r, g, b = img.getpixel((x, y))
            if b > 100 and r < 100:  # the label's blue text on white
                return True
    return False


def settle(hp, reader, longest=30.0):
    """The screen once the calc line has held a number twice in a row."""
    end, last = time.time() + longest, None
    time.sleep(0.5)
    while True:
        img = hp.screen()
        got = reader.read(img)
        if got is not None and got == last or time.time() > end:
            return img
        last = got
        time.sleep(0.5)


# ---- Comparing ------------------------------------------------------------------

def agree(hp, ours):
    """Less than one unit of the 10th significant digit apart."""
    a, b = Decimal(hp.replace("e", "E")), Decimal(ours.replace("e", "E"))
    if a == b:
        return True
    if b == 0:
        return abs(a) < Decimal("1e-90")
    unit = Decimal(1).scaleb(b.adjusted() - 9)
    return abs(a - b) < unit


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("names", nargs="*", help="run only the cases whose names start so")
    ap.add_argument("--cpack", default=os.path.expanduser("~/dos/CPACK200"))
    ap.add_argument("--oracle", default=os.path.join(ROOT, "build", "calc_oracle"))
    ap.add_argument("--display", default=":83")
    ap.add_argument("--list", action="store_true", help="list the cases and stop")
    ap.add_argument("--shots", help="save HP Calc's screen after each case in this folder")
    args = ap.parse_args()

    todo = [c for c in CASES if not args.names or any(c[0].startswith(n) for n in args.names)]
    if args.list:
        for name, script, known, _, _ in todo:
            print(f"{name:14} {script}" + (f"   [{known}]" if known else ""))
        return 0
    if not todo:
        raise SystemExit("no such case")

    # Calc's answers.
    work = tempfile.mkdtemp(prefix="calc-oracle-")
    os.makedirs(os.path.join(work, "calc"))
    res = subprocess.run([args.oracle, work], input="".join(c[1] + "\n" for c in todo),
                         capture_output=True, text=True, check=True)
    shutil.rmtree(work, ignore_errors=True)
    ours = res.stdout.splitlines()

    hp = Dosbox(args.cpack, args.display)
    try:
        time.sleep(4)
        hp.keys("h Wait=4")                      # HP Calc from the launcher
        hp.keys("Esc Esc Ctrl+a Wait=1")
        # The Solver's catalog: the copied settings may name a file that is
        # not there ("File does not exist"); OK leaves an empty catalog.
        hp.keys("Ctrl+s Wait=1 Enter Wait=0.5 Esc Ctrl+a Wait=1")
        # Scientific, 11 digits: Home in the list is 0.
        hp.keys("Alt Wait=0.3 o Wait=0.3 n Wait=0.6 s Tab Home "
                + "Down " * 11 + "F10 Wait=0.6")
        reader = Reader()
        for keys, text in (('"1.23456789012" Enter', "1.23456789012e0"),
                           ('"5" Enter "1" "0" "/"', "5.00000000000e-1"),
                           ('"1.5" l Enter', "-1.50000000000e0"),
                           # Date Arithmetic shows X in its own format
                           ('Ctrl+d "1234.5" Enter', "1,234.500000")):
            hp.keys(keys + " Wait=0.8")
            reader.learn(hp.screen(), text)
        hp.keys("Ctrl+a Wait=0.5")

        bad = 0
        for i, (name, _, known, script, one_var) in enumerate(todo):
            if one_var:
                hp.keys("Ctrl+l Wait=1")
                img = hp.screen()
                if args.shots:
                    img.save(os.path.join(args.shots, f"{name}-before.png"))
                if two_var(img):
                    hp.keys("F4 Wait=0.3")
            hp.keys(script)
            img = settle(hp, reader)
            if args.shots:
                img.save(os.path.join(args.shots, f"{name}.png"))
            got = reader.read(img)
            mine = ours[i]
            if got is None:
                verdict = "HP Calc shows no number"
                hp.keys("Esc Wait=0.3")
            elif not mine.startswith("x "):
                verdict = f"Calc: {mine}"
            elif agree(got, mine[2:]):
                verdict = "ok"
            else:
                verdict = f"known: {known}" if known else "DIFFERS"
            if verdict not in ("ok",) and not verdict.startswith("known"):
                bad += 1
            print(f"{name:14} HP {got or '-':20} Calc {mine[2:] if mine.startswith('x ') else mine:22} "
                  f"{verdict}")
            sys.stdout.flush()
            hp.keys("Esc Esc Ctrl+a Wait=0.3")
        print(f"{len(todo)} cases, {bad} not agreeing")
        return 1 if bad else 0
    finally:
        hp.close()


if __name__ == "__main__":
    sys.exit(main())
