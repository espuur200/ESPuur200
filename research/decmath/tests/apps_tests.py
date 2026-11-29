#!/usr/bin/env python3
"""Calculator applications on each backend (T15-T19): percentages, TVM,
cash flows (NPV, IRR), statistics and the solver, every arithmetic step
done by the backend through the protocol (iterations steered from here,
one batch per function evaluation). The algorithms are the point as much
as the library: naive and stable forms are compared side by side.

    python3 research/decmath/tests/apps_tests.py [--serial PORT]

Writes results/host/apps.json and apps_summary.md (or results/esp32s3/).
"""
import argparse
import json
import math
import os
import sys
from fractions import Fraction

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle as O  # noqa: E402
import transport  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROFILES = [("e200", 12, "half_up"), ("double", 16, "half_even"), ("decnumber", 16, "half_even"),
            ("decnumber", 34, "half_even"), ("intel64", 16, "half_even"), ("intel128", 34, "half_even"),
            ("mpdec", 34, "half_even")]


class Calc:
    """A tiny register machine over the protocol: values live in slots 0-15."""

    def __init__(self, prof):
        self.prof = prof
        self.lines = []

    def begin(self):
        b, p, r = self.prof
        self.lines = [f"B {b} {p} {r}"]
        self.marks = []

    def set(self, slot, text):
        self.lines.append(f"S {slot} {text}")

    def op(self, name, dst, a, b=None):
        self.lines.append(f"O {name} {dst} {a}" + (f" {b}" if b is not None else ""))

    def mark(self):
        """Remember the answer of the last command."""
        self.marks.append(len(self.lines) - 1)

    def run(self):
        out = transport.run(self.lines)
        vals = []
        for i in self.marks:
            fl, _, v = out[i].partition(" ")
            vals.append((int(fl, 16), v))
        return vals


def rel(got, ref):
    g = O.parse(got)
    if g is None:
        return None
    if ref == 0:
        return float(abs(g))
    return float(abs(g - ref) / abs(ref))


def digits_ok(r):
    """Correct significant digits from a relative error."""
    if r is None:
        return None
    if r == 0:
        return 99
    return max(0, int(-math.log10(r)))


# ---- T15 percentages and currency ----------------------------------------------------

def t15(c):
    res = {}
    cases = [("200 x 10%", [("set", 0, "200"), ("set", 1, "10"), ("mul", 2, 0, 1), ("set", 3, "100"), ("div", 2, 2, 3)], "20"),
             ("200 + 10%", [("set", 0, "200"), ("set", 1, "1.1"), ("mul", 2, 0, 1)], "220"),
             ("200 - 10%", [("set", 0, "200"), ("set", 1, "0.9"), ("mul", 2, 0, 1)], "180"),
             ("%CH 100 -> 120", [("set", 0, "100"), ("set", 1, "120"), ("sub", 2, 1, 0), ("div", 2, 2, 0), ("set", 3, "100"), ("mul", 2, 2, 3)], "20"),
             ("%CH 120 -> 100", [("set", 0, "120"), ("set", 1, "100"), ("sub", 2, 1, 0), ("div", 2, 2, 0), ("set", 3, "100"), ("mul", 2, 2, 3)], str(Fraction(-50, 3))),
             ("margin cost 80 price 100", [("set", 0, "80"), ("set", 1, "100"), ("sub", 2, 1, 0), ("div", 2, 2, 1), ("set", 3, "100"), ("mul", 2, 2, 3)], "20"),
             ("markup cost 80 price 100", [("set", 0, "80"), ("set", 1, "100"), ("sub", 2, 1, 0), ("div", 2, 2, 0), ("set", 3, "100"), ("mul", 2, 2, 3)], "25"),
             ("100 +10% -10%", [("set", 0, "100"), ("set", 1, "1.1"), ("set", 3, "0.9"), ("mul", 2, 0, 1), ("mul", 2, 2, 3)], "99"),
             ("1000.05 x 0.1", [("set", 0, "1000.05"), ("set", 1, "0.1"), ("mul", 2, 0, 1)], "100.005")]
    for name, prog, want in cases:
        c.begin()
        for st in prog:
            if st[0] == "set":
                c.set(st[1], st[2])
            else:
                c.op(st[0], st[1], st[2], st[3])
        c.mark()
        (fl, v), = c.run()
        w = Fraction(want) if "/" in want else O.parse(want)
        res[name] = {"got": v, "exact": O.parse(v) == w, "rel_error": rel(v, w)}
    return res


