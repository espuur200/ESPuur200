#!/usr/bin/env python3
"""Which arithmetic HP Calc (HP 200LX Connectivity Pack, DOSBox) uses: cases where
16-digit decimal, binary double and the rounding of ties give different answers,
through tools/hpcalc_compare.py (its Calc column is e200 and not the point here).

    python3 research/decmath/tools/hpcalc_decimal_check.py SHOTS_DIR
"""
import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
sys.argv = ["hpcalc_compare.py", "--shots", sys.argv[1]]
import hpcalc_compare as H
H.CASES.clear()
H.case("forensic9", 'Ctrl+m F10 "9" F3 F4 F5 F8 F7 F6 F10 F10 F10')
H.case("tenths-minus", 'Ctrl+a "0.1" Enter "0.2" "+" "0.3" "-"')
H.case("third-minus", 'Ctrl+a "1" Enter "3" "/" "3" "*" "1" "-"')
H.case("sqrt2-sq-minus", 'Ctrl+a "2" z Enter "*" "2" "-"')
H.case("tie-even", 'Ctrl+a "1.000000000000003" Enter "1.5" "*" "1.5" "-"')
H.case("tie-odd", 'Ctrl+a "1.000000000000001" Enter "1.5" "*" "1.5" "-"')
H.case("digits17", 'Ctrl+a "1.000000000000000" Enter "3" "/" "0.3333333333333333" "-"')
sys.exit(H.main())
