/* The terminal application: an SSH session shown through the terminal
 * emulator, with the device's Japanese input.
 *
 * Before connecting it asks for user@host, a host name or an alias, and
 * lists the aliases to pick from. While a session is being set up
 * its questions (a new host key, a password) appear in the terminal, as
 * OpenSSH asks them. While the shell runs, keys go to the remote program:
 * the function keys too, so the device's own commands are on Ctrl+F3
 * (font), Ctrl+F8 (end the session) and the app host's Ctrl+F10 (the app
 * used last), and
 * no key bar is shown. Ctrl+Space or the Kana key switches Japanese input;
 * settled text is sent as if typed. On the setup screen and in the
 * session's questions F10 is OK and F9 Cancel, as in the HP 200LX's
 * dialogs. Shift+PgUp and Shift+PgDn scroll back through older lines.
 * The Quit key (the program closing) asks "End session?" while a session
 * is there: Y or F10 ends it and quits, N, Esc or F9 stays.
 *
 * Like the editor, key handling, drawing and the tick need no hardware
 * layer, so tests drive it with key events and a stand-in for SSH. */
#ifndef E200_TERM_APP_H
#define E200_TERM_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/help.h"
#include "e200/menu.h"
#include "e200/ime.h"
#include "e200/profile.h"
#include "e200/ssh.h"
#include "e200/term.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_TERM_APP_MSG_MAX 15
#define E200_TERM_APP_SCROLLBACK 500

typedef enum {
    E200_TERM_APP_SETUP,      /* typing user@host */
    E200_TERM_APP_CONNECTING, /* the session is being set up */
    E200_TERM_APP_HOST,       /* asking whether to trust a new host key */
    E200_TERM_APP_SECRET,     /* typing a password or passphrase */
    E200_TERM_APP_OPEN,       /* the shell is running */
    E200_TERM_APP_ENDED       /* the session is over; its last screen stays */
} e200_term_app_mode;

typedef enum {
    E200_TERM_APP_STAY,  /* the key was dealt with */
    E200_TERM_APP_LEAVE, /* go back to the editor */
    E200_TERM_APP_QUIT   /* the program may end: nothing is open, or the
                          * user agreed to end the session */
} e200_term_app_result;

typedef struct {
    e200_display_profile profile;
    int font_px;
    const e200_ssh_ops *ops; /* NULL when the target has no SSH */
    char key_file[E200_SSH_PATH_MAX];
    char known_hosts[E200_SSH_PATH_MAX];
    bool has_known_hosts;
    char aliases_file[E200_SSH_PATH_MAX];
    e200_ssh_aliases aliases; /* read again each time the connect screen opens */
    int sel;                  /* alias picked on the connect screen, or -1 */
    char typed[E200_SSH_SECRET_MAX]; /* what was typed for the last session */

    e200_term_app_mode mode;
    e200_term *term; /* NULL until memory for it was found */
    e200_ssh *ssh;   /* the session, while there is one */
    e200_ssh_target target;
    e200_ime ime;
    char input[E200_SSH_SECRET_MAX]; /* user@host, or the secret being typed */
    size_t input_len;
    char msg[E200_TERM_APP_MSG_MAX];
    bool ask_end; /* asking whether to end the session, before quitting */
    bool help;    /* the help pages show (Ctrl+F1, or F1 with no shell) */
    e200_help pages;
    e200_menu_state menu; /* the menu bar (Alt alone, Menu) */
} e200_term_app;

/* Set up the app. host is the user@host offered at first (may be NULL),
 * key_file a private key to try first (NULL or "" for none), known_hosts
 * the host key file (NULL to ask every time). ops is the target's SSH, or
 * NULL. Nothing is connected yet. */
void e200_term_app_init(e200_term_app *ta, const e200_display_profile *profile,
                        const e200_ssh_ops *ops, const char *host, const char *key_file,
                        const char *known_hosts);

/* Name the host alias file (see ssh.h), or NULL for none, and read it. */
void e200_term_app_set_aliases(e200_term_app *ta, const char *path);

/* Start again after the app host closed the app: the connect screen, with
 * what was typed for the last session. */
void e200_term_app_reopen(e200_term_app *ta);

/* End any session and free the terminal. */
void e200_term_app_close(e200_term_app *ta);

/* Give it a converter for Japanese input, or NULL. Not owned. */
void e200_term_app_set_japanese(e200_term_app *ta, e200_kkc *kkc);

e200_term_app_result e200_term_app_handle_key(e200_term_app *ta, const e200_key_event *ev);

/* Draw the whole screen. The terminal takes the size of the space between
 * the bars, and the remote side is told when that changes. */
void e200_term_app_render(e200_term_app *ta, e200_fb *fb);

/* Take what the session sent and follow its state. Call it regularly while
 * e200_term_app_wants_tick is true. Returns true if the screen needs to be
 * drawn again. */
bool e200_term_app_tick(e200_term_app *ta);
bool e200_term_app_wants_tick(const e200_term_app *ta);

#ifdef __cplusplus
}
#endif

#endif