# ---- T16 TVM -------------------------------------------------------------------------------

def tvm_fv(c, n, i, pv, pmt, begin, stable):
    """FV = -(PV (1+i)^N + PMT (1+iS) ((1+i)^N - 1)/i), on the backend."""
    c.begin()
    c.set(0, n)
    c.set(1, i)
    c.set(2, pv)
    c.set(3, pmt)
    c.set(4, "1")
    if stable:
        c.op("log1p", 5, 1)       # ln(1+i)
        c.op("mul", 5, 5, 0)      # N ln(1+i)
        c.op("expm1", 6, 5)       # (1+i)^N - 1
        c.op("add", 7, 6, 4)      # (1+i)^N
    else:
        c.op("add", 7, 1, 4)      # 1+i
        c.op("pow", 7, 7, 0)      # (1+i)^N
        c.op("sub", 6, 7, 4)      # (1+i)^N - 1
    c.op("div", 6, 6, 1)          # annuity factor
    if begin:
        c.op("add", 8, 1, 4)
        c.op("mul", 6, 6, 8)
    c.op("mul", 6, 6, 3)
    c.op("mul", 7, 7, 2)
    c.op("add", 9, 6, 7)
    c.op("neg", 9, 9)
    c.mark()
    return c.run()[0][1]


def fv_exact(n, i, pv, pmt, begin):
    n, i, pv, pmt = int(n), Fraction(i), Fraction(pv), Fraction(pmt)
    g = (1 + i) ** n
    if i == 0:
        return -(pv + n * pmt)
    return -(pv * g + pmt * (1 + (i if begin else 0)) * (g - 1) / i)


def t16(c):
    res = {}
    cases = [("simple", "1", "0.1", "-1000", "0", False, "1100"), ("compound", "2", "0.1", "-1000", "0", False, "1210"),
             ("negative rate", "1", "-0.1", "-1000", "0", False, "900"), ("END annuity", "2", "0.1", "0", "-100", False, "210"),
             ("BEGIN annuity", "2", "0.1", "0", "-100", True, "231")]
    for name, n, i, pv, pmt, beg, want in cases:
        for stable in (False, True):
            v = tvm_fv(c, n, i, pv, pmt, beg, stable)
            res[f"{name} ({'expm1/log1p' if stable else '(1+i)^N'})"] = {"got": v, "exact": O.parse(v) == O.parse(want)}
    # mortgage PMT: PV 100000, 6%/12, N 360, FV 0 (reference exact rational)
    i, n, pv = Fraction(6, 1200), 360, Fraction(100000)
    g = (1 + i) ** n
    want = -pv * g * i / (g - 1)
    c.begin()
    c.set(0, "360"); c.set(1, "0.005"); c.set(2, "100000"); c.set(4, "1")
    c.op("add", 5, 1, 4); c.op("pow", 5, 5, 0); c.op("sub", 6, 5, 4)
    c.op("mul", 7, 2, 5); c.op("mul", 7, 7, 1); c.op("div", 7, 7, 6); c.op("neg", 7, 7); c.mark()
    v = c.run()[0][1]
    res["mortgage PMT"] = {"got": v, "rel_error": rel(v, want), "correct_digits": digits_ok(rel(v, want)),
                           "reference": O.to_sci(want, 20)}
    # low rates: annuity factor ((1+i)^N - 1)/i vs expm1(N log1p(i))/i, N = 360
    low = {}
    for k in range(2, 21, 2):
        i = f"1e-{k}"
        exact = fv_exact(360, i, "0", "-1", False)
        a = tvm_fv(c, "360", i, "0", "-1", False, False)
        b = tvm_fv(c, "360", i, "0", "-1", False, True)
        low[i] = {"naive_digits": digits_ok(rel(a, exact)), "stable_digits": digits_ok(rel(b, exact)),
                  "naive": a, "stable": b}
    res["low rate annuity N=360"] = low
    return res


