#!/usr/bin/env python3
"""Run the deterministic test cases on every backend profile and judge them.

    python3 research/decmath/tests/run_tests.py                # all cases, all profiles
    python3 research/decmath/tests/run_tests.py --only T03 --profiles e200:12:half_up
    python3 research/decmath/tests/run_tests.py --smoke         # for ctest

Writes results/host/results.jsonl (one record a case and profile) and
results/host/summary.md. Each step of a case is checked against its own
reference computed from the backend's actual input (the step's error), and
the final value against the exact mathematical chain (propagated error).
Verdicts: PASS, FAIL, UNSUPPORTED (the backend lacks the operation or the
rounding mode), SKIP (the value is outside the profile's exponent range:
a limit of the format, not a fault) and INFO (recorded, no verdict).
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import time
from fractions import Fraction

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle as O  # noqa: E402
import transport  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

PROFILES = [
    ("e200", 12, "half_up"), ("double", 16, "half_even"),
    ("decnumber", 12, "half_up"), ("decnumber", 16, "half_even"), ("decnumber", 34, "half_even"),
    ("decnumber", 50, "half_even"), ("decnumber", 100, "half_even"),
    ("intel64", 16, "half_even"), ("intel128", 34, "half_even"),
    ("mpdec", 16, "half_even"), ("mpdec", 34, "half_even"), ("mpdec", 50, "half_even"), ("mpdec", 100, "half_even"),
    ("mapm", 16, "half_up"), ("mapm", 34, "half_up"), ("mapm", 50, "half_up"),
]

# Largest adjusted exponent and smallest nonzero magnitude exponent of each format.
RANGES = {"e200": (99, -99), "double": (308, -323), "intel64": (384, -398), "intel128": (6144, -6176)}
IEEE = {7: (96, -101), 16: (384, -398), 34: (6144, -6176)}

F_INEXACT, F_ROUNDED, F_OVERFLOW, F_UNDERFLOW, F_SUBNORMAL, F_DIVZERO, F_INVALID, F_CLAMPED, F_DOMAIN, \
    F_UNSUPPORTED, F_NORESULT = (1 << i for i in range(11))
FLAG_NAMES = ["inexact", "rounded", "overflow", "underflow", "subnormal", "division_by_zero", "invalid",
              "clamped", "domain", "unsupported", "no_result"]
ERROR_FLAGS = F_DIVZERO | F_INVALID | F_DOMAIN | F_NORESULT


def flag_list(f):
    return [n for i, n in enumerate(FLAG_NAMES) if f & (1 << i)]


def prange(backend, prec):
    if backend in RANGES:
        return RANGES[backend]
    if backend in ("decnumber", "mpdec") and prec in IEEE:
        return IEEE[prec]
    return (999999, -999999 - prec)


def load_cases(only):
    cases = []
    for path in sorted(glob.glob(os.path.join(HERE, "cases", "*.json"))):
        with open(path) as f:
            for c in json.load(f):
                if only and not any(c["id"].startswith(o) or c["category"] == o for o in only):
                    continue
                cases.append(c)
    return cases


# ---- running ----------------------------------------------------------------------

def commands(case, prof):
    b, p, r = prof
    cmds = [f"B {b} {p} {r}", f"S 0 {case['input']}"]
    steps = [("parse", case["input"], None)]
    for op in case["ops"]:
        name = op[0]
        if name == "sto":
            cmds.append(f"O copy {10 + op[1]} 0")
            steps.append(("sto", op[1], None))
        elif name == "rcl":
            cmds.append(f"O copy 0 {10 + op[1]}")
            steps.append(("rcl", op[1], None))
        elif name == "quantize":
            cmds.append(f"Q 0 0 {op[1]} {op[2]}")
            steps.append(("quantize", op[1], op[2]))
        elif len(op) == 1:
            cmds.append(f"O {name} 0 0")
            steps.append((name, None, None))
        else:
            arg = op[1]
            if arg.startswith("R"):
                cmds.append(f"O {name} 0 0 {10 + int(arg[1:])}")
                steps.append((name, ("reg", int(arg[1:])), None))
            else:
                cmds.append(f"S 1 {arg}")
                steps.append(("parse_arg", arg, None))
                cmds.append(f"O {name} 0 0 1")
                steps.append((name, ("lit", arg), None))
    return cmds, steps


def run_batch(runner, lines):
    transport.RUNNER = runner
    return transport.run(lines)


# ---- references -----------------------------------------------------------------------

def quantize_fraction(x, places, mode):
    scale = Fraction(10) ** places
    v = x * scale
    if v == 0:
        return Fraction(0)
    neg = v < 0
    a = -v if neg else v
    n = a.numerator // a.denominator
    rem = a - n
    half = Fraction(1, 2)
    up = {"half_even": rem > half or (rem == half and n % 2 == 1), "half_up": rem >= half,
          "half_down": rem > half, "down": False, "up": rem > 0, "ceiling": rem > 0 and not neg,
          "floor": rem > 0 and neg}[mode]
    n += 1 if up else 0
    r = Fraction(n) / scale
    return -r if neg else r


def chain_math(case, p):
    """The exact mathematical value of the whole sequence (Fraction close to
    it for irrational steps), or a Domain kind string."""
    if "math" in case:
        return case["math"] if case["math"] == "error" else O.parse(case["math"])
    regs = {}
    try:
        x = O.parse(case["input"])
        if x is None:
            return None
        for op in case["ops"]:
            name = op[0]
            if name == "sto":
                regs[op[1]] = x
            elif name == "rcl":
                x = regs.get(op[1], Fraction(0))
            elif name == "quantize":
                x = quantize_fraction(x, op[1], op[2])
            else:
                args = [x]
                if len(op) > 1:
                    args.append(regs.get(int(op[1][1:]), Fraction(0)) if op[1].startswith("R") else O.parse(op[1]))
                    if args[1] is None:
                        return None
                x = O.func(name, args, max(p, 34) + 20)
        return x
    except O.Domain:
        return "error"


def fmt_display(v, spec):
    """v (Fraction) formatted as the display spec says (decimal, independent of backend)."""
    if v is None:
        return "Error"
    mode, places, rnd = spec["mode"], spec["places"], spec.get("rounding", "half_up")
    if mode == "FIX":
        q = quantize_fraction(v, places, rnd)
        neg = q < 0
        n = abs(q) * (Fraction(10) ** places)
        s = str(int(n)).rjust(places + 1, "0")
        body = s[:-places] + "." + s[-places:] if places else s + "."
        return ("-" if neg and q != 0 else "") + body
    if mode in ("SIG", "SCI"):
        if v == 0:
            return "0"
        r = O.round_fraction(v, places, rnd)
        return O.to_sci(r)
    raise ValueError(mode)


# ---- judging --------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runner", default=os.path.join(ROOT, "build", "dm_run"))
    ap.add_argument("--only", nargs="*", help="ids or categories (prefix match)")
    ap.add_argument("--profiles", nargs="*", help="BACKEND:PREC:ROUNDING")
    ap.add_argument("--out", default=os.path.join(ROOT, "results", "host"))
    ap.add_argument("--smoke", action="store_true")
    ap.add_argument("--serial", help="run on the ESP32-S3 firmware at this port")
    args = ap.parse_args()
    if args.serial:
        transport.use_serial(args.serial)
    profiles = PROFILES
    if args.profiles:
        profiles = [(s.split(":")[0], int(s.split(":")[1]), s.split(":")[2]) for s in args.profiles]
    if args.smoke:
        profiles = [("e200", 12, "half_up"), ("decnumber", 34, "half_even"), ("intel64", 16, "half_even"),
                    ("mpdec", 34, "half_even")]
    cases = load_cases(args.only)
    t0 = time.time()
    records = []
    for prof in profiles:
        lines, plan = [], []
        for case in cases:
            cmds, steps = commands(case, prof)
            plan.append((case, len(cmds), steps))
            lines += cmds
        outs = run_batch(args.runner, lines)
        i = 0
        for case, n, steps in plan:
            chunk = outs[i:i + n]
            i += n
            records.append(judge(case, prof, chunk, steps))
    os.makedirs(args.out, exist_ok=True)
    if not args.smoke:
        with open(os.path.join(args.out, "results.jsonl"), "w") as f:
            for r in records:
                f.write(json.dumps(r, ensure_ascii=False) + "\n")
        write_summary(records, profiles, os.path.join(args.out, "summary.md"))
    bad = summarize_console(records, profiles)
    print(f"{len(records)} records in {time.time() - t0:.1f} s")
    if args.smoke:
        # the decimal backends must pass every exact decimal case of T01
        fails = [r for r in records if r["category"] == "T01" and r["backend"] != "double" and r["result"] == "FAIL"]
        for r in fails:
            print("SMOKE FAIL", r["test_id"], r["backend"], r.get("reason"))
        return 1 if fails else 0
    return 0


def judge(case, prof, lines, steps):
    b, p, rnd = prof
    rec = {"test_id": case["id"], "category": case["category"], "desc": case["desc"], "backend": b,
           "precision": p, "rounding": rnd}
    if lines[0] != "OK":
        rec.update(result="UNSUPPORTED", reason="context (precision or rounding mode) not offered")
        return rec
    outs = lines[1:]
    emax, emin = prange(b, p)
    regs = {}
    x = None
    arg = None
    max_ulp = Fraction(0)
    fail = None
    unsup = None
    out_of_range = False
    err_seen = False
    raw = []
    flags_all = 0
    input_rounded = False
    check = case.get("check", "info")
    for (kind, a1, a2), line in zip(steps, outs):
        fl_s, _, val = line.partition(" ")
        fl = int(fl_s, 16)
        flags_all |= fl
        raw.append([kind, val, flag_list(fl)])
        if fl & F_UNSUPPORTED:
            unsup = kind
            break
        got = O.parse(val)
        domain = None
        ref = None
        try:
            if kind in ("parse", "parse_arg"):
                ref = O.parse(a1)
            elif kind == "sto":
                ref = x
            elif kind == "rcl":
                ref = regs.get(a1, Fraction(0))
            elif kind == "quantize":
                ref = None if x is None else quantize_fraction(x, a1, a2)
            else:
                fargs = [x]
                if a1 is not None:
                    fargs.append(regs.get(a1[1], Fraction(0)) if a1[0] == "reg" else arg)
                if all(v is not None for v in fargs):
                    ref = O.func(kind, fargs, p)
        except O.Domain as d:
            domain = d.kind
        errored = bool(fl & ERROR_FLAGS) or got is None
        if errored:
            err_seen = True
            if domain is None and ref is not None and kind not in ("parse", "parse_arg") and check != "info":
                fail = fail or f"{kind}: error where a result exists"
        elif domain is not None:
            if check in ("cr", "ulp1", "exact") and case.get("math") != "error":
                fail = fail or f"{kind}: result {val} where none exists"
        elif ref is not None and kind not in ("sto", "rcl"):
            if kind == "parse" and len(a1) > 300:
                pass
            elif ref != 0 and (O.adjexp(ref) > emax or O.adjexp(ref) < emin):
                out_of_range = True
            else:
                want = ref if kind == "quantize" else O.round_fraction(ref, p, rnd)
                e = abs(got - ref) / O.ulp(ref, p) if ref != 0 else (Fraction(0) if got == 0 else Fraction(10 ** 9))
                if kind not in ("parse", "parse_arg") or b != "double":
                    max_ulp = max(max_ulp, e)
                if check == "cr" and got != want:
                    if b == "double":
                        # binary: correct when it is the double nearest the reference
                        # (float(Fraction) rounds correctly, ties to even)
                        if got != Fraction(float(ref)):
                            fail = fail or f"{kind}: {O.to_sci(got, 17)} is not the double nearest {O.to_sci(ref, 20)}"
                    else:
                        fail = fail or f"{kind}: {val} is not the correctly rounded {O.to_sci(want)}"
        if kind in ("parse", "parse_arg") and got is not None and ref is not None and got != ref:
            input_rounded = True
        # the backend's X, registers and second operand now
        if kind == "parse_arg":
            arg = got
        elif kind == "sto":
            regs[a1] = got
        else:
            x = got
    rec["steps"] = raw
    rec["status_flags"] = flag_list(flags_all)
    final_val = raw[-1][1] if raw else ""
    rec["actual_raw"] = final_val
    if unsup:
        rec.update(result="UNSUPPORTED", reason=f"{unsup} not available")
        return rec
    math = chain_math(case, p)
    rec["mathematical_expected"] = case.get("math")
    final = O.parse(final_val)
    if isinstance(math, Fraction):
        rec["reference_raw"] = O.to_sci(math, digits=max(p, 34) + 6) if math != 0 else "0"
        if final is not None:
            ae = abs(final - math)
            rec["absolute_error"] = O.to_sci(ae, digits=6) if ae else "0"
            if math != 0:
                rec["relative_error"] = O.to_sci(ae / abs(math), digits=6) if ae else "0"
                rec["ulp_error"] = float(ae / O.ulp(math, p))
    rec["max_step_ulp"] = float(max_ulp)
    if "display" in case:
        disp = fmt_display(final, case["display"]) if final is not None or not raw else "Error"
        exp_disp = case.get("expected_display") or (fmt_display(math, case["display"]) if isinstance(math, Fraction) else None)
        rec["actual_display"] = disp
        rec["expected_display"] = exp_disp
        rec["display_match"] = disp == exp_disp
    if out_of_range and check in ("cr", "ulp1", "exact", "display"):
        rec.update(result="SKIP", reason="a value lies outside the profile's exponent range")
        return rec
    res, why = "INFO", ""
    if check == "exact":
        if math == "error":
            res, why = ("PASS", "") if err_seen else ("FAIL", f"no error; got {final_val}")
        elif fail:
            res, why = "FAIL", fail
        elif final is not None and final == math:
            res = "PASS"
        else:
            res, why = "FAIL", f"{final_val} != {case.get('math')}"
    elif check == "cr":
        res, why = ("FAIL", fail) if fail else ("PASS", "")
    elif check == "ulp1":
        if fail:
            res, why = "FAIL", fail
        elif max_ulp > 1:
            res, why = "FAIL", f"step error {float(max_ulp):.3g} ulp"
        else:
            res = "PASS"
    elif check == "error":
        res, why = ("PASS", "") if err_seen else ("FAIL", f"no error; got {final_val}")
    elif check == "display":
        res = "PASS" if rec.get("display_match") else "FAIL"
        if res == "FAIL":
            why = f"display {rec.get('actual_display')} != {rec.get('expected_display')}"
    if res == "FAIL" and input_rounded and check in ("exact", "display"):
        res, why = "LIMIT", "the input itself has more digits than the precision (rounded on entry): " + why
    rec["result"] = res
    if why:
        rec["reason"] = why
    return rec


def pname(p):
    return f"{p[0]}/{p[1]}" + ("" if p[2] == "half_even" else f"/{p[2]}")


def summarize_console(records, profiles):
    by = {}
    for r in records:
        k = (r["backend"], r["precision"], r["rounding"])
        d = by.setdefault(k, {})
        d[r["result"]] = d.get(r["result"], 0) + 1
    for prof in profiles:
        d = by.get(prof, {})
        print(f"{pname(prof):24} " + " ".join(f"{k}={d.get(k, 0)}" for k in
                                             ("PASS", "FAIL", "LIMIT", "UNSUPPORTED", "SKIP", "INFO")))
    return 0


def write_summary(records, profiles, path):
    cats = sorted({r["category"] for r in records})
    lines = ["# Host accuracy results", "",
             "Generated by `tests/run_tests.py`. PASS / FAIL / LIMIT (input rounded on entry) / UNSUPPORTED / SKIP (out of range) / INFO per "
             "category and profile; max step ULP is the largest error of a single step against its own "
             "reference (excluding INFO cases' error is still counted).", ""]
    lines.append("| Category | " + " | ".join(pname(p) for p in profiles) + " |")
    lines.append("|---|" + "---|" * len(profiles))
    for cat in cats:
        row = [cat]
        for prof in profiles:
            rs = [r for r in records if r["category"] == cat and (r["backend"], r["precision"], r["rounding"]) == prof]
            n = {k: sum(1 for r in rs if r["result"] == k) for k in ("PASS", "FAIL", "LIMIT", "UNSUPPORTED", "SKIP", "INFO")}
            row.append(f"{n['PASS']}/{n['FAIL']}/{n['LIMIT']}/{n['UNSUPPORTED']}/{n['SKIP']}/{n['INFO']}")
        lines.append("| " + " | ".join(row) + " |")
    lines += ["", "## Failures", ""]
    for r in records:
        if r["result"] == "FAIL":
            lines.append(f"- {r['test_id']} {pname((r['backend'], r['precision'], r['rounding']))}: "
                         f"{r['desc']} — {r.get('reason', '')}")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    sys.exit(main())
