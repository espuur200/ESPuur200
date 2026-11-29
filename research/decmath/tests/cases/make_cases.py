#!/usr/bin/env python3
"""Write the deterministic test cases (tests/cases/*.json).

Each case is one calculator sequence on X: an input, then operations in
order, each a separate step (["add", "0.2"]: X = X + 0.2; ["sqrt"];
["sto", 1] / ["rcl", 1]; an operand "R1" names register 1; ["quantize",
places, rounding]). Numbers are strings, never JSON numbers.

Fields: id, category (T01...), desc, input, ops, and optionally
  math      the exact mathematical result ("error" for none); otherwise
            the chain is evaluated exactly or with mpmath
  check     cr (every step correctly rounded), exact (final equals math),
            ulp1 (every step within 1 ulp), error (an error is due),
            display (only the display), info (recorded, no verdict)
  display   {"mode": "FIX"|"SCI"|"SIG", "places": n, "rounding": r}
  expected_display, hp_reference_status, source
Run it to regenerate the files; edit it, not the JSON.
"""
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
FILES = {}


def add(file, case):
    FILES.setdefault(file, []).append(case)


def c(file, cid, cat, desc, inp, ops, **kw):
    case = {"id": cid, "category": cat, "desc": desc, "input": inp, "ops": ops}
    case.update(kw)
    add(file, case)


# ---- T01 basic decimal arithmetic --------------------------------------------
t01 = [
    ("0.1 + 0.2", "0.1", [["add", "0.2"]], "0.3"),
    ("0.3 - 0.2", "0.3", [["sub", "0.2"]], "0.1"),
    ("0.3 - 0.1 - 0.2", "0.3", [["sub", "0.1"], ["sub", "0.2"]], "0"),
    ("0.1 + 0.1 + 0.1", "0.1", [["add", "0.1"], ["add", "0.1"]], "0.3"),
    ("0.7 + 0.1", "0.7", [["add", "0.1"]], "0.8"),
    ("0.1 x 0.1", "0.1", [["mul", "0.1"]], "0.01"),
    ("0.1 x 0.2", "0.1", [["mul", "0.2"]], "0.02"),
    ("0.3 / 0.1", "0.3", [["div", "0.1"]], "3"),
    ("0.01 / 0.1", "0.01", [["div", "0.1"]], "0.1"),
    ("1.23 + 4.56", "1.23", [["add", "4.56"]], "5.79"),
    ("1.23 x 4.56", "1.23", [["mul", "4.56"]], "5.6088"),
    ("10 / 4", "10", [["div", "4"]], "2.5"),
    ("100 / 8", "100", [["div", "8"]], "12.5"),
    ("-2 x -3", "-2", [["mul", "-3"]], "6"),
    ("-2 x 3", "-2", [["mul", "3"]], "-6"),
    ("-2 / -3", "-2", [["div", "-3"]], None),
    ("0 x 123456789", "0", [["mul", "123456789"]], "0"),
    ("1 / 1", "1", [["div", "1"]], "1"),
    ("123456789 x 1", "123456789", [["mul", "1"]], "123456789"),
    ("123456789 - 123456789", "123456789", [["sub", "123456789"]], "0"),
]
for i, (d, inp, ops, m) in enumerate(t01, 1):
    kw = {"check": "cr"}
    if m is not None:
        kw["math"] = m
        kw["check"] = "exact"
    c("arithmetic", f"T01-{i:03d}", "T01", d, inp, ops, **kw)

# ---- T02 repeating decimals and reciprocals ----------------------------------
t02 = [
    ("1 / 3", "1", [["div", "3"]]),
    ("1 / 3 x 3", "1", [["div", "3"], ["mul", "3"]]),
    ("2 / 3 x 3", "2", [["div", "3"], ["mul", "3"]]),
]
for n in (7, 9, 11, 13, 17, 19, 81, 97):
    t02.append((f"1 / {n} x {n}", "1", [["div", str(n)], ["mul", str(n)]]))
