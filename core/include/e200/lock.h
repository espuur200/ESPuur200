/* The lock: with a password in the settings (E200_PASSWORD), the device asks
 * for it at every start (deep standby and the power key end in a start)
 * and after E200_LOCK_AFTER minutes without a key, and Ctrl+Alt+Enter locks
 * it at once, after the 200LX's ON+Enter (Ctrl+Alt stands in for ON, as for
 * the brightness).
 *
 * The password is kept in the settings file as it is, so the lock only
 * keeps casual hands off: anyone who can read the card's or the flash's
 * files, or copy settings over the console, gets past it. While locked,
 * keys go to the lock and the screen shows only the owner's card, the time
 * and the password typed as stars; the apps keep running beneath (a
 * recording, sending). After three wrong passwords each try waits, from 5
 * seconds doubling to 5 minutes.
 *
 * The run loop owns it: every key goes through e200_lock_key first, and
 * while e200_lock_locked the screen is e200_lock_render's. */
#ifndef E200_LOCK_H
#define E200_LOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/profile.h"
#include "e200/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    e200_display_profile profile;
    int font_px;
    int64_t (*clock)(void); /* the time shown, or NULL for none */
    char password[E200_PASSWORD_MAX]; /* empty: no lock */
    uint64_t after_ms;      /* without a key this long, lock; 0 only at start */
    uint64_t last_key_ms;
    bool locked;
    char typed[E200_PASSWORD_MAX];
    int typed_len;
    int fails;              /* wrong passwords since the last right one */
    uint64_t wait_until_ms; /* no tries before this */
    int shown_wait_s;       /* the wait last drawn, for the countdown */
    const char *msg;
    char owner[E200_OWNER_LINES][E200_OWNER_MAX];
} e200_lock;

/* Set up from the settings: locked at once when there is a password.
 * `now_ms` is e200_hal_millis()'s; clock gives the time on the screen. */
void e200_lock_init(e200_lock *l, const e200_display_profile *profile, const e200_settings *s,
                    int64_t (*clock)(void), uint64_t now_ms);

/* True if a password is set. */
bool e200_lock_enabled(const e200_lock *l);

/* True while the password is asked for. */
bool e200_lock_locked(const e200_lock *l);

/* Lock now (no effect without a password). */
void e200_lock_now(e200_lock *l);

/* Every key, before anything else sees it. True if the lock took it: it is
 * locked (the key goes to the password), or the key was Ctrl+Alt+Enter and
 * it locked. A recording's stop (RecOff) and the program's Quit are never
 * taken, so that they still reach the apps. */
bool e200_lock_key(e200_lock *l, const e200_key_event *ev, uint64_t now_ms);

/* Lock when the time without a key has run out. True when the screen must
 * be drawn again (it locked, or a wait shown counts down). */
bool e200_lock_tick(e200_lock *l, uint64_t now_ms);

/* The lock screen. */
void e200_lock_render(e200_lock *l, e200_fb *fb, uint64_t now_ms);

/* Wipe the password and what was typed. */
void e200_lock_wipe(e200_lock *l);

#ifdef __cplusplus
}
#endif

#endif
