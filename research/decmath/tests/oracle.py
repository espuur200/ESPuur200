"""Reference values for the decimal engine study.

Oracle A (exact): rational results as Fraction, from the decimal strings.
Oracle B (correctly rounded): `round_fraction` rounds a Fraction to p
digits in any mode with integer arithmetic only, so it does not depend on
libmpdec (which Python's decimal module is).
Oracle C (high precision): mpmath at a precision that grows with the
argument's exponent, checked for convergence on request; an mpmath value
within 10^-(p+35) (relative) of a short decimal is snapped to it, so exact
results (sqrt 4, sin 30 degrees, 2^10) are recognised as exact.

No reference ever passes through binary double: inputs are parsed from
their decimal strings into Fraction or mpmath at the working precision.
"""
from fractions import Fraction
import math
import re

import mpmath as mp
import sys

sys.set_int_max_str_digits(0)

ROUNDINGS = ("half_even", "half_up", "half_down", "down", "ceiling", "floor", "up")

EXACT_OPS = {"add", "sub", "mul", "div", "neg", "abs", "inv", "sq", "copy",
             "floor", "ceil", "trunc", "rint", "rem"}


class Domain(Exception):
    """No real result: kind is 'domain', 'divzero' or 'undefined'."""

    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


# ---- decimal strings <-> Fraction ------------------------------------------

_NUM = re.compile(r"^([+-]?)(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$")


def parse(s):
    """A decimal string as Fraction; None for NaN, Error, infinities and
    anything that is not a number."""
    s = s.strip()
    m = _NUM.match(s)
    if not m or not (m.group(2) or m.group(3)):
        return None
    sign, ip, fp, ex = m.group(1), m.group(2), m.group(3) or "", m.group(4)
    e = int(ex) if ex else 0
    if abs(e) > 10 ** 7:
        return None
    e -= len(fp)
    v = Fraction(int((ip + fp) or "0")) * (Fraction(10) ** e)
    return -v if sign == "-" else v


def is_negative_zero(s):
    return s.strip().startswith("-") and parse(s) == 0


def adjexp(q):
    """Exponent of the first digit of a nonzero Fraction."""
    a = abs(q)
    e = int((a.numerator.bit_length() - a.denominator.bit_length()) * 0.30102999566398120)
    while Fraction(10) ** e > a:
        e -= 1
    while Fraction(10) ** (e + 1) <= a:
        e += 1
    return e


def round_fraction(q, p, mode):
    """q rounded to p significant digits: a Fraction (unbounded exponent)."""
    if q == 0:
        return Fraction(0)
    neg = q < 0
    a = -q if neg else q
    e = adjexp(a) - p + 1
    scaled = a / (Fraction(10) ** e)
    n = scaled.numerator // scaled.denominator
    rem = scaled - n
    half = Fraction(1, 2)
    up = False
    if mode == "half_even":
        up = rem > half or (rem == half and n % 2 == 1)
    elif mode == "half_up":
        up = rem >= half
    elif mode == "half_down":
        up = rem > half
    elif mode == "down":
        up = False
    elif mode == "up":
        up = rem > 0
    elif mode == "ceiling":
        up = rem > 0 and not neg
    elif mode == "floor":
        up = rem > 0 and neg
    else:
        raise ValueError(mode)
    if up:
        n += 1
    r = Fraction(n) * (Fraction(10) ** e)
    return -r if neg else r


def to_sci(q, digits=None):
    """A Fraction that is a finite decimal as a plain string."""
    if q == 0:
        return "0"
    neg = q < 0
    a = -q if neg else q
    if digits is not None:
        a = abs(round_fraction(a, digits, "half_even"))
    # find exponent so that a * 10^k is an integer
    k = 0
    while (a * (Fraction(10) ** k)).denominator != 1:
        k += 1
        if k > 2000:
            raise ValueError("not a finite decimal")
    n = int(a * (Fraction(10) ** k))
    s = str(n)
    e = -k
    while s.endswith("0") and len(s) > 1:
        s = s[:-1]
        e += 1
    adj = e + len(s) - 1
    body = s[0] + ("." + s[1:] if len(s) > 1 else "") + ("E%+d" % adj if adj else "")
    return ("-" if neg else "") + body


def ulp(q, p):
    """Unit in the last place of p digits at the magnitude of q (nonzero)."""
    return Fraction(10) ** (adjexp(q) - p + 1)


# ---- high-precision functions -----------------------------------------------

def _mpf(q):
    return mp.mpf(q.numerator) / q.denominator


def _frac(v):
    """An mpf as an exact Fraction."""
    v = mp.mpf(v)
    man, exp = v.man_exp  # man is the magnitude: mpmath keeps the sign apart
    f = Fraction(int(man) * 2 ** int(exp)) if exp >= 0 else Fraction(int(man), 2 ** int(-exp))
    return -f if v < 0 else f


def _snap(v, p):
    """v (mpf) to a Fraction, snapped to a short decimal when it is one."""
    if v == 0:
        return Fraction(0)
    f = _frac(v)
    short = round_fraction(f, p + 5, "half_even")
    if short != 0 and abs(f - short) <= abs(short) * Fraction(10) ** -(p + 35):
        return short
    return f