t02 += [
    ("10 / 3 x 3", "10", [["div", "3"], ["mul", "3"]]),
    ("1 / (1 / 3)", "1", [["div", "3"], ["inv"]]),
    ("1 / (1 / 7)", "1", [["div", "7"], ["inv"]]),
    ("(1/3) + (1/3) + (1/3)", "1", [["div", "3"], ["sto", 1], ["add", "R1"], ["add", "R1"]]),
    ("(1 / 3 x 3) - 1", "1", [["div", "3"], ["mul", "3"], ["sub", "1"]]),
    ("(1 / 7 x 7) - 1", "1", [["div", "7"], ["mul", "7"], ["sub", "1"]]),
]
for i, (d, inp, ops) in enumerate(t02, 1):
    c("arithmetic", f"T02-{i:03d}", "T02", d, inp, ops, check="cr",
      display={"mode": "FIX", "places": 9, "rounding": "half_up"})

# ---- T06 cancellation ---------------------------------------------------------
for i, k in enumerate((15, 16, 20, 30, 33, 34), 1):
    c("arithmetic", f"T06-{i:03d}", "T06", f"(1e{k} + 1) - 1e{k}", f"1e{k}", [["add", "1"], ["sub", f"1e{k}"]],
      math="1", check="cr")
for i, k in enumerate((15, 16, 33, 34), 7):
    c("arithmetic", f"T06-{i:03d}", "T06", f"(1 + 1e-{k}) - 1", "1", [["add", f"1e-{k}"], ["sub", "1"]],
      math=f"1e-{k}", check="cr")
j = 11
for x in ("1e-5", "1e-10", "1e-15", "1e-20", "1e-30", "1e-34"):
    c("arithmetic", f"T06-{j:03d}", "T06", f"sqrt(1 + x) - 1, x = {x}", "1", [["add", x], ["sqrt"], ["sub", "1"]],
      check="info")
    j += 1
    c("arithmetic", f"T06-{j:03d}", "T06", f"x / (sqrt(1 + x) + 1), x = {x}", "1",
      [["add", x], ["sqrt"], ["add", "1"], ["inv"], ["mul", x]], check="info")
    j += 1
for x in ("1e5", "1e10", "1e20", "1e30"):
    c("arithmetic", f"T06-{j:03d}", "T06", f"sqrt(x + 1) - sqrt(x), x = {x}", x,
      [["sqrt"], ["sto", 1], ["rcl", 2], ["add", x], ["add", "1"], ["sqrt"], ["sub", "R1"]], check="info")
    j += 1
    c("arithmetic", f"T06-{j:03d}", "T06", f"1 / (sqrt(x + 1) + sqrt(x)), x = {x}", x,
      [["sqrt"], ["sto", 1], ["rcl", 2], ["add", x], ["add", "1"], ["sqrt"], ["add", "R1"], ["inv"]], check="info")
    j += 1

# ---- T03 historical HP / YHP tests --------------------------------------------
YHP = "Secondary source (tylor.jp, 'HP製RPN電卓の特長') reporting a YHP catalogue; original catalogue not found"
c("historical_hp", "T03-001", "T03", "YHP catalogue: 780 1/x SQRT x^2 1/x", "780",
  [["inv"], ["sqrt"], ["sq"], ["inv"]], math="780", check="display",
  display={"mode": "FIX", "places": 7, "rounding": "half_up"}, expected_display="780.0000000",
  hp_reference_status="secondary_source", source=YHP)
c("historical_hp", "T03-002", "T03", "1 / 3 x 3 (HP display 1.000000000)", "1", [["div", "3"], ["mul", "3"]],
  math="1", check="display", display={"mode": "FIX", "places": 9, "rounding": "half_up"},
  expected_display="1.000000000", hp_reference_status="secondary_source", source=YHP)
c("historical_hp", "T03-002b", "T03", "1 / 3 x 3 - 1 (raw)", "1", [["div", "3"], ["mul", "3"], ["sub", "1"]],
  math="0", check="info")
for i, n in enumerate(["2", "3", "5", "7", "10", "11", "17", "37", "99", "100", "101", "123", "780", "999",
                       "1024", "9999", "123456789", "0.1", "0.01", "1e-20", "1e20"], 1):
    c("historical_hp", f"T03-003-{i:02d}", "T03", f"1 / (sqrt(1 / n))^2, n = {n}", n,
      [["inv"], ["sqrt"], ["sq"], ["inv"]], math=n, check="display",
      display={"mode": "SIG", "places": 10, "rounding": "half_up"})
c("historical_hp", "T03-004", "T03", "sin(atan(cos(atan(tan(89 deg))))) in DEG", "89",
  [["tand"], ["atand"], ["cosd"], ["atand"], ["sind"]], check="info")
