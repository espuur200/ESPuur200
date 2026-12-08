# Calculator

Written for people using an ESPuur200.

Calc (Fn+3, or C in the launcher) follows the HP 200LX's Calculator in its
RPN mode. Numbers are decimal, kept to 12 significant digits as on HP's
financial calculators, with exponents to ±99 as on the 200LX, so
0.1 + 0.2 is 0.3, and each result is rounded once, half away from zero
(1/3 × 3 is 0.999999999999, as on HP's decimal calculators).

All ten of HP Calc's applications are built, chosen from Applications
in the menus or with their shortcuts: Arithmetic (Ctrl+A), Math
Functions (Ctrl+M), Business Percentages (Ctrl+B), Time Value of Money
(Ctrl+T), Date Arithmetic (Ctrl+D), the Solver (Ctrl+S), Cash Flows
(Ctrl+F), List Stat (Ctrl+L), Conversions (Ctrl+O) and Custom (Ctrl+U),
the last five below. The status row names the one in front. All have
the calc line at the bottom, showing X or the number being typed.
Arithmetic and Math show the stack's T, Z and Y above it, and Arithmetic
the registers R0 to R9 where the screen has room (on the CoreS3-SE's
320×240, with Show Stack off in Calculator Modes they show in its place); the others show their
values, with HP Calc's long labels and dotted leaders on a wide screen. The stack lifts as on HP's RPN calculators: a number typed after
an operation pushes the stack, one typed after Enter or a cleared X
replaces X.

| Keys | Action |
|---|---|
| 0-9, `.`, `e` | Type a number (up to 12 digits); `e` starts the exponent (up to 2 digits) |
| Enter or `=` | Enter: X is copied to Y |
| `+` `-` `*` `/` | Y with X; the stack drops, T stays |
| `%` | X% of Y, with Y kept (so `+` then adds the percentage) |
| `^` | Y to the power X |
| Z, X, L | Square root, 1/X, change sign (of the exponent while one is typed), the functions printed under these keys on the 200LX |
| C, V, B | X and Y swapped, the stack rolled down, Last X |
| N, then 0-9 | STO: X into a register. `+`, `-`, `*` or `/` before the digit does that to the register with X. |
| M, then 0-9 | RCL: a register into X |
| Backspace | Take back the last character typed, or clear X |
| Del | Clear X |
| F1 | Help: topics on the keys, the stack, the registers and the format |
| Alt alone or Menu | HP Calc's menus: File (Exit), Clear (Data, Stack, Registers, Calc Line), Applications (all ten), Options (Number Format, Calculator Modes, Startup Application, Custom Application, Update Currency Rates), Quit, Help. Clear, Data clears the values of Business%, TVM's case, the dates or the equation in Solve Calc, and (after a box asking) Cash Flows' or List Stat's list. Number Format is HP Calc's dialog: Fixed Point, Scientific, Engineering or All, and the digits, 0-11 (two to start, as on the 200LX; Fixed shows at most 12 digits, and a number too small for its places with as many as its first digit needs, 0.001 in Fix 2). Calculator Modes chooses the angle mode (Degrees, Radians, Grads) and whether the stack and the registers show. |
| Ctrl+A, M, B, T, D, S, F, L, O, U | Arithmetic, Math Functions, Business%, TVM, Date Arithmetic, the Solver, Cash Flows, List Stat, Conversions, Custom |
| F2 | TVM (in Arithmetic) |
| F3 | Cash Flows (in Arithmetic) |
| F4 | Business% (in Arithmetic) |
| F5 | The Solver (in Arithmetic) |
| F6 | % |
| F7, F8, F9, F10 | →M, RM, M+, M-: register 0, as in the 200LX's Arithmetic app |
| Ctrl+Q | Close |

Arithmetic's F2-F5 are HP Calc's: TVM, Cash Flows, Business%, the
Solver. The stack and the registers are cleared from the Clear menu.

In Math, F2-F9 are the functions of the page shown and F10 (More) goes
to the next of four pages, as in HP Calc; the letter keys, `^` and F1 stay
as in Arithmetic:

| Page | F2-F9 |
|---|---|
| 1 | RND (X rounded as shown), IP, FP, ABS, LN, E^X, LOG, 10^X |
| 2 | PI, SIN, COS, TAN, ASIN, ACOS, ATAN (in the angle mode) |
| 3 | →DEG, →RAD, →HR (H.MMSS to hours), →HMS, and the values XCOORD, YCOORD, RADIUS, ANGLE |
| 4 | the values X, Y, Cx,y, Px,y, then N!, Seed, RAN# |

The values of pages 3 and 4 show above the stack. A value's key stores X
when X was just typed or worked out; otherwise it works the value out and
brings it into X as RCL does: XCOORD or YCOORD (both) from RADIUS and
ANGLE, RADIUS or ANGLE (both) from XCOORD and YCOORD. X and Y always store,
Cx,y and Px,y (combinations and permutations of X things taken Y at a
time) always work out. The calc line shows the value (`RADIUS = 5.00`)
until the next key. RAD or GRAD on the rule shows the angle mode in Math
(degrees show nothing, as on the 200LX).

In Business%, TVM and Date Arithmetic each value has a function key, and
the same rule holds: a number typed (or just worked out) is stored, and
the key alone works the value out from the others and brings it into X.

| Application | F2-F10 |
|---|---|
| Business% page 1 | OLD, NEW, %CHG (percent change); TOTAL, PART, %TOTAL (percent of total); More |
| Business% page 2 | COST, PRICE, MARKUP (a percent of cost), MARGIN (of price; storing either sets the other); More |
| TVM | Amort, Iconv, B/E (Begin or End), P/YR (1-999), N (Shift+N: X years), I%YR, PV, PMT, FV. Right or Left: the other of two cases |
| Amortization (F2 in TVM) | Go (a group of P/YR payments, or of X; Shift+Go: X groups), Adjust, I%YR', PMT' (alone: the payment that pays off the balance), BAL, INT, ACCUM, PRIN. Amounts are rounded as shown, as on the 200LX. Esc: TVM |
| Adjust (F3 in Amortization) | N', I%YR', BAL, PMT', FV' as a TVM problem of their own. Esc: Amortization |
| Iconv (F3 in TVM) | P/YR (keeps the effective rate), I%YR, EFF%, I%PER, CONT, 360/5; storing any sets the others. Esc: TVM |
| Date Arithmetic | DATE1, DATE2, DDAYS (days between), 360/YR, 365/YR, TODAY |

Money received is positive and paid out negative, as on HP's financial
calculators; `No solution` says no I%YR (or N) balances the others. Dates
are YYYY.MMDD (1996.0704), HP's year-month-day format, while Setup's date
format puts the year first (the default). As in HP Calc, a format with the
day first makes them DD.MMYYYY (4.071996) and one with the month first
MM.DDYYYY (7.041996), shown with six places; the Solver's DATE, DDAYS and
CDATE follow too, and dates Calc kept from before a change of format come
back in the new order. The calc line names the day in Setup's format
(`DATE1 = Thu 1996-07-04`). Date Arithmetic starts at today's date.

The Solver keeps equations and solves each for any of its variables, as
HP Calc's does (User's Guide, chapter 19). Its catalog lists them with
their optional names; the equations are kept in `calc/equations.txt` in
the vault, one a line, a name before a `|` when there is one
(`Carpet | PPSY*L*W/9=COST`), so Notes can edit them too.

