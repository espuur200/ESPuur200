/* Desktop simulator: an SDL2 implementation of the hardware layer. */
#ifndef E200_SIM_H
#define E200_SIM_H

#include <stdbool.h>

#include "e200/hal.h"
#include "e200/profile.h"

typedef struct {
    e200_display_profile profile;
    int scale;              /* window pixels per panel pixel */
    const char *root;       /* storage root directory */
    const char *settings;   /* settings file, or NULL for none */
    const char *dict;       /* conversion dictionary, or NULL for none */
    const char *learn;      /* file for remembered conversions, or NULL */
    const char *session;    /* the editor's session and recovery copy, or NULL */
    const char *known_hosts; /* SSH host keys the user trusted, or NULL */
    const char *ssh_config;  /* SSH host aliases, or NULL */
    int exit_after_ms;      /* > 0: post a quit after this long (test aid) */
    /* Keys pressed in the window's run (--keys without --screenshot), one
     * every 30 ms; a NONE key is a pause of a second. Not owned. */
    const e200_key_event *script;
    size_t script_count;
    e200_net_status net;    /* what the status row shows of the network (--net) */
} sim_config;

/* What e200_hal_net_status gives, from --net. Set before sim_init or a
 * screenshot. */
void sim_set_net(const e200_net_status *net);

/* Open the window. Returns false and prints a message on failure. */
bool sim_init(const sim_config *cfg);
void sim_shutdown(void);

/* TLS on OpenSSL (sim_tls.c). Present only when the build found OpenSSL. */
const e200_tls_ops *sim_tls(void);

/* SSH on libssh2 (sim_ssh.c). Present only when the build found libssh2. */
const e200_ssh_ops *sim_ssh(void);

#endif
