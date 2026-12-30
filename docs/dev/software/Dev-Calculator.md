# Calculator internals

Written for people working on ESPuur200's code or hardware.

Step 8, built 2026-11-26: the RPN calculator core and an app for it,
after the HP 200LX's Calculator (User's Guide, chapters 12 and 20). Step
9 adds HP Calc's other applications and the Solver; 9a, the math
functions in the core, was built 2026-11-28 ([Math functions](#math-functions) below).

## Decimal numbers

`dec.c` keeps a number as a 12-digit coefficient, an exponent from -99
to 99 (the power of ten of the first digit) and a sign. The 12 digits are
those of HP's financial calculators of the 200LX's time (the HP-17BII);
the range is the 200LX's own. Nothing is binary floating point, so
0.1 + 0.2 is 0.3; 1/3 × 3 is 0.999999999999 (1.00 in Fix 2), as on
HP's 12-digit calculators. Twelve digits is a decision, not a stopgap
(2026-11-29, after a study of decimal libraries):
[ADR-0005](../decisions/ADR-0005-Decimal-Math-Engine.md) has
the reasons, [Calculator numbers: specification](Dev-Calculator-Numbers.md)
what the numbers do, and [Calculator numbers: roadmap](../../future/Future-Calculator-Numbers.md)
the work left. Every operation forms at least 13 digits of the exact
result in 64-bit integers (addition with six guard digits, multiplication
in two halves of 12 digits, division by 18 steps of long division, the
square root digit by digit, two at a time) and rounds once, half away
from zero. That rounding needs only the digits dropped, never a sticky
bit, with one exception: a subtraction whose smaller operand lost digits
takes one unit off first. A result above the range is the largest number
of its sign (overflow), one below it zero (underflow); division by
zero and the root of a negative number give no result. Checked against
Python's `decimal` (12 digits, half up) on 200,000 random operations with
no difference, besides the cases in `test_calc`.

Formats are the 200LX's (chapter 20): Fixed with 0-11 places (two to
start), Scientific and Engineering with the places after the first digit,
and All. Fixed follows HP Calc's rule with our precision in place of its
16 digits: no more than 12 digits, so a long whole part takes places away
(`123,456,789,012.`, the point kept as with no places) and one of more
than 12 digits is Scientific with the places asked for (`1.00e12`); a
number that is not zero but would show as zero gets the places its first
digit needs (`0.001`, `-0.004` in Fix 2), or Scientific past 11 places
(`1.00e-20`). Commas group the thousands in Fixed and All and in the
number being typed. Exponents are written `1.325e4`, as the 200LX shows
them.

### HP Calc compared

Checked 2026-11-26 against HP Calc of the HP 200LX Connectivity Pack
(the 200LX's own applications for DOS) in DOSBox. It computes in 16-digit
decimal, rounding ties half to even (found 2026-11-29; until then this
section said binary doubles, which its results do not fit): in All,
1/3 × 3 is 9.999999999999999e-1 (Eng 5 rounds that to 1.00000e0),
0.1 + 0.2 − 0.3 is 0, and the calculator forensics test gives
9.000000000029361, the value published for the 200LX. We keep 12 digits
and ties away from zero on purpose (the decision record above), so its
results differ from ours from the 13th digit on. Its exponents end at ±99, typed with two
digits; a larger result is 9.999999999999999e99 with an Information
Message box saying `Overflow` (any key closes it and acts), a smaller one
is zero without a message, and division by zero and the root of a
negative number bring up an Error Message box (`Can't divide by 0`,
`Can't take square root of a negative number`; 1/0 says the former) with
OK, which only Enter, Esc or F10 closes and which leaves the stack as it
was. Fixed shows 1e15 in Fix 2 as `1,000,000,000,000,000.` and 1e16 as
`1.00e16`; 0.0012345 as `0.001`; Fix 0 keeps the point (`5.`). A STO to a
register not on its screen shows `Reg9 = -4` on the calc line. The
layout (registers, then `Stack:` with T, Z, Y, the rule with `RPN` and
`STO`, X at the bottom, all right-aligned), the letter keys and the stack
lift are as here. We took the range, the formats, the boxes and the
register note from it, and kept the 12 decimal digits.

`tools/hpcalc_compare.py` (step 9k, 2026-11-28) types the same key
scripts into HP Calc in DOSBox and into Calc's applications
(`build/calc_oracle`, a fresh calculator a script), reads HP Calc's calc
line in Scientific 11 from the window (its large font matched against
glyphs learned from known numbers), and compares X to 10 digits. Its
cases cover arithmetic, the Math pages, Business%, TVM, Date Arithmetic,
Cash Flows, List Stat with forecasts, Conversions and the Solver (direct,
searched, IF, SIGMA, the TVM and series functions, DDAYS and FLOW over
the cash flow list): 75 cases, all agreeing to 10 digits, in about 15
minutes. The first run found one real difference: HP Calc's
365/YR counts February 29th as March 1st (from the 28th to the 29th is a
day, from the 29th to March 1st none), where ours had left the 29th out
of the count; ours now does as HP Calc. Typed decimals such as
1.00000000001 are read exactly by HP Calc too (1.00000000001 − 1 and its
logarithm agree), as a decimal calculator reads them, and the
differences of 16 digits against 12 show only past the 10th digit (the
Guide's leasing payment: 64.4541534499 there, 64.4541534501 here). The script needs HP Calc's own keys where they differ: its dates
are D.MMYYYY (the Setup's format in the Connectivity Pack), its lists
CASH and STAT. HP Calc is slow to open an application (it reads the
catalog or the list) and to redraw, and drops keys typed meanwhile, so
the script waits after those keys.

## Stack and registers

`calc.c` is the engine, without a screen: X, Y, Z, T, Last X, ten
registers, the number being typed, and the stack-lift flag of HP's RPN
calculators. Typing or recalling a number pushes the stack unless the
last operation was Enter or Clear X; Enter pushes and turns that off; a
two-number operation drops Y into the result and keeps T; Percent keeps
Y. An operation that fails ends the typing and changes nothing else.
Typing is limited to 12 digits and a 2-digit exponent; the exponent's
sign is changed with CHS while it is typed, as on HP calculators. STO
with `+ - * /` does arithmetic in a register (the 200LX's page 12-10).

## Math functions

Step 9a, built 2026-11-28: HP Calc's Math functions and y^x in the core,
without keys yet (9b puts them in the app). `decmath.c` has y^x, ln, e^x,
log, 10^x, ln(1+x) and e^x - 1; sin, cos, tan and their inverses in
degrees, radians or grads; π; to degrees and radians; H.MMSS to hours and
back; rectangular to polar and back; the whole part and the fraction; n!,
combinations and permutations. `calc.c` gives the ones that work on the
stack as operations (Y^X takes two numbers as + does; π and RAND bring a
number as RCL does; the rest work on X, with Last X the old X), keeps the
angle mode (degrees to start, as the 200LX) and RAND's state, and saves
both in `calc.txt`. RND rounds X to what the format shows. RAND is
SplitMix64, 12 digits in [0, 1); a seed from X starts it anew, and 0 the
numbers the calculator starts with (HP's own generator is not known).

Each function works in an 18-digit decimal with an exponent that cannot
overflow, in 64-bit integers only (the ESP32-S3's compiler has no 128-bit
type), and rounds once to 12 digits. The ways in are in `decmath.c`'s
first comment: logarithms by the atanh series after taking out powers of
10 and 2 (nothing near 1, so a result near 0 keeps its digits), e^x after
taking out multiples of ln 10 and ln 2 split so that the products are
exact, trigonometry in quarter turns with g and 1 - g both kept whole so
that the series is only summed below π/4. Degrees and grads are reduced
exactly in decimal, so sin 180° and cos 90° are 0 and tan 90° has no
result. Radians are reduced by 2/π to 210 digits (Payne and Hanek's way),
enough for any argument up to 10^99: sin(10^22) is -0.852200849767.

Checked with `tools/dec_check.py` against mpmath (60 digits, 260 for
large radians) on 20,000 random arguments a function, 32 functions and
angle modes: every result within one unit of the 12th digit, all but 7 of
634,488 correctly rounded (those 7 lie within about 10^-4 of a unit
from half a unit), and the errors exactly where due. `tests/dec_oracle.c`
(built as `dec_oracle`) runs the functions for it.

Errors take HP Calc's words, checked in DOSBox 2026-11-28 (an Error
Message box each, the stack unchanged): `Can't take logarithm of 0`,
`Can't take logarithm of negative number`, `Can't raise 0 to 0 power`,
`Can't raise 0 to a negative power`, `Can't raise negative number to a
noninteger power`, `Can't take factorial of negative number or
noninteger`, and `Invalid Input` for tan 90° and an inverse sine or
cosine beyond 1. The words are in `e200_dec_message`, so the app shows
whichever comes. Overflow differs: HP Calc's Math functions give the
largest number without the Overflow box its arithmetic shows (e^231, 70!);
here every overflow shows it, as for arithmetic. Underflow is zero, without
a message, in both.

`CONFIG_ESP200_CALC_BENCH` times a set of the slow cases on the board at
start-up (`calc_bench.c`), and `tools/calc_bench.py` checks that the
board's digits are the desktop's. On the CoreS3-Lite (2026-11-28) all 34
cases gave the desktop's digits; the slowest is C(400,200) at 3.5 ms, and
every other case is under 1 ms (sin 1 0.72 ms, y^x 0.78 ms, 69! 0.72 ms).

## The applications

Step 9b, built 2026-11-28 after HP Calc's Math application was tried in
DOSBox the same day. HP Calc is one program with ten applications, chosen
from its Applications menu, each with a Ctrl shortcut (TVM Ctrl+T, Cash
Flows Ctrl+F, Business% Ctrl+B, Solver Ctrl+S, List Stat Ctrl+L,
Conversions Ctrl+O, Math Ctrl+M, Custom Ctrl+U, Date Calcs Ctrl+D,
Arithmetic Ctrl+A). Each keeps the stack, the calc line and the letter
keys and has its own upper screen and F2-F10. Here the menu lists all ten;
those built can be chosen (Arithmetic and Math since 9b, Business%, TVM and
Date Calcs since 9c, the Solver since 9d, Cash Flows and List Stat since
9e, Conversions since 9f, Custom since 9h): all ten. The status row names the one in front ("Calculator: Math
Functions", HP Calc's title-row words), and `calc.txt` keeps it.

Math has four pages of keys, F10 More going round them, and remembers the
page across a switch to Arithmetic and back, as HP Calc does: RND IP FP
ABS LN E^X LOG 10^X; PI SIN COS TAN ASIN ACOS ATAN; →DEG →RAD →HR →HMS
XCOORD YCOORD RADIUS ANGLE; X Y Cx,y Px,y N! Seed RAN#. The named values of
the third and fourth pages show above the stack, with the calc line saying
`RADIUS = 5.00` after their key until the next. How their keys work, seen
in DOSBox (`e200_calc_var_key`): XCOORD to ANGLE store X when it was just
typed or worked out by an operation, and otherwise work out their pair
from the other pair (RADIUS works out ANGLE with it), bringing the value
into X as RCL does; X and Y only store; Cx,y and Px,y only work out. A
store leaves the stack as it is, and either way the next such key works
out. `^` is y^x in every application. RAD or GRAD shows on the rule after
RPN in Math when the angle mode is not degrees; HP Calc shows it in Math
and not in Arithmetic, and so does this.

Options, Calculator Modes is HP Calc's dialog: Angle Mode (Degrees,
Radians, Grads), Show Stack, Show Registers. Its Operation Mode is a line
of text (RPN), as there is no algebraic mode. With Show Stack off,
Arithmetic shows the ten registers in the stack's place, as HP Calc does;
on a screen too narrow for both (the CoreS3-Lite's), that is the way to see
them. Until 9d F5 was a switch for it; it opens the Solver now.

Arithmetic's key bar in HP Calc is F2 TVM, F3 CFlows, F4 Bus%, F5 Solver,
F6 %, then the M-register keys. F6 is % here, F2 and F4 open TVM and
Business% since 9c, F5 the Solver since 9d, F3 Cash Flows since 9e, so all
are HP Calc's. Step 8's F2 Format with its letters
went with 9c; Number Format is in the Options menu, as in HP Calc.

## Business%, TVM and dates

Step 9c, built 2026-11-28 after the three were tried in DOSBox and read in
the User's Guide (chapters 13, 14 and 18). Each is a screen of values
with a key apiece, kept on the rule of Math's values: a fresh X (just typed
or worked out by an operation) is stored, the key alone works the value
out from the others and brings it into X. The engine is `calcapps.c`; the
arithmetic of money and dates is in `decmath.c` at 18 digits.

- **Business%** (two pages): OLD, NEW, %CHG; TOTAL, PART, %TOTAL; COST,
  PRICE, MARKUP, MARGIN. MARKUP (a percent of cost) and MARGIN (of price)
  are one ratio, as HP Calc keeps them: storing either sets the other.
- **TVM**: N, I%YR, PV, PMT, FV, P/YR (a whole number from 1 to 999, else
  `Invalid P/YR`) and Begin/End, in two cases (Right and Left), with HP's
  equation and signs (dec.h, "Money"). N, PV, PMT and FV are closed forms
  through ln(1 + i) and e^x - 1, so small rates and periods keep their
  digits; I%YR is searched for by secant steps from the rate held (the
  root HP's calculators find when there are two), then on a grid of rates
  from -99% to 10,000% a period with false position; `No solution` when
  none balances. Shift+N stores X years. Clear, Data clears the case.
- **Amortization** (F2): GO amortizes a group (P/YR payments, or X typed;
  Shift+GO X groups) with PMT and each payment's interest rounded to what
  the format shows, as the 200LX does; BAL starts as PV so rounded. The
  screen shows the group, its payments, INT, PRIN, BAL and ACCUM. I%YR' and
  PMT' change the rate and payment; PMT' alone pays off BAL over the
  periods left (N - payments done). Adjust (F3) has N', I%YR', BAL, PMT',
  FV' as a TVM problem of their own. HP Calc keeps a number typed before
  Shift+GO fresh (seen in DOSBox: PMT' then stored it); here GO uses it
  up, as the Guide's own example needs (24 GO, then PMT' works it out).
  The 1-2-3 key is out, as there is no 1-2-3.
- **Interest Rate Conversion** (F3): P/YR, I%YR, EFF%, I%PER, CONT,
  360/5, all from I%YR and P/YR through the continuous rate. Storing any
  sets I%YR; storing P/YR here keeps the effective rate (in one step at
  18 digits).
- **Date Arithmetic**: DATE1, DATE2, DDAYS, 360/YR (30-day months: a 31st
  is the 30th, and so is a closing 31st after an opening 30th or 31st, as
  HP's), 365/YR (every year 365 days, February 29th counted as March
  1st: from the 28th to the 29th is a day, from the 29th to March 1st
  none, as HP Calc counts in DOSBox), TODAY. Dates run from 1582-10-15 to
  9999-12-31 (`Invalid date` otherwise). HP Calc takes its date format
  from the 200LX's Setup, and so does this one from Setup's
  (`E200_DATE_FORMAT`, [Date and time formats](Dev-Settings-and-Lock.md#date-and-time-formats)): YYYY.MMDD with the
  year first (the default), DD.MMYYYY with the day first, MM.DDYYYY with
  the month first. The calc line names the day in the date format
  (`DATE1 = Thu 1996-07-04`), and X shows with four places for YYYY.MMDD,
  six for the others, as HP Calc does. The dates start at today's.

The screens follow HP Calc's: its long labels with dotted leaders and the
short names where 26 cells are spare, the short names alone on the
CoreS3-Lite; the titles (`Time Value of Money - case 1`) shortened to fit
beside the format there (`TVM - case 1`).

Checked with `tools/dec_check.py` on 20,000 cases each: N, PV, PMT, FV,
the rate conversions and all date sums exact or within one unit; I%YR
within one unit but for 8 cases with two roots almost touching, where 12
digits of input decide whether there is a root at all (4 gave `No
solution`, 4 were off by up to 22 units). The Guide's examples (car loan,
balloon mortgage, savings, lease, discounted mortgage yield, APR with fees,
Canadian mortgage, amortization of a mortgage, ARM and GPM, interest rate
conversions, dates) give its answers; the tests have most of them.

## The Solver

Step 9d, built 2026-11-28 after HP Calc's Solver was tried in DOSBox the
same day and chapter 19 of the User's Guide read. The language and its
solving are `solve.c` (solve.h), the catalog and the values `solver.c`
(solver.h), the three screens `app_solve.c`.

**The language** is the 200LX's basic one (19-13 to 19-21): numbers,
variables of up to 15 characters (case kept, ASCII here), `+ - * / ^` and
parentheses with functions first, then `^` (left to right, its exponent may
carry a sign), then `* /`, then `+ -`; a sign binds looser than `^`
(`-X^2` is `-(X^2)`); no implied multiplication; one `=` or none (`= 0`);
comments between two `!`. The functions are those of HP Calc's Math, Trig,
Conv and Prob typing aids, all 9a's arithmetic, in any case; a name
followed by `(` is a function and without it a variable, as the Guide's
leasing example uses PMT, PV and N as variables. RND and TRN take places
0-15, digits -1 to -16 and 16 for the display's places, as on the 200LX.
The rest of the 200LX's language came with step 9j (below). An
equation is read into a tree of nodes; the reader's nesting and the tree's
depth are limited to 24 each for the editor's task of 16 KB, and a run of
`+ - * /` is evaluated in a loop so long sums cost no depth. On the
CoreS3-Lite (2026-11-28) a level costs about 290 bytes while reading and
about 270 while evaluating (`eval_node` and `eval_fn`; each function's
arithmetic is in a leaf kept out of line, as it was 704 bytes a level when
inlined). Measured with the task's stack raised to 32 KB, the deepest
equations at the limits take at most 10.2 KB (start-up takes 9.1 KB), so
about 6 KB is left; at the earlier limits (40 and 32) an equation 38 deep
took more than the 16 KB and crashed the board.

**Solving.** When the unknown appears once, the operations around it are
undone from the top (`+ - * /`, powers either way, the functions with an
inverse: SQRT and SQ, EXP and LN, ALOG and LOG, EXPM1 and LNP1, INV, the
trigonometric pairs in the angle mode, DEG and RAD, HR and HMS); if the
result does not make Left equal Right to the digit, the search starts
from it. Otherwise the search (`e200_solve_run`, a step at a time) starts
from two guesses: secant steps, no step more than 64 times the last, a
level stretch stepped along four times wider each time; when a step makes
|Left - Right| worse, the lowest point of the parabola through the last
three; once the sign changes, secant steps inside the bracket with halving
when three of them have not halved it, until its ends are neighbouring
12-digit numbers. The outcomes are the 200LX's four (19-11): an answer
(Left = Right, a sign change between neighbours, or secant steps that
have come to rest); an answer with Left and Right shown (a lowest point
that is not 0, or solving again that changed nothing beyond the 12th
digit, as the Guide's "additional information"); `Try again. Bad guesses`
when there is no value at either guess nor between them; `Solution not
found` when the guesses run off past 10^98 or 800 evaluations pass. What
HP Calc gave in DOSBox: `X^2+1=0` from 0 `Solution not found`, where this
gives the lowest point with Left 0 and Right 1; `X*X-2*X+2=0` from 2.2 the
lowest point at 1 with Left and Right, as here; `INT(X)-1.5=0` 2, then
Left and Right on solving again, as here; `1/(X-2)=0` `Solution not found`,
and `LN(X)+X=5` from -1 and -2 `Try again. Bad guesses`, as here.

**The catalog** (`calc/equations.txt` in the vault) is one row a line,
`name | equation`, an equation alone, `name |`, or blank; the Guide's
`{name|equation}` for files made on a PC (19-35) is read too. Blank rows at
the end are dropped; a 16th character of a name and a line past 2,279
characters are cut. It is written whole through `safefile.h` after each
change, its folder made if need be, and read again when the Solver comes
to the front if its time or size changed (Notes may have edited it).
HP Calc's File menu for other lists (Open, New, Copy, Merge) is not built.

**The values** are shared by name between the equations, as on the 200LX,
in one list of up to 1,024, kept in `calc.txt` as `sv NAME value` lines
(`e200_calc.solver` points at the list, so that `calc.c` keeps them).
Opening an equation in Solve Calc gives each of its variables a place in
the list, 0 when new. Delete (Variables or Both) forgets the row's names
from the list, shared ones too, as HP Calc warns.

**Keys.** A variable's key follows the rule of the other applications: a
fresh X is stored, the key alone solves. A store that follows a store into
the same variable makes the two values the two guesses (19-12: one guess
is a number stored and the key again, two are both stored and the key
again); otherwise the variable's value is the first guess and the second
is 1.001 times it (0.001 from 0). The search runs for 40 evaluations at
once and then 40 a tick, with `wants_tick` true; the screen shows its
two last points with the sign of Left - Right and `Solving` on the calc
line, as HP Calc's. Any key stops it (`Interrupted`), the best point into
the variable and X, and does nothing more; the key again goes on from
the last two points. Up and Down highlight a variable, storing a number
being typed into the one left, and Space solves for it: the Guide's
point-and-shoot (19-4).

**Screens** after HP Calc's: the catalog with a name field (16 cells, 10 on
40 columns) and the equation field, the highlight in one of them and the
catalog's own empty row at the end; typing starts a name or an equation
(on a row with an equation, a new one goes in before it); F2 Insert, F3
Delete (a name, a blank row, or HP Calc's Delete Equation box: Equation,
Variables, Both, Both first), F4 Find (with Case Sensitive, Prev and Next),
F6 Edit, F9 Calc and Enter, F10 Plot (below). Calc on an equation
that breaks the rules says `Invalid equation` in a Warning Message box and
opens the editor with the cursor at the fault. The editor wraps the
equation over the screen; F2-F5 open the typing aids, the 200LX's pages
less the functions not built (Fin and Other wait for S1-S3), each putting
in `NAME(,)` with the cursor after the parenthesis and the page kept; F8
NUM→ puts in X in full; F9 Cancel; F10 OK; Esc asks HP Calc's Save
changes? (Yes, No, Cancel) when the text changed. Solve Calc has the
equation on top (`Carpet: PPSY*L*W/9=COST`), the variables of the page on
the right (eight and F10 More when there are more than nine, as HP Calc),
the rule and the calc line; Esc goes back to the catalog.

**The whole language** (step 9j, built 2026-11-28 with all four optional
parts, the owner's choice on open question 20):

- **S1.** Comparisons `< <= > >= = <>` after arithmetic, then NOT, then
  AND, then OR and XOR (19-22), each giving 1 or 0, any number but 0
  true; IF(cond, then, else). `=` compares inside parentheses and
  function arguments and is the equation's own outside them, which is
  how `IF(A=0,...)=X` reads. IF works out only the branch taken, AND and
  OR their right side only when it decides, so `IF(X>0, LN(X), 0)` has a
  value at 0. An IF makes the equation jump; the search's bracket copes,
  and solving again shows Left and Right at a jump, as for INT.
- **S2.** S(var) is true while solving for var (the search, the direct
  solution and the graph, where XVAR counts as solved for), so that
  `IF(S(WPAY), WPAY-WAGE*HRS, SLPAY-SALRY-.05*SALES)` gives two equations
  one set of keys (19-23). G(var) is var itself. L(var, x) stores x in
  var as it goes and gives x; what L stored at the answer is kept as the
  variable's value. SIGMA(counter, from, to, step, x) sums x with the
  counter set from `from` by `step` (worked out as from + k step, so steps
  do not drift) while it has not passed `to`, at most 10,000 terms; its
  counter is a variable of the equation with no key and no kept value
  (as in DOSBox). Whether a variable set only by L gets a key was not
  settled in DOSBox; it gets one here, as on the HP-17B. An equation with
  L or SIGMA is never solved directly, as they change values as they go.
- **S3.** N, I%YR, PV, PMT and FV as functions of the other four, P/YR
  and the mode (1 Begin, 0 End), through TVM's own arithmetic and
  separate from TVM's values (19-24); SPFV, SPPV, USFV and USPV through
  ln(1 + i) so that a small rate keeps its digits; DATE and DDAYS through
  Date Arithmetic's (dates YYYY.MMDD as there, the 200LX taking them in
  its Setup's format; cal 1 actual, 2 365-day, 3 360-day); CDATE and
  CTIME (H.MMSS) from the time the app gives with each solve, so that the
  answer moves with the clock.
- **S4.** FLOW(list, n) (the initial flow is 0), #T(list, n) (its count,
  1 unless given), SIZEC(list) (the last flow's number), ITEM(list, row,
  col) (rows from 1, column 1 or 2, 1 when left out) and SIZES(list),
  the list by the name of its file beside the equations (`cashflow`,
  `stat`; a name in capitals finds the file in small letters). The
  Guide's table gives #T a third argument (19-20), and HP Calc in DOSBox
  refused both forms there; #T here takes two, as the HP-17B's, and a
  third is read and not used. The lists an equation names are read once
  each time it is solved (`read_lists`), not on every step; a row or a
  list missing has no value (`Insufficient data`).

The editor's typing aids have all their pages: Math's third with SIGMA,
Conv's second (CTIME, CDATE, DATE, DDAYS), Fin (the TVM functions and
the four series), and Other, whose first page holds the lists' functions
where the 200LX has 1-2-3's, and whose second is HP Calc's IF, OR, XOR,
AND, NOT, S, L, G (the words go in with spaces, NOT before a space). The
Guide's examples give its answers in the tests: the bonus and other IF
equations, S's pay equation (400 and 1,100), SIGMA's 63, the leasing
payment of $64.45, the simple interest of $1,316.52, the discounted
note's 96.28 and 9.04%.

**On the CoreS3-Lite** (step 9k, 2026-11-28, the Tab5 Keyboard on Port A):
the Guide's examples above were typed in over the console and gave its
answers, the same screens as the simulator's. The device build logs
`[e200-solve]` per solve and `[e200-plot]` per curve (`E200_CALC_TRACE`).
Each solve of the examples took 0-7 ms (direct, or 2-8 evaluations of a
search); the NPV of the cash flows through SIGMA, FLOW and SIZEC searched
in 20 evaluations and 149 ms, and its RATE matched Cash Flows' IRR%/YR
to the shown digits (11.92624988); a 113-point plot took 12-22 ms and
Solve on the graph 1 ms. With the graph open, internal RAM had 116 KB
free (79 KB at the lowest). An equation 38 levels deep crashed the board
on its first solve, which led to the limits of 24 and the smaller frames
above.

## Plotting

Step 9i, built 2026-11-28 after HP Calc's Function Plotting was tried in
DOSBox the same day and 19-36 to 19-46 of the Guide read. The arithmetic
is `plot.c` (plot.h), on the 12-digit numbers; the conditions are a value
screen of `app_calc.c`; the graph is `app_plot.c`.

**What is plotted** follows the Guide's table (19-42) and DOSBox: when the
left side is a variable alone (`Y=X^2+1`), the right side; otherwise the
left less the right. RES + 1 points from XMIN to XMAX (the last exactly
XMAX) are joined by lines; a point with no value breaks the line.

**The conditions** (F10 in the catalog): the equation on top, then XMIN,
XMAX, YMIN, YMAX, XVAR and RES with HP Calc's long labels (X-minimum ...
Plot-variable, Resolution). F3 Auto, F4 Draw, F5-F8 the bounds, F9 XVAR
going round the equation's variables (the first other than a lone left
one to start), F10 RES (a whole number from 1 to 999, else `Invalid
Input`); a fresh X is stored, as with the other applications' values.
Clear, Data sets the 200LX's first conditions: -5 to 5, -3 to 3, RES 112.
They are kept in `calc.txt` (`plot_xmin` ... `plot_xvar`), one set for all
equations as on the 200LX.

**Auto** takes the least and greatest of the points' values with a
twentieth of their spread to spare at each end: Y=X^2+1 on -5 to 5 gives
-0.25 and 27.25 as in DOSBox, and the Guide's x^2+10x=75 gives -105 and
5 (19-40).

**The graph** fills the content area: the Y labels' width at the left, a
frame on the left and at the foot, ticks at steps of 1, 2 or 5 times a
power of ten (about five, eight across on a wide screen) with labels where
they fit (one a text row up the side, apart across the foot), dotted lines
at X = 0 and Y = 0, the curve, and the cursor as + (a tick on the curve
while tracing) and Z-Box's mark as x, drawn by inverting pixels. The
points' pixels are worked out once for each set of conditions and size
(two numbers a point, in PSRAM on the board), and each segment is cut to the area
before it is drawn, so a curve far off the graph costs nothing. The
cursor holds values, not pixels: it starts in the middle, an arrow moves
it a 28th of the width (as HP Calc's, measured in DOSBox) or a 20th of the
height, Shift and an arrow a pixel, and Solve leaves it on the root
exactly (HP Calc leaves it on the nearest pixel). Ctrl and an arrow move
the graph by a quarter. Z-In and Z-Out scale by 5 about the cursor,
Center puts the graph about it; with Shift each changes only the width
and scales Y to the curve, as does the second Z-Box with Shift. (X,Y) goes
round HP Calc's three modes: plain, COORD and TRACE (Left and Right
follow the curve). The coordinates, and `ROOT X= Y=` after Solve, are a
line over the graph rather than in the title row, as 640 × 200 shows no
title. Solve searches with 9d's search for a root of what is plotted (the
lone left variable at 0), from the cursor's X or between the mark's and
the cursor's, at once (800 evaluations at most); `EXTREMUM` for a lowest
point, and the 200LX's boxes when there is no answer. X Enter or Enter
brings the cursor's X to the calc line as RCL does, Y Enter its Y, so X
Enter then Y Enter leaves X in Y and Y in X (19-46). Esc goes back to the
conditions.

Cash Flows' and List Stat's plots (9e) are this graph and these
conditions too, one set of conditions for all three as on the 200LX: the
graph's function is a callback (`e200_plot_fn`), and Solve searches with
`e200_solve_start_fn` for a zero of whatever is drawn.

## Cash Flows and List Stat

Step 9e, built 2026-11-28 after both were tried in DOSBox and chapters 15
and 17 of the Guide read. The arithmetic is `decmath.c` (cash flows, at 18
digits) and `stats.c`; the lists `lists.c`; the screens `app_lists.c`,
with Stats, Forecast and Sums as value screens of `app_calc.c`.

**The lists** are rows of one or two numbers, either of which may be
blank while it is typed in, kept as files in the vault:
`calc/cashflow.txt` (a flow and its count a line) and `calc/stat.txt` (X,
or X and Y, a line; "- Y" for a blank X; `#` starts a comment), written
whole after each change and read again when the application comes to the
front if they changed. HP Calc's .CFL and .STA files and its File menu
for other lists are not built. A list shows a row a line with HP Calc's
labels (`Init Flow:`, `Flow#  1)`, `Item  1)`), the highlighted cell, and
an empty row at the end. A number typed and Enter stores it in the cell
and moves on (down; across, then down, with two columns), and so does an
arrow while a number is typed; Enter here does not push the stack. A
flow's count is 1 unless another is stored, and must be a whole number
from 1 (`Invalid Input`).

**Cash Flows** (Ctrl+F; F3 in Arithmetic): F2 Insert, F3 Delete, F4
IRR%/YR, F5 NPV, F6 NUS, F7 NFV, F8 I%YR, F9 P/YR, F10 Plot, as HP Calc's.
P/YR and I%YR are shown in a framed box at the left where the screen is
wide, else on a line on top, and follow the rule of stored values. NPV
sums each group of k equal flows after t periods as CF (1 + i)^-t a(k),
with TVM's (1 + i)^-k and a(k) through ln(1 + i); NUS is NPV over a(N),
NFV NPV times (1 + i)^N, N the periods in all. IRR shares I%YR's search
in TVM (the rate search took a function of the rate for it), from 1% a
period; `No solution` when NPV never reaches 0. IRR does not change
I%YR, as in DOSBox. Clear, Data asks HP Calc's `Delete cash flow list?`
and sets P/YR to 12 (15-7). The plot is NPV against I%YR (the conditions'
XVAR row says I%YR and has no key), and Solve on it finds the IRR.

**List Stat** (Ctrl+L): the list with F2 Insert, F3 Delete, F4 1-Var or
2-Var, F5 SwapVar, F6 Sort (by the highlighted column, pairs kept, blanks
last), F7 SUM, F8 Frcast (two columns), F9 Stats, and a framed Sum row at
the foot. The title says the column (`Statistics: Edit X`) and the rule
`1-Var` or `2-Var`. Stats shows MEAN, STDEV, MIN, MEDIAN, MAX of the
highlighted column and, with two columns, W.MEAN and G.STDEV (X weighted
by Y); F9 switches Sample and Popul (on the rule), F10 or Esc goes back.
Deviations are taken about the mean in two passes. Forecast fits the four
models (Linear, Log, Exp, Power, chosen in HP Calc's Select Forecast
Model box) from the sums, as the 200LX keeps them, which is exact for
whole numbers where centring on a mean like 3.333 would round; CORR,
SLOPE and INTRCPT are of the straightened data (INTRCPT is B for Exp and
Power), XVALUE and YVALUE store a fresh X or work themselves out from the
other through the curve. Sums shows the five sums. List Stat's plot draws
each pair as a small diamond and the curve, and its Auto fits both ranges
to the data with a twentieth to spare (0.8 to 5.2 and 821.5 to 2,988.5 for
the Guide's pet store, as in DOSBox). Too few numbers say `Insufficient
data`, HP Calc's words.

The values of the Guide's examples come out: 11.93, 4,774.63, 1,275.66,
7,865.95, 2,762.43, 11.30, 6,728.63, 9.72, 182.30 for cash flows; 435.83,
211.37, 0.90, 425.88, 376.25, 3,357.38 and the sums for statistics; and
HP Calc's at P/YR 12 and for weighted data.

## Conversions

Step 9f, built 2026-11-28 after HP Calc's Conversions were tried in
DOSBox the same day (every page of units, the currency Edit screen and
its Name box) and chapter 16 of the Guide read. The units and currencies
are `conv.c` (conv.h); the screens are value screens of `app_calc.c`,
their rows and keys made at run time from the unit tables (`conv_rows`,
`conv_fkey`).

Ctrl+O, or Conversions in the menu, opens HP Calc's Select Conversion box
(a choice of six, the first letter going to one); Esc on a conversion
screen opens it again, and Cancel leaves the screen as it was. The units
are the 200LX's, with its long labels and key names: length (miles to
millimeters, then nautical and US survey miles, chains, rods, US survey
feet and fathoms), area (square miles to square centimeters with
hectares, then acres, square US survey feet and miles, square rods and
chains), volume (US gallons, quarts, pints, liters and cubic yards, feet,
inches and meters, then cups, fluid ounces, tablespoons, teaspoons,
milliliters, imperial gallons, bushels and pecks), mass (pounds, ounces,
troy ounces, kilograms, grams, milligrams, short tons, short
hundredweight and metric tons, nine keys and no More) and temperature
(°F, °C, °R, K). Each unit is an exact fraction of the SI unit, its
numerator and denominator whole numbers; the international foot, pound,
acre and nautical mile, the US survey foot (1200/3937 m) for the survey
units with chains and rods of it, US liquid gallons, the US bushel of
2150.42 cubic inches. A conversion cancels the fractions, then multiplies
and divides at 18 digits and rounds once (`e200_dec_ratio`); a
temperature is one step of (v + offset) × scale too (`e200_dec_affine`).
`tools/dec_check.py conv` compares them with exact fractions: 20,000 of
20,000 correctly rounded (before the fractions were cancelled, ties such
as hundredweight to tons, exactly 1/20, rounded the wrong way; before the
one step, temperatures lost digits through kelvins).

Each kind keeps the number last converted and the unit it was in, so
the unit typed always shows the number typed, and the others are worked
out from it; a unit's key converts X, just typed or not, as HP Calc does.
RCL and a unit's key brings that unit's value into X. Clear, Data sets the
kind's value to 0.

Currency has HP Calc's 21 places, three pages of seven: its sixteen
currencies with the rates of its manual (Dollar 1, Yen 123 ... Rupee
28.7) and five empty ("....."). The values start as one Dollar, so the
screen shows the rates. A rate is what one of the first currency buys; a
currency's value is the amount times its rate over the rate of the
currency typed, rounded once (`e200_dec_muldiv`); a rate of 0 leaves a
currency out, and its key says HP Calc's `Currency rate can't equal 0`.
F2 Edit shows `Update currency conversion rates.` and each currency's
Rate, with a highlight that Up and Down move (and the page with it); a
number and Enter sets the highlighted rate, an arrow while a number is
typed sets it and moves, a number and a currency's key sets that one's;
F2 Name opens HP Calc's Edit Currency Name box. On a screen too narrow
for the long labels the names stand in for "Rate". The names and rates
are kept in `calc.txt`.

**Rates from the net** (step 9g, built 2026-11-28): `fx.c` reads the
European Central Bank's daily reference rates (`eurofxref-daily.xml`, 1.5
KB, about 30 currencies against the euro with their day) and fetches it on
a worker thread with `net.h`: one HTTP/1.1 GET with `Connection: close`,
chunked replies put together, one redirect followed, 64 KB at most,
nothing in the request but a generic User-Agent. The URL is
`E200_FX_URL` (`off` for none). Each currency place has an ISO code (HP
Calc's sixteen are given theirs; the Edit Currency Name box has a Code
field besides HP's Name), a typed mark and the rate last fetched. The euro
area's former currencies are not in the ECB's file; they are worked out
from the euro by their irrevocable rates (a Mark is 1/1.95583 euro), so HP
Calc's Mark, Franc, Lira, Peseta, Escudo, Guilder and Belgian Franc follow
the euro. Applying a table converts each rate to the first currency's
(per euro of it over per euro of the first, rounded once); a rate typed on
the Edit screen keeps its value and shows `Rate*`, and Del there puts back
the fetched rate; a first currency the table lacks changes nothing.
Options, Update Currency Rates fetches; Currency fetches by itself from
the app's tick when it is in front, the device online and the rates more
than a day old, at most once in ten minutes, never otherwise. The status
row says `Fetching rates...`, then `Rates of 2026-11-27`; a failure is an
Information Message box (`Rates not updated: no connection`, `HTTP 404`,
`not rates`) and changes nothing. A line above the currencies says
where the rates are from (`ECB rates of 2026-11-27`, `Rates as typed`);
the day, the time of the fetch and each currency's code, mark and fetched
rate are kept in `calc.txt`. Checked against a stub server in the tests
and once against the ECB from the desktop (2026-11-28: its rates of
2026-11-27, USD 1.0957) and on the CoreS3-Lite (2026-11-28, the same
rates; the handshake 2.6 s). The handshake with the ECB (ECDHE-ECDSA)
took 6.5 KB of the worker's stack, against text completion's 4.3 KB, so
the device build gives the worker 12 KB (`E200_FX_STACK`, only while a
fetch runs; 5.7 KB left). On 320×240 `Rates of 2026-11-27` does not fit
beside `Currency Conversions`: the title shortens to fit the message, and
a message that fits beside no title has the row alone.

## Custom and the Startup Application

Step 9h, built 2026-11-28 after both were tried in DOSBox the same day
and chapter 20 of the Guide read. Options has HP Calc's Startup
Application and Custom Application.

**Set Custom Keys** is HP Calc's box: a field for each of F1-F10 in two
columns, F1 Help to start and changeable too. Each holds one of HP
Calc's 42 choices, in its order as DOSBox stepped through them: none;
TVM, CFlows, Bus%, Solver, Stat, Currncy, Length, Area, Volume, Mass,
Temp, Math, Date, Arith; →M, RM, M+, M-; PI, SIN, COS, TAN, ASIN, ACOS,
ATAN, RND, IP, FP, ABS, LN, E^X, LOG, 10^X, →DEG, →RAD, →HR, →HMS, N!,
RAN#, SEED; Help. Tab and Shift+Tab move between the fields, Left and
Right between the columns, Up and Down go through the list, a letter or
digit goes to the next entry beginning with it (HP Calc's: the same
letter again goes on), F3 Clear empties a field, F10 or Enter keeps them
and starts Custom (as HP Calc's F10 does), Esc or F9 cancels. The box is
drawn by `app_calc.c` (`draw_pick`), with the fields outlined, as the
dialogs of `dialog.h` have no such list control. **Custom** (Ctrl+U) is
laid out as Arithmetic, the stack with the registers where Show
Registers puts them; its F1-F10 run their choices: an application opens
(a kind of conversion opens Conversions on it), an M register key or a
Math function works as on Arithmetic or Math.

**Set Startup Application** lists HP Calc's sixteen: Last Screen (the
start), TVM, Cash Flows, Business%, Solver, List Stat, Currency, Length,
Area, Volume, Mass, Temperature, Math, Custom, Date Calcs, Arithmetic,
with Up, Down, letters, Enter and Esc. The application chosen comes to
the front when the calculator's file is read at start and when Calc is
opened again after Quit (the host's `reopen`); Esc that nothing else
takes (TVM's main screen, Arithmetic, Math, the Solver's catalog, the
lists, Custom) goes back to it, as the Guide says (20-2), while Esc keeps
its own meaning where it has one (TVM's other screens back to TVM,
Conversions to the Select Conversion box, the Solver's screens to the
catalog). Custom's keys and the Startup Application are kept in
`calc.txt`.

## The app

`app_calc.c` puts it on the app host as "Calc", third in the launcher
(Fn+3). The 200LX's keys are kept where this keyboard has them: its
Calculator redefines the bottom row of letters (Z √x, X 1/x, C x⇄y,
V R↓, B LAST, N STO, M RCL, L +/-), and F7-F10 are its Arithmetic app's
M-register keys (→M, RM, M+, M-). The 200LX's Menu commands for the
format and for clearing were on F2 and F3 too, each asking for one more
key on the rule above the calc line; since 9e all of F2-F5 open HP Calc's
applications, clearing is in the Clear menu, and the registers' switch is
Calculator Modes'. Since step 18e the menu bar has them as
well ([Menus in the other apps](Dev-UI-Toolkit.md#menus-in-the-other-apps)). Departures from the 200LX: RPN only
(its algebraic mode is out of scope), no ZOOM, and Ctrl+Q closes, as in
the editor (F8 is RM here).

The screen follows the 200LX's: the calc line at the bottom, a rule above
it with the annunciators (`RPN`, and the prompt while STO, RCL, the format
or Clear waits), the stack above the rule, all right-aligned. A STO to a
register the screen does not show puts `R7 = 42.00` on the calc line
until the next key. Errors and overflow come in the 200LX's boxes,
centred with a title bar and a shadow: an Error Message with OK (F10 in
the key bar), closed only by Enter, Esc or F10, and an Information
Message that any key closes before acting. The
registers go above the stack in two columns of five where 50 columns fit,
in one column where 15 rows do, and otherwise (40 × 15 on the CoreS3-Lite)
F5 shows them in place of the stack.

The state is kept in a text file of its own (`e200_hal_calc_file`:
`/flash/calc.txt` on the device, beside the session in the simulator),
one `name value` line each with every digit, through `safefile.c`: after
a pause of 2 s, at deep standby (the host's checkpoint) and when the app
or the program closes.

Checked on the CoreS3-Lite 2026-11-26 (bench UART build, through the
XIAO): the 200LX's example gives 298.12, STO, the registers' view (F5),
Sci 3 and division by zero (then on the status line) show as in the
simulator; after a reset the
calculator was in front again with its stack and registers, and a STO
made 0.3 s before deep standby (inside the 2 s pause) was there after
waking, so the checkpoint keeps it. The app adds 656 B of static internal
RAM; after the first flush the bench build had 104,895 B of internal heap
free (minimum 72,864, largest block 31,744).
