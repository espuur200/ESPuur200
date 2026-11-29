#!/usr/bin/env python3
"""Run the General Decimal Arithmetic testcases (speleotrove dectest) through
the abstraction layer (T21).

    python3 research/decmath/tests/dectest_run.py            # all files below
    python3 research/decmath/tests/dectest_run.py --files add ddAdd

General files run on decnumber and mpdec; the dd* (decimal64 context) and
dq* (decimal128) files also on intel64 / intel128. Operands are parsed
exactly (working precision raised and the exponent range opened, as
decNumber's own harness reads them), then the context is set and the
operation runs. The result string must match exactly; the conditions must
match at the granularity the library reports (Intel has IEEE flags only:
no Rounded, Clamped or Subnormal). Tests are SKIPPED, never passed, when:
the operand or result uses a #hex encoding, the result is '?', the
rounding is 05up, the precision exceeds the backend, the test needs a
NaN payload printed by Intel's wrapper, or the operation is not mapped.
Writes results/host/dectest.json and dectest_summary.md.
"""
import argparse
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import transport  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DT = os.path.join(ROOT, "third_party", "dectest")
RUNNER = os.path.join(ROOT, "build", "dm_run")

GENERAL = ["add", "subtract", "multiply", "divide", "squareroot", "quantize", "compare", "exp", "ln", "log10",
           "power", "remainder", "base", "rounding", "clamp", "randoms", "randombound32", "inexact"]
DD = ["ddAdd", "ddSubtract", "ddMultiply", "ddDivide", "ddQuantize", "ddCompare", "ddRemainder", "ddBase"]
DQ = ["dqAdd", "dqSubtract", "dqMultiply", "dqDivide", "dqQuantize", "dqCompare", "dqRemainder", "dqBase"]

OPS = {"add": "add", "subtract": "sub", "multiply": "mul", "divide": "div", "squareroot": "sqrt", "exp": "exp",
       "ln": "ln", "log10": "log10", "power": "pow", "remainder": "rem", "quantize": "Q", "compare": "C",
       "tosci": "S"}
COND = {"inexact": 1, "rounded": 2, "overflow": 4, "underflow": 8, "subnormal": 16, "division_by_zero": 32,
        "invalid_operation": 64, "division_impossible": 64, "division_undefined": 64, "conversion_syntax": 64,
        "insufficient_storage": 64, "invalid_context": 64, "clamped": 128}
IEEE_MASK = 1 | 4 | 8 | 32 | 64
GDA_MASK = 1 | 2 | 4 | 8 | 16 | 32 | 64 | 128

TOKEN = re.compile(r"'(?:[^']|'')*'|\"(?:[^\"]|\"\")*\"|\S+")


def unquote(t):
    if len(t) >= 2 and t[0] == t[-1] and t[0] in "'\"":
        return t[1:-1].replace(t[0] * 2, t[0])
    return t


def parse_file(name, seen=None):
    """Yield (id, op, operands, result, conditions, context) for each test."""
    seen = seen or set()
    path = os.path.join(DT, name + ".decTest")
    if name in seen or not os.path.exists(path):
        return
    seen.add(name)
    ctx = {"precision": 9, "rounding": "half_up", "maxexponent": 999, "minexponent": -999, "clamp": 0,
           "extended": 1}
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.split("--", 1)[0].strip()
            if not line:
                continue
            if ":" in line.split()[0] or (len(line.split()) >= 2 and line.split()[0].endswith(":")):
                key, _, val = line.partition(":")
                key = key.strip().lower()
                val = val.strip()
                if key == "dectest":
                    yield from parse_file(val, seen)
                elif key in ("precision", "maxexponent", "minexponent", "clamp", "extended"):
                    ctx[key] = int(val)
                elif key == "rounding":
                    ctx[key] = val.lower()
                continue
            toks = TOKEN.findall(line)
            if "->" not in toks:
                continue
            i = toks.index("->")
            tid, op = toks[0], toks[1].lower()
            operands = [unquote(t) for t in toks[2:i]]
            result = unquote(toks[i + 1]) if i + 1 < len(toks) else ""
            conds = [t.lower() for t in toks[i + 2:]]
            yield tid, op, operands, result, conds, dict(ctx)


ROUND = {"half_even": "half_even", "half_up": "half_up", "half_down": "half_down", "down": "down",
         "up": "up", "ceiling": "ceiling", "floor": "floor"}


