/* The lock (lock.h). */
#include "e200/lock.h"

#include <stdio.h>
#include <string.h>

#include "e200/datefmt.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/layout.h"

/* Wrong passwords before each try waits, and the waits. */
#define FREE_TRIES 3
#define FIRST_WAIT_MS 5000u
#define LONGEST_WAIT_MS 300000u

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static void clear_typed(e200_lock *l)
{
    wipe(l->typed, sizeof l->typed);
    l->typed_len = 0;
}

void e200_lock_init(e200_lock *l, const e200_display_profile *profile, const e200_settings *s,
                    int64_t (*clock)(void), uint64_t now_ms)
{
    memset(l, 0, sizeof *l);
    l->profile = *profile;
    l->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    l->clock = clock;
    snprintf(l->password, sizeof l->password, "%s", s->password);
    l->after_ms = (uint64_t)s->lock_after_min * 60000u;
    l->last_key_ms = now_ms;
    for (int i = 0; i < E200_OWNER_LINES; i++)
        snprintf(l->owner[i], sizeof l->owner[i], "%s", s->owner[i]);
    l->locked = l->password[0] != '\0';
}

bool e200_lock_enabled(const e200_lock *l)
{
    return l->password[0] != '\0';
}

bool e200_lock_locked(const e200_lock *l)
{
    return l->locked;
}

void e200_lock_now(e200_lock *l)
{
    if (!e200_lock_enabled(l) || l->locked) return;
    l->locked = true;
    l->msg = NULL;
    clear_typed(l);
}

/* Compare all of both, so that the time taken says nothing of where they
 * differ. */
static bool same(const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    unsigned diff = na != nb;
    for (size_t i = 0; i < na && i < nb; i++) diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0;
}

static void try_password(e200_lock *l, uint64_t now_ms)
{
    if (same(l->typed, l->password)) {
        l->locked = false;
        l->fails = 0;
        l->msg = NULL;
        l->last_key_ms = now_ms;
    } else {
        l->fails++;
        l->msg = "Wrong password";
        if (l->fails >= FREE_TRIES) {
            uint64_t wait = FIRST_WAIT_MS;
            for (int k = FREE_TRIES; k < l->fails && wait < LONGEST_WAIT_MS; k++) wait *= 2;
            if (wait > LONGEST_WAIT_MS) wait = LONGEST_WAIT_MS;
            l->wait_until_ms = now_ms + wait;
        }
    }
    clear_typed(l);
}

bool e200_lock_key(e200_lock *l, const e200_key_event *ev, uint64_t now_ms)
{
    if (ev->key == E200_KEY_QUIT || ev->key == E200_KEY_REC_OFF) return false;
    if (!l->locked) {
        l->last_key_ms = now_ms;
        const uint8_t both = E200_MOD_CTRL | E200_MOD_ALT;
        if (ev->key == E200_KEY_ENTER && (ev->mods & both) == both && e200_lock_enabled(l)) {
            e200_lock_now(l);
            return true;
        }
        return false;
    }
    if (now_ms < l->wait_until_ms) return true;
    switch (ev->key) {
    case E200_KEY_ENTER: try_password(l, now_ms); break;
    case E200_KEY_ESC: clear_typed(l); break;
    case E200_KEY_BACKSPACE:
        if (l->typed_len > 0) l->typed[--l->typed_len] = '\0';
        break;
    case E200_KEY_CHAR:
        if (!(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) && ev->ch >= 0x20 && ev->ch <= 0x7E &&
            l->typed_len + 1 < (int)sizeof l->typed) {
            l->typed[l->typed_len++] = (char)ev->ch;
            l->typed[l->typed_len] = '\0';
            l->msg = NULL;
        }
        break;
    default: break;
    }
    return true;
}

static int wait_left_s(const e200_lock *l, uint64_t now_ms)
{
    if (now_ms >= l->wait_until_ms) return 0;
    return (int)((l->wait_until_ms - now_ms + 999) / 1000);
}

bool e200_lock_tick(e200_lock *l, uint64_t now_ms)
{
    if (!l->locked) {
        if (e200_lock_enabled(l) && l->after_ms && now_ms - l->last_key_ms >= l->after_ms) {
            e200_lock_now(l);
            return true;
        }
        return false;
    }
    return wait_left_s(l, now_ms) != l->shown_wait_s;
}

static void put_centered(const e200_grid *g, int row, const char *text, unsigned attrs)
{
    int w = e200_text_cells(g->font, text);
    if (w > g->cols - 2) w = g->cols - 2;
    e200_grid_put(g, (g->cols - w) / 2, row, text, w, attrs);
}

void e200_lock_render(e200_lock *l, e200_fb *fb, uint64_t now_ms)
{
    e200_fb_clear(fb);
    const e200_font *font = e200_font_by_px(l->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &lay)) return;

    char when[40] = "";
    if (l->clock) {
        int64_t t = l->clock();
        if (t > 0) e200_datefmt_when(when, sizeof when, t);
    }
    int top = lay.content.row, rows = lay.content.rows;
    if (lay.status.rows > 0) {
        e200_status_draw(&g, &lay, "Locked", when);
    } else {
        e200_layout bar = lay;
        bar.status = (e200_region){0, (uint16_t)top, g.cols, 1};
        e200_status_draw(&g, &bar, "Locked", when);
        top++;
        rows--;
    }

    /* The owner's card, then the password. */
    int lines = 0;
    for (int i = 0; i < E200_OWNER_LINES; i++) lines += l->owner[i][0] != '\0';
    int block = (lines ? lines + 1 : 0) + 3;
    int row = top + (rows > block ? (rows - block) / 2 : 0);
    bool first = true;
    for (int i = 0; i < E200_OWNER_LINES; i++) {
        if (!l->owner[i][0]) continue;
        put_centered(&g, row++, l->owner[i], first ? E200_ATTR_BOLD : E200_ATTR_NORMAL);
        first = false;
    }
    if (lines) row++;

    char field[E200_PASSWORD_MAX + 16];
    int n = snprintf(field, sizeof field, "Password: ");
    for (int i = 0; i < l->typed_len && n + 1 < (int)sizeof field; i++) field[n++] = '*';
    field[n] = '\0';
    int w = e200_text_cells(font, "Password: ") + 16;
    if (w > g.cols - 2) w = g.cols - 2;
    int col = (g.cols - w) / 2;
    e200_grid_put(&g, col, row, field, w, E200_ATTR_NORMAL);
    /* The cursor after the stars. */
    int at = col + n;
    if (at < g.cols) e200_grid_fill(&g, at, row, 1, 1, E200_ATTR_INVERSE);
    row += 2;

    int wait = wait_left_s(l, now_ms);
    l->shown_wait_s = wait;
    char msg[48];
    if (wait > 0)
        snprintf(msg, sizeof msg, "Wrong password; wait %d s", wait);
    else
        snprintf(msg, sizeof msg, "%s", l->msg ? l->msg : "Type the password, then Enter");
    put_centered(&g, row, msg, l->msg || wait ? E200_ATTR_BOLD : E200_ATTR_DIM);
}

void e200_lock_wipe(e200_lock *l)
{
    wipe(l->password, sizeof l->password);
    clear_typed(l);
}
