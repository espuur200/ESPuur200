/* One Intel BID format as a backend; included by backend_intel.c with
 * W 64 or 128, T the type, P the precision. */
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
#define F(name) CAT(CAT(CAT(bid, W), _), name)
#define B(name) CAT(CAT(name, _), W)

typedef struct {
    T n[DM_SLOTS];
    _IDEC_round rnd;
} B(S);

#define ST(c) ((B(S) *)(c)->state)

static int B(i_open)(dm_ctx *c)
{
    if (rmap[c->round] < 0) return -1; /* no half-down or away-from-zero in BID */
    B(S) *s = calloc(1, sizeof *s);
    if (!s) return -1;
    _IDEC_flags fl = 0;
    s->rnd = (_IDEC_round)rmap[c->round];
    for (int i = 0; i < DM_SLOTS; i++) s->n[i] = F(from_string)("0", s->rnd, &fl);
    c->state = s;
    return 0;
}

static void B(i_close)(dm_ctx *c)
{
    free(c->state);
    c->state = NULL;
}

static unsigned B(i_parse)(dm_ctx *c, int slot, const char *t)
{
    _IDEC_flags fl = 0;
    char buf[DM_TEXT_MAX];
    snprintf(buf, sizeof buf, "%s", t);
    ST(c)->n[slot] = F(from_string)(buf, ST(c)->rnd, &fl);
    unsigned f = iflags(fl);
    if (F(isNaN)(ST(c)->n[slot]) && strstr(t, "NaN") == NULL && strstr(t, "nan") == NULL) f |= DM_F_INVALID;
    return f;
}

static void B(i_format)(dm_ctx *c, int slot, char *out, size_t cap)
{
    char buf[DM_TEXT_MAX];
    _IDEC_flags fl = 0;
    F(to_string)(buf, ST(c)->n[slot], &fl);
    intel_to_sci(buf, out, cap);
}

static unsigned B(i_op)(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    B(S) *s = ST(c);
    T x = s->n[a], y = s->n[b], r;
    _IDEC_round rm = s->rnd;
    _IDEC_flags fl = 0;
    switch (op) {
    case DM_ADD: r = F(add)(x, y, rm, &fl); break;
    case DM_SUB: r = F(sub)(x, y, rm, &fl); break;
    case DM_MUL: r = F(mul)(x, y, rm, &fl); break;
    case DM_DIV: r = F(div)(x, y, rm, &fl); break;
    case DM_POW: r = F(pow)(x, y, rm, &fl); break;
    case DM_ATAN2: r = F(atan2)(x, y, rm, &fl); break;
    case DM_REM: r = F(fmod)(x, y, &fl); break;
    case DM_COPY: r = x; break;
    case DM_NEG: r = F(negate)(x); break;
    case DM_ABS: r = F(abs)(x); break;
    case DM_INV: r = F(div)(F(from_string)("1", rm, &fl), x, rm, &fl); break;
    case DM_SQ: r = F(mul)(x, x, rm, &fl); break;
    case DM_SQRT: r = F(sqrt)(x, rm, &fl); break;
    case DM_CBRT: r = F(cbrt)(x, rm, &fl); break;
    case DM_EXP: r = F(exp)(x, rm, &fl); break;
    case DM_EXPM1: r = F(expm1)(x, rm, &fl); break;
    case DM_EXP10: r = F(exp10)(x, rm, &fl); break;
    case DM_LN: r = F(log)(x, rm, &fl); break;
    case DM_LOG10: r = F(log10)(x, rm, &fl); break;
    case DM_LOG1P: r = F(log1p)(x, rm, &fl); break;
    case DM_SIN: r = F(sin)(x, rm, &fl); break;
    case DM_COS: r = F(cos)(x, rm, &fl); break;
    case DM_TAN: r = F(tan)(x, rm, &fl); break;
    case DM_ASIN: r = F(asin)(x, rm, &fl); break;
    case DM_ACOS: r = F(acos)(x, rm, &fl); break;
    case DM_ATAN: r = F(atan)(x, rm, &fl); break;
    case DM_SINH: r = F(sinh)(x, rm, &fl); break;
    case DM_COSH: r = F(cosh)(x, rm, &fl); break;
    case DM_TANH: r = F(tanh)(x, rm, &fl); break;
    case DM_FLOOR: r = F(round_integral_negative)(x, &fl); break;
    case DM_CEIL: r = F(round_integral_positive)(x, &fl); break;
    case DM_TRUNC: r = F(round_integral_zero)(x, &fl); break;
    case DM_RINT: r = F(round_integral_nearest_even)(x, &fl); break;
#if W == 64
    /* Degrees through decimal128 (Policy C: guard digits), rounded once. */
    case DM_SIND: case DM_COSD: case DM_TAND: case DM_ASIND: case DM_ACOSD: case DM_ATAND:
        return intel64_via128(c, op, dst, a);
#endif
    default: return dm_generic_op(c, op, dst, a, b);
    }
    s->n[dst] = r;
    unsigned f = iflags(fl);
    if ((f & DM_F_INVALID) && F(isNaN)(r) && !F(isNaN)(x) && op >= DM_SQRT) f |= DM_F_DOMAIN;
    if (op == DM_POW && (f & DM_F_INVALID) && F(isNaN)(r)) f |= DM_F_DOMAIN;
    return f;
}

