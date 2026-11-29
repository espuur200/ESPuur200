/* The line protocol of the test drivers (tests/run_tests.py and the others),
 * shared by the host's dm_run and the ESP32-S3 firmware.
 *
 *   B NAME PREC ROUND        open a context: "OK" or "UNSUPPORTED"
 *   R EMAX EMIN CLAMP        set the exponent range: "OK" or "UNSUPPORTED"
 *   P PREC                   working precision for what follows: "OK" or "UNSUPPORTED"
 *   S SLOT TEXT              parse into a slot
 *   O OP DST A [B]           operation (names as dm_op_name)
 *   Q DST A PLACES ROUND     quantize
 *   C A B                    compare: "-1", "0", "1" or "2"
 *   G SLOT                   read a slot
 *   K OP                     native, wrapper or unsupported
 *   Z SLOT                   bytes for the number in a slot
 *   L                        list backends: "NAME|VERSION|LICENCE|MAXPREC|FIXED" lines, then "."
 *
 * S, O, Q and G answer "FLAGS VALUE" with FLAGS in hex (DM_F_*) and VALUE
 * the slot's every digit in to-sci-string form. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"
#include "dm_proto.h"

static dm_ctx ctx;
static int open_ok;
static char text[DM_TEXT_MAX + 32];

static void put(void (*out)(const char *), unsigned f, int slot)
{
    char t[DM_TEXT_MAX];
    dm_format(&ctx, slot, t, sizeof t);
    snprintf(text, sizeof text, "%x %s", f, t);
    out(text);
}

static void say(void (*out)(const char *), const char *fmt, long v)
{
    snprintf(text, sizeof text, fmt, v);
    out(text);
}

void dm_proto_line(char *line, void (*out)(const char *))
{
    line[strcspn(line, "\r\n")] = 0;
    char *tok[8], *save = NULL;
    int n = 0;
    while (n < 8 && (tok[n] = strtok_r(n ? NULL : line, " ", &save)) != NULL) n++;
    if (n == 0) return;
    char cmd = tok[0][0];
    if (cmd == 'L') {
        for (int i = 0; dm_backends[i]; i++) {
            const dm_backend *b = dm_backends[i];
            int k = snprintf(text, sizeof text, "%s|%s|%s|%d|", b->name, b->version, b->licence, b->max_prec);
            if (b->fixed_prec)
                for (const int *q = b->fixed_prec; *q && k < (int)sizeof text - 8; q++)
                    k += snprintf(text + k, sizeof text - (size_t)k, "%s%d", q == b->fixed_prec ? "" : ",", *q);
            out(text);
        }
        out(".");
    } else if (cmd == 'B' && n == 4) {
        if (open_ok) dm_close(&ctx);
        int r = dm_round_from_name(tok[3]);
        open_ok = r >= 0 && dm_open(&ctx, dm_find(tok[1]), atoi(tok[2]), (dm_round)r) == 0;
        out(open_ok ? "OK" : "UNSUPPORTED");
    } else if (!open_ok) {
        out("NOCTX");
    } else if (cmd == 'R' && n == 4) {
        int ok = ctx.b->set_range && ctx.b->set_range(&ctx, atol(tok[1]), atol(tok[2]), atoi(tok[3])) == 0;
        out(ok ? "OK" : "UNSUPPORTED");
    } else if (cmd == 'P' && n == 2) {
        int ok = ctx.b->set_work_prec && atoi(tok[1]) >= 1 && atoi(tok[1]) <= ctx.b->max_prec;
        if (ok) ctx.b->set_work_prec(&ctx, atoi(tok[1]));
        out(ok ? "OK" : "UNSUPPORTED");
    } else if (cmd == 'S' && n >= 2) {
        int slot = atoi(tok[1]);
        put(out, dm_parse(&ctx, slot, n >= 3 ? tok[2] : ""), slot);
    } else if (cmd == 'O' && n >= 4) {
        int op = dm_op_from_name(tok[1]);
        if (op < 0) {
            out("BADOP");
            return;
        }
        int dst = atoi(tok[2]), a = atoi(tok[3]), b = n >= 5 ? atoi(tok[4]) : a;
        put(out, dm_op2(&ctx, (dm_op)op, dst, a, b), dst);
    } else if (cmd == 'Q' && n == 5) {
        int r = dm_round_from_name(tok[4]);
        int dst = atoi(tok[1]);
        put(out, r < 0 ? DM_F_UNSUPPORTED : dm_quantize(&ctx, dst, atoi(tok[2]), atoi(tok[3]), (dm_round)r), dst);
    } else if (cmd == 'C' && n == 3) {
        say(out, "%ld", ctx.b->compare(&ctx, atoi(tok[1]), atoi(tok[2])));
    } else if (cmd == 'G' && n == 2) {
        put(out, 0, atoi(tok[1]));
    } else if (cmd == 'K' && n == 2) {
        int op = dm_op_from_name(tok[1]);
        dm_kind k = op < 0 ? DM_UNSUPPORTED : dm_kind_of(&ctx, (dm_op)op);
        out(k == DM_NATIVE ? "native" : k == DM_WRAPPER ? "wrapper" : "unsupported");
    } else if (cmd == 'Z' && n == 2) {
        say(out, "%ld", (long)ctx.b->num_size(&ctx, atoi(tok[1])));
    } else {
        out("BADCMD");
    }
}

void dm_proto_reset(void)
{
    if (open_ok) dm_close(&ctx);
    open_ok = 0;
}
