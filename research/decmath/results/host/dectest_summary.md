# dectest results (host)

| Backend | Total | Executed | Passed | Failed | Skipped |
|---|---:|---:|---:|---:|---:|
| decnumber | 31798 | 29342 | 29336 | 6 | 2456 |
| mpdec | 31798 | 29332 | 29324 | 8 | 2466 |
| intel64 | 5552 | 4820 | 4778 | 42 | 732 |
| intel128 | 5464 | 4854 | 4808 | 46 | 610 |

## Per file

| File | Backend | Total | Executed | Passed | Failed | Skipped | Skip reasons |
|---|---|---:|---:|---:|---:|---:|---|
| add | decnumber | 2100 | 2094 | 2094 | 0 | 6 | operation not mapped: 4; hex encoding or undefined result: 2 |
| add | mpdec | 2100 | 2094 | 2094 | 0 | 6 | operation not mapped: 4; hex encoding or undefined result: 2 |
| subtract | decnumber | 681 | 679 | 679 | 0 | 2 | hex encoding or undefined result: 2 |
| subtract | mpdec | 681 | 679 | 679 | 0 | 2 | hex encoding or undefined result: 2 |
| multiply | decnumber | 521 | 504 | 504 | 0 | 17 | precision above the backend's: 15; hex encoding or undefined result: 2 |
| multiply | mpdec | 521 | 504 | 504 | 0 | 17 | precision above the backend's: 15; hex encoding or undefined result: 2 |
| divide | decnumber | 631 | 629 | 629 | 0 | 2 | hex encoding or undefined result: 2 |
| divide | mpdec | 631 | 629 | 629 | 0 | 2 | hex encoding or undefined result: 2 |
| squareroot | decnumber | 3586 | 3585 | 3585 | 0 | 1 | hex encoding or undefined result: 1 |
| squareroot | mpdec | 3586 | 3585 | 3585 | 0 | 1 | hex encoding or undefined result: 1 |
| quantize | decnumber | 775 | 591 | 591 | 0 | 184 | special operand for quantize (wrapper takes places only): 69; special quantum: 40; quantum exponent beyond the wrapper's int: 52; quantum outside the context's range (the wrapper rebuilds it in the context): 21; hex encoding or undefined result: 2 |
| quantize | mpdec | 775 | 591 | 591 | 0 | 184 | special operand for quantize (wrapper takes places only): 69; special quantum: 40; quantum exponent beyond the wrapper's int: 52; quantum outside the context's range (the wrapper rebuilds it in the context): 21; hex encoding or undefined result: 2 |
| compare | decnumber | 639 | 578 | 578 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| compare | mpdec | 639 | 578 | 578 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| exp | decnumber | 440 | 437 | 437 | 0 | 3 | precision above the backend's: 2; hex encoding or undefined result: 1 |
| exp | mpdec | 440 | 435 | 435 | 0 | 5 | implementation-limit test (decNumber's DEC_MAX_MATH); libmpdec's limits are wider: 4; hex encoding or undefined result: 1 |
| ln | decnumber | 414 | 411 | 409 | 2 | 3 | precision above the backend's: 2; hex encoding or undefined result: 1 |
| ln | mpdec | 414 | 409 | 409 | 0 | 5 | implementation-limit test (decNumber's DEC_MAX_MATH); libmpdec's limits are wider: 4; hex encoding or undefined result: 1 |
| log10 | decnumber | 389 | 386 | 386 | 0 | 3 | precision above the backend's: 2; hex encoding or undefined result: 1 |
| log10 | mpdec | 389 | 384 | 384 | 0 | 5 | implementation-limit test (decNumber's DEC_MAX_MATH); libmpdec's limits are wider: 4; hex encoding or undefined result: 1 |
| power | decnumber | 1207 | 1203 | 1199 | 4 | 4 | hex encoding or undefined result: 2; precision above the backend's: 2 |
| power | mpdec | 1207 | 1199 | 1191 | 8 | 8 | hex encoding or undefined result: 2; implementation-limit test (decNumber's DEC_MAX_MATH); libmpdec's limits are wider: 6 |
| remainder | decnumber | 517 | 515 | 515 | 0 | 2 | hex encoding or undefined result: 2 |
| remainder | mpdec | 517 | 515 | 515 | 0 | 2 | hex encoding or undefined result: 2 |
| base | decnumber | 1168 | 971 | 971 | 0 | 197 | operation not mapped: 190; operand with spaces or empty (not expressible in the line protocol): 7 |
| base | mpdec | 1168 | 971 | 971 | 0 | 197 | operation not mapped: 190; operand with spaces or empty (not expressible in the line protocol): 7 |
| rounding | decnumber | 1030 | 860 | 860 | 0 | 170 | rounding 05up: 170 |
| rounding | mpdec | 1030 | 860 | 860 | 0 | 170 | rounding 05up: 170 |
| clamp | decnumber | 132 | 0 | 0 | 0 | 132 | operation not mapped: 132 |
| clamp | mpdec | 132 | 0 | 0 | 0 | 132 | operation not mapped: 132 |
| randoms | decnumber | 4000 | 3500 | 3500 | 0 | 500 | operation not mapped: 500 |
| randoms | mpdec | 4000 | 3500 | 3500 | 0 | 500 | operation not mapped: 500 |
| randombound32 | decnumber | 2400 | 2100 | 2100 | 0 | 300 | operation not mapped: 300 |
| randombound32 | mpdec | 2400 | 2100 | 2100 | 0 | 300 | operation not mapped: 300 |
| inexact | decnumber | 152 | 139 | 139 | 0 | 13 | operation not mapped: 13 |
| inexact | mpdec | 152 | 139 | 139 | 0 | 13 | operation not mapped: 13 |
| ddAdd | decnumber | 1091 | 1031 | 1031 | 0 | 60 | operation not mapped: 2; rounding 05up: 56; hex encoding or undefined result: 2 |
| ddAdd | mpdec | 1091 | 1031 | 1031 | 0 | 60 | operation not mapped: 2; rounding 05up: 56; hex encoding or undefined result: 2 |
| ddAdd | intel64 | 1091 | 947 | 947 | 0 | 144 | rounding mode absent in BID: 60; NaN payload: 24; operation not mapped: 2; rounding 05up: 56; hex encoding or undefined result: 2 |
| ddSubtract | decnumber | 516 | 514 | 514 | 0 | 2 | hex encoding or undefined result: 2 |
| ddSubtract | mpdec | 516 | 514 | 514 | 0 | 2 | hex encoding or undefined result: 2 |
| ddSubtract | intel64 | 516 | 494 | 494 | 0 | 22 | NaN payload: 20; hex encoding or undefined result: 2 |
| ddMultiply | decnumber | 446 | 444 | 444 | 0 | 2 | hex encoding or undefined result: 2 |
| ddMultiply | mpdec | 446 | 444 | 444 | 0 | 2 | hex encoding or undefined result: 2 |
| ddMultiply | intel64 | 446 | 410 | 410 | 0 | 36 | NaN payload: 34; hex encoding or undefined result: 2 |
| ddDivide | decnumber | 717 | 711 | 711 | 0 | 6 | rounding 05up: 4; hex encoding or undefined result: 2 |
| ddDivide | mpdec | 717 | 711 | 711 | 0 | 6 | rounding 05up: 4; hex encoding or undefined result: 2 |
| ddDivide | intel64 | 717 | 670 | 670 | 0 | 47 | NaN payload: 32; rounding mode absent in BID: 9; rounding 05up: 4; hex encoding or undefined result: 2 |
| ddQuantize | decnumber | 683 | 525 | 525 | 0 | 158 | special operand for quantize (wrapper takes places only): 73; special quantum: 29; rounding 05up: 54; hex encoding or undefined result: 2 |
| ddQuantize | mpdec | 683 | 525 | 525 | 0 | 158 | special operand for quantize (wrapper takes places only): 73; special quantum: 29; rounding 05up: 54; hex encoding or undefined result: 2 |
| ddQuantize | intel64 | 683 | 504 | 504 | 0 | 179 | special operand for quantize (wrapper takes places only): 73; special quantum: 25; NaN payload: 4; rounding mode absent in BID: 21; rounding 05up: 54; hex encoding or undefined result: 2 |
| ddCompare | decnumber | 649 | 588 | 588 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| ddCompare | mpdec | 649 | 588 | 588 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| ddCompare | intel64 | 649 | 588 | 588 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| ddRemainder | decnumber | 505 | 503 | 503 | 0 | 2 | hex encoding or undefined result: 2 |
| ddRemainder | mpdec | 505 | 503 | 503 | 0 | 2 | hex encoding or undefined result: 2 |
| ddRemainder | intel64 | 505 | 486 | 486 | 0 | 19 | spec difference: IEEE fmod is exact, no Division impossible: 7; NaN payload: 10; hex encoding or undefined result: 2 |
| ddBase | decnumber | 945 | 764 | 764 | 0 | 181 | operation not mapped: 174; operand with spaces or empty (not expressible in the line protocol): 7 |
| ddBase | mpdec | 945 | 764 | 764 | 0 | 181 | operation not mapped: 174; operand with spaces or empty (not expressible in the line protocol): 7 |
| ddBase | intel64 | 945 | 721 | 679 | 42 | 224 | operation not mapped: 174; rounding mode absent in BID: 22; operand with spaces or empty (not expressible in the line protocol): 7; NaN payload: 21 |
| dqAdd | decnumber | 1012 | 1008 | 1008 | 0 | 4 | operation not mapped: 2; hex encoding or undefined result: 2 |
| dqAdd | mpdec | 1012 | 1008 | 1008 | 0 | 4 | operation not mapped: 2; hex encoding or undefined result: 2 |
| dqAdd | intel128 | 1012 | 950 | 950 | 0 | 62 | rounding mode absent in BID: 34; NaN payload: 24; operation not mapped: 2; hex encoding or undefined result: 2 |
| dqSubtract | decnumber | 520 | 518 | 518 | 0 | 2 | hex encoding or undefined result: 2 |
| dqSubtract | mpdec | 520 | 518 | 518 | 0 | 2 | hex encoding or undefined result: 2 |
| dqSubtract | intel128 | 520 | 498 | 498 | 0 | 22 | NaN payload: 20; hex encoding or undefined result: 2 |
| dqMultiply | decnumber | 473 | 471 | 471 | 0 | 2 | hex encoding or undefined result: 2 |
| dqMultiply | mpdec | 473 | 471 | 471 | 0 | 2 | hex encoding or undefined result: 2 |
| dqMultiply | intel128 | 473 | 437 | 437 | 0 | 36 | NaN payload: 34; hex encoding or undefined result: 2 |
| dqDivide | decnumber | 688 | 686 | 686 | 0 | 2 | hex encoding or undefined result: 2 |
| dqDivide | mpdec | 688 | 686 | 686 | 0 | 2 | hex encoding or undefined result: 2 |
| dqDivide | intel128 | 688 | 653 | 653 | 0 | 35 | NaN payload: 32; rounding mode absent in BID: 1; hex encoding or undefined result: 2 |
| dqQuantize | decnumber | 686 | 528 | 528 | 0 | 158 | special operand for quantize (wrapper takes places only): 73; special quantum: 29; rounding 05up: 54; hex encoding or undefined result: 2 |
| dqQuantize | mpdec | 686 | 528 | 528 | 0 | 158 | special operand for quantize (wrapper takes places only): 73; special quantum: 29; rounding 05up: 54; hex encoding or undefined result: 2 |
| dqQuantize | intel128 | 686 | 507 | 507 | 0 | 179 | special operand for quantize (wrapper takes places only): 73; special quantum: 25; NaN payload: 4; rounding mode absent in BID: 21; rounding 05up: 54; hex encoding or undefined result: 2 |
| dqCompare | decnumber | 659 | 598 | 598 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| dqCompare | mpdec | 659 | 598 | 598 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| dqCompare | intel128 | 659 | 598 | 598 | 0 | 61 | compare's NaN result (sign, payload) not exposed by the wrapper: 59; hex encoding or undefined result: 2 |
| dqRemainder | decnumber | 500 | 498 | 498 | 0 | 2 | hex encoding or undefined result: 2 |
| dqRemainder | mpdec | 500 | 498 | 498 | 0 | 2 | hex encoding or undefined result: 2 |
| dqRemainder | intel128 | 500 | 481 | 481 | 0 | 19 | spec difference: IEEE fmod is exact, no Division impossible: 7; NaN payload: 10; hex encoding or undefined result: 2 |
| dqBase | decnumber | 926 | 773 | 773 | 0 | 153 | operation not mapped: 146; operand with spaces or empty (not expressible in the line protocol): 7 |
| dqBase | mpdec | 926 | 773 | 773 | 0 | 153 | operation not mapped: 146; operand with spaces or empty (not expressible in the line protocol): 7 |
| dqBase | intel128 | 926 | 730 | 684 | 46 | 196 | operation not mapped: 146; rounding mode absent in BID: 22; operand with spaces or empty (not expressible in the line protocol): 7; NaN payload: 21 |

## First failures

- ln decnumber: `lnx116 ln 0.99999991000000405 -> -8.9999999999999878E-8 inexact rounded | got -8.9999999999999879E-8 flags 0x3`
- ln decnumber: `lnx732 ln 9.99999999999266E+999 -> 2302.58509299404 inexact rounded | got 2302.58509299405 flags 0x3`
- power decnumber: `powx4302 power 1.000001 1e-101 -> 1.000001 inexact rounded | got 1.000000 flags 0x3`
- power decnumber: `powx4303 power 1.000001 1e-95 -> 1.000001 inexact rounded | got 1.000000 flags 0x3`
- power decnumber: `powx4342 power 0.9999999 1e-101 -> 0.9999999 inexact rounded | got 1.000000 flags 0x3`
- power decnumber: `powx4343 power 0.9999999 1e-95 -> 0.9999999 inexact rounded | got 1.000000 flags 0x3`
- power mpdec: `powx4008 power 1 1.1E+1000000 -> NaN invalid_operation | got 1 flags 0x0`
- power mpdec: `powx4010 power 1.1E+1000000 1.1 -> NaN invalid_operation | got Infinity flags 0x7`
- power mpdec: `powx4012 power 1 1.1E-1999998 -> NaN invalid_operation | got 1.00000000 flags 0x3`
- power mpdec: `powx4014 power 1.1E-1999998 1.1 -> NaN invalid_operation | got 0E-1000006 flags 0x9b`
- power mpdec: `powx4302 power 1.000001 1e-101 -> 1.000001 inexact rounded | got 1.000000 flags 0x3`
- power mpdec: `powx4303 power 1.000001 1e-95 -> 1.000001 inexact rounded | got 1.000000 flags 0x3`
- power mpdec: `powx4342 power 0.9999999 1e-101 -> 0.9999999 inexact rounded | got 1.000000 flags 0x3`
- power mpdec: `powx4343 power 0.9999999 1e-95 -> 0.9999999 inexact rounded | got 1.000000 flags 0x3`
- ddBase intel64: `ddbsr401 tosci 1.1111111111123450 -> 1.111111111112345 rounded | got 1.111111111112346 flags 0x0`
- ddBase intel64: `ddbsr510 tosci -1.1111111111123450 -> -1.111111111112345 rounded | got -1.111111111112346 flags 0x0`
- ddBase intel64: `ddbas501 tosci . -> NaN conversion_syntax | got 0 flags 0x0`
- ddBase intel64: `ddbas505 tosci -+1 -> NaN conversion_syntax | got -NaN flags 0x40`
- ddBase intel64: `ddbas516 tosci -1- -> NaN conversion_syntax | got -NaN flags 0x40`
- ddBase intel64: `ddbas561 tosci qNaN -> NaN conversion_syntax | got NaN flags 0x0`
- ddBase intel64: `ddbas562 tosci NaNq -> NaN conversion_syntax | got NaN flags 0x0`
- ddBase intel64: `ddbas563 tosci NaNs -> NaN conversion_syntax | got NaN flags 0x0`
- dqBase intel128: `dqbas501 tosci . -> NaN conversion_syntax | got 0 flags 0x0`
- dqBase intel128: `dqbas505 tosci -+1 -> NaN conversion_syntax | got -NaN flags 0x40`
- dqBase intel128: `dqbas521 tosci 7e99999a -> NaN conversion_syntax | got Infinity flags 0x7`
- dqBase intel128: `dqbas522 tosci 7e123567890x -> NaN conversion_syntax | got Infinity flags 0x7`
- dqBase intel128: `dqbas523 tosci 7e12356789012x -> NaN conversion_syntax | got Infinity flags 0x7`
- dqBase intel128: `dqbas537 tosci 111e123- -> NaN conversion_syntax | got 1.11E+125 flags 0x0`
- dqBase intel128: `dqbas538 tosci 111e+12+ -> NaN conversion_syntax | got 1.11E+14 flags 0x0`
- dqBase intel128: `dqbas539 tosci 111e1-3- -> NaN conversion_syntax | got 1.11E+3 flags 0x0`