| Screen | Keys |
|---|---|
| Solve Catalog | Up, Down: a row. Left, Right: the name or the equation field. Typing: a new equation, or a name (Enter keeps it). F2 Insert (a blank row), F3 Delete (the name, a blank row, or in a box the equation, its variables or both), F4 Find, F6 Edit, F9 Calc or Enter, F10 Plot |
| Solve Editor | The equation's characters. F2-F7: Math, Trig, Conv, Prob, Fin, Other, keys that put in a function with its parentheses and commas (Esc back); F8 NUM→ (the calc line's number in full), F9 Cancel, F10 OK, Esc (Save changes? if it changed) |
| Solve Calc | F2-F10: the variables, F10 More past nine. A number and the key stores it; the key alone solves for it. Up, Down: highlight a variable (a number typed is stored as the highlight leaves it), Space: solve for it. Esc: the catalog |
| Plot conditions | F3 Auto (Y scaled to the curve, then the graph), F4 Draw, F5-F8 XMIN, XMAX, YMIN, YMAX, F9 XVAR (round the variables), F10 RES (1-999); a number and the key stores it. Clear, Data: -5 to 5, -3 to 3, RES 112. Esc: the catalog |
| Graph | Arrows: the cursor by a jump (Shift: a pixel; Ctrl: the graph by a quarter). F2 Z-Box (a mark, then the box; Shift: across, Y scaled), F3 Z-In, F4 Z-Out (by 5 about the cursor; Shift: across, Y scaled), F5 Center, F6 (X,Y) (coordinates, then trace, then neither), F8 Auto, F9 or Space Solve (a root near the cursor, or between the mark and it), X Enter or Enter (X to the calc line), Y Enter (Y). Esc: the conditions |

