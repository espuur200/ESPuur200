/* The test drivers' line protocol (see dm_proto.c). */
#ifndef DM_PROTO_H
#define DM_PROTO_H

/* Handle one command line (modified in place); `out` gets each answer line. */
void dm_proto_line(char *line, void (*out)(const char *));
/* Close the open context, if any. */
void dm_proto_reset(void);

#endif
