/* The line protocol (src/dm_proto.c) on stdin and stdout, for the test
 * drivers on the host. */
#include <stdio.h>

#include "dm_proto.h"

static void out(const char *s)
{
    fputs(s, stdout);
    fputc('\n', stdout);
}

int main(void)
{
    static char line[8192];
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    while (fgets(line, sizeof line, stdin)) dm_proto_line(line, out);
    dm_proto_reset();
    return 0;
}
