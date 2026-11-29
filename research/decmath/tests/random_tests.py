#!/usr/bin/env python3
"""Randomized and sweep tests (T22, and the T02 / T03 sweeps), fixed seeds.

    python3 research/decmath/tests/random_tests.py               # everything
    python3 research/decmath/tests/random_tests.py arith funcs   # some parts
    python3 research/decmath/tests/random_tests.py -n 2000 funcs # fewer cases

Parts:
  arith    100,000 random add/sub/mul/div/sqrt a profile, each checked to be
           correctly rounded (Oracle B with integer rounding, not libmpdec)
  funcs    10,000 random arguments per function per profile, error in ULP
           against mpmath (references shared by profiles of one precision)
  parse    10,000 random strings: parse, format with every digit, parse
           again (must give the same number); and parse correctly rounded
  props    properties (a+0=a, a*1=a, a-a=0, commutativity, abs, sqrt>=0,
           floor<=a<=ceil) on 10,000 random values
  seq      10,000 random sequences of 8 operations, each step checked
  sweep    T02: (1/n) n and 1/(1/n) for n = 2..10000; T03-003: 1/(sqrt(1/n))^2
           for n = 1..10000; T03-005: repeated sqrt then square
Writes results/host/random_summary.md and random.json.
"""
import argparse
import json
import multiprocessing as mpc
import os
import random
import subprocess
import sys
import time
from fractions import Fraction

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle as O  # noqa: E402
import transport  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RUNNER = os.path.join(ROOT, "build", "dm_run")

ARITH_PROFILES = [("e200", 12, "half_up"), ("double", 16, "half_even"), ("decnumber", 12, "half_up"),
                  ("decnumber", 16, "half_even"), ("decnumber", 34, "half_even"), ("decnumber", 34, "half_up"),
                  ("decnumber", 34, "down"), ("decnumber", 34, "floor"), ("intel64", 16, "half_even"),
                  ("intel128", 34, "half_even"), ("intel128", 34, "down"), ("mpdec", 16, "half_even"),
                  ("mpdec", 34, "half_even"), ("mpdec", 34, "ceiling"), ("mapm", 16, "half_up"),
                  ("mapm", 34, "half_up")]
FUNC_PROFILES = [("e200", 12, "half_up"), ("double", 16, "half_even"), ("decnumber", 16, "half_even"),
                 ("decnumber", 34, "half_even"), ("intel64", 16, "half_even"), ("intel128", 34, "half_even"),
                 ("mpdec", 34, "half_even"), ("mapm", 34, "half_up")]
EXP_RANGE = {"e200": 90, "double": 290}

# function: (argument generator kind, ...)
FUNCS = ["sqrt", "exp", "expm1", "ln", "log10", "log1p", "pow", "sin", "cos", "tan", "asin", "acos", "atan",
         "sind", "cosd", "tand", "asind", "acosd", "atand", "sinh", "cosh", "tanh", "cbrt", "atan2", "exp10"]


def run(lines):
    return transport.run(lines)