c("historical_hp", "T03-004b", "T03", "Forensic: asin(acos(atan(tan(cos(sin(9)))))) in DEG", "9",
  [["sind"], ["cosd"], ["tand"], ["atand"], ["acosd"], ["asind"]], math="9", check="info",
  source="Mike Sebastian's calculator forensics (expected 9; the error shows the method)")
k = 1
for start in ("2", "0.1", "3", "10", "780", "1e20", "1e-20"):
    for it in (5, 10, 20, 50):
        c("historical_hp", f"T03-005-{k:02d}", "T03", f"{start}: sqrt x{it} then square x{it}", start,
          [["sqrt"]] * it + [["sq"]] * it, math=start, check="info",
          display={"mode": "SIG", "places": 10, "rounding": "half_up"})
        k += 1

# ---- T04 roots and powers -------------------------------------------------------
t04 = [
    ("sqrt(0)", "0", [["sqrt"]], "0"), ("sqrt(1)", "1", [["sqrt"]], "1"), ("sqrt(4)", "4", [["sqrt"]], "2"),
    ("sqrt(0.04)", "0.04", [["sqrt"]], "0.2"), ("sqrt(2)", "2", [["sqrt"]], None),
    ("sqrt(2)^2", "2", [["sqrt"], ["sq"]], None), ("sqrt(3)^2", "3", [["sqrt"], ["sq"]], None),
    ("sqrt(10)^2", "10", [["sqrt"], ["sq"]], None), ("sqrt(780)^2", "780", [["sqrt"], ["sq"]], None),
    ("sqrt(1e-98)", "1e-98", [["sqrt"]], "1e-49"), ("sqrt(1e98)", "1e98", [["sqrt"]], "1e49"),
    ("sqrt(1e-100)", "1e-100", [["sqrt"]], "1e-50"), ("sqrt(1e100)", "1e100", [["sqrt"]], "1e50"),
    ("sqrt(-1)", "-1", [["sqrt"]], "error"),
    ("cbrt(8)", "8", [["cbrt"]], "2"), ("cbrt(-8)", "-8", [["cbrt"]], "-2"), ("cbrt(0.001)", "0.001", [["cbrt"]], "0.1"),
    ("cbrt(2)^3", "2", [["cbrt"], ["sto", 1], ["mul", "R1"], ["mul", "R1"]], None),
    ("2^10", "2", [["pow", "10"]], "1024"), ("2^-10", "2", [["pow", "-10"]], "0.0009765625"),
    ("10^-30", "10", [["pow", "-30"]], "1e-30"), ("10^30", "10", [["pow", "30"]], "1e30"),
    ("2^0.5", "2", [["pow", "0.5"]], None), ("9^0.5", "9", [["pow", "0.5"]], "3"),
    ("0.25^0.5", "0.25", [["pow", "0.5"]], "0.5"), ("(-2)^3", "-2", [["pow", "3"]], "-8"),
    ("(-2)^4", "-2", [["pow", "4"]], "16"), ("(-2)^0.5", "-2", [["pow", "0.5"]], "error"),
    ("0^0", "0", [["pow", "0"]], None), ("0^-1", "0", [["pow", "-1"]], "error"),
    ("1^1000000", "1", [["pow", "1000000"]], "1"),
    ("1.000000000000001^1000000", "1.000000000000001", [["pow", "1000000"]], None),
    ("1.000001^1000000", "1.000001", [["pow", "1000000"]], None),
]
for i, (d, inp, ops, m) in enumerate(t04, 1):
    kw = {"check": "ulp1"}
    if m == "error":
        kw = {"math": "error", "check": "error"}
    elif m is not None:
        kw = {"math": m, "check": "exact"}
    if d == "0^0":
        kw = {"check": "info"}
    c("roots_powers", f"T04-{i:03d}", "T04", d, inp, ops, **kw)

# ---- T05 rounding and quantization ------------------------------------------------
t05 = [("1.005", 2, "1.00", "1.01"), ("1.015", 2, "1.02", "1.02"), ("2.675", 2, "2.68", "2.68"),
       ("2.685", 2, "2.68", "2.69"), ("-1.005", 2, "-1.00", "-1.01"), ("9.995", 2, "10.00", "10.00"),
       ("2.5", 0, "2", "3"), ("3.5", 0, "4", "4"), ("-2.5", 0, "-2", "-3"), ("0.005", 2, "0.00", "0.01"),
       ("0.015", 2, "0.02", "0.02"), ("0.025", 2, "0.02", "0.03"), ("0.035", 2, "0.04", "0.04"),
       ("99.995", 2, "100.00", "100.00"), ("1.004999999999999", 2, "1.00", "1.00"),
       ("1.005000000000000", 2, "1.00", "1.01"), ("1.005000000000001", 2, "1.01", "1.01")]
