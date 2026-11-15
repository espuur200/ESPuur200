/* The terminal app over the simulator's real SSH (libssh2), against a
 * private sshd that tests/ssh_live.sh starts on the local machine.
 *
 *   test_ssh_live PORT USER KEY LOCKED_KEY KNOWN_HOSTS
 *
 * KEY has no passphrase; LOCKED_KEY has "open sesame". */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "e200/term_app.h"
#include "e200/utf8.h"
#include "sim.h"

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static bool wait_mode(e200_term_app *ta, e200_term_app_mode mode)
{
    for (int i = 0; i < 1000; i++) {
        e200_term_app_tick(ta);
        if (ta->mode == mode) return true;
        sleep_ms(10);
    }
    fprintf(stderr, "mode is %d, wanted %d (%s)\n", (int)ta->mode, (int)mode, ta->msg);
    return false;
}

static bool screen_has(e200_term_app *ta, const char *text)
{
    for (int i = 0; i < 1000; i++) {
        e200_term_app_tick(ta);
        char all[16384];
        size_t n = 0;
        for (int y = 0; y < e200_term_rows(ta->term); y++) {
            for (int x = 0; x < e200_term_cols(ta->term); x++) {
                const e200_term_cell *c = e200_term_cell_at(ta->term, x, y);
                if (c->flags & E200_TERM_WIDE_TAIL) continue;
                if (n + 4 < sizeof all) n += (size_t)e200_utf8_encode(c->cp, all + n);
            }
            if (n + 1 < sizeof all) all[n++] = '\n';
        }
        all[n] = '\0';
        if (strstr(all, text)) return true;
        sleep_ms(10);
    }
    fprintf(stderr, "not on screen: %s\n", text);
    return false;
}

static void key(e200_term_app *ta, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    e200_term_app_handle_key(ta, &ev);
}

static void type(e200_term_app *ta, const char *s)
{
    const char *p = s, *end = s + strlen(s);
    while (p < end) key(ta, E200_KEY_CHAR, e200_utf8_next(&p, end), 0);
}

int main(int argc, char **argv)
{
    if (argc != 6) {
        fprintf(stderr, "usage: %s PORT USER KEY LOCKED_KEY KNOWN_HOSTS\n", argv[0]);
        return 2;
    }
    char target[256];
    snprintf(target, sizeof target, "%s@127.0.0.1:%s", argv[2], argv[1]);
    const char *known = argv[5];
    e200_display_profile profile;
    e200_profile_parse("640x200", &profile);

    /* First visit: trust the host, log in with the key, run commands. */
    e200_term_app ta;
    e200_term_app_init(&ta, &profile, sim_ssh(), target, argv[3], known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    CHECK(screen_has(&ta, "ssh-ed25519"));
    key(&ta, E200_KEY_CHAR, 'y', 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    /* Quoting keeps the command's own echo from matching. cat holds the
     * prompt back, which would set a title of its own. */
    type(&ta, "stty size; echo he''llo; printf '\\033]0;live-title\\007\\346\\227\\245\\n'; cat");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(screen_has(&ta, "hello"));
    CHECK(screen_has(&ta, "日"));
    CHECK(strcmp(e200_term_title(ta.term), "live-title") == 0);
    char size[32];
    snprintf(size, sizeof size, "%d %d", e200_term_rows(ta.term), e200_term_cols(ta.term));
    CHECK(screen_has(&ta, size));
    key(&ta, E200_KEY_CHAR, 'c', E200_MOD_CTRL);

    /* A smaller font: the remote side learns the new width. */
    key(&ta, E200_KEY_F3, 0, E200_MOD_CTRL);
    sleep_ms(300);
    type(&ta, "clear; echo W=$(stty size)");
    key(&ta, E200_KEY_ENTER, 0, 0);
    snprintf(size, sizeof size, "W=%d %d", e200_term_rows(ta.term), e200_term_cols(ta.term));
    CHECK(screen_has(&ta, size));

    type(&ta, "exit");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Closed") == 0);
    e200_term_app_close(&ta);

    /* Second visit with the locked key: no host question, a passphrase one. */
    e200_term_app_init(&ta, &profile, sim_ssh(), target, argv[4], known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "wrong");
    key(&ta, E200_KEY_ENTER, 0, 0);
    sleep_ms(200);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "open sesame");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    type(&ta, "echo pass''phrase-ok");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(screen_has(&ta, "passphrase-ok"));
    key(&ta, E200_KEY_F8, 0, E200_MOD_CTRL);
    CHECK_EQ(ta.mode, E200_TERM_APP_ENDED);
    e200_term_app_close(&ta);

    /* No key the server takes and no password method: login fails. */
    e200_term_app_init(&ta, &profile, sim_ssh(), target, NULL, known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Login failed") == 0);
    e200_term_app_close(&ta);

    sleep_ms(100);
    return check_report("test_ssh_live");
}