# ---- T17 NPV / IRR -------------------------------------------------------------------------

def npv(c, flows, rate):
    """Horner: v = CF_n; v = v/(1+r) + CF_t, t = n-1..0."""
    c.begin()
    c.set(0, rate)
    c.set(1, "1")
    c.op("add", 2, 0, 1)
    c.set(3, flows[-1])
    for f in reversed(flows[:-1]):
        c.set(4, f)
        c.op("div", 3, 3, 2)
        c.op("add", 3, 3, 4)
    c.mark()
    fl, v = c.run()[0]
    return O.parse(v)


def npv_exact(flows, rate):
    r = Fraction(rate)
    return sum(Fraction(f) / (1 + r) ** t for t, f in enumerate(flows))


def irr(c, flows, guess="0.1", tol_digits=None):
    """Secant on NPV(r), then bisection if a sign change is found; returns (rate, iterations, status)."""
    p = c.prof[1]
    x0, x1 = Fraction(0), Fraction(guess)
    f0, f1 = npv(c, flows, O.to_sci(x0)), npv(c, flows, O.to_sci(x1))
    it = 0
    for it in range(1, 60):
        if f0 is None or f1 is None:
            return None, it, "domain"
        if f1 == 0:
            return x1, it, "root"
        if f1 == f0:
            break
        x2 = x1 - f1 * (x1 - x0) / (f1 - f0)
        x2 = O.round_fraction(x2, p, "half_even") if x2 != 0 else x2
        if x2 <= -1:
            x2 = (x1 - 1) / 2
        if abs(x2 - x1) <= abs(x2) * Fraction(10) ** -(p - 1):
            return x2, it, "converged"
        x0, f0, x1, f1 = x1, f1, x2, npv(c, flows, O.to_sci(x2))
    return x1, it, "no_convergence"


def t17(c):
    res = {}
    for flows, rate, want in [(["-100", "110"], "0.1", "0"), (["-1000", "1210"], "0", "210"),
                              (["-1000", "0", "1210"], "0.1", "0"), (["-100", "30", "40", "50"], "0", "20"),
                              (["-100", "60", "60"], "0.1", None)]:
        v = npv(c, flows, rate)
        ex = npv_exact(flows, rate)
        res[f"NPV {flows} @ {rate}"] = {"got": O.to_sci(v) if v is not None else None, "exact": v == ex,
                                        "abs_error": float(abs(v - ex)) if v is not None else None}
    for flows, want in [(["-100", "110"], ["0.1"]), (["-1000", "0", "1210"], ["0.1"]), (["-100", "100"], ["0"]),
                        (["-100", "90"], ["-0.1"]), (["-100", "230", "-132"], ["0.1", "0.2"]),
                        (["-100", "200", "-100"], ["0"]), (["-100", "-50", "-20"], []), (["100", "50", "20"], [])]:
        r, it, st = irr(c, flows)
        near = None
        if r is not None and want:
            near = min(want, key=lambda w: abs(r - Fraction(w)))
        res[f"IRR {flows}"] = {"rate": O.to_sci(r, 20) if r is not None else None, "iterations": it, "status": st,
                               "expected": want, "error": float(abs(r - Fraction(near))) if near is not None else None}
    # 100 equal flows: NPV at 5% against the exact value
    flows = ["-1000"] + ["15"] * 100
    v = npv(c, flows, "0.05")
    ex = npv_exact(flows, "0.05")
    res["NPV 100 flows"] = {"rel_error": float(abs(v - ex) / abs(ex)) if v is not None else None}
    return res


# ---- T18 statistics ------------------------------------------------------------------------