k = 1
for inp, pl, he, hu in t05:
    for mode in ("half_even", "half_up", "half_down", "down", "up", "ceiling", "floor"):
        kw = {}
        if mode == "half_even":
            kw["math"] = he
        if mode == "half_up":
            kw["math"] = hu
        c("rounding", f"T05-{k:03d}", "T05", f"quantize({inp}, {pl}) {mode}", inp, [["quantize", pl, mode]],
          check="cr", **kw)
        k += 1
c("rounding", "T05-DR-A", "T05", "1.2451 to 2 places half_even directly", "1.2451", [["quantize", 2, "half_even"]],
  math="1.25", check="exact")
c("rounding", "T05-DR-B", "T05", "1.2451 to 3 then 2 places half_even (double rounding)", "1.2451",
  [["quantize", 3, "half_even"], ["quantize", 2, "half_even"]], math="1.24", check="exact")
c("rounding", "T05-CUR-1", "T05", "1000.05 x 0.1 to cents half_up", "1000.05", [["mul", "0.1"], ["quantize", 2, "half_up"]],
  math="100.01", check="exact")
c("rounding", "T05-CUR-2", "T05", "1000.05 x 0.1 to cents half_even", "1000.05",
  [["mul", "0.1"], ["quantize", 2, "half_even"]], math="100.00", check="exact")

# ---- T08 exp and log ------------------------------------------------------------------
t08 = [("exp(0)", "0", [["exp"]], "1"), ("exp(1)", "1", [["exp"]], None), ("exp(-1)", "-1", [["exp"]], None),
       ("ln(1)", "1", [["ln"]], "0"), ("ln(e) via exp(1)", "1", [["exp"], ["ln"]], None),
       ("exp(ln(2))", "2", [["ln"], ["exp"]], None), ("log10(1)", "1", [["log10"]], "0"),
       ("log10(10)", "10", [["log10"]], "1"), ("log10(1000)", "1000", [["log10"]], "3"),
       ("log10(0.001)", "0.001", [["log10"]], "-3"), ("ln(0)", "0", [["ln"]], "error"),
       ("ln(-1)", "-1", [["ln"]], "error"), ("exp(100)", "100", [["exp"]], None),
       ("exp(-100)", "-100", [["exp"]], None), ("exp(227)", "227", [["exp"]], None),
       ("ln(2)", "2", [["ln"]], None), ("ln(1.000000000000001)", "1.000000000000001", [["ln"]], None)]
for i, (d, inp, ops, m) in enumerate(t08, 1):
    kw = {"check": "ulp1"}
    if m == "error":
        kw = {"math": "error", "check": "error"}
    elif m is not None:
        kw = {"math": m, "check": "exact"}
    c("exp_log", f"T08-{i:03d}", "T08", d, inp, ops, **kw)
k = len(t08) + 1
for s in ("1e-2", "1e-5", "1e-10", "1e-15", "1e-20", "1e-30", "1e-34"):
    for sign in ("", "-"):
        x = sign + s
        c("exp_log", f"T08-{k:03d}", "T08", f"expm1({x})", x, [["expm1"]], check="ulp1"); k += 1
        c("exp_log", f"T08-{k:03d}", "T08", f"exp({x}) - 1", x, [["exp"], ["sub", "1"]], check="info"); k += 1
        c("exp_log", f"T08-{k:03d}", "T08", f"log1p({x})", x, [["log1p"]], check="ulp1"); k += 1
        c("exp_log", f"T08-{k:03d}", "T08", f"ln(1 + {x})", "1", [["add", x], ["ln"]], check="info"); k += 1