Equations use numbers, variables (up to 15 characters, case kept),
`+ - * / ^`, parentheses, one `=` (none means `= 0`), comments between two
`!`, and the 200LX's functions but for 1-2-3's: Math, Trig, Conv and
Prob's, IF with comparisons and NOT, AND, OR, XOR (`=` compares inside
parentheses), S(var), L, G and SIGMA, the TVM functions and SPFV, SPPV,
USFV, USPV, DATE, DDAYS, CDATE and CTIME, and FLOW, #T, SIZEC, ITEM and
SIZES on Cash Flows' and List Stat's lists by the name of their files
(`FLOW(cashflow, 1)`). A name followed by `(` is a function, otherwise a
variable. F9 Calc checks
the equation and, if it breaks the rules, opens the editor at the fault
with `Invalid equation`. Variables of the same name share one value across
the equations, as on the 200LX.

An unknown that appears once is solved directly, by undoing the
operations around it; otherwise the Solver searches, showing its two last
guesses with the sign of Left − Right, and any key stops it (`Interrupted`;
the key again goes on). A number stored and the key again is a guess; two
numbers stored in turn, then the key, search between them. As on the
200LX there are four outcomes: an answer; an answer with Left and Right
shown, when it only brings them closest (or when solving again changes
nothing); `Try again. Bad guesses`; and `Solution not found`.

Plot draws the equation against its plot variable, as HP Calc's Function
Plotting does: `Y=f(X)` plots f(X), any other equation its left side less
its right, RES + 1 points joined by lines, with ticks, labels and light
grey lines at 0. The coordinates, the trace and a root found show on the
graph's top row.

Cash Flows and List Stat keep a list each, after HP Calc's (User's
Guide, chapters 15 and 17): a number typed and Enter stores it in the
highlighted cell and moves on, and the arrows move (storing a number
being typed). The lists are files in the vault, `calc/cashflow.txt` (a
flow and its count a line) and `calc/stat.txt` (X, or X and Y, a line),
so Notes can edit them too; Clear, Data empties one after asking.

| Screen | Keys |
|---|---|
| Cash Flows | The initial flow, then flows with their counts (1 unless one is stored; Right for the count). F2 Insert, F3 Delete, F4 IRR%/YR, F5 NPV, F6 NUS, F7 NFV, F8 I%YR, F9 P/YR (a number and the key stores them), F10 Plot (NPV against I%YR). Clear, Data also sets P/YR to 12 |
| List Stat | X, or X and Y with 2-Var (Enter goes across, then down). F2 Insert, F3 Delete, F4 1-Var or 2-Var, F5 SwapVar, F6 Sort (by the highlighted column, pairs kept), F7 SUM, F8 Frcast (two columns), F9 Stats. A Sum row shows at the foot |
| Stats | F2-F6 MEAN, STDEV, MIN, MEDIAN, MAX of the highlighted column, with two columns F7 W.MEAN and F8 G.STDEV (X weighted by Y); F9 Sample or Popul for the deviations; F10 or Esc: the list |
| Forecast | F2 XVALUE, F3 YVALUE (a number and the key stores it; the key alone works it out from the other through the curve), F4 CORR, F5 SLOPE, F6 INTRCPT, F7 Model (Linear, Log, Exp, Power), F8 Sums, F9 Plot (the data and the curve; Auto fits both ranges to the data), F10 or Esc: the list |
| Sums | Sum X, Sum Y, Sum XY, Sum X², Sum Y²; F10 or Esc: Forecast |

