# ADR-0005: Calc's decimal math engine

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted, 2026-11-29
- **Scope:** the numbers of Calc and every application in it (stack,
  registers, Solver, TVM, Cash Flows, List Stat, Conversions, plotting)
- **Related:** [Calculator numbers: specification](../software/Dev-Calculator-Numbers.md)
  (what the numbers do), [Calculator numbers: roadmap](../../future/Future-Calculator-Numbers.md)
  (what comes next), [Calculator internals](../software/Dev-Calculator.md)
  (how it is built), and the study in `research/decmath/` (its Japanese
  report is `research/decmath/docs/report.md`).

## Decision

Calc keeps its own decimal engine, `e200_dec` (`core/src/dec.c` and
`core/src/decmath.c`), as the product's only number engine:

- 12 significant decimal digits, stored and in every result;
- exponents from -99 to 99;
- each result rounded once, half away from zero;
- no heap, no binary floating point, portable C with 64-bit integers.

Twelve digits is a chosen specification, not a stopgap. For now Calc does
not move to 16 digits or decimal128, does not adopt decNumber, libmpdec or
Intel's library, and does not ship more than one backend. The external
libraries stay in the study as host-side references.

## Context

HP Calc on the 200LX was the model for Calc. Calc was built with 12 digits
and the 200LX's range in step 8 (2026-11-26) and extended through step 9.
In November 2026 a study compared it with the libraries a pocket decimal
calculator could use:

- decNumber (ICU 3.68) at 12, 16, 34, 50 and 100 digits;
- libmpdec 4.0.1;
- the Intel Decimal Floating-Point Math Library 2.0 Update 2;
- MAPM;
- binary double, as a control.

The comparison ran on the desktop and on the CoreS3-Lite (ESP32-S3,
240 MHz, ESP-IDF v6.1.1). It covered 491 fixed cases, 100,000 random
cases per operation, the General Decimal Arithmetic and Intel test
suites, sanitizers, threads, speed, flash and RAM.

What it found, in short:

- **HP Calc computes in 16-digit decimal, not binary double.** Run in
  DOSBox from the Connectivity Pack, it rounds ties half to even and keeps
  exponents within ±99. Mike Sebastian's calculator forensics table gives
  the HP 200LX 9.000000000029361, which is the 16-digit decimal result.
  Calc's documents had said "binary doubles" since step 8; this was wrong.
- **e200 is best or close to best on everything but its digit count.**
  - Arithmetic was correctly rounded in all 100,000 random cases per
    operation.
  - Functions were within half a unit of the 12th digit on 10,000 random
    arguments each. `tools/dec_check.py` found 7 of 634,488 cases off by
    one unit, all within about 10^-4 of a unit of a tie.
  - Under 0.9 ms per function on the board (P95), 22 KB of flash, no heap.
  - No ASan or UBSan reports, and safe across threads.
  - On the forensics test it gives 8.99999864267, the value of HP's
    12-digit calculators.
- **The libraries:**
  - libmpdec (BSD, maintained with CPython) and decNumber are workable at
    16 digits and meet the speed targets. Neither has trigonometry, so a
    wrapper written for the study supplies it.
  - Intel's library adds 2.3 MB of flash, and at 34 digits its functions
    are off by up to 48 units in the last place.
  - MAPM corrupts its heap when used from several threads.
  - At 34 digits HP Calc is no longer matched digit for digit, and the
    functions are 2-3 times slower.
- **The weighted decision matrix** (`research/decmath/tools/decision_matrix.py`)
  ties e200 and libmpdec at 4.35. libmpdec is ahead only through the
  weight given to 200LX compatibility.

### Why 12 digits

- HP's scientific calculators kept 12 digits for decades: HP-71B, HP-28,
  HP-32SII, HP-42S, HP-48 and HP-35s (12 stored, 15 internal). The
  financial calculators of the 200LX's time, such as the HP-17BII, also
  kept 12. The 200LX's 16 digits are the exception.
- For what ESPuur200 is for, the digits past the 12th rarely matter.
  Moving to 16 digits would mean:
  - wider integer arithmetic (the ESP32-S3's compiler has no 128-bit
    type);
  - new function kernels;
  - redoing every check in steps 8-9k;
  - a library to maintain, or about twice the integer code.
- The product aims to carry over what made the 200LX and HP's
  calculators good (usefulness, accuracy, predictability, speed, small
  size), not to reproduce every detail of the 200LX.

## Alternatives considered

| Option | Why not now |
|---|---|
| libmpdec at 16 digits, half even, ±99 | Matches HP Calc digit for digit. It needs the study's trigonometry wrapper, is 2-4 times slower than e200 on the board, adds about 62 KB and uses the heap. Its gain (digits 13-16) does not pay for that today |
| decNumber at 16 digits | As libmpdec, about 2 times faster than libmpdec and heap-free, but UBSan reports 6 sites, and upstream has been inactive since 2010 |
| Widen e200 to 16 digits | Keeps the code ours but needs 128-bit products done by hand and new kernels throughout; deferred (conditions below) |
| Intel library, decimal64 or decimal128 | 2.3 MB of flash and 34 KB of internal RAM, a hang at -O2 without `-fwrapv`, a lenient parser, function errors up to 48 ulp at 34 digits |
| MAPM | Not thread-safe, keeps 168 KB of heap, large errors in tan, tanh and sinh |
| Binary double | HP Calc is decimal, so a double matches neither HP Calc nor HP's 12-digit calculators |
| Several backends selectable | Doubles the testing and the specification for no user benefit |

## Consequences

- Calc differs from HP Calc beyond the 12th digit, and tests compare to
  10 digits (`tools/hpcalc_compare.py`). Such differences are by design;
  the specification lists them.
- A number typed or read with more than 12 digits is rounded to 12.
- 1/3 × 3 is 0.999999999999 (shown as 1.00 in Fix 2, and as
  0.999999999999 in All), as on HP's 12-digit calculators. On HP Calc it
  is 9.999999999999999e-1.
- Work goes into numerical quality at 12 digits: hard-to-round cases,
  Solver robustness, stable financial and statistical algorithms, and
  regression tests. It does not go into more digits. The roadmap lists
  the work.
- The study's harness (`research/decmath/`) stays as a host-side
  reference and test tool. None of its libraries go into the firmware.
- The precision, the default rounding, the exponent range, the number's
  layout (`e200_dec`) and the saved form of numbers (`calc.txt` and the
  lists) change only with the maintainer's approval.

## Known limitations

- 12 digits cannot hold inputs of 13 digits or more, such as some account
  numbers, long integers, or 16-digit values pasted from elsewhere.
- About one function result in 10^5 is off by one unit of the 12th digit.
  These are cases within about 10^-4 of a unit from a tie. Correct
  rounding is not guaranteed for the functions; it is for `+ - × ÷` and
  √.
- Exponents stop at ±99. HP's 12-digit calculators go to ±499.
- Statistics forecasts are fitted from raw sums, which loses the fit for
  data on a large offset (Roadmap, R1).
- Ill-conditioned problems cannot have 12 correct digits; the Solver and
  IRR report what they found, not a guarantee.

## Revisit when

Consider 16 digits again only for a concrete need, weighed against its
cost:

- 12 stored digits lose information that matters in real use;
- the Solver cannot reach the accuracy asked of it, even with stable
  algorithms;
- a financial or statistical requirement cannot be met at 12 digits;
- a new application needs more than 12 digits;
- exact 16-digit compatibility with the HP 200LX becomes a product
  requirement;
- widening is shown to be cheap.

"16 digits are more accurate" is not a reason on its own.
