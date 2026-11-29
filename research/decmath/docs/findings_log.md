# Findings log (working notes, folded into the report)

- Intel RDFP 2.0U2: its makefile builds with no -O flag (-O0). With GCC 13 at -O2/-O3, bid32/64/128_pow
  hang (endless loop) on readtest cases: bid64_pow.c:183 negates INT_MIN (UBSan: "negation of
  -2147483648 cannot be represented in type 'int'"). -fwrapv (or -fno-strict-overflow) fixes it; with
  -fwrapv at -O3 the official readtest passes 119,993/119,993 (0 result, 0 status failures). At -O0 (its
  makefile) it also passes 119,993/119,993. Also: implicit declaration of abs() in bid*_pow.c.
- Intel transcendental functions: bid64_sin reduces in decimal (192-bit table of 10^a/2π) then computes in
  binary80 (emulated in software by the dpml "ux" code in LIBRARY/float128) and converts back. Measured
  accuracy at 34 digits: up to ~3.6 ulp (atand via wrapper), pow 11 ulp random, 1.84e3 ulp for
  1.000001^1000000 (bid128), 7.35e4 ulp (bid64).
- decNumber / libmpdec (General Decimal Arithmetic): square root, exp, ln, log10 always round half-even
  whatever the context rounding (spec). Intel honours the rounding mode (IEEE 754).
- e200: 1/3 x 3 is 0.999999999999 internally (12 nines); architecture.md "1/3 x 3 is 1" holds for the
  display only.
- MAPM: no rounding modes (half-up only), no flags; prints errors to stderr and returns 0; sin of
  arguments near multiples of pi and large radians loses accuracy (sin(pi_16) 1.6e5 ulp; sin(1e100) at 50
  digits 1.7e17 ulp); tan up to 120 ulp, sinh/tanh 33 ulp (small arguments); wrapper double-rounds sqrt.
- double: sin(180 deg) = 1.22e-16, tan(90 deg) = 1.6e16 without error, tan(89.999999999999 deg) 6e12 ulp.
- Generic wrapper bugs found and fixed during the study: sine skipped the cosine kernel in odd
  quadrants; radian reduction lost relative precision near multiples of pi/2 (now adds digits).
- dectest (speleotrove 2.62) through the abstraction layer: decnumber 29,336/29,342 executed pass (2 ln
  1-ulp cases lnx116/lnx732 — decNumber documents "may be up to 1 ulp in error in rare cases"; 4 power
  cases under ceiling rounding near 1, powx4302/4303/4342/4343, result rounded as half-even); mpdec
  29,324/29,332 (same 4 power cases + 4 tests encoding decNumber's math-operand limit). Intel ddBase/dqBase
  (string conversion) 42/46 failures: lenient parser ("." -> 0, "111e123-" -> 1.11E+125, "qNaN" accepted,
  "7e99999a" -> Infinity), and a real rounding bug: bid64_from_string("1.1111111111123450") under
  ceiling/floor gives ...346 (dropped digit is 0; no flag). Arithmetic dd/dq files: Intel 0 failures.
- Wrapper bug found by dectest and fixed: quantize parsed its quantum in the context, so the quantum's
  own Subnormal leaked into the result's flags (decnumber and mpdec backends).
- Intel remainder = IEEE fmod (always exact): no GDA Division_impossible (7 tests skipped as spec difference).
- Sanitizers (host, ASan+UBSan, RelWithDebInfo, deterministic suite + 200 random args per function): no
  ASan errors, no leaks. UBSan: decNumber 3.68 six sites (decNumber.c:598 signed overflow/shift parsing
  huge exponents; :2202 and :5469 left shift of int; :4623 load past object in decDivideOp, via exp and
  sqrt); Intel bid128_to_int32.c:304/623 shift by 64 (and bid64_pow INT_MIN negation, hidden by -fwrapv);
  e200, mpdec, MAPM, double: none.
- Threads: own context per thread, 6 threads x 20 runs: e200, double, decnumber, intel64/128, mpdec all
  identical to single-threaded; MAPM aborts with heap corruption ("realloc(): invalid next size").
  TSan could not start on this kernel (unexpected memory mapping; setarch -R ran it but output lacked
  TSan reports -> treat as not measured).
- TVM low rates (N=360): naive ((1+i)^N-1)/i loses all digits at i=1e-12 on 12-digit e200 (0) and at
  1e-16 on 16-digit formats; expm1(N log1p i)/i keeps full precision everywhere. Variance of 1e12+k:
  12-digit e200 cannot even hold the 13-digit inputs (0 digits all methods); naive one-pass fails on all
  16-digit formats; two-pass and Welford exact (Welford 1 digit at 1e15+k for 16-digit).
- HP Calc (Connectivity Pack, DOSBox, 2026-11-29, tools/hpcalc_decimal_check.py) is 16-digit DECIMAL,
  not binary double: sin/cos/tan/atan/acos/asin from 9 deg -> 9.00000000003e0 (decimal16 9.000000000029361;
  double 8.9999999998326); 0.1+0.2-0.3 -> 0 (double 5.6e-17); 1/3*3-1 -> -1e-16 (double 0);
  sqrt(2)^2-2 -> 0 (double 4.4e-16); 1.000000000000003*1.5-1.5 -> 4e-15 (half-even; half-up 5e-15);
  1/3 - 0.3333333333333333 -> 3e-16 (entry keeps 16 characters incl. the leading 0). Mike Sebastian's
  forensics table lists HP 200LX Solver 9.000000000029361 and HP 12-digit models (42S, 32SII, 48, 28S,
  71B) 8.99999864267 = e200's result exactly. architecture.md "HP Calc compared" (binary doubles) is wrong.
- ESP32-S3 (CoreS3-SE on the PPK2 bench, UART0 through the XIAO bridge in raw mode, 2026-11-29): all six
  libraries build and run. Intel needs: -std=gnu17, -include stdlib.h (GCC 15 rejects the implicit abs),
  DPML with ia32/linux/gcc and MINIMAL_SILENT_MODE_EXCEPTION_HANDLER (else signal.h clashes with
  picolibc), -fwrapv. The XIAO bridge puts wake bytes before each frame unless "raw 1".
- Board memory: stack <= 8.6 KB for every backend; MAPM keeps 168 KB internal heap after use (peak 175
  KB); others return to the same free heap. Intel adds 34 KB .data (non-const tables).
- Wrapper cost found on the board: degree functions parsed the whole 1050-digit pi string each call
  (Intel sind 2.9 ms against native sin 23 us); now only the digits needed are parsed.