def rand_dec(rng, p, emin, emax, neg=True):
    """A random decimal string with up to p digits and exponent in [emin, emax]."""
    nd = rng.choice([1, 2, 3, p // 2, p, p]) if p > 3 else p
    digits = str(rng.randint(10 ** (nd - 1), 10 ** nd - 1))
    e = rng.randint(emin, emax)
    s = digits[0] + ("." + digits[1:] if nd > 1 else "") + f"e{e}"
    if neg and rng.random() < 0.5:
        s = "-" + s
    return s


def mp_arg(fn, rng, p):
    """A random argument (or pair) inside fn's domain, as strings."""
    r = rng.random
    def d(lo, hi, neg=True):
        return rand_dec(rng, p, lo, hi, neg)
    if fn in ("sqrt", "ln", "log10", "cbrt"):
        return [d(-30, 30, fn == "cbrt")]
    if fn in ("exp", "expm1", "sinh", "cosh", "tanh", "exp10"):
        return [d(-12, 1)] if r() < 0.7 else [str(round(rng.uniform(-200, 200), rng.randint(0, 6)))]
    if fn == "log1p":
        return [d(-30, -1)]
    if fn == "pow":
        return [d(-3, 2, False), str(round(rng.uniform(-30, 30), rng.randint(0, 4)))]
    if fn in ("sin", "cos", "tan"):
        return [d(-10, 1)] if r() < 0.8 else [d(2, 22)]
    if fn in ("asin", "acos", "asind", "acosd"):
        return ["%s0.%s" % ("-" if r() < 0.5 else "", str(rng.randint(0, 10 ** (p - 1))).rjust(p - 1, "0"))]
    if fn in ("atan", "atand"):
        return [d(-15, 15)]
    if fn in ("sind", "cosd", "tand"):
        return [str(round(rng.uniform(-720, 720), rng.randint(0, p - 4)))] if r() < 0.8 else [d(-6, 9)]
    if fn == "atan2":
        return [d(-10, 10), d(-10, 10)]
    raise KeyError(fn)


def _ref_worker(job):
    fn, args, p = job
    try:
        v = O.func(fn, [O.parse(a) for a in args], p)
        return ("v", v.numerator, v.denominator)
    except O.Domain as e:
        return ("d", e.kind, 0)


def references(jobs, pool):
    return pool.map(_ref_worker, jobs, chunksize=64)


def classify_ulp(got, ref, p):
    if ref == 0:
        return 0.0 if got == 0 else float("inf")
    return float(abs(got - ref) / O.ulp(ref, p))


# ---- arith ------------------------------------------------------------------------

def part_arith(n, results):
    ops = ["add", "sub", "mul", "div", "sqrt"]
    for prof in ARITH_PROFILES:
        b, p, rnd = prof
        rng = random.Random(f"arith-{b}-{p}")
        er = EXP_RANGE.get(b, 60)
        lines = [f"B {b} {p} {rnd}"]
        cases = []
        for i in range(n):
            op = ops[i % len(ops)]
            a = rand_dec(rng, p, -er // 2, er // 2, op != "sqrt")
            bb = rand_dec(rng, p, -er // 2, er // 2) if op != "sqrt" else None
            if op == "add" and rng.random() < 0.3:  # near-cancellation
                bb = ("-" + a) if not a.startswith("-") else a[1:]
                bb = bb[:-3] + str(rng.randint(0, 9)) + bb[-2:] if len(bb) > 6 else bb
            lines += [f"S 0 {a}"] + ([f"S 1 {bb}"] if bb else []) + [f"O {op} 2 0 1"]
            cases.append((op, a, bb))
        if lines and run([lines[0]])[0] != "OK":
            results[f"arith {b}/{p}/{rnd}"] = {"status": "unsupported"}
            continue
        out = run(lines)[1:]
        k = 0
        bad, inexact_parse, worst = 0, 0, []
        for op, a, bb in cases:
            sa = out[k]; k += 1
            sb = None
            if bb:
                sb = out[k]; k += 1
            sr = out[k]; k += 1
            fa = O.parse(sa.split(" ", 1)[1])
            fb = O.parse(sb.split(" ", 1)[1]) if sb else None
            got = O.parse(sr.split(" ", 1)[1])
            if fa is None or (bb and fb is None):
                continue
            if fa != O.parse(a) or (bb and fb != O.parse(bb)):
                inexact_parse += 1
            try:
                exact = O.exact_op(op, fa, fb) if op != "sqrt" else None
                if op == "sqrt":
                    ref = O.func("sqrt", [fa], p)
                    # General Decimal Arithmetic (decNumber, libmpdec): square root
                    # is always rounded half-even, whatever the context says
                    want = O.round_fraction(ref, p, "half_even" if b in ("decnumber", "mpdec") else rnd)
                    # sqrt references are mpmath: correct rounding is checked only away from ties
                    exact = ref
                else:
                    want = O.round_fraction(exact, p, rnd)
            except O.Domain:
                continue
            if b == "double":
                want = Fraction(float(exact)) if exact != 0 else Fraction(0)
            if exact != 0 and b != "double":
                ae = O.adjexp(want) if want != 0 else 0
                lo = -EXP_RANGE.get(b, 10 ** 6) if b in EXP_RANGE else -10 ** 6
                if b == "e200" and (ae > 99 or ae < -99):
                    continue
            if got != want:
                bad += 1
                if len(worst) < 5:
                    worst.append(f"{op} {a} {bb or ''} -> {sr} want {O.to_sci(want)}")
        results[f"arith {b}/{p}/{rnd}"] = {"cases": len(cases), "not_correctly_rounded": bad,
                                           "inputs_rounded_on_entry": inexact_parse, "examples": worst}
        print(f"arith {b}/{p}/{rnd}: {len(cases)} cases, {bad} not correctly rounded")


# ---- funcs ------------------------------------------------------------------------

def part_funcs(n, results, pool, only=None):
    by_p = {}
    for prof in FUNC_PROFILES:
        by_p.setdefault(prof[1], []).append(prof)
    for p, profs in by_p.items():
        for fn in FUNCS:
            if only and fn not in only:
                continue
            rng = random.Random(f"funcs-{fn}-{p}")
            args = [mp_arg(fn, rng, p) for _ in range(n)]
            t0 = time.time()
            refs = references([(fn, a, p) for a in args], pool)
            tref = time.time() - t0
            for prof in profs:
                b, _, rnd = prof
                lines = [f"B {b} {p} {rnd}", f"K {fn}"]
                for a in args:
                    lines.append(f"S 0 {a[0]}")
                    if len(a) > 1:
                        lines.append(f"S 1 {a[1]}")
                    lines.append(f"O {fn} 2 0 1")
                out = run(lines)
                kind = out[1]
                if kind == "unsupported":
                    results[f"func {fn} {b}/{p}"] = {"kind": kind}
                    continue
                k = 2
                ulps, wrong_status, cr, total, skipped = [], 0, 0, 0, 0
                worst = []
                for a, rf in zip(args, refs):
                    ins = []
                    for _ in a:
                        ins.append(O.parse(out[k].split(" ", 1)[1])); k += 1
                    fl_s, _, val = out[k].partition(" "); k += 1
                    fl = int(fl_s, 16)
                    # judge against the reference of the backend's own (rounded) inputs
                    if any(x is None for x in ins):
                        skipped += 1
                        continue
                    if [O.parse(x) for x in a] != ins:
                        try:
                            v = O.func(fn, ins, p)
                            rf = ("v", v.numerator, v.denominator)
                        except O.Domain as e:
                            rf = ("d", e.kind, 0)
                    got = O.parse(val)
                    if rf[0] == "d":
                        if got is not None and not (fl & 0x560):
                            wrong_status += 1
                        continue
                    ref = Fraction(rf[1], rf[2])
                    lim = EXP_RANGE.get(b)
                    if ref != 0 and (b == "e200" and abs(O.adjexp(ref)) > 99):
                        skipped += 1
                        continue
                    if got is None:
                        wrong_status += 1
                        if len(worst) < 3:
                            worst.append((float("inf"), f"{fn}{tuple(a)} -> {val} flags {fl:x}"))
                        continue
                    total += 1
                    u = classify_ulp(got, ref, p)
                    want = O.round_fraction(ref, p, rnd) if b != "double" else Fraction(float(ref))
                    if got == want:
                        cr += 1
                    ulps.append(u)
                    if u > 0.5 and (len(worst) < 3 or u > min(w[0] for w in worst)):
                        worst.append((u, f"{fn}{tuple(a)} -> {val[:40]} ({u:.3g} ulp)"))
                        worst.sort(reverse=True)
                        worst = worst[:3]
                ulps.sort()
                res = {"kind": kind, "cases": total, "correctly_rounded": cr,
                       "max_ulp": ulps[-1] if ulps else None,
                       "median_ulp": ulps[len(ulps) // 2] if ulps else None,
                       "p99_ulp": ulps[int(len(ulps) * 0.99)] if ulps else None,
                       "over_1ulp": sum(1 for u in ulps if u > 1),
                       "wrong_status": wrong_status, "skipped_range": skipped,
                       "worst": [w[1] for w in worst]}
                results[f"func {fn} {b}/{p}"] = res
                print(f"func {fn:6} {b:9}/{p}: {total} cases, max {res['max_ulp']:.3g} ulp, "
                      f">1ulp {res['over_1ulp']}, cr {cr}, status {wrong_status} (refs {tref:.1f}s)"
                      if ulps else f"func {fn} {b}/{p}: no cases")


# ---- parse / props / seq ----------------------------------------------------------------

def part_parse(n, results):
    for prof in ARITH_PROFILES[:5] + ARITH_PROFILES[8:10] + ARITH_PROFILES[11:13] + ARITH_PROFILES[14:]:
        b, p, rnd = prof
        rng = random.Random(f"parse-{b}-{p}")
        er = EXP_RANGE.get(b, 300)
        strs = []
        for _ in range(n):
            nd = rng.randint(1, p + 6)
            digits = str(rng.randint(0, 10 ** nd - 1)).rjust(nd, "0")
            pt = rng.randint(0, nd)
            s = ("-" if rng.random() < 0.5 else "") + digits[:pt] + ("." if pt < nd or rng.random() < 0.2 else "") + digits[pt:]
            if rng.random() < 0.5:
                s += rng.choice("eE") + rng.choice(["", "+", "-"]) + str(rng.randint(0, er // 2))
            if s.strip("-.") == "" or s in ("-", "."):
                s = "0"
            strs.append(s)
        lines = [f"B {b} {p} {rnd}"]
        for s in strs:
            lines.append(f"S 0 {s}")
        out = run(lines)[1:]
        # round trip: parse what was written
        lines2 = [f"B {b} {p} {rnd}"] + [f"S 0 {o.split(' ', 1)[1]}" for o in out]
        out2 = run(lines2)[1:]
        bad_cr, bad_rt, invalid = 0, 0, 0
        ex = []
        for s, o, o2 in zip(strs, out, out2):
            v = O.parse(o.split(" ", 1)[1])
            v2 = O.parse(o2.split(" ", 1)[1])
            want = O.parse(s)
            if v is None:
                invalid += 1
                continue
            if b == "double":
                w = Fraction(float(want))
            else:
                w = O.round_fraction(want, p, rnd)
            if b == "e200" and w != 0 and abs(O.adjexp(w)) > 99:
                continue
            if v != w:
                bad_cr += 1
                if len(ex) < 3:
                    ex.append(f"{s} -> {o}")
            if v2 != v:
                bad_rt += 1
        results[f"parse {b}/{p}/{rnd}"] = {"cases": n, "not_correctly_rounded": bad_cr, "round_trip_fail": bad_rt,
                                           "invalid": invalid, "examples": ex}
        print(f"parse {b}/{p}: {n}, not cr {bad_cr}, round trip fail {bad_rt}, invalid {invalid}")


def part_props(n, results):
    for prof in ARITH_PROFILES[:5] + ARITH_PROFILES[8:10] + ARITH_PROFILES[11:13] + ARITH_PROFILES[14:]:
        b, p, rnd = prof
        rng = random.Random(f"props-{b}-{p}")
        er = EXP_RANGE.get(b, 60)
        lines = [f"B {b} {p} {rnd}"]
        vals = []
        for _ in range(n):
            a, c = rand_dec(rng, p, -er // 2, er // 2), rand_dec(rng, p, -er // 2, er // 2)
            vals.append((a, c))
            lines += [f"S 0 {a}", f"S 1 {c}", "S 2 0", "S 3 1",
                      "O add 4 0 2", "O mul 5 0 3", "O sub 6 0 0", "O add 7 0 1", "O add 8 1 0",
                      "O mul 9 0 1", "O mul 10 1 0", "O abs 11 0", "O neg 12 0", "O abs 12 12",
                      "O floor 13 0", "O ceil 14 0", "O abs 15 0", "O sqrt 15 15"]
        out = run(lines)[1:]
        per = 18
        fails = {k: 0 for k in ("a+0=a", "a*1=a", "a-a=0", "a+b=b+a", "a*b=b*a", "abs>=0", "abs(-a)=abs(a)",
                                "floor<=a", "ceil>=a", "sqrt>=0")}
        for i in range(n):
            r = [O.parse(x.split(" ", 1)[1]) for x in out[i * per:(i + 1) * per]]
            a, bb = r[0], r[1]
            if a is None or bb is None:
                continue
            def chk(name, cond):
                if not cond:
                    fails[name] += 1
            chk("a+0=a", r[4] == a)
            chk("a*1=a", r[5] == a)
            chk("a-a=0", r[6] == 0)
            chk("a+b=b+a", r[7] == r[8])
            chk("a*b=b*a", r[9] == r[10])
            chk("abs>=0", r[11] is not None and r[11] >= 0)
            chk("abs(-a)=abs(a)", r[13] == r[11])
            if r[14] is not None:
                chk("floor<=a", r[14] <= a)
            if r[15] is not None:
                chk("ceil>=a", r[15] >= a)
            chk("sqrt>=0", r[17] is not None and r[17] >= 0)
        results[f"props {b}/{p}/{rnd}"] = {"cases": n, "failures": fails}
        print(f"props {b}/{p}: " + " ".join(f"{k}:{v}" for k, v in fails.items() if v) or "all hold")


def part_seq(n, results):
    ops = ["add", "sub", "mul", "div", "sqrt", "sq", "inv"]
    for prof in ARITH_PROFILES[:5] + ARITH_PROFILES[8:10] + ARITH_PROFILES[11:13] + ARITH_PROFILES[14:]:
        b, p, rnd = prof
        rng = random.Random(f"seq-{b}-{p}")
        lines = [f"B {b} {p} {rnd}"]
        seqs = []
        for _ in range(n):
            x = rand_dec(rng, p, -5, 5, False)
            steps = []
            lines.append(f"S 0 {x}")
            for _ in range(8):
                op = rng.choice(ops)
                if op in ("add", "sub", "mul", "div"):
                    y = rand_dec(rng, p, -5, 5)
                    lines += [f"S 1 {y}", f"O {op} 0 0 1"]
                    steps.append((op, y))
                else:
                    lines.append(f"O {op if op != 'sqrt' else 'abs'} 0 0")
                    if op == "sqrt":
                        lines.append("O sqrt 0 0")
                    steps.append((op, None))
            seqs.append((x, steps))
        out = run(lines)[1:]
        k = 0
        bad = 0
        seq_ex = []
        for x, steps in seqs:
            cur = O.parse(out[k].split(" ", 1)[1]); k += 1
            for op, y in steps:
                yv = None
                if y is not None:
                    yv = O.parse(out[k].split(" ", 1)[1]); k += 1
                if op == "sqrt":
                    k += 1  # abs
                    cur = abs(cur) if cur is not None else None
                got = O.parse(out[k].split(" ", 1)[1]); k += 1
                if cur is None or got is None or (y is not None and yv is None):
                    cur = got
                    continue
                try:
                    if op == "sqrt":
                        ref = O.func("sqrt", [cur], p)
                    else:
                        ref = O.exact_op(op, cur, yv)
                    want = O.round_fraction(ref, p, rnd) if b != "double" else Fraction(float(ref))
                    big = want != 0 and abs(O.adjexp(want)) > (99 if b == "e200" else 300)
                    if not big and got != want:
                        bad += 1
                        if len(seq_ex) < 3:
                            seq_ex.append(f"{op} {O.to_sci(cur)} {y or ''} -> {O.to_sci(got)} want {O.to_sci(want)}")
                except (O.Domain, OverflowError):
                    pass
                cur = got
        results[f"seq {b}/{p}/{rnd}"] = {"sequences": n, "steps": n * 8, "not_correctly_rounded": bad,
                                         "examples": seq_ex}
        print(f"seq {b}/{p}: {n} sequences, {bad} steps not correctly rounded")


# ---- sweeps -------------------------------------------------------------------------------

SWEEP_PROFILES = [("e200", 12, "half_up"), ("double", 16, "half_even"), ("decnumber", 12, "half_up"),
                  ("decnumber", 16, "half_even"), ("decnumber", 34, "half_even"), ("intel64", 16, "half_even"),
                  ("intel128", 34, "half_even"), ("mpdec", 34, "half_even"), ("mapm", 16, "half_up"),
                  ("mapm", 34, "half_up")]


def display_sig(v, n):
    return O.to_sci(O.round_fraction(v, n, "half_up")) if v else "0"


def part_sweep(results):
    for prof in SWEEP_PROFILES:
        b, p, rnd = prof
        lines = [f"B {b} {p} {rnd}"]
        for n in range(2, 10001):
            lines += [f"S 0 {n}", f"S 1 {n}", "O inv 2 0", "O mul 3 2 1", "O inv 4 2"]
        for n in range(1, 10001):
            lines += [f"S 0 {n}", "O inv 0 0", "O sqrt 0 0", "O sq 0 0", "O inv 0 0"]
        out = run(lines)[1:]
        k = 0
        st = {"mul_exact": 0, "inv_exact": 0, "mul_disp10": 0, "inv_disp10": 0, "max_mul_ulp": 0.0,
              "max_inv_ulp": 0.0}
        for n in range(2, 10001):
            r = [O.parse(x.split(" ", 1)[1]) for x in out[k:k + 5]]
            k += 5
            m, iv = r[3], r[4]
            st["mul_exact"] += m == 1
            st["inv_exact"] += iv == n
            st["mul_disp10"] += display_sig(m, 10) == "1"
            st["inv_disp10"] += O.round_fraction(iv, 10, "half_up") == n
            st["max_mul_ulp"] = max(st["max_mul_ulp"], float(abs(m - 1) / O.ulp(Fraction(1), p)))
            st["max_inv_ulp"] = max(st["max_inv_ulp"], float(abs(iv - n) / O.ulp(Fraction(n), p)))
        y = {"exact": 0, "disp10": 0, "disp_fix7": 0, "max_ulp": 0.0, "hist": {}}
        for n in range(1, 10001):
            r = O.parse(out[k + 4].split(" ", 1)[1])
            k += 5
            y["exact"] += r == n
            y["disp10"] += r is not None and O.round_fraction(r, 10, "half_up") == n
            u = float(abs(r - n) / O.ulp(Fraction(n), p))
            y["max_ulp"] = max(y["max_ulp"], u)
            key = str(round(u))
            y["hist"][key] = y["hist"].get(key, 0) + 1
        results[f"sweep T02 {b}/{p}/{rnd}"] = {"n": 9999, **st}
        results[f"sweep T03-003 {b}/{p}/{rnd}"] = {"n": 10000, **y}
        print(f"sweep {b}/{p}: (1/n)n exact {st['mul_exact']}/9999 disp10 {st['mul_disp10']}, "
              f"1/(1/n) exact {st['inv_exact']}; YHP exact {y['exact']}/10000 disp10 {y['disp10']} max {y['max_ulp']:.3g} ulp")
        # T03-005 repeated sqrt and square
        rep = {}
        for start in ("2", "0.1", "3", "10", "780", "1e20", "1e-20"):
            for it in (5, 10, 20, 50):
                if b == "e200" and start in ("1e20", "1e-20"):
                    pass
                ls = [f"B {b} {p} {rnd}", f"S 0 {start}"] + ["O sqrt 0 0"] * it + ["O sq 0 0"] * it
                o = run(ls)
                v = O.parse(o[-1].split(" ", 1)[1])
                s0 = O.parse(start)
                rep[f"{start} x{it}"] = {"raw": o[-1].split(" ", 1)[1],
                                         "rel_error": float(abs(v - s0) / s0) if v is not None else None,
                                         "disp10_match": v is not None and display_sig(v, 10) == display_sig(s0, 10)}
        results[f"sweep T03-005 {b}/{p}/{rnd}"] = rep


def write_summary(results, path):
    lines = ["# Randomized and sweep results (host)", "", "Generated by `tests/random_tests.py`.", ""]
    for k, v in results.items():
        lines.append(f"- **{k}**: " + json.dumps(v, ensure_ascii=False))
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("parts", nargs="*", default=["arith", "funcs", "parse", "props", "seq", "sweep"])
    ap.add_argument("-n", type=int, default=None)
    ap.add_argument("--funcs", nargs="*")
    ap.add_argument("--out", default=os.path.join(ROOT, "results", "host"))
    ap.add_argument("--serial", help="run on the ESP32-S3 firmware at this port")
    args = ap.parse_args()
    if args.serial:
        transport.use_serial(args.serial)
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, "random.json")
    results = {}
    if os.path.exists(path):
        with open(path) as f:
            results = json.load(f)
    t0 = time.time()
    with mpc.Pool() as pool:
        if "arith" in args.parts:
            part_arith(args.n or 100000, results)
        if "funcs" in args.parts:
            part_funcs(args.n or 10000, results, pool, args.funcs)
        if "parse" in args.parts:
            part_parse(args.n or 10000, results)
        if "props" in args.parts:
            part_props(args.n or 10000, results)
        if "seq" in args.parts:
            part_seq(args.n or 10000, results)
        if "sweep" in args.parts:
            part_sweep(results)
    with open(path, "w") as f:
        json.dump(results, f, indent=1, ensure_ascii=False)
    write_summary(results, os.path.join(args.out, "random_summary.md"))
    print(f"done in {time.time() - t0:.0f} s")


if __name__ == "__main__":
    main()