# ---- T09 / T10 trigonometry --------------------------------------------------------------
deg = [("sin", "0", "0"), ("sin", "30", "0.5"), ("sin", "45", None), ("sin", "60", None), ("sin", "90", "1"),
       ("sin", "180", "0"), ("sin", "270", "-1"), ("sin", "360", "0"), ("cos", "0", "1"), ("cos", "30", None),
       ("cos", "60", "0.5"), ("cos", "90", "0"), ("cos", "180", "-1"), ("cos", "270", "0"), ("cos", "360", "1"),
       ("tan", "0", "0"), ("tan", "45", "1"), ("tan", "90", "error"), ("tan", "135", "-1"), ("tan", "180", "0"),
       ("sin", "-30", "-0.5"), ("cos", "-60", "0.5")]
for i, (f, x, m) in enumerate(deg, 1):
    kw = {"check": "ulp1"}
    if m == "error":
        kw = {"math": "error", "check": "error"}
    elif m is not None:
        kw = {"math": m, "check": "exact"}
    c("trig", f"T09-D{i:02d}", "T09", f"{f}({x} deg)", x, [[f + "d"]], **kw)
PI = "3.14159265358979323846264338327950288419716939937510582097494459230781640628620899863"
rad = [("sin", "0", []), ("sin", "pi/6", [["div", "6"]]), ("sin", "pi/2", [["div", "2"]]), ("sin", "pi", []),
       ("cos", "pi/2", [["div", "2"]]), ("cos", "pi", []), ("tan", "pi/4", [["div", "4"]])]
for i, (f, d, pre) in enumerate(rad, 1):
    inp = "0" if d == "0" else PI
    c("trig", f"T09-R{i:02d}", "T09", f"{f}({d}) with pi rounded to the working precision", inp, pre + [[f]],
      check="ulp1")
inv = [("asin", "0", "0"), ("asin", "0.5", "30"), ("asin", "1", "90"), ("asin", "-1", "-90"), ("acos", "1", "0"),
       ("acos", "0.5", "60"), ("acos", "0", "90"), ("acos", "-1", "180"), ("atan", "0", "0"), ("atan", "1", "45"),
       ("atan", "-1", "-45")]
for i, (f, x, m) in enumerate(inv, 1):
    c("trig", f"T09-I{i:02d}", "T09", f"{f}({x}) in degrees", x, [[f + "d"]], math=m, check="exact")
for i, (y, x) in enumerate([("1", "1"), ("1", "-1"), ("-1", "-1"), ("-1", "1"), ("0", "1"), ("0", "-1"),
                            ("1", "0"), ("-1", "0"), ("0", "0")], 1):
    c("trig", f"T09-A{i:02d}", "T09", f"atan2({y}, {x})", y, [["atan2", x]], check="ulp1")
for i, x in enumerate(["89", "89.9", "89.99", "89.999999", "89.999999999999", "90", "90.000000000001",
                       "90.000001", "91"], 1):
    c("trig", f"T10-T{i:02d}", "T10", f"tan({x} deg)", x, [["tand"]],
      **({"math": "error", "check": "error"} if x == "90" else {"check": "ulp1"}))
for i, (f, x, m) in enumerate([("sin", "360000030", "0.5"), ("cos", "360000060", "0.5"),
                               ("sin", "360000000000030", "0.5"), ("sin", "360000000000000000030", "0.5"),
                               ("sin", "-360000030", "-0.5")], 1):
    c("trig", f"T10-R{i:02d}", "T10", f"{f}({x} deg)", x, [[f + "d"]], math=m, check="exact")
for i, (f, x) in enumerate([("sin", "1e10"), ("sin", "1e20"), ("sin", "1e22"), ("sin", "1e30"), ("sin", "1e99"),
                            ("sin", "1e100"), ("cos", "1e100")], 1):
    c("trig", f"T10-L{i:02d}", "T10", f"{f}({x} rad)", x, [[f]], check="ulp1")
for i, x in enumerate(["1 - 1e-15", "1 - 1e-30", "1", "1 + 1e-15", "1 + 1e-30"], 1):
    sign = "-" if "-" in x else "+"
    tiny = x.split(" ")[-1] if " " in x else None
    ops = ([["sub" if sign == "-" else "add", tiny]] if tiny else []) + [["asin"]]
    c("trig", f"T10-B{i:02d}", "T10", f"asin({x}) (1 {sign} tiny formed by the backend)", "1", ops, check="info")