static unsigned B(i_quantize)(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    if (rmap[r] < 0) return DM_F_UNSUPPORTED;
    char t[32];
    _IDEC_flags fl = 0;
    snprintf(t, sizeof t, "1E%d", -places);
    T q = F(from_string)(t, BID_ROUNDING_TO_NEAREST, &fl);
    ST(c)->n[dst] = F(quantize)(ST(c)->n[a], q, (_IDEC_round)rmap[r], &fl);
    return iflags(fl);
}

static int B(i_compare)(dm_ctx *c, int a, int b)
{
    _IDEC_flags fl = 0;
    T x = ST(c)->n[a], y = ST(c)->n[b];
    if (F(quiet_unordered)(x, y, &fl)) return 2;
    if (F(quiet_less)(x, y, &fl)) return -1;
    if (F(quiet_greater)(x, y, &fl)) return 1;
    return 0;
}

static dm_kind B(i_kind)(dm_op op)
{
    switch (op) {
    case DM_SIND: case DM_COSD: case DM_TAND: case DM_ASIND: case DM_ACOSD: case DM_ATAND:
        return DM_WRAPPER;
    default: return DM_NATIVE;
    }
}

static size_t B(i_size)(dm_ctx *c, int slot)
{
    (void)c, (void)slot;
    return sizeof(T);
}

static long B(i_adjexp)(dm_ctx *c, int slot)
{
    _IDEC_flags fl = 0;
    T x = ST(c)->n[slot];
    if (F(isZero)(x) || !F(isFinite)(x)) return 0;
    return F(ilogb)(x, &fl);
}

static int B(i_sign)(dm_ctx *c, int slot)
{
    T x = ST(c)->n[slot];
    if (F(isNaN)(x)) return 2;
    if (F(isZero)(x)) return 0;
    return F(isSigned)(x) ? -1 : 1;
}

static int B(i_special)(dm_ctx *c, int slot) { return !F(isFinite)(ST(c)->n[slot]); }

static const int B(fixed)[] = {P, 0};

const dm_backend B(dm_backend_intel) = {
    .name = "intel" NAME,
    .version = "Intel RDFP Math Library 2.0 Update 2",
    .licence = "BSD-3-Clause",
    .fixed_prec = B(fixed),
    .max_prec = P,
    .open = B(i_open),
    .close = B(i_close),
    .set_range = NULL,
    .parse = B(i_parse),
    .format = B(i_format),
    .op = B(i_op),
    .quantize = B(i_quantize),
    .compare = B(i_compare),
    .kind = B(i_kind),
    .num_size = B(i_size),
    .set_work_prec = NULL,
    .adjexp = B(i_adjexp),
    .sign = B(i_sign),
    .is_special = B(i_special),
};

#undef ST
#undef F
#undef B