def var_methods(c, xs):
    """Population and sample variance by naive one-pass, two-pass and Welford, on the backend."""
    n = len(xs)
    out = {}
    # naive: (sum x^2 - (sum x)^2 / n) / (n - 1)
    c.begin()
    c.set(0, "0"); c.set(1, "0"); c.set(5, str(n)); c.set(6, str(n - 1))
    for x in xs:
        c.set(2, x); c.op("add", 0, 0, 2); c.op("sq", 3, 2); c.op("add", 1, 1, 3)
    c.op("sq", 4, 0); c.op("div", 4, 4, 5); c.op("sub", 4, 1, 4); c.op("div", 7, 4, 6); c.mark()
    out["naive"] = c.run()[0][1]
    # two-pass
    c.begin()
    c.set(0, "0"); c.set(5, str(n)); c.set(6, str(n - 1))
    for x in xs:
        c.set(2, x); c.op("add", 0, 0, 2)
    c.op("div", 0, 0, 5); c.set(1, "0")
    for x in xs:
        c.set(2, x); c.op("sub", 3, 2, 0); c.op("sq", 3, 3); c.op("add", 1, 1, 3)
    c.op("div", 7, 1, 6); c.mark()
    out["two_pass"] = c.run()[0][1]
    # Welford
    c.begin()
    c.set(0, "0"); c.set(1, "0"); c.set(6, str(n - 1))
    for k, x in enumerate(xs, 1):
        c.set(2, x); c.set(5, str(k))
        c.op("sub", 3, 2, 0)          # d = x - mean
        c.op("div", 4, 3, 5)          # d / k
        c.op("add", 0, 0, 4)          # mean += d/k
        c.op("sub", 4, 2, 0)          # x - new mean
        c.op("mul", 4, 4, 3)
        c.op("add", 1, 1, 4)          # M2 += d (x - mean)
    c.op("div", 7, 1, 6); c.mark()
    out["welford"] = c.run()[0][1]
    return out


def t18(c):
    res = {}
    for name, xs in [("[1..5]", ["1", "2", "3", "4", "5"]),
                     ("1e12 + [1..5]", [str(10 ** 12 + k) for k in range(1, 6)]),
                     ("1e15 + [1..5]", [str(10 ** 15 + k) for k in range(1, 6)]),
                     ("1e9 + 0.1 k, 1000 points", [str(Fraction(10 ** 9) + Fraction(k, 10)).replace("/", "") if False
                                                   else O.to_sci(Fraction(10 ** 10 + k, 10)) for k in range(1000)])]:
        exact_mean = sum(Fraction(x) for x in xs) / len(xs)
        exact = sum((Fraction(x) - exact_mean) ** 2 for x in xs) / (len(xs) - 1)
        got = var_methods(c, xs)
        res[name] = {m: {"got": v, "correct_digits": digits_ok(rel(v, exact))} for m, v in got.items()}
        res[name]["exact_sample_variance"] = O.to_sci(exact, 20)
    # regression y = 2x + 1
    c.begin()
    xs, ys = ["1", "2", "3", "4", "5"], ["3", "5", "7", "9", "11"]
    for s in (0, 1, 2, 3):
        c.set(s, "0")
    c.set(9, "5")
    for x, y in zip(xs, ys):
        c.set(4, x); c.set(5, y)
        c.op("add", 0, 0, 4); c.op("add", 1, 1, 5); c.op("mul", 6, 4, 5); c.op("add", 2, 2, 6)
        c.op("sq", 6, 4); c.op("add", 3, 3, 6)
    # slope = (n Sxy - Sx Sy) / (n Sxx - Sx^2)
    c.op("mul", 6, 9, 2); c.op("mul", 7, 0, 1); c.op("sub", 6, 6, 7)
    c.op("mul", 7, 9, 3); c.op("sq", 8, 0); c.op("sub", 7, 7, 8); c.op("div", 10, 6, 7); c.mark()
    c.op("mul", 11, 10, 0); c.op("sub", 11, 1, 11); c.op("div", 11, 11, 9); c.mark()
    (f1, slope), (f2, icpt) = c.run()
    res["regression y=2x+1"] = {"slope": slope, "intercept": icpt,
                                "exact": O.parse(slope) == 2 and O.parse(icpt) == 1}
    return res


