#!/usr/bin/env python3
"""Check the calculator's decimal functions against mpmath.

Random arguments for each function go through build/dec_oracle (made by
the desktop build); each result is compared with the true value worked out
by mpmath at 60 digits and rounded to 12, half away from zero, within the
range of the 200LX (|x| up to 9.99999999999e99; smaller than 1e-99 is 0).

    python3 tools/dec_check.py               # 2000 cases a function
    python3 tools/dec_check.py -n 20000 sin cos
    python3 tools/dec_check.py --show 5      # print the worst cases too

It needs mpmath (pip install mpmath; a venv is fine). For each function it
prints how many results were exact, how many one unit of the 12th digit
off, how many worse, and how many had a different status (an error where
none was due, or the other way). It exits with 1 if any was worse than one
unit or had a different status.
"""
import argparse
import os
import random
import subprocess
import sys
from decimal import ROUND_HALF_UP, Decimal, getcontext
from fractions import Fraction

try:
    import mpmath as mp
except ImportError:
    sys.exit("dec_check.py needs mpmath: pip install mpmath")

mp.mp.dps = 60
getcontext().prec = 80

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LARGEST = Decimal("9.99999999999e99")

OK, OVERFLOW, UNDERFLOW = 0, 1, 2


def num(rng, emin, emax, neg=True):
    """A random 12-digit number with an exponent in [emin, emax]."""
    coef = rng.randrange(10**11, 10**12)
    # Fewer digits now and then, as people type them.
    if rng.random() < 0.3:
        keep = rng.randrange(1, 12)
        coef -= coef % 10 ** (12 - keep)
    e = rng.randint(emin, emax)
    s = "-" if neg and rng.random() < 0.5 else ""
    return Decimal(f"{s}{coef}e{e - 11}")


def twelve(d):
    """d rounded to 12 digits, as the calculator reads it."""
    if d == 0:
        return Decimal(0)
    return d.quantize(Decimal(1).scaleb(d.adjusted() - 11), rounding=ROUND_HALF_UP)


def text(d):
    if isinstance(d, Decimal) and d == d.to_integral_value() and abs(d) < 10**12:
        return str(int(d))
    return format(d, "e") if isinstance(d, Decimal) else str(d)


def date_text(d):
    """A date as YYYY.MMDD, every digit shown."""
    return f"{d:.4f}" if d != d.to_integral_value() or 1000 <= abs(d) < 10000 else text(d)


def round12(v):
    """The true value v (mpf or Fraction) as the 200LX would hold it, with
    the status that goes with it."""
    if isinstance(v, Fraction):
        d = Decimal(v.numerator) / Decimal(v.denominator)
    else:
        d = Decimal(mp.nstr(v, 40, min_fixed=1, max_fixed=0))
    if d == 0:
        return Decimal(0), OK
    e = d.adjusted()
    q = d.quantize(Decimal(1).scaleb(e - 11), rounding=ROUND_HALF_UP)
    if abs(q) > LARGEST:
        return (LARGEST if q > 0 else -LARGEST), OVERFLOW
    if q.adjusted() < -99:
        return Decimal(0), UNDERFLOW
    return q, OK


def ulps(got, want):
    if got == want:
        return 0
    ref = want if want != 0 else got
    unit = Decimal(1).scaleb(ref.adjusted() - 11)
    return float(abs(got - want) / unit)


def angle_in(x, mode):
    """x in radians, reduced exactly first in degrees and grads (a huge
    number of them is a whole number of turns plus a little)."""
    if mode:
        full = 360 if mode == "d" else 400
        r = Fraction(x) % full
        return mp.mpf(r.numerator) / r.denominator * 2 * mp.pi / full
    with mp.workdps(260):  # enough for 10^99 radians
        return +(mp.mpf(str(x)) % (2 * mp.pi))


def angle_out(r, mode):
    return r * 180 / mp.pi if mode == "d" else r * 200 / mp.pi if mode == "g" else r