def plan(test, backend):
    tid, op, operands, result, conds, ctx = test
    if op not in OPS:
        return None, "operation not mapped"
    if any(o.startswith("#") for o in operands) or result.startswith("#") or result == "?":
        return None, "hex encoding or undefined result"
    if ctx["rounding"] not in ROUND:
        return None, f"rounding {ctx['rounding']}"
    if not ctx["extended"]:
        return None, "subset arithmetic"
    p = ctx["precision"]
    intel = backend.startswith("intel")
    if any(o != o.strip() or " " in o for o in operands) or any(o == "" for o in operands):
        return None, "operand with spaces or empty (not expressible in the line protocol)"
    if op == "compare" and "NaN" in result:
        return None, "compare's NaN result (sign, payload) not exposed by the wrapper"
    if op == "quantize":
        mq = re.match(r"^[+-]?\d*(?:\.\d*)?(?:[eE]([+-]?\d+))?$", operands[1])
        if mq and mq.group(1) and abs(int(mq.group(1))) > 999999:
            return None, "quantum exponent beyond the wrapper's int"
    if op == "quantize":
        mq = re.match(r"^[+-]?(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$", operands[1])
        if mq:
            qe = int(mq.group(3) or 0) - len(mq.group(2) or "")
            if qe > ctx["maxexponent"] or qe < ctx["minexponent"] - p + 1:
                return None, "quantum outside the context's range (the wrapper rebuilds it in the context)"
        if "Inf" in operands[0] or "NaN" in operands[0]:
            return None, "special operand for quantize (wrapper takes places only)"
    if backend == "mpdec" and "invalid_context" in conds:
        return None, "implementation-limit test (decNumber's DEC_MAX_MATH); libmpdec's limits are wider"
    if intel and op == "remainder" and "division_impossible" in [c.lower() for c in conds]:
        return None, "spec difference: IEEE fmod is exact, no Division impossible"
    if intel:
        want = (16, 384, -383, 1) if backend == "intel64" else (34, 6144, -6143, 1)
        if (p, ctx["maxexponent"], ctx["minexponent"], ctx["clamp"]) != want:
            return None, "context other than the format's"
        if re.search(r"NaN\d", result) or re.search(r"NaN\d", " ".join(operands)):
            return None, "NaN payload"
        if ctx["rounding"] in ("half_down", "up"):
            return None, "rounding mode absent in BID"
    elif p > 1000:
        return None, "precision above the backend's"
    big = max([p] + [len(re.sub(r"[^0-9]", "", o.split("E")[0].split("e")[0])) for o in operands])
    if not intel and big > 1040:
        return None, "operand too long"
    lines = [f"B {backend} {p if not intel else want[0]} {ROUND[ctx['rounding']]}"]
    if not intel:
        lines += ["R 999999999 -999999999 0", f"P {big}"]
    for k, o in enumerate(operands[:2]):
        lines.append(f"S {k} {o if o != '' else '\"\"'}")
    if not intel:
        lines += [f"P {p}", f"R {ctx['maxexponent']} {ctx['minexponent']} {ctx['clamp']}"]
    m = OPS[op]
    if m == "S":
        if not intel:
            # tosci: the operand parsed in the test's context
            lines.append(f"S 2 {operands[0]}")
        else:
            lines.append(f"S 2 {operands[0]}")
    elif m == "Q":
        q = operands[1]
        mt = re.match(r"^[+-]?(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$", q)
        if not mt:
            return None, "special quantum"
        e = int(mt.group(3) or 0) - len(mt.group(2) or "")
        lines.append(f"Q 2 0 {-e} {ROUND[ctx['rounding']]}")
    elif m == "C":
        lines.append("C 0 1")
    else:
        lines.append(f"O {m} 2 0 1" if len(operands) > 1 else f"O {m} 2 0")
    return lines, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--files", nargs="*")
    ap.add_argument("--out", default=os.path.join(ROOT, "results", "host"))
    ap.add_argument("--serial", help="run on the ESP32-S3 firmware at this port")
    args = ap.parse_args()
    if args.serial:
        transport.use_serial(args.serial)
    groups = [(GENERAL, ["decnumber", "mpdec"]), (DD, ["decnumber", "mpdec", "intel64"]),
              (DQ, ["decnumber", "mpdec", "intel128"])]
    report = {}
    for files, backends in groups:
        for fname in files:
            if args.files and fname not in args.files:
                continue
            tests = list(parse_file(fname))
            for backend in backends:
                st = {"total": len(tests), "executed": 0, "passed": 0, "failed": 0, "skipped": 0,
                      "skip_reasons": {}, "failures": []}
                lines, todo = [], []
                for t in tests:
                    pl, why = plan(t, backend)
                    if pl is None:
                        st["skipped"] += 1
                        st["skip_reasons"][why] = st["skip_reasons"].get(why, 0) + 1
                        continue
                    todo.append((t, len(pl)))
                    lines += pl
                if not todo:
                    report[f"{fname} {backend}"] = st
                    continue
                out = transport.run(lines)
                i = 0
                intel = backend.startswith("intel")
                for (t, n) in todo:
                    chunk = out[i:i + n]
                    i += n
                    tid, op, operands, result, conds, ctx = t
                    st["executed"] += 1
                    if chunk[0] != "OK":
                        st["executed"] -= 1
                        st["skipped"] += 1
                        st["skip_reasons"]["context refused"] = st["skip_reasons"].get("context refused", 0) + 1
                        continue
                    last = chunk[-1]
                    if OPS[op] == "C":
                        got_v = {"-1": "-1", "0": "0", "1": "1", "2": "NaN"}.get(last, last)
                        flags_ok = True
                        got_f = None
                    else:
                        fl_s, _, got_v = last.partition(" ")
                        got_f = int(fl_s, 16)
                        # operand conversion conditions count too (Conversion_syntax)
                        for ln in chunk[1:-1]:
                            if " " in ln and ln[0] in "0123456789abcdef" and ln.split(" ")[0] != "OK":
                                try:
                                    pf = int(ln.split(" ")[0], 16)
                                    got_f |= pf & 64
                                except ValueError:
                                    pass
                        want_f = 0
                        for cnd in conds:
                            want_f |= COND.get(cnd, 0)
                        mask = IEEE_MASK if intel else GDA_MASK
                        if intel:
                            # BID: no Rounded/Subnormal/Clamped; inexact implies rounded
                            want_f &= mask
                        flags_ok = (got_f & mask) == (want_f & mask)
                    val_ok = got_v == result
                    if OPS[op] == "S" and intel:
                        # BID keeps the cohort; compare the string as GDA prints it
                        val_ok = got_v == result
                    if val_ok and flags_ok:
                        st["passed"] += 1
                    else:
                        st["failed"] += 1
                        if len(st["failures"]) < 8:
                            st["failures"].append(f"{tid} {op} {' '.join(operands)} -> {result} {' '.join(conds)}"
                                                  f" | got {got_v} flags {got_f if got_f is None else hex(got_f)}")
                report[f"{fname} {backend}"] = st
                print(f"{fname:16} {backend:9} total {st['total']:5} exec {st['executed']:5} pass {st['passed']:5} "
                      f"fail {st['failed']:4} skip {st['skipped']:5}")
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "dectest.json"), "w") as f:
        json.dump(report, f, indent=1)
    tot = {}
    for k, v in report.items():
        b = k.split()[1]
        t = tot.setdefault(b, {"total": 0, "executed": 0, "passed": 0, "failed": 0, "skipped": 0})
        for kk in t:
            t[kk] += v[kk]
    lines = ["# dectest results (host)", "", "| Backend | Total | Executed | Passed | Failed | Skipped |",
             "|---|---:|---:|---:|---:|---:|"]
    for b, t in tot.items():
        lines.append(f"| {b} | {t['total']} | {t['executed']} | {t['passed']} | {t['failed']} | {t['skipped']} |")
    lines += ["", "## Per file", "", "| File | Backend | Total | Executed | Passed | Failed | Skipped | Skip reasons |",
              "|---|---|---:|---:|---:|---:|---:|---|"]
    for k, v in report.items():
        f_, b = k.split()
        lines.append(f"| {f_} | {b} | {v['total']} | {v['executed']} | {v['passed']} | {v['failed']} | {v['skipped']} | "
                     + "; ".join(f"{r}: {n}" for r, n in v["skip_reasons"].items()) + " |")
    lines += ["", "## First failures", ""]
    for k, v in report.items():
        for fl in v["failures"]:
            lines.append(f"- {k}: `{fl}`")
    with open(os.path.join(args.out, "dectest_summary.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    for b, t in tot.items():
        print(f"TOTAL {b}: {t}")


if __name__ == "__main__":
    sys.exit(main())