# ---- T19 solver ---------------------------------------------------------------------------

FUNCS = {
    "x^2-2": ([("sq", 1, 0), ("set", 2, "2"), ("sub", 3, 1, 2)], ["1.4142135623730950488016887242096980785696718753769"]),
    "cos x - x": ([("cos", 1, 0), ("sub", 3, 1, 0)], ["0.73908513321516064165531208767387340401341175890076"]),
    "exp x - 2": ([("exp", 1, 0), ("set", 2, "2"), ("sub", 3, 1, 2)], ["0.69314718055994530941723212145817656807550013436026"]),
    "ln x - 1": ([("ln", 1, 0), ("set", 2, "1"), ("sub", 3, 1, 2)], ["2.7182818284590452353602874713526624977572470937000"]),
    "x^3 - 8": ([("sq", 1, 0), ("mul", 1, 1, 0), ("set", 2, "8"), ("sub", 3, 1, 2)], ["2"]),
    "(x-1)^2": ([("set", 2, "1"), ("sub", 1, 0, 2), ("sq", 3, 1)], ["1"]),
    "x^2+1": ([("sq", 1, 0), ("set", 2, "1"), ("add", 3, 1, 2)], []),
    "(x-1)(x-1.000000001)": ([("set", 2, "1"), ("sub", 1, 0, 2), ("set", 2, "1.000000001"), ("sub", 4, 0, 2),
                              ("mul", 3, 1, 4)], ["1", "1.000000001"]),
}


def feval(c, prog, x):
    c.begin()
    c.set(0, O.to_sci(x) if isinstance(x, Fraction) else x)
    for st in prog:
        if st[0] == "set":
            c.set(st[1], st[2])
        elif len(st) == 3:
            c.op(st[0], st[1], st[2])
        else:
            c.op(st[0], st[1], st[2], st[3])
    c.mark()
    fl, v = c.run()[0]
    return O.parse(v)


def solve(c, prog, a, b, method, p):
    """Bisection, secant or Brent-style (secant with bisection fallback) on [a, b]."""
    a, b = Fraction(a), Fraction(b)
    fa, fb = feval(c, prog, a), feval(c, prog, b)
    evals = 2
    if fa is None or fb is None:
        return None, evals, "domain"
    tol = lambda x: abs(x) * Fraction(10) ** -(p - 1) + Fraction(10) ** -(p + 50)
    rnd = lambda x: O.round_fraction(x, p, "half_even") if x != 0 else x
    for it in range(200):
        if fb == 0:
            return b, evals, "root"
        if method == "bisection":
            if fa * fb > 0:
                return None, evals, "no_sign_change"
            m = rnd((a + b) / 2)
            fm = feval(c, prog, m); evals += 1
            if m in (a, b) or abs(b - a) <= tol(m):
                return m, evals, "converged"
            if (fm < 0) == (fa < 0):
                a, fa = m, fm
            else:
                b, fb = m, fm
            continue
        if fb == fa:
            return b, evals, "flat"
        s = rnd(b - fb * (b - a) / (fb - fa))
        if method == "brent" and fa * fb < 0 and not (min(a, b) < s < max(a, b)):
            s = rnd((a + b) / 2)
        fs = feval(c, prog, s); evals += 1
        if fs is None:
            return None, evals, "domain"
        if abs(s - b) <= tol(s):
            return s, evals, "converged"
        if method == "brent" and fa * fb < 0:
            if (fs < 0) == (fa < 0):
                a, fa = s, fs
            else:
                b, fb = s, fs
            if abs(fa) < abs(fb):
                a, b, fa, fb = b, a, fb, fa
        else:
            a, fa, b, fb = b, fb, s, fs
    return b, evals, "no_convergence"


