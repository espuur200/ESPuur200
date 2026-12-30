# Calc's numbers: roadmap and test plan

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

What to do next for Calc's numbers, after the decision to keep 12 digits
([ADR-0005](../dev/decisions/ADR-0005-Decimal-Math-Engine.md)).
What the numbers do is in
[Calculator numbers: specification](../dev/software/Dev-Calculator-Numbers.md).

Each item below has:
- what already exists, so it is not built twice;
- what is missing;
- an estimate in working days;
- what it depends on.

Items that would change the precision, the default rounding, the exponent
range, the public number type or the saved form need the maintainer's approval
first. They are marked **maintainer**.

How the effort is spread across areas (a guide, not a budget):

| Area | Priority | Share | Items |
|---|---|---:|---|
| Numerical quality and edge cases | P0 | 25% | R1, R2, R3, R4 |
| Solver robustness | P0 | 20% | R7 |
| Financial and statistical algorithms | P1 | 20% | R1, R8 |
| Regression tests and CI | P1 | 15% | R10 |
| Specification and HP-style behaviour | P1 | 10% | R5, R6, R11 |
| Portability, documents, modules | P2 | 10% | R12 |
| 16 digits, external libraries | Deferred | 0% | — |

## Overview

| # | Item | Priority | State | Days | Needs |
|---|---|---|---|---:|---|
| R1 | Forecasts lose the fit on data with a large offset | P0 | **Defect found 2026-11-29** | 0.5-1 | — |
| R2 | Hard-to-round search for the functions | P0 | Not started | 2-3 | mpmath |
| R3 | Function boundaries as fixed regression cases | P0 | Partly (random checks; few fixed cases) | 1 | — |
| R4 | The stack after every error | P0 | Partly (`test_calc_errors`) | 0.5 | — |
| R5 | How HP's 12-digit calculators break ties | P1 | Searched, unsettled | 1-2 | maintainer (any change) |
| R6 | Exponent range ±499 | P1 | Assessed (below) | 2-3 | **maintainer** |
| R7 | Solver robustness set | P0 | Partly (Guide's examples, DOSBox cases) | 1-2 | — |
| R8 | Money and statistics edge cases | P1 | Partly (`dec_check.py`, Guide's examples) | 1-2 | R1 |
| R9 | Application timings on the board | P1 | Partly (functions, Solver, plot timed) | 1 | the bench |
| R10 | Test tiers and a CI job | P1 | Tiers exist as local commands; no CI | 1-2 | — |
| R11 | Documents match the findings | P1 | **Done 2026-11-29** | — | — |
| R12 | Engine as a library of its own | P2 | Boundary already clean; not started | later | — |

Suggested order: R1, R4, R3, R10's tier-1 additions, R7, R2, R9, R8, then
R5 and R6 for the maintainer to decide.

## R1. Forecasts lose the fit on data with a large offset (P0, defect)

**Found.** `e200_stat_fit` takes CORR, SLOPE and INTRCPT from the raw sums
Σx, Σy, Σx², Σy² and Σxy, as the 200LX's statistics registers hold them
(`stats.c`). At 12 digits, Σx² − (Σx)²/n cancels when the data sit far
from zero. Measured on the desktop build, 2026-11-29, with five pairs
x = k+1 for k = 0-4, plus an offset, and y = 2x + (0 or 1):

| Offset | CORR | SLOPE | Status |
|---|---|---|---|
| 0 | 0.985329278164 | 2 | OK |
| 1,000 | 0.985329278164 | 2 | OK |
| 1,000,000 | **0** | **0** | OK (wrong, and no message) |
| 100,000,000 | 0 | 0 | **Insufficient data** |

STDEV on the same data is right (1.58113883008), because it already takes
two passes. HP Calc has the same weakness, but its 16 digits move it four
digits further out. Times and dates as x values (1996.0704, or
seconds-of-day) reach it easily.

**Fix.** Shift the data by its first point before summing:
u = x − x₀, v = y − y₀. The shift is exact for whole numbers and for
data of similar size, so the reason the sums were kept (exact results for
whole numbers) still holds. Then fit u and v and shift the intercept
back. The Log, Exp and Power models straighten first, then shift. This
keeps the specification; it is a quality fix.

**Tests.** The table above as regression cases, at offsets 0, 10^3, 10^6,
10^8 and 10^10. The Guide's pet-store example and the existing forecast
tests must not change.

## R2. Hard-to-round search (P0)

**Exists.**
- `tools/dec_check.py` compares 32 functions and angle modes with mpmath
  on random arguments. It accepts one unit of error and reports the
  cases not correctly rounded: 7 in 634,488 on the last full run.
- The study's `random_tests.py` measures the error in ulps per backend.

**Missing.** Inputs chosen to be hard: arguments whose true result lies
within 10^-5 of a unit or less from a tie of the 12th digit. These are
where an 18-digit intermediate can round the wrong way. Random search
seldom finds them.

**Plan.**
1. Add a `--hard` mode to `dec_check.py`. For each function, scan many
   arguments with mpmath on the host, keep those whose result is within
   10^-5 of a unit from a tie, and run only those through
   `build/dec_oracle`.
2. Use structured arguments as well as random ones: 12-digit
   neighbourhoods of exact points, such as x near n·ln 10, √ near
   squares, and pow with small whole exponents.
3. Record for each case:
   - the input and the true value to 30 digits;
   - its distance from the tie;
   - the expected and actual results;
   - the error in ulps.
4. Keep the worst 20-50 per function in `tests/data/dec_hard.txt` and
   run them from `test_calc` as fixed cases. The expected value is the
   correctly rounded one. A case e200 gets wrong is marked as known and
   reported, not failed, until the function improves.
5. Look at where the misses cluster. A function that misses often may
   earn a wider final step there, such as a double-word tail on the last
   multiply. That stays heap-free.

Targets: sqrt (where e200 must be exact), exp, expm1, ln, log10, log1p,
pow, sin, cos, tan, asin, acos, atan, and polar's angle (atan2). Fudging
values near zero or near integers is not allowed.

## R3. Function boundaries as fixed cases (P0)

`dec_check.py` covers the whole range at random. `test_calc` (`test_logs`,
`test_pow`, `test_trig`) has the exact cases. Missing are fixed cases at
the edges the decision document lists. Each needs its true value from
mpmath, kept in a data file with its source:

- exp and expm1 near 0 (±1e-99, ±1e-13, ±1e-6);
- ln and log1p near 1 and 0;
- asin and acos at ±(1 − 1e-11) and ±1;
- atan at 1e-99, 1e99, and ±1;
- tan at 90° ± 1e-9° and at π/2 rounded;
- pow:
  - (−2)^3 and (−8)^(1/3) (an error);
  - (1 + 1e-11)^1e11;
  - 0.99999999999^1e12;
- √ of 9.99999999999e99 and 1e-99;
- e^230.258509299 (just in range) and e^231 (overflow);
- sin of 1e22, 1e99 and π rounded to 12 digits.

The historical tests also go here, with their expected value in each of
four kinds: the mathematical value, the correctly rounded sequence, the
display, and the value an HP calculator gave.
- 1 ÷ 3 × 3 and 1 ÷ 3 × 3 − 1.
- YHP 780 (780 1/x √x x² 1/x, which shows 780.0000000 in Fix 7).
- Calculator forensics, which gives 8.99999864267.
- Repeated √ and x².
- Today these exist only in `research/decmath`'s cases, not in the
  repository's tests.

## R4. The stack after every error (P0)

`test_calc_errors` checks some errors. Add a table-driven test: for every
status of `e200_dec_status` that has no result, and every operation that
can produce it, check that X, Y, Z, T, Last X, the registers and the
stack-lift flag are as before. Also check:
- Overflow: the largest number, with Last X set as for a success;
- underflow: zero, without a message;
- STO arithmetic that fails: the register unchanged.

## R5. How HP's 12-digit calculators break ties (P1)

**Known.**
- HP's Saturn-based calculators (HP-28, 42S, 48, 32SII) and the HP-71B
  work internally with 15 digits and round to 12.
- The HP-71B offers OPTION ROUND NEAR (the default), ZERO, POS and NEG,
  after the IEEE 854 draft.
- A forum report reads ROUND NEAR as applying to the 12th digit only,
  with the display rounding away from zero on a 5.
- Nothing found so far says whether NEAR, or the Saturn machines'
  rounding, breaks ties to even.
- HP Calc on the 200LX (16 digits) breaks ties to even.

Sources so far:
- [HP Museum forum, 71B rounding](https://hpmuseum.org/forum/printthread.php?tid=15121)
- [HP-42S data](https://finseth.com/hpdata/hp42s.php)
- [IEEE 854](https://en.wikipedia.org/wiki/IEEE_854-1987)
- [28/48 accuracy thread](https://www.hpmuseum.org/forum/post-164185.html)

**Plan.**
1. Read the HP-71B Owner's Manual (pages 56 and 198, cited in that
   thread) and the HP-71B IDS volume on its arithmetic.
2. Run exact-tie cases on an emulator with a ROM that may be used.
   HP made the HP 48 ROMs available for emulators. HP-42S ROMs are not
   free to copy, so use one only with a legal copy. Free42 is
   not usable as evidence, as it computes in decimal128.
3. With one of these calculators at hand, enter the same cases on it.

Cases, each with both signs and for arithmetic and for display rounding
separately:
- the four rows of the specification's table;
- the same for × (1.00000000001 × 1.5 is a tie at 12 digits);
- for ÷;
- the display of 2.5 in Fix 0.

Outcome: a recommendation to keep half away from zero or move to half
even. The default changes only with the maintainer's approval, and no
user-selectable modes are added without a use for them.

## R6. Exponent range ±499 (P1, maintainer)

HP's 12-digit calculators (HP-71B, 28, 32SII, 42S, 48, 35s) go to ±499.
What a change from ±99 would touch, from reading the code (2026-11-29):

| Part | Today | For ±499 |
|---|---|---|
| `E200_DEC_EXP_MAX` (dec.h) | 99 | 499; `e200_dec.exp` is `int16_t`, already wide enough |
| Intermediate exponent (`w_t.e`, `int`) | cannot overflow | no change |
| Radian reduction (2/π, `decmath.c`) | 210 digits, enough for 10^99 | about 560 digits (about 350 bytes more of table), and the reduction loop over more words: sin(10^499) gets slower |
| Typing | 2-digit exponent | 3 digits |
| Display width | 18 cells (`-9.99999999999e-99`) | 19 cells; check the CoreS3-Lite's 40-column layouts |
| Solver | runs off past 10^98 | past 10^498 |
| n!, C, P | 69! is the largest | 253!; C(400,200) and similar get slower |
| `calc.txt`, lists | text, every digit | Old files read unchanged. A number beyond e99 written by the new firmware reads as overflow on an older one |
| Tests | overflow cases at e99 (`test_calc`, `dec_check.py`, `hpcalc_compare.py`'s overflow case) | updated; HP Calc's own overflow at e99 becomes a documented difference |
| TVM, dates, conversions | no range dependence found | check with `dec_check.py` |

Cost: about 2-3 days with the checks, then a run on the board. Benefit:
- physics and engineering values (10^-120, 10^150 as products) no longer
  overflow;
- it matches HP's 12-digit calculators.

Cost to compatibility: HP Calc stops at ±99, and so do the 200LX's files.

Recommendation: worth doing if the maintainer wants it, independently of the
digit count. It changes the specification, so the maintainer decides.

## R7. Solver robustness (P0)

**Exists** ([The Solver](../dev/software/Dev-Calculator.md#the-solver)):
- direct inversion when the unknown appears once;
- secant steps, capped at 64 times the last;
- a level stretch stepped along four times wider each time;
- the parabola's lowest point when a step gets worse;
- a bracket with secant and halving;
- the 200LX's four outcomes;
- 800 evaluations at most;
- interruption by any key.

The Guide's examples and five DOSBox cases are in `test_solve`. The board
solved them in 0-149 ms.

**Missing.** The decision document's set run as one table, with its
results recorded. For each equation, record:
- the outcome and the root;
- the scaled residual |L − R| / (|L| + |R|);
- iterations and evaluations;
- sensitivity to the guesses (a grid of starts).

The equations:
- x² − 2;
- cos x − x;
- (x − 1)² and (x − 1)³;
- x³ − x;
- e^x − 2;
- ln x − 1;
- x² + 1;
- 1/x;
- e^x;
- 1/(x − 1);
- (x − 1)(x − 1.000000001);
- 1e-20(x − 2) and 1e20(x − 2).

**Watch for false successes.**
- An answer over a pole: 1/(x − 1) has a sign change between neighbours
  at 1.
- Scale: Left = Right to the digit is scale-free, but the "come to rest"
  test of the secant steps should be checked at 1e±20.

A false success becomes a defect with a test. A failure that is a
limitation of 12 digits becomes a documented limit. Some cases differ
from HP Calc on purpose: `X^2+1=0` gives the lowest point here.

## R8. Money and statistics edge cases (P1)

**Exists.**
- TVM uses closed forms through ln(1+i) and e^x−1, already in place.
- `dec_check.py` checks 20,000 cases each of N, PV, PMT, FV, the
  conversions and dates.
- I%YR has 8 known hard cases where two roots nearly touch.
- The Guide's examples are covered.
- NPV groups equal flows through a(k).
- Standard deviations take two passes.

**Missing, as fixed cases:**
- TVM:
  - zero rate;
  - ±1e-9% rates;
  - negative rates;
  - N = 1e6;
  - PV 1e12 with PMT 1e-2;
  - Begin and End.
- I%YR and IRR:
  - two sign changes (two IRRs);
  - no IRR;
  - a repeated root;
  - a negative IRR;
  - flows of mixed magnitude (1e9 and 1e-2);
  - 100 flows.
- Statistics:
  - R1's offsets;
  - nearly constant data;
  - correlation ±1 and 0;
  - one point;
  - an empty list;
  - a degenerate fit (every x the same).

Summation: NPV's terms are summed in 18 digits inside `decmath.c`, so
compensated summation is not needed at 12 digits. List Stat's sums are
12-digit `e200_dec` additions, and R1 is where that matters.

## R9. Application timings on the board (P1)

**Exists.**
- `CONFIG_ESP200_CALC_BENCH` times 34 function cases at start-up, and
  `tools/calc_bench.py` checks their digits.
- The `[e200-solve]` and `[e200-plot]` log lines time each solve and
  plot.
- The study's benchmark times single operations per library.

**Missing.** Cases in `calc_bench.c` for whole applications, timed on the
board without serial traffic. Provisional targets (P95):

| Workload | Target |
|---|---:|
| TVM I%YR solve, typical | < 20 ms |
| NPV, 100 flows | < 50 ms |
| IRR, 100 flows | < 200 ms |
| Solver, typical equation | < 200 ms |
| Statistics, 1,000 points (stats and a fit) | baseline |
| Worst case: I%YR's grid search with no root; the Solver's 800 evaluations | baseline |

Run once on the bench (PPK2 and XIAO bridge) and record the results in
[Calculator internals](../dev/software/Dev-Calculator.md).

## R10. Test tiers and CI (P1)

What exists, sorted into the decision document's tiers:

| Tier | When | What runs today | To add |
|---|---|---|---|
| 1 Fast | every change | `ctest -R 'calc\|solve\|lists'` (a few seconds) | R3's historical cases, R4, R1's regression cases, R2's worst cases as fixed data |
| 2 Deterministic | larger changes | all of `ctest`; `idf.py -C port/cores3 build` | R7's Solver table, R8's fixed cases |
| 3 Extended | before a release, or after engine changes | `tools/dec_check.py -n 20000`; `research/decmath` (`run_tests.py`, `random_tests.py`, `dectest_run.py`, where they apply to e200); an ASan and UBSan build of the core tests | `dec_check.py --hard` (R2); a sanitizer preset in CMake |
| 4 Board | before a release, or after engine changes | `CONFIG_ESP200_CALC_BENCH` with `calc_bench.py`; the study's `board_bench.py` | R9's application cases |
| — HP reference | when behaviour is meant to match | `tools/hpcalc_compare.py` (DOSBox and a licensed Connectivity Pack; local only, about 15 minutes) | cases for R1, R5 and R6 if those change |

**CI.** The repository has no CI. Tiers 1-2 without the board, SDL2 or
libssh2 could run in a hosted job: the core and the calc, solve and
lists tests need only a C compiler and CMake. Tier 3 needs mpmath and
takes minutes. The DOSBox comparison needs a licensed
Connectivity Pack and must stay local. Add CI when the repository goes
public, with tier 1-2 on every push.

**Regression rule.** Every reproducible defect gets a test when it is
fixed. Each case records:
- an ID;
- the input and the expected result;
- the original wrong result;
- the reference that gave the expected value (exact arithmetic, mpmath,
  HP Calc, an HP calculator);
- the specification section it belongs to;
- the date found.

General Decimal Arithmetic conformance as a whole is not a goal. Its
cases are used where they apply to e200: 12 digits, ±99, half up, no
specials. Those that do not apply are listed as such, as the study's
`dectest_run.py` does.

## R11. Documents (P1, done 2026-11-29)

- [Decimal numbers](../dev/software/Dev-Calculator.md#decimal-numbers) and [HP Calc compared](../dev/software/Dev-Calculator.md#hp-calc-compared): HP Calc is
  16-digit decimal (ties to even, ±99), not binary doubles, and
  1/3 × 3 here is 0.999999999999, not 1.
- `tools/hpcalc_compare.py`'s docstring says the same.
- This roadmap, the specification and the decision record were added.
- The study's decision matrix is now computed by
  `research/decmath/tools/decision_matrix.py`. The hand-computed totals
  were wrong: libmpdec 4.35 (was 4.30), Intel 3.50 (was 3.45), MAPM 2.40
  (was 2.20).

## R12. Engine as a library of its own (P2, later)

The boundary is already in place:
- `dec.h` with `dec.c` and `decmath.c` depend on nothing but
  `<string.h>`;
- they hold no state and use no heap;
- they build unchanged for the ESP32-S3 and the desktop.

Above them:
- `stats.c` uses `malloc`;
- `calc.c`, `calcapps.c`, `solve.c` and `plot.c` are the applications'
  engines.

Making it a library would mean:
- a header of its own;
- a licence note;
- its own CMake target outside `cmake/e200core.cmake`;
- the tests split out.

There is no refactoring to do first. Not before the product needs it.

## Deferred

- 16 digits and decimal128 in the product: only under the ADR's
  conditions.
- Replacing the engine with an external library: only for a defect e200
  cannot fix.
- Exact HP 200LX compatibility: not a goal. Differences are listed in the
  specification.
- Arbitrary precision for the user: not a goal.
