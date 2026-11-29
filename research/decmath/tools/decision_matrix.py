#!/usr/bin/env python3
"""The report's decision matrix (docs/report.md, section 10), computed.

    python3 research/decmath/tools/decision_matrix.py           # print the table
    python3 research/decmath/tools/decision_matrix.py --check   # also check report.md's totals

The scores are the report's judgement, kept here as data; the script only
does the arithmetic, so that the weighted totals cannot drift from the
scores. --check exits 1 when the totals row in report.md differs.
"""
import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPORT = os.path.join(ROOT, "docs", "report.md")

CANDIDATES = ["e200", "decNumber/16", "libmpdec/16", "Intel64", "MAPM"]

# (criterion, weight in percent, score for each candidate in CANDIDATES' order)
CRITERIA = [
    ("精度・頑健性", 25, [4, 4, 5, 3, 2]),
    ("関数の網羅", 20, [5, 3, 3, 5, 4]),
    ("HP 互換", 15, [3, 5, 5, 4, 2]),
    ("ESP32-S3 移植性", 15, [5, 4, 5, 2, 3]),
    ("性能", 10, [5, 4, 3, 5, 1]),
    ("メモリ", 5, [5, 5, 4, 1, 1]),
    ("License・保守", 10, [4, 3, 5, 3, 2]),
]


def totals(criteria=CRITERIA):
    if sum(w for _, w, _ in criteria) != 100:
        raise SystemExit("weights do not add up to 100")
    # in hundredths, exactly
    return [sum(w * s[i] for _, w, s in criteria) for i in range(len(CANDIDATES))]


def fmt(hundredths):
    return f"{hundredths // 100}.{hundredths % 100:02d}"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true", help="compare with the totals row of report.md")
    a = ap.parse_args()
    t = totals()
    print("| 基準（重み） | " + " | ".join(CANDIDATES) + " |")
    print("|---|" + "---:|" * len(CANDIDATES))
    for name, w, s in CRITERIA:
        print(f"| {name}（{w}%） | " + " | ".join(str(v) for v in s) + " |")
    print("| **加重合計** | " + " | ".join(f"**{fmt(v)}**" for v in t) + " |")
    if a.check:
        m = re.search(r"^\| \*\*加重合計\*\* \|(.*)\|$", open(REPORT, encoding="utf-8").read(), re.M)
        if not m:
            print("report.md: no totals row", file=sys.stderr)
            return 1
        got = [c.strip().strip("*") for c in m.group(1).split("|")]
        want = [fmt(v) for v in t]
        if got != want:
            print(f"report.md totals {got} differ from computed {want}", file=sys.stderr)
            return 1
        print("report.md totals agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