# ---- T11 identities (residuals) --------------------------------------------------------
k = 1
for x in ("0.5", "1", "10", "1e5", "1e-10"):
    c("identities", f"T11-{k:03d}", "T11", f"sin^2 + cos^2 - 1, x = {x}", x,
      [["sto", 1], ["sin"], ["sq"], ["sto", 2], ["rcl", 1], ["cos"], ["sq"], ["add", "R2"], ["sub", "1"]],
      math="0", check="info"); k += 1
    c("identities", f"T11-{k:03d}", "T11", f"exp(x) exp(-x) - 1, x = {x}", x,
      [["sto", 1], ["exp"], ["sto", 2], ["rcl", 1], ["neg"], ["exp"], ["mul", "R2"], ["sub", "1"]],
      math="0", check="info"); k += 1
    c("identities", f"T11-{k:03d}", "T11", f"atan(x) + atan(1/x) - pi/2 (as degrees - 90), x = {x}", x,
      [["sto", 1], ["atand"], ["sto", 2], ["rcl", 1], ["inv"], ["atand"], ["add", "R2"], ["sub", "90"]],
      math="0", check="info"); k += 1
for a, b in (("2", "3"), ("1e10", "7"), ("0.001", "1000")):
    c("identities", f"T11-{k:03d}", "T11", f"ln(a b) - ln a - ln b, a = {a}, b = {b}", a,
      [["sto", 1], ["mul", b], ["ln"], ["sto", 2], ["rcl", 1], ["ln"], ["neg"], ["add", "R2"], ["sto", 2],
       ["rcl", 3], ["add", b], ["ln"], ["neg"], ["add", "R2"]], math="0", check="info"); k += 1

# ---- T13 special values ---------------------------------------------------------------------
sv = [("1 / 0", "1", [["div", "0"]]), ("-1 / 0", "-1", [["div", "0"]]), ("0 / 0", "0", [["div", "0"]]),
      ("0 x Infinity", "0", [["mul", "Infinity"]]), ("Infinity - Infinity", "Infinity", [["sub", "Infinity"]]),
      ("Infinity / Infinity", "Infinity", [["div", "Infinity"]]), ("Infinity + 1", "Infinity", [["add", "1"]]),
      ("NaN + 1", "NaN", [["add", "1"]]), ("NaN x 0", "NaN", [["mul", "0"]]), ("sqrt(-1)", "-1", [["sqrt"]]),
      ("ln(-1)", "-1", [["ln"]]), ("ln(0)", "0", [["ln"]]), ("asin(2)", "2", [["asin"]]),
      ("acos(-2)", "-2", [["acos"]]), ("0^0", "0", [["pow", "0"]]), ("0^-1", "0", [["pow", "-1"]]),
      ("-0 (parse)", "-0", []), ("-0 + 0", "-0", [["add", "0"]]), ("-0 x 1", "-0", [["mul", "1"]]),
      ("sNaN + 1", "sNaN", [["add", "1"]])]
for i, (d, inp, ops) in enumerate(sv, 1):
    c("special", f"T13-{i:03d}", "T13", d, inp, ops, check="info")

# ---- T14 parsing ------------------------------------------------------------------------------
good = ["0", "-0", "+0", "00000123", "001.2300", ".5", "-.5", "5.", "+1.23", "-1.23", "1e10", "1E-10", "1e+100",
        "1.234567890123456789012345678901234", "123456789012345678901234567890123456789"]
for i, s in enumerate(good, 1):
    c("parsing", f"T14-G{i:02d}", "T14", f"parse '{s}'", s, [], check="cr")
bad = ["", ".", "+", "-", "1.2.3", "1e", "1e+", "abc", "12abc", "1e999999999999999999999999", "1" * 600]
for i, s in enumerate(bad, 1):
    c("parsing", f"T14-B{i:02d}", "T14", f"parse invalid '{s[:20]}'", s, [], check="info")

# ---- T23 RPN sequences: STO/RCL keep every digit -----------------------------------------------
c("rpn", "T23-001", "T23", "1 ENTER 3 / 3 x, then 1 -", "1", [["div", "3"], ["mul", "3"], ["sub", "1"]],
  check="info", display={"mode": "FIX", "places": 2, "rounding": "half_up"})
c("rpn", "T23-002", "T23", "STO then RCL returns the value", "2", [["sqrt"], ["sto", 5], ["rcl", 6], ["rcl", 5],
                                                                     ["sq"]], check="cr")

for name, cases in FILES.items():
    with open(os.path.join(HERE, name + ".json"), "w") as f:
        json.dump(cases, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print(f"{name}.json: {len(cases)} cases")