def _deg_exact(fn, x):
    """sin, cos, tan of x degrees when x is a multiple of 30 or 45 with a rational value."""
    if fn not in ("sind", "cosd", "tand"):
        return None
    if (x / 90).denominator == 1:
        n = int(x / 90) % 4
        s = (0, 1, 0, -1)[n]
        c = (1, 0, -1, 0)[n]
        if fn == "sind":
            return Fraction(s)
        if fn == "cosd":
            return Fraction(c)
        if c == 0:
            raise Domain("domain")
        return Fraction(0)
    return None


def exact_op(op, a, b=None):
    """Exact result of a rational operation, or Domain."""
    if op == "add":
        return a + b
    if op == "sub":
        return a - b
    if op == "mul":
        return a * b
    if op == "div":
        if b == 0:
            raise Domain("divzero" if a != 0 else "undefined")
        return a / b
    if op == "inv":
        if a == 0:
            raise Domain("divzero")
        return 1 / a
    if op == "neg":
        return -a
    if op == "abs":
        return abs(a)
    if op == "sq":
        return a * a
    if op == "copy":
        return a
    if op == "floor":
        return Fraction(math.floor(a))
    if op == "ceil":
        return Fraction(math.ceil(a))
    if op == "trunc":
        return Fraction(math.trunc(a))
    if op == "rint":
        return Fraction(round(a))  # Python rounds Fraction ties to even
    if op == "rem":
        if b == 0:
            raise Domain("undefined")
        qt = a / b
        return a - Fraction(math.trunc(qt)) * b
    raise KeyError(op)


def _pow(a, b, dps):
    if a == 0:
        if b == 0:
            raise Domain("undefined")
        if b < 0:
            raise Domain("divzero")
        return Fraction(0)
    if b.denominator == 1 and abs(b) <= 4000:
        return a ** int(b)  # exact
    if a < 0:
        if b.denominator != 1:
            raise Domain("domain")
        v = mp.power(_mpf(-a), _mpf(b))
        return -v if int(b) % 2 else v
    return mp.power(_mpf(a), _mpf(b))


def func(op, args, p, extra=0):
    """Reference of `op` on Fraction args: Fraction when exact, else an
    mpmath value as Fraction close enough for p digits."""
    a = args[0]
    b = args[1] if len(args) > 1 else None
    if op in EXACT_OPS:
        return exact_op(op, a, b)
    mag = max(0, adjexp(a)) if a != 0 else 0
    dps = 40 + 2 * p + mag + extra
    with mp.workdps(dps):
        d = _deg_exact(op, a)
        if d is not None:
            return d
        x = _mpf(a)
        if op == "sqrt":
            if a < 0:
                raise Domain("domain")
            v = mp.sqrt(x)
        elif op == "cbrt":
            v = mp.cbrt(abs(x)) * (-1 if a < 0 else 1)
        elif op == "exp":
            v = mp.exp(x)
        elif op == "expm1":
            v = mp.expm1(x)
        elif op == "exp10":
            if a.denominator == 1 and abs(a) < 5000:
                return Fraction(10) ** int(a)
            v = mp.power(10, x)
        elif op in ("ln", "log10"):
            if a == 0:
                raise Domain("divzero")
            if a < 0:
                raise Domain("domain")
            if op == "log10" and a == Fraction(10) ** adjexp(a):
                return Fraction(adjexp(a))
            if op == "ln" and a == 1:
                return Fraction(0)
            v = mp.log(x) if op == "ln" else mp.log10(x)
        elif op == "log1p":
            if a == -1:
                raise Domain("divzero")
            if a < -1:
                raise Domain("domain")
            v = mp.log1p(x)
        elif op == "pow":
            v = _pow(a, b, dps)
            if isinstance(v, Fraction):
                return v
        elif op in ("sin", "cos", "tan"):
            v = getattr(mp, op)(x)
        elif op in ("sind", "cosd", "tand"):
            v = getattr(mp, op[:-1])(x * mp.pi / 180)
        elif op in ("asin", "acos", "asind", "acosd"):
            if abs(a) > 1:
                raise Domain("domain")
            v = mp.asin(x) if op.startswith("asin") else mp.acos(x)
            if op.endswith("d"):
                v = v * 180 / mp.pi
        elif op in ("atan", "atand"):
            v = mp.atan(x)
            if op == "atand":
                v = v * 180 / mp.pi
        elif op == "atan2":
            if a == 0 and b == 0:
                return Fraction(0)
            v = mp.atan2(x, _mpf(b))
        elif op in ("sinh", "cosh", "tanh"):
            v = getattr(mp, op)(x)
        else:
            raise KeyError(op)
        return _snap(v, p)


def func_checked(op, args, p):
    """func at two precisions; raises if they disagree at p + 10 digits."""
    r1 = func(op, args, p)
    r2 = func(op, args, p, extra=40)
    if r1 != r2 and r2 != 0:
        if abs(r1 - r2) > abs(r2) * Fraction(10) ** -(p + 10):
            raise RuntimeError(f"reference for {op}{tuple(map(str, args))} did not converge")
    return r2