def t19(c):
    res = {}
    p = c.prof[1]
    for name, (prog, roots) in FUNCS.items():
        for method in ("bisection", "secant", "brent"):
            a, b = ("0.5", "2") if name != "ln x - 1" else ("1", "4")
            if name == "(x-1)^2":
                a, b = "0.5", "1.7"
            r, evals, st = solve(c, prog, a, b, method, p)
            err = None
            if r is not None and roots:
                err = float(min(abs(r - Fraction(x)) / abs(Fraction(x)) for x in roots))
            res[f"{name} {method}"] = {"root": O.to_sci(r, 20) if r is not None else None, "evals": evals,
                                       "status": st, "rel_error": err, "correct_digits": digits_ok(err)}
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial")
    ap.add_argument("--profiles", nargs="*")
    args = ap.parse_args()
    out_dir = os.path.join(ROOT, "results", "esp32s3" if args.serial else "host")
    if args.serial:
        transport.use_serial(args.serial)
    profs = PROFILES
    if args.profiles:
        profs = [(s.split(":")[0], int(s.split(":")[1]), s.split(":")[2]) for s in args.profiles]
    results = {}
    for prof in profs:
        c = Calc(prof)
        name = f"{prof[0]}/{prof[1]}"
        results[name] = {"T15": t15(c), "T16": t16(c), "T17": t17(c), "T18": t18(c), "T19": t19(c)}
        print(name, "done", flush=True)
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "apps.json"), "w") as f:
        json.dump(results, f, indent=1, ensure_ascii=False)
    # compact summary
    lines = ["# Calculator applications (T15-T19)", "", "Generated by `tests/apps_tests.py`.", ""]
    names = list(results)
    lines.append("| Check | " + " | ".join(names) + " |")
    lines.append("|---|" + "---|" * len(names))

    def row(label, get):
        vals = []
        for n in names:
            try:
                vals.append(str(get(results[n])))
            except (KeyError, TypeError):
                vals.append("-")
        lines.append(f"| {label} | " + " | ".join(vals) + " |")
    row("T15 exact percentage cases (of 9)", lambda r: sum(1 for v in r["T15"].values() if v["exact"]))
    row("T16 exact TVM cases (of 10)", lambda r: sum(1 for k, v in r["T16"].items() if isinstance(v, dict) and v.get("exact")))
    row("T16 mortgage PMT digits", lambda r: r["T16"]["mortgage PMT"]["correct_digits"])
    for k in ("1e-4", "1e-8", "1e-12", "1e-16", "1e-20"):
        row(f"T16 annuity digits i={k} naive / expm1-log1p",
            lambda r, k=k: f"{r['T16']['low rate annuity N=360'][k]['naive_digits']} / {r['T16']['low rate annuity N=360'][k]['stable_digits']}")
    row("T17 exact NPV (of 5)", lambda r: sum(1 for k, v in r["T17"].items() if k.startswith("NPV [") and v["exact"]))
    row("T17 IRR [-100,230,-132] found", lambda r: r["T17"]["IRR ['-100', '230', '-132']"]["rate"])
    row("T17 IRR no-solution cases status", lambda r: r["T17"]["IRR ['-100', '-50', '-20']"]["status"])
    for ds in ("1e12 + [1..5]", "1e15 + [1..5]"):
        row(f"T18 variance digits {ds} naive/two-pass/Welford",
            lambda r, ds=ds: "/".join(str(r["T18"][ds][m]["correct_digits"]) for m in ("naive", "two_pass", "welford")))
    row("T18 regression exact", lambda r: r["T18"]["regression y=2x+1"]["exact"])
    for fn in ("x^2-2", "cos x - x", "(x-1)^2", "(x-1)(x-1.000000001)", "x^2+1"):
        row(f"T19 {fn}: digits (evals) bisection/secant/brent",
            lambda r, fn=fn: " / ".join(f"{r['T19'][f'{fn} {m}']['correct_digits']}({r['T19'][f'{fn} {m}']['evals']},"
                                        f"{r['T19'][f'{fn} {m}']['status'][:4]})" for m in ("bisection", "secant", "brent")))
    with open(os.path.join(out_dir, "apps_summary.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