The plots share the Solver's plot conditions and graph, as in HP Calc;
Solve on Cash Flows' graph finds the IRR. A list too short for what is
asked says `Insufficient data`, as on the 200LX.

Conversions (Ctrl+O) opens HP Calc's Select Conversion box: Currency,
Length, Area, Volume, Mass or Temperature, with the 200LX's units and
labels (two pages of eight for length, area and volume; F10 More). A
number and a unit's key converts it to every unit on the screen; RCL and
a unit's key brings that unit's value into X; Esc goes back to the box.
Each unit is an exact fraction of the SI unit (the US survey foot
1200/3937 m, the international acre, US liquid gallons and the US
bushel), and each conversion is correctly rounded to 12 digits
(`tools/dec_check.py conv`). Currency has HP Calc's 21 places with its
sixteen currencies and their rates of 1993 to start: F2 Edit shows the
rates (Up and Down, a number and Enter, F2 Name), and a rate of 0 leaves
a currency out (`Currency rate can't equal 0`).

Currency rates come from the net too: Options, Update Currency Rates
fetches the European Central Bank's daily reference rates (or the file at
`E200_FX_URL`), and Currency fetches them by itself when it is in front,
the device is online and the rates are more than a day old (at most once
in ten minutes). Each currency has an ISO code (F2 Name sets it; HP
Calc's euro-area currencies follow the euro by their fixed rates); its
rate becomes the fetched one against the first currency, unless it was
typed (`Rate*` on the Edit screen; Del there puts the fetched rate
back). The line above the currencies says the rates' day (`ECB rates of
2026-11-27`, or `Rates as typed`). A failed or garbled fetch changes
nothing and says why in a box. The request carries nothing but a
generic User-Agent.

Custom (Ctrl+U) is a screen like Arithmetic's whose F1-F10 do what
Options, Custom Application sets: HP Calc's Set Custom Keys box, a field
a key (F1 is Help to start), each an application, a kind of conversion,
an M register key or a Math function from HP Calc's list in its order.
Tab and the arrows choose a key, Up and Down go through the list, a
letter goes to the next entry starting with it, F3 clears, F10 keeps them
and starts Custom. Options, Startup Application chooses where the
calculator opens (the last screen to start, or any application); Esc,
when it has nothing else to do, goes back there, as on the 200LX.

Esc, Backspace or F9 cancels a STO, RCL or clear that waits for
its next key. A STO to a register the screen does not show shows it on
the calc line (`R7 = 42.00`) until the next key. As on the 200LX,
an operation with no result (division by zero, the root or logarithm of a
negative number, tan 90° and so on) changes nothing and brings up an
Error Message box with HP Calc's words, which Enter, Esc or F10 (OK) closes and
other keys leave open; a result too large keeps the largest number of its
sign and brings up an Information Message box saying `Overflow`, which
any key closes before doing its work. A result too small is zero,
without a message.

The stack, the registers, the format, the angle mode, every
application's values (both TVM cases, the Solver's variables, Cash Flows'
P/YR and I%YR, List Stat's columns, model and forecasts, each
conversion's value and the currencies' names and rates, Custom's keys
and the Startup Application) and pages,
and the application in front are kept after each pause of
2 seconds, at deep standby and on closing: in `calc.txt` in the device's
flash, and beside the session file in the simulator
(`session-…-calc.txt`). A `--screenshot` run starts empty and keeps
nothing but the Solver's equations and the lists, which are files of the
vault.
