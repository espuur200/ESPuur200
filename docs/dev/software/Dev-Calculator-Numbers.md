# Calc's numbers: the specification

Written for people working on ESPuur200's code or hardware.

What Calc's numbers do, readable without the code. The decision behind it
is [ADR-0005](../decisions/ADR-0005-Decimal-Math-Engine.md). How
it is built, and the history of each part, is in
[Calculator internals](Dev-Calculator.md). The code is
`core/include/e200/dec.h` (the interface) with `core/src/dec.c`
(arithmetic, parsing, formatting) and `core/src/decmath.c` (functions,
money, dates, cash flows).

Each item is marked:
- **Decided:** settled; changes only with the maintainer's approval.
- **Built:** how it works now; can be improved without changing what
  the user sees.
- **Open:** under investigation (the roadmap's item is named).

## 1. Representation

| Item | Value | State |
|---|---|---|
| Kind | Decimal floating point, sign and magnitude | Decided |
| Significant digits | 12 (`E200_DEC_DIGITS`) | Decided |
| Exponent | -99 to 99, the power of ten of the first digit (`E200_DEC_EXP_MAX`) | Decided for now; ±499 under study (R6) |
| Layout | `e200_dec`: a 64-bit coefficient of exactly 12 digits (0 for zero), a 16-bit exponent, a sign; 16 bytes on the ESP32-S3 and x86-64 | Decided (public type) |
| Zero | One zero: coefficient 0, exponent 0, no sign. There is no -0 | Built |
| Specials | None: no NaN, no infinity, no subnormals | Decided |
| Binary floating point | Never used for a number's value, not even as a fallback | Decided |

A number is a value type and is copied freely. Every number shown, stored
or kept on the stack has this one form: X, Y, Z, T, Last X, the ten
registers, every application's values, the Solver's variables, and the
lists.

Decimal fractions such as 0.1 and 0.01 are exact, so 0.1 + 0.2 is 0.3.
A fraction that does not end in decimal, such as 1/3, is rounded to 12
digits:

    1 ÷ 3        = 0.333333333333
    1 ÷ 3 × 3    = 0.999999999999   (1.00 in Fix 2; 0.999999999999 in All)
    1 ÷ 3 × 3 − 1 = −1e−12

The internal value of 1/3 × 3 is not 1, and the documents do not say it
is.

## 2. Rounding

| Item | Value | State |
|---|---|---|
| Arithmetic (+ − × ÷), √ | The exact result rounded once to 12 digits: correctly rounded | Decided |
| Tie rule | Half away from zero | Decided for now; half even under study (R5) |
| Functions | Computed with 18 digits and rounded once to 12; within one unit of the 12th digit, and exact where the true value has 12 digits or fewer | Built |
| User-selectable rounding modes | None | Decided |

How arithmetic rounds:
- Addition forms the exact result with six guard digits.
- Multiplication works in two halves of 12 digits.
- Division takes 18 steps of long division.
- √ is found digit by digit, two at a time.

Each then rounds once, which needs only the digits dropped. A subtraction
whose smaller operand lost digits takes one unit off first.

Ties, with 12 digits (the examples of the decision document; these are
e200's results):

| Expression | Result |
|---|---|
| 1 + 5e−12 | 1.00000000001 |
| 1.00000000001 + 5e−12 | 1.00000000002 |
| −1 − 5e−12 | −1.00000000001 |
| 9.99999999999 + 5e−12 | 10 |

Half even would give 1.00000000000 and −1.00000000000 in the first and
third rows. HP Calc (16 digits) rounds half even. Whether HP's 12-digit
calculators do is not yet known (R5).

**Functions.** About one function result in 10^5 is off by one unit of
the 12th digit, always where the true value lies within about 10^-4 of a
unit from a tie. The figure comes from `tools/dec_check.py` against
mpmath: 7 of 634,488 such cases over 32 functions and angle modes.
Correct rounding is a goal for the functions, not a guarantee (R2).

## 3. Range, overflow and underflow

- A result above 9.99999999999e99 in magnitude becomes that number, with
  its sign, and the status `Overflow`. The app shows HP Calc's
  Information Message box with that word, for arithmetic and for
  functions alike. (HP Calc's Math functions give the largest number
  without the box.)
- A result below 1e−99 in magnitude becomes zero, without a message, as
  in HP Calc.
- Inside a function the 18-digit intermediate has an exponent that
  cannot overflow. Only the final rounding meets the range.

## 4. Errors

An operation that has no result leaves its output unchanged. In the
calculator it changes nothing but ending the number being typed. The
stack, Last X and the registers stay as they were, and the app shows an
Error Message box with HP Calc's words (`e200_dec_message`):

| Status | Words | When |
|---|---|---|
| `DIV_ZERO` | Can't divide by 0 | x ÷ 0, 1/0 |
| `INVALID` | Can't take square root of a negative number | √ of a negative number |
| `LOG_ZERO` | Can't take logarithm of 0 | ln 0, log 0 |
| `LOG_NEG` | Can't take logarithm of negative number | |
| `POW_ZERO_ZERO` | Can't raise 0 to 0 power | |
| `POW_ZERO_NEG` | Can't raise 0 to a negative power | |
| `POW_NEG_FRAC` | Can't raise negative number to a noninteger power | (−8)^0.333333333333 |
| `FACT_BAD` | Can't take factorial of negative number or noninteger | |
| `BAD_INPUT` | Invalid Input | tan 90°, asin 2, a bad P/YR row and so on |
| `NO_SOLUTION` | No solution | TVM's I%YR, IRR |
| `BAD_PYR` | Invalid P/YR | P/YR not a whole number 1-999 |
| `BAD_DATE` | Invalid date | outside 1582-10-15 to 9999-12-31 |
| `NO_DATA` | Insufficient data | too few numbers for a statistic |

The Solver's outcomes are those of the 200LX (Guide 19-11):
- an answer;
- an answer with Left and Right shown;
- `Try again. Bad guesses`;
- `Solution not found`.

"Not found" means the search failed, not that no root exists
(section 8).

**Open (R4):** the tests do not yet check, operation by operation, that
the stack and registers are untouched after each error.

## 5. Parsing

`e200_dec_parse` reads:
- an optional sign;
- digits with at most one point;
- an optional exponent: `e` or `E`, an optional sign, then digits.

Nothing may come before or after. Digits past the 12th are rounded, half
away from zero. A value beyond the range overflows or underflows as in
section 3. Anything else is invalid and leaves the output unchanged.

On the keyboard, typing takes at most 12 digits and a 2-digit exponent.
CHS changes the exponent's sign while it is being typed.

## 6. Formatting and display

| Style | Places | Rule |
|---|---|---|
| Fix | 0-11 (2 to start) | No more than 12 digits: a long whole part takes places away (`123,456,789,012.`). A number of more than 12 whole digits is shown in Sci with the places asked for. A non-zero number that would show as zero gets the places its first digit needs (`0.001`), or Sci past 11 places |
| Sci | 0-11 after the first digit | `1.325e4` |
| Eng | 0-11 after the first digit | exponent a multiple of 3 |
| All | — | every digit the number has |

- Commas group thousands in Fix and All, and in the number being typed.
- The widest number shown is 18 cells (`-9.99999999999e-99`).
- Changing the display style or places never changes a stored value.
- Formatting is a function of the value; it does not touch the stack.
- The one exception is RND, an operation the user asks for: it rounds X
  to what the format shows, half away from zero, and makes the old X
  Last X.
- Display rounding is done from the 12-digit value directly, so a shown
  value is rounded once.

## 7. Stored values

- STO and RCL copy all 12 digits. STO with `+ − × ÷` rounds once, as the
  operation does.
- Last X holds X as it was before the last operation that consumed it.
- `calc.txt` and the lists (`calc/cashflow.txt`, `calc/stat.txt`) keep
  each number as text with every digit (`e200_dec_to_string`), which
  `e200_dec_parse` reads back to the same number.

## 8. Functions

Every function works in an 18-digit decimal with an exponent that cannot
overflow, uses 64-bit integers only, and rounds once to 12 digits.

| Group | Functions |
|---|---|
| Powers and logs | y^x, x², √x, ln, e^x, log, 10^x, ln(1+x), e^x − 1 |
| Trigonometry | sin, cos, tan, asin, acos, atan; degrees, radians or grads (the angle mode, degrees to start) |
| Angles and time | π, →DEG, →RAD, →HR, →HMS, rectangular ↔ polar (angle in (−180°, 180°]) |
| Parts | IP (toward zero), FP, ABS, RND |
| Counting | n!, Cx,y, Px,y |
| Random | RAN# (SplitMix64, 12 digits in [0, 1); a seed from X) |
| Money | TVM (N, I%YR, PV, PMT, FV), amortization, interest conversion, Business% |
| Dates | DDAYS, actual, 365-day and 360-day counts, 1582-10-15 to 9999-12-31 |
| Cash flows | NPV, NUS, NFV, IRR |
| Statistics | mean, standard deviation (sample or population), min, median, max, weighted mean and deviation, four forecast models (linear, log, exponential, power) |

**Constants.** π, π/2, π/4, π/180, ln 10 and ln 2 are 18-digit constants
taken from mpmath. ln 10 and ln 2 are split into a 15-digit head and a
tail, so that products with small whole numbers are exact. 2/π is kept to
210 digits for reducing radians. `π` on the keyboard is π rounded to 12
digits.

**Special angles.** Degrees and grads are reduced exactly in decimal:
sin 180°, cos 90° and sin 200 grad are 0, and tan 90° has no result
(Invalid Input). In radians no argument is a special angle. Radians are
reduced by 2/π to 210 digits, which is enough for any argument up to
10^99: sin(10^22) is −0.852200849767.

**Stable forms.** The fragile computations use these:
- TVM's N, PV, PMT and FV are closed forms through ln(1 + i) and
  e^x − 1, so (1 + i)^N − 1 keeps its digits at small rates.
- The series functions and NPV use the same forms.
- I%YR and IRR search from the rate held, by secant steps, then on a grid
  of rates from −99% to 10,000% with false position.
- Standard deviations are taken about the mean, in two passes.

**Limits of 12 digits.** Information lost when a number was stored cannot
be recovered by any algorithm. A problem that is ill-conditioned, such as
two roots closer than 10^-6 or a cancelling sum, cannot have 12 correct
digits in its answer. The Solver and IRR report the point they reached
and do not promise its accuracy.

## 9. Resources

Measured on the CoreS3-Lite (ESP32-S3, 240 MHz, -O2), 2026-11-29, in the
study's benchmark task:

| Metric | Measured | Budget (preferred) |
|---|---:|---:|
| Flash added by the engine | 22.2 KB | under 32 KB |
| Heap | none | none (required) |
| Stack, the engine's functions | 5.7 KB | under 8 KB |
| One number | 16 bytes | 16 bytes |
| Scientific functions, P95 | under 0.9 ms | under 2 ms |
| Slowest Calc case at start-up (C(400,200)) | 3.5 ms | — |

"Heap: none" is for the engine, `dec.c` and `decmath.c`. The lists hold
their rows on the heap. Statistics take a working copy of the data: a
sorted copy for the median (`stats.c`), and the straightened pairs for a
fit. Each copy is freed before the function returns.

The stack budget is for the number functions alone. Solver equations add
about 270 bytes a level of nesting; at the limit of 24 levels, the
editor's task uses at most 10.2 KB of its 16 KB ([The
Solver](Dev-Calculator.md#the-solver)).

A budget may be exceeded for a clear gain in quality or function, with
the numbers before and after reported.

## 10. Portability and threads

- C11 with 64-bit integers, no `__int128` and no floating point. `dec.c`
  and `decmath.c` call nothing beyond `<string.h>`; `stats.c` also uses
  `malloc` and `qsort`. The same code runs on the desktop and
  on the ESP32-S3, and the study found the results identical in every
  digit.
- `dec.c` and `decmath.c` hold no mutable state: every function depends
  only on its arguments, so it may be called from any number of threads
  at once.
- The calculator (`e200_calc`) and its applications keep their state in
  their own structures. One structure is used by one thread at a time.
- The engine depends on no display, keyboard, file, network or ESP-IDF
  code.

## 11. Compatibility with HP

Four statements, from strongest to weakest claim:

| Statement | Holds? |
|---|---|
| Inspired by HP calculators (RPN, stack lift, the 200LX's applications, keys and messages) | Yes |
| Consistent with HP's traditional 12-digit calculators | In digit count. The calculator forensics value (8.99999864267) is identical. The exponent range (±99 here, ±499 there) differs, and the tie rule is not yet compared (R5) |
| Agrees with HP Calc on specific cases | Yes: 75 cases of `tools/hpcalc_compare.py` agree to 10 digits |
| Exact numerical compatibility with the HP 200LX | **No.** Not a product goal |

What is known of HP Calc:
- It was observed in the Connectivity Pack's HP Calc for DOS, in DOSBox.
- It uses 16-digit decimal with ties half even and exponents to ±99.
- On the forensics test it gives 9.000000000029361, which is what Mike
  Sebastian's table reports for the 200LX's Solver.

That the 200LX itself computes exactly like the DOS program is inferred,
not observed on a 200LX.

Known differences from HP Calc, all intended:
- 12 digits, not 16;
- ties half away from zero, not half even;
- every overflow shows the Overflow box;
- `X^2+1=0` gives the lowest point, not `Solution not found`;
- dates are YYYY.MMDD.