def to_hr(x):
    x = Fraction(x)
    neg = x < 0
    x = abs(x)
    h = int(x)
    t = (x - h) * 100
    m = int(t)
    s = (t - m) * 100
    r = h + Fraction(m, 60) + s / 3600
    return -r if neg else r


def to_hms(x):
    x = Fraction(x)
    neg = x < 0
    x = abs(x)
    h = int(x)
    t = (x - h) * 60
    m = int(t)
    s = (t - m) * 60
    r = h + Fraction(m, 100) + s / 10000
    return -r if neg else r


def is_int(d):
    return d == d.to_integral_value()


# Each function: argument maker, and the true value (None for an error).
def mk_cases(rng):
    M = lambda x: mp.mpf(str(x))
    near1 = lambda r: Decimal(1) + num(r, -11, -1)

    def pos_any(r):
        return abs(num(r, -99, 99)) if r.random() < 0.8 else abs(near1(r))

    cases = {
        "ln": (lambda r: (pos_any(r),), lambda a: mp.log(M(a))),
        "log": (lambda r: (pos_any(r),), lambda a: mp.log10(M(a))),
        "exp": (lambda r: (num(r, -12, 2) if r.random() < 0.85 else num(r, -40, -12),),
                lambda a: mp.exp(M(a))),
        "alog": (lambda r: (num(r, -12, 2) if r.random() < 0.9 else num(r, -40, -12),),
                 lambda a: mp.power(10, M(a))),
        "lnp1": (lambda r: (num(r, -40, 3),), lambda a: mp.log1p(M(a)) if a > -1 else None),
        "expm1": (lambda r: (num(r, -40, 2),), lambda a: mp.expm1(M(a))),
        "pow": (None, None),
        "sin": (None, None),
        "fact": (lambda r: (Decimal(r.randint(0, 75)),), lambda a: mp.factorial(int(a))),
        "comb": (None, None),
        "perm": (None, None),
        "todeg": (lambda r: (num(r, -20, 97),), lambda a: M(a) * 180 / mp.pi),
        "torad": (lambda r: (num(r, -20, 99),), lambda a: M(a) * mp.pi / 180),
        "tohr": (lambda r: (num(r, -3, 6),), lambda a: to_hr(a)),
        "tohms": (lambda r: (num(r, -3, 6),), lambda a: to_hms(a)),
    }

    def pow_args(r):
        k = r.random()
        if k < 0.3:  # whole powers, negative bases too
            y = num(r, -5, 5)
            x = Decimal(r.randint(-60, 60))
        elif k < 0.4:
            y = Decimal(r.randint(-12, 12))
            x = Decimal(r.randint(-40, 40))
        else:
            y = abs(num(r, -30, 30))
            lim = 230 / max(abs(mp.log(M(y))), mp.mpf("1e-30"))
            x = Decimal(str(mp.nstr(mp.mpf(r.uniform(-1, 1)) * min(lim, 1e6), 12)))
        return y, x

    def pow_true(y, x):
        if y == 0:
            return None if x <= 0 else mp.mpf(0)
        if y < 0 and not is_int(x):
            return None
        if is_int(x):
            return mp.power(M(y), int(x))
        return mp.power(M(y), M(x))

    cases["pow"] = (pow_args, pow_true)

    def comb_args(r):
        n = r.randint(0, 400)
        return Decimal(n), Decimal(r.randint(0, n))

    cases["comb"] = (comb_args, lambda n, k: mp.binomial(int(n), int(k)))
    cases["perm"] = (comb_args, lambda n, k: mp.ff(int(n), int(k)))
    del cases["sin"]

    for mode in ("", "d", "g"):
        big = 99
        def targ(r, big=big):
            k = r.random()
            if k < 0.5:
                return (num(r, -3, 3),)
            if k < 0.6:
                return (num(r, -30, -3),)
            return (num(r, 3, big),)
        for fn, f in (("sin", mp.sin), ("cos", mp.cos), ("tan", mp.tan)):
            def true(a, f=f, mode=mode, fn=fn):
                v = f(angle_in(a, mode))
                if mode and abs(v) < mp.mpf("1e-50"):
                    v = mp.mpf(0)  # an exact multiple of a quarter turn
                if fn == "tan" and mode:
                    full = 360 if mode == "d" else 400
                    if Fraction(a) % (full // 2) == full // 4:
                        return None
                return v
            cases[fn + mode] = (targ, true)
        def unit_arg(r):
            return (num(r, -20, 0) if r.random() < 0.8 else Decimal(1) - abs(num(r, -12, -1)),)
        cases["asin" + mode] = (unit_arg, lambda a, mode=mode: angle_out(mp.asin(M(a)), mode)
                                if abs(a) <= 1 else None)
        cases["acos" + mode] = (unit_arg, lambda a, mode=mode: angle_out(mp.acos(M(a)), mode)
                                if abs(a) <= 1 else None)
        cases["atan" + mode] = (lambda r: (num(r, -40, 40),),
                                lambda a, mode=mode: angle_out(mp.atan(M(a)), mode))
    # Money: TVM's closed forms at 60 digits; I%YR checked by solving
    # again from the rate the calculator found.
    def tvm_args(r):
        n = Decimal(r.choice([12, 36, 60, 120, 360, 480, r.randint(1, 600)]))
        i = twelve(abs(num(r, -1, 1)))
        pv = twelve(num(r, 2, 6))
        pmt = twelve(num(r, 0, 4))
        fv = twelve(num(r, 2, 6)) if r.random() < 0.5 else Decimal(0)
        pyr = Decimal(r.choice([1, 2, 4, 12, 52, 365]))
        begin = Decimal(r.randint(0, 1))
        return n, i, pv, pmt, fv, pyr, begin

    def tvm_parts(x, which):
        n, i, pv, pmt, fv, pyr, begin = (M(v) for v in x)
        r_ = i / (100 * pyr)
        b = 1 + r_ * begin
        v = (1 + r_) ** -n
        a = (1 - v) / r_ if r_ != 0 else n
        return n, r_, pv, pmt, fv, b, v, a

    def tvm_true(which):
        def f(*x):
            n, r_, pv, pmt, fv, b, v, a = tvm_parts(x, which)
            if which == 0:
                k = b * pmt / r_
                vv = -(pv + k) / (fv - k)
                return None if vv <= 0 else -mp.log(vv) / mp.log(1 + r_)
            if which == 2:
                return -(b * pmt * a + fv * v)
            if which == 3:
                return -(pv + fv * v) / (b * a)
            return -(pv + b * pmt * a) / v
        return f

    for which, name in ((0, "tvmN"), (2, "tvmPV"), (3, "tvmPMT"), (4, "tvmFV")):
        cases[name] = (tvm_args, tvm_true(which))

    # I%YR: from a PMT made to fit a known rate, so a root exists.
    def tvmi_args(r):
        n, i, pv, pmt, fv, pyr, begin = tvm_args(r)
        x = (n, i, pv, pmt, fv, pyr, begin)
        nn, r_, pv_, pmt_, fv_, b, v, a = tvm_parts(x, 3)
        pmt = twelve(Decimal(mp.nstr(-(pv_ + fv_ * v) / (b * a), 20)))
        return n, i, pv, pmt, fv, pyr, begin

    def tvmi_true(n, i, pv, pmt, fv, pyr, begin):
        f = lambda rr: (M(pv) + (1 + rr * M(begin)) * M(pmt) * (1 - (1 + rr) ** -M(n)) / rr
                        + M(fv) * (1 + rr) ** -M(n))
        try:
            root = mp.findroot(f, M(i) / (100 * M(pyr)))
        except ValueError:  # two roots too close for mpmath too: not a case
            return "skip"
        return root * 100 * M(pyr)

    cases["tvmI"] = (tvmi_args, tvmi_true)

    def rate_args(r):
        return (Decimal(r.randint(0, 4)), Decimal(r.randint(0, 4)), twelve(abs(num(r, -2, 1))),
                Decimal(r.choice([1, 2, 4, 12, 52, 365, r.randint(1, 999)])))

    def rate_true(fr, to, x, p):
        x, p = M(x), M(p)
        c = [p * mp.log1p(x / (100 * p)), mp.log1p(x / 100), p * mp.log1p(x / 100), x / 100,
             365 * mp.log1p(x / 36000)][int(fr)]
        return [100 * p * mp.expm1(c / p), 100 * mp.expm1(c), 100 * mp.expm1(c / p), 100 * c,
                36000 * mp.expm1(c / 365)][int(to)]

    cases["rate"] = (rate_args, rate_true)

    import datetime

    def rdate(r):
        d = datetime.date(1600, 1, 1) + datetime.timedelta(days=r.randint(0, 3000000))
        return Decimal(f"{d.year}.{d.month:02d}{d.day:02d}")

    def pdate(x):
        s_ = f"{x:.4f}"
        y, md = s_.split(".")
        return datetime.date(int(y), int(md[:2]), int(md[2:]))

    def dateadd_true(d, k):
        try:
            e = pdate(d) + datetime.timedelta(days=int(k))
        except OverflowError:
            return None
        if e > datetime.date(9999, 12, 31) or e < datetime.date(1582, 10, 15):
            return None
        return Fraction(Decimal(f"{e.year}.{e.month:02d}{e.day:02d}"))

    cases["dateadd"] = (lambda r: (rdate(r), Decimal(r.randint(-100000, 100000))), dateadd_true)

    def feb29s(a, b):  # in (a, b]
        n = 0
        for y in range(min(a.year, b.year), max(a.year, b.year) + 1):
            if y % 4 == 0 and (y % 100 != 0 or y % 400 == 0):
                f = datetime.date(y, 2, 29)
                if a < f <= b:
                    n += 1
                if b < f <= a:
                    n -= 1
        return n

    def diff_true(basis, d1, d2):
        a, b = pdate(d1), pdate(d2)
        if basis == 2:
            a1, a2 = a.day, b.day
            if a1 == 31:
                a1 = 30
            if a2 == 31 and a1 >= 30:
                a2 = 30
            return Fraction((b.year - a.year) * 360 + (b.month - a.month) * 30 + a2 - a1)
        n = (b - a).days
        return Fraction(n - feb29s(a, b) if basis == 1 else n)

    for basis in (0, 1, 2):
        cases[f"datediff{basis}"] = (lambda r: (rdate(r), rdate(r)),
                                     lambda d1, d2, basis=basis: diff_true(basis, d1, d2))

    # Conversions (conv.h): each unit as an exact fraction of the SI unit,
    # written out here again from the definitions; temperatures through
    # kelvins.
    units = {
        1: [(1609344, 1000), (9144, 10**4), (3048, 10**4), (254, 10**4), (1000, 1), (1, 1),
            (1, 100), (1, 1000), (1852, 1), (6336000, 3937), (79200, 3937), (19800, 3937),
            (1200, 3937), (18288, 10**4)],
        2: [(1609344**2, 10**6), (9144**2, 10**8), (3048**2, 10**8), (254**2, 10**8), (10**6, 1),
            (10**4, 1), (1, 1), (1, 10**4), (40468564224, 10**7), (1200**2, 3937**2),
            (6336000**2, 3937**2), (19800**2, 3937**2), (79200**2, 3937**2)],
        3: [(3785411784, 10**12), (3785411784, 4 * 10**12), (3785411784, 8 * 10**12), (1, 1000),
            (9144**3, 10**12), (3048**3, 10**12), (254**3, 10**12), (1, 1),
            (3785411784, 16 * 10**12), (3785411784, 128 * 10**12), (3785411784, 256 * 10**12),
            (3785411784, 768 * 10**12), (1, 10**6), (454609, 10**8),
            (215042 * 254**3, 100 * 10**12), (215042 * 254**3, 400 * 10**12)],
        4: [(45359237, 10**8), (45359237, 16 * 10**8), (311034768, 10**10), (1, 1), (1, 1000),
            (1, 10**6), (2000 * 45359237, 10**8), (100 * 45359237, 10**8), (1000, 1)],
    }

    def to_k(i, v):
        return [(v + Fraction(45967, 100)) * Fraction(5, 9), v + Fraction(27315, 100),
                v * Fraction(5, 9), v][i]

    def from_k(j, k):
        return [k * Fraction(9, 5) - Fraction(45967, 100), k - Fraction(27315, 100),
                k * Fraction(9, 5), k][j]

    def conv_args(r):
        k = r.randint(1, 5)
        n = 4 if k == 5 else len(units[k])
        v = num(r, -2, 3) if k == 5 else num(r, -20, 20, neg=False)
        return (Decimal(k), Decimal(r.randrange(n)), Decimal(r.randrange(n)), v)

    def conv_true(k, i, j, v):
        k, i, j, v = int(k), int(i), int(j), Fraction(v)
        if k == 5:
            return v if i == j else from_k(j, to_k(i, v))
        (a, b), (c, d) = units[k][i], units[k][j]
        return v * Fraction(a, b) / Fraction(c, d)

    cases["conv"] = (conv_args, conv_true)
    return cases


def line_for(name, argv):
    """The oracle's line for a case."""
    if name.startswith("tvm"):
        which = {"tvmN": 0, "tvmI": 1, "tvmPV": 2, "tvmPMT": 3, "tvmFV": 4}[name]
        return f"tvm {which} {' '.join(text(a) for a in argv)}"
    if name.startswith("datediff"):
        return f"datediff {name[-1]} {' '.join(date_text(a) for a in argv)}"
    if name == "conv":
        return f"conv {' '.join(str(int(a)) for a in argv[:3])} {text(argv[3])}"
    if name == "dateadd":
        return f"dateadd {date_text(argv[0])} {text(argv[1])}"
    return f"{name} {' '.join(text(a) for a in argv)}"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("names", nargs="*", help="functions to check (default: all)")
    ap.add_argument("-n", type=int, default=2000, help="cases a function")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--show", type=int, default=0, help="print the N worst cases of each")
    ap.add_argument("--oracle", default=os.path.join(ROOT, "build", "dec_oracle"))
    args = ap.parse_args()
    rng = random.Random(args.seed)
    cases = mk_cases(rng)
    names = args.names or list(cases)
    bad = False
    for name in names:
        if name not in cases:
            sys.exit(f"no function {name}; there are: {' '.join(cases)}")
        maker, true = cases[name]
        argsets = [tuple(twelve(a) for a in maker(rng)) for _ in range(args.n)]
        inp = "".join(line_for(name, s) + "\n" for s in argsets)
        out = subprocess.run([args.oracle], input=inp, capture_output=True, text=True,
                             check=True).stdout.splitlines()
        exact = one = worse = status = 0
        worst = []
        for s, line in zip(argsets, out):
            st, *vals = line.split()
            want = true(*s)
            if isinstance(want, str):
                continue
            if want is None:
                if st == "0" or st == "1" or st == "2":
                    status += 1
                    worst.append((1e9, s, line, "an error"))
                continue
            wv, wst = round12(want)
            if st not in ("0", "1", "2"):
                status += 1
                worst.append((1e9, s, line, text(wv)))
                continue
            u = ulps(Decimal(vals[0]), wv)
            if u == 0:
                exact += 1
            elif u <= 1:
                one += 1
            else:
                worse += 1
            worst.append((u, s, line, text(wv)))
        bad = bad or worse > 0 or status > 0
        print(f"{name:7} {args.n:6}  exact {exact:6}  1 unit {one:5}  worse {worse:4}  "
              f"status {status:3}")
        worst.sort(key=lambda t: -t[0])
        for u, s, line, want in worst[: args.show]:
            if u > 0:
                print(f"    {' '.join(text(a) for a in s)} -> {line}  want {want} ({u:g})")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
