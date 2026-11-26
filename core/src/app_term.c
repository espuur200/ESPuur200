#include "e200/term_app.h"

#include <stdio.h>
#include <string.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/ime_ui.h"
#include "e200/layout.h"
#include "e200/utf8.h"

#define KANA_MARK "\xE3\x81\x82" /* あ */

static void set_msg(e200_term_app *ta, const char *text)
{
    snprintf(ta->msg, sizeof ta->msg, "%s", text);
}

static void wipe_input(e200_term_app *ta)
{
    volatile char *p = ta->input;
    for (size_t i = 0; i < sizeof ta->input; i++) p[i] = 0;
    ta->input_len = 0;
}

static void set_input(e200_term_app *ta, const char *text)
{
    wipe_input(ta);
    snprintf(ta->input, sizeof ta->input, "%s", text ? text : "");
    ta->input_len = strlen(ta->input);
}

/* The grid and layout for the current font. The setup screen has a key
 * bar; the session has none, as its function keys go to the remote side.
 * Returns false if the screen is too small. */
static bool screen_layout(const e200_term_app *ta, e200_grid *g, e200_layout *l, e200_fb *fb,
                          bool keys)
{
    const e200_font *font = e200_font_by_px(ta->font_px);
    if (!font) font = &e200_font_shinonome16;
    if (e200_grid_init(g, fb, font) != 0) return false;
    return keys ? e200_layout_compute(g, l) : e200_layout_compute_no_keys(g, l);
}

/* The emulator's size: the session's screen, which has no key bar. */
static void term_size(const e200_term_app *ta, int *cols, int *rows)
{
    e200_fb fb = {0};
    fb.width = ta->profile.width;
    fb.height = ta->profile.height;
    e200_grid g;
    e200_layout l;
    if (screen_layout(ta, &g, &l, &fb, false)) {
        *cols = l.content.cols;
        *rows = l.content.rows;
    } else {
        *cols = 40;
        *rows = 10;
    }
}

/* Make the terminal match the space between the bars. */
static void fit_term(e200_term_app *ta, int cols, int rows)
{
    if (cols < 2 || rows < 2) return;
    if (!ta->term) {
        ta->term = e200_term_new(cols, rows, E200_TERM_APP_SCROLLBACK);
        if (!ta->term) set_msg(ta, "No memory");
        return;
    }
    if (e200_term_cols(ta->term) == cols && e200_term_rows(ta->term) == rows) return;
    if (!e200_term_resize(ta->term, cols, rows)) {
        set_msg(ta, "No memory");
        return;
    }
    if (ta->ssh) e200_ssh_resize(ta->ssh, cols, rows);
}

/* Show a line of the device's own in the terminal, as ssh prints its
 * questions and messages. */
static void say(e200_term_app *ta, const char *text)
{
    if (ta->term) e200_term_feed(ta->term, text, strlen(text));
}

void e200_term_app_init(e200_term_app *ta, const e200_display_profile *profile,
                        const e200_ssh_ops *ops, const char *host, const char *key_file,
                        const char *known_hosts)
{
    memset(ta, 0, sizeof *ta);
    ta->profile = *profile;
    ta->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    ta->ops = ops;
    if (key_file) snprintf(ta->key_file, sizeof ta->key_file, "%s", key_file);
    if (known_hosts) {
        snprintf(ta->known_hosts, sizeof ta->known_hosts, "%s", known_hosts);
        ta->has_known_hosts = true;
    }
    ta->mode = E200_TERM_APP_SETUP;
    ta->sel = -1;
    set_input(ta, host);
    e200_ime_init(&ta->ime, NULL);
    int cols, rows;
    term_size(ta, &cols, &rows);
    fit_term(ta, cols, rows);
}

static void load_aliases(e200_term_app *ta)
{
    if (!e200_ssh_aliases_load(&ta->aliases, ta->aliases_file[0] ? ta->aliases_file : NULL))
        set_msg(ta, "Hosts unread");
    if (ta->sel >= ta->aliases.count) ta->sel = -1;
}

void e200_term_app_set_aliases(e200_term_app *ta, const char *path)
{
    snprintf(ta->aliases_file, sizeof ta->aliases_file, "%s", path ? path : "");
    load_aliases(ta);
}

void e200_term_app_set_japanese(e200_term_app *ta, e200_kkc *kkc)
{
    e200_ime_init(&ta->ime, kkc);
}

static void end_session(e200_term_app *ta)
{
    e200_ssh_free(ta->ssh);
    ta->ssh = NULL;
    e200_ime_reset(&ta->ime);
    wipe_input(ta);
}

void e200_term_app_reopen(e200_term_app *ta)
{
    if (ta->ssh) return; /* still connected: nothing was closed */
    ta->ask_end = false;
    ta->msg[0] = '\0';
    if (ta->mode != E200_TERM_APP_SETUP) {
        set_input(ta, ta->typed);
        load_aliases(ta);
        ta->mode = E200_TERM_APP_SETUP;
    }
}

void e200_term_app_close(e200_term_app *ta)
{
    end_session(ta);
    e200_term_free(ta->term);
    ta->term = NULL;
    ta->ime.kkc = NULL;
}

/* ---- Session ------------------------------------------------------------- */

static void start_session(e200_term_app *ta)
{
    e200_ssh_target t;
    char key_file[E200_SSH_PATH_MAX];
    switch (e200_ssh_resolve(&ta->aliases, ta->input, ta->key_file, &t, key_file, sizeof key_file)) {
    case E200_SSH_RESOLVED: break;
    case E200_SSH_NEED_USER: set_msg(ta, "Need user@host"); return;
    case E200_SSH_PROXY: set_msg(ta, "Needs a proxy"); return;
    default: set_msg(ta, "Bad host"); return;
    }
    if (!ta->term) {
        set_msg(ta, "No memory");
        return;
    }
    ta->target = t;
    snprintf(ta->typed, sizeof ta->typed, "%s", ta->input);
    e200_term_feed(ta->term, "\033c", 2);
    char text[E200_SSH_SECRET_MAX + E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 64];
    char name[E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 16];
    e200_ssh_target_text(&t, name, sizeof name);
    if (strchr(ta->input, '@') || strcmp(ta->input, t.host) == 0)
        snprintf(text, sizeof text, "Connecting to %s...\r\n", name);
    else
        snprintf(text, sizeof text, "Connecting to %s (%s)...\r\n", ta->input, name);
    say(ta, text);
    ta->ssh = e200_ssh_new(ta->ops, &t, key_file, ta->has_known_hosts ? ta->known_hosts : NULL,
                           e200_term_cols(ta->term), e200_term_rows(ta->term));
    if (!ta->ssh) {
        set_msg(ta, "No memory");
        return;
    }
    ta->mode = E200_TERM_APP_CONNECTING;
}

static const char *error_text(e200_ssh_error err)
{
    switch (err) {
    case E200_SSH_ERR_NO_SSH: return "This device has no SSH.";
    case E200_SSH_ERR_CONNECT: return "Could not connect.";
    case E200_SSH_ERR_HANDSHAKE: return "The SSH handshake failed.";
    case E200_SSH_ERR_HOST_CHANGED:
        return "THE HOST KEY HAS CHANGED. Refusing to connect: someone may be listening in. "
               "If the change is expected, take the host's line out of the known-hosts file.";
    case E200_SSH_ERR_HOST_REFUSED: return "Host key not trusted.";
    case E200_SSH_ERR_AUTH: return "Login failed.";
    case E200_SSH_ERR_SHELL: return "The server gave no shell.";
    case E200_SSH_ERR_BROKEN: return "The connection broke.";
    case E200_SSH_ERR_CANCELLED: return "Disconnected.";
    default: return "Connection closed.";
    }
}

static const char *error_msg(e200_ssh_error err)
{
    switch (err) {
    case E200_SSH_ERR_NO_SSH: return "No SSH";
    case E200_SSH_ERR_CONNECT: return "No connection";
    case E200_SSH_ERR_HANDSHAKE: return "Handshake fail";
    case E200_SSH_ERR_HOST_CHANGED: return "HOST KEY BAD";
    case E200_SSH_ERR_HOST_REFUSED: return "Not trusted";
    case E200_SSH_ERR_AUTH: return "Login failed";
    case E200_SSH_ERR_SHELL: return "No shell";
    case E200_SSH_ERR_BROKEN: return "Broken";
    case E200_SSH_ERR_CANCELLED: return "Disconnected";
    default: return "Closed";
    }
}

static void finish(e200_term_app *ta, e200_ssh_state st, e200_ssh_error err)
{
    char text[256];
    snprintf(text, sizeof text, "\r\n\033[m%s\r\n", st == E200_SSH_CLOSED ? "Connection closed." : error_text(err));
    say(ta, text);
    set_msg(ta, st == E200_SSH_CLOSED ? "Closed" : error_msg(err));
    end_session(ta);
    ta->mode = E200_TERM_APP_ENDED;
}

/* Pass what the shell sent to the terminal, and the terminal's answers
 * back. Returns true if anything arrived. */
static bool drain(e200_term_app *ta)
{
    char buf[4096];
    bool any = false;
    size_t n;
    while ((n = e200_ssh_read(ta->ssh, buf, sizeof buf)) > 0) {
        any = true;
        e200_term_feed(ta->term, buf, n);
    }
    while ((n = e200_term_take_reply(ta->term, buf, sizeof buf)) > 0) e200_ssh_write(ta->ssh, buf, n);
    e200_term_take_bell(ta->term);
    return any;
}

bool e200_term_app_wants_tick(const e200_term_app *ta)
{
    return ta->ssh != NULL;
}

bool e200_term_app_tick(e200_term_app *ta)
{
    if (!ta->ssh) return false;
    bool redraw = e200_ssh_take_change(ta->ssh);
    e200_ssh_error err;
    e200_ssh_state st = e200_ssh_poll(ta->ssh, &err);
    if (st == E200_SSH_OPEN && ta->mode != E200_TERM_APP_OPEN) {
        /* The shell starts on a clean screen. Its first bytes come after
         * the state changed, so they are drained below, not lost. */
        ta->mode = E200_TERM_APP_OPEN;
        e200_term_feed(ta->term, "\033c", 2);
        redraw = true;
    }
    if (ta->term && drain(ta)) redraw = true;

    switch (st) {
    case E200_SSH_ASK_HOST:
        if (ta->mode != E200_TERM_APP_HOST) {
            char type[E200_SSH_TYPE_MAX], fp[E200_SSH_FP_MAX], text[512];
            e200_ssh_host_key(ta->ssh, type, fp);
            snprintf(text, sizeof text,
                     "The host %s is not known yet. Its %s key is\r\n  %s\r\n"
                     "Trust it and connect (y/n)? ",
                     ta->target.host, type, fp);
            say(ta, text);
            ta->mode = E200_TERM_APP_HOST;
            redraw = true;
        }
        break;
    case E200_SSH_ASK_PASSWORD:
    case E200_SSH_ASK_PASSPHRASE:
        if (ta->mode != E200_TERM_APP_SECRET) {
            char text[E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 48];
            if (st == E200_SSH_ASK_PASSWORD)
                snprintf(text, sizeof text, "%s@%s's password: ", ta->target.user, ta->target.host);
            else
                snprintf(text, sizeof text, "Passphrase for the key file: ");
            say(ta, text);
            wipe_input(ta);
            ta->mode = E200_TERM_APP_SECRET;
            redraw = true;
        }
        break;
    case E200_SSH_CLOSED:
    case E200_SSH_FAILED:
        finish(ta, st, err);
        redraw = true;
        break;
    default:
        break;
    }
    return redraw;
}

/* ---- Keys ---------------------------------------------------------------- */

static void send(e200_term_app *ta, const char *bytes, size_t n)
{
    if (!ta->ssh || n == 0) return;
    if (!e200_ssh_write(ta->ssh, bytes, n)) set_msg(ta, "Busy");
}

/* Text the input method settled goes out as if typed. */
static void send_settled(e200_term_app *ta)
{
    if (ta->ime.out_len == 0) return;
    char buf[E200_IME_TEXT_MAX * 2];
    size_t n = e200_term_paste(ta->term, ta->ime.out, ta->ime.out_len, buf, sizeof buf);
    /* Typed, not pasted: without the bracket marks. */
    const char *p = buf;
    if (n >= 12 && memcmp(buf, "\033[200~", 6) == 0) {
        p += 6;
        n -= 12;
    }
    send(ta, p, n);
    ta->ime.out_len = 0;
}

static bool is_fkey(const e200_key_event *ev, e200_key k)
{
    return ev->key == k;
}

static void change_font(e200_term_app *ta)
{
    ta->font_px = e200_font_next_px(ta->font_px);
    int cols, rows;
    term_size(ta, &cols, &rows);
    fit_term(ta, cols, rows);
}

static e200_term_app_result key_setup(e200_term_app *ta, const e200_key_event *ev)
{
    switch (ev->key) {
    case E200_KEY_F10:
    case E200_KEY_ENTER: start_session(ta); break;
    case E200_KEY_F9:
    case E200_KEY_ESC: return E200_TERM_APP_LEAVE;
    case E200_KEY_UP:
    case E200_KEY_DOWN: {
        /* Pick an alias: its name goes into the field. */
        int n = ta->aliases.count;
        if (n == 0) break;
        if (ev->key == E200_KEY_DOWN) ta->sel = ta->sel + 1 < n ? ta->sel + 1 : n - 1;
        else ta->sel = ta->sel > 0 ? ta->sel - 1 : 0;
        set_input(ta, ta->aliases.items[ta->sel].alias);
        break;
    }
    case E200_KEY_BACKSPACE:
        while (ta->input_len > 0) {
            unsigned char c = (unsigned char)ta->input[--ta->input_len];
            if ((c & 0xC0u) != 0x80u) break;
        }
        ta->input[ta->input_len] = '\0';
        break;
    case E200_KEY_CHAR:
        if (ev->mods & E200_MOD_CTRL) {
            if (ev->ch == 'u' || ev->ch == 'U') set_input(ta, "");
        } else if (ev->ch > 0x20 && ev->ch < 0x7F && ta->input_len + 1 < E200_SSH_HOST_MAX) {
            ta->input[ta->input_len++] = (char)ev->ch;
            ta->input[ta->input_len] = '\0';
        }
        break;
    default: break;
    }
    return E200_TERM_APP_STAY;
}

static void key_host(e200_term_app *ta, const e200_key_event *ev)
{
    bool plain = ev->key == E200_KEY_CHAR && !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
    bool yes = ev->key == E200_KEY_F10 || (plain && (ev->ch == 'y' || ev->ch == 'Y'));
    bool no = ev->key == E200_KEY_F9 || (plain && (ev->ch == 'n' || ev->ch == 'N'));
    if (yes) {
        say(ta, "yes\r\n");
        e200_ssh_answer_host(ta->ssh, true);
        ta->mode = E200_TERM_APP_CONNECTING;
    } else if (no) {
        say(ta, "no\r\n");
        e200_ssh_answer_host(ta->ssh, false);
        ta->mode = E200_TERM_APP_CONNECTING;
    }
}

/* The secret is not shown, not even by its length. */
static void key_secret(e200_term_app *ta, const e200_key_event *ev)
{
    switch (ev->key) {
    case E200_KEY_ENTER:
    case E200_KEY_F10:
        say(ta, "\r\n");
        e200_ssh_answer_secret(ta->ssh, ta->input);
        wipe_input(ta);
        ta->mode = E200_TERM_APP_CONNECTING;
        break;
    case E200_KEY_ESC:
    case E200_KEY_F9:
        say(ta, "\r\n");
        e200_ssh_answer_secret(ta->ssh, NULL);
        wipe_input(ta);
        ta->mode = E200_TERM_APP_CONNECTING;
        break;
    case E200_KEY_BACKSPACE:
        while (ta->input_len > 0) {
            unsigned char c = (unsigned char)ta->input[--ta->input_len];
            ta->input[ta->input_len] = '\0';
            if ((c & 0xC0u) != 0x80u) break;
        }
        break;
    case E200_KEY_CHAR:
        if (ev->mods & E200_MOD_CTRL) {
            if (ev->ch == 'u' || ev->ch == 'U') wipe_input(ta);
        } else if (ev->ch >= 0x20) {
            char u[4];
            int n = e200_utf8_encode(ev->ch, u);
            if (n > 0 && ta->input_len + (size_t)n < sizeof ta->input) {
                memcpy(ta->input + ta->input_len, u, (size_t)n);
                ta->input_len += (size_t)n;
                ta->input[ta->input_len] = '\0';
            }
        }
        break;
    default: break;
    }
}

static void key_open(e200_term_app *ta, const e200_key_event *ev)
{
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0, shift = (ev->mods & E200_MOD_SHIFT) != 0;
    int rows = e200_term_rows(ta->term);

    /* Scrolling back through older lines. */
    if (shift && !ctrl && (ev->key == E200_KEY_PAGE_UP || ev->key == E200_KEY_PAGE_DOWN) &&
        !e200_ime_active(&ta->ime)) {
        int page = rows > 2 ? rows - 1 : 1;
        e200_term_scroll_view(ta->term, ev->key == E200_KEY_PAGE_UP ? page : -page);
        return;
    }

    /* Japanese input, switched by Ctrl+Space or the Kana key: Ctrl+\ is the
     * remote program's (SIGQUIT), and Ctrl+@ still sends the NUL that
     * Ctrl+Space would. */
    bool toggle = ev->key == E200_KEY_KANA ||
                  (ev->key == E200_KEY_CHAR && ev->ch == ' ' && ev->mods == E200_MOD_CTRL);
    bool chord = ev->key == E200_KEY_CHAR && (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
    if (toggle && !ta->ime.kkc) {
        set_msg(ta, "No kana input");
        return;
    }
    if (ta->ime.kkc && (toggle || e200_ime_active(&ta->ime) || (ta->ime.on && !chord))) {
        e200_key_event k = *ev;
        if (toggle) k = (e200_key_event){E200_KEY_KANA, 0, 0};
        int cols = e200_term_cols(ta->term);
        const e200_font *font = e200_font_by_px(ta->font_px);
        bool used = e200_cand_key(&ta->ime, &k, font, cols) || e200_ime_key(&ta->ime, &k);
        send_settled(ta);
        if (used) {
            e200_term_scroll_view(ta->term, -e200_term_view_offset(ta->term));
            return;
        }
    }

    char out[E200_TERM_KEY_MAX];
    size_t n = e200_term_key(ta->term, ev, out);
    if (n > 0) {
        e200_term_scroll_view(ta->term, -e200_term_view_offset(ta->term));
        send(ta, out, n);
    }
}

#define END_QUESTION "End session?"

/* ---- The list of keys (Ctrl+F1) ----------------------------------------- */

/* The keys the device keeps from the remote program, short enough for 40
 * columns. */
static const char *const help_lines[] = {
    "Ctrl+F1    This list (F1 unconnected)",
    "Ctrl+F3    Font size",
    "Ctrl+F8    End the session",
    "Ctrl+F10   The app used last",
    "Fn+8       Applications (Tab5: Sym+&)",
    "Fn+1-3     Notes, Terminal, Calc",
    "Ctrl+Alt++ Brighter (Ctrl+Alt+-: dim)",
    "Ctrl+Space Japanese input (or Kana)",
    "Ctrl+@     The NUL Ctrl+Space sends",
    "Shift+PgUp Scroll back (Shift+PgDn)",
    "",
    "Every other key goes to the remote",
    "program: F1-F10, Esc and Ctrl+\\ too.",
    "",
    "Unconnected:",
    "F10, Enter Connect, or the list again",
    "F9, Esc    Close (cancel connecting)",
    "F3         Font size",
    "",
    "Japanese input, while composing:",
    "Space      Convert, next candidate",
    "Enter      Send the text",
    "F6, F7     Hiragana, katakana",
    "Esc        Back to the kana",
};
#define HELP_LINES ((int)(sizeof help_lines / sizeof help_lines[0]))

static void key_help(e200_term_app *ta, const e200_key_event *ev)
{
    int rows = ta->help_rows > 0 ? ta->help_rows : 1;
    int last = HELP_LINES > rows ? HELP_LINES - rows : 0;
    int step = rows > 1 ? rows - 1 : 1;
    switch (ev->key) {
    case E200_KEY_UP: ta->help_top--; break;
    case E200_KEY_DOWN: ta->help_top++; break;
    case E200_KEY_PAGE_UP: ta->help_top -= step; break;
    case E200_KEY_PAGE_DOWN: ta->help_top += step; break;
    case E200_KEY_HOME: ta->help_top = 0; break;
    case E200_KEY_END: ta->help_top = last; break;
    case E200_KEY_ESC:
    case E200_KEY_ENTER:
    case E200_KEY_F1:
    case E200_KEY_F9:
    case E200_KEY_F10: ta->help = false; break;
    default: break; /* nothing reaches the remote program meanwhile */
    }
    if (ta->help_top > last) ta->help_top = last;
    if (ta->help_top < 0) ta->help_top = 0;
}

static void draw_help(e200_term_app *ta, const e200_grid *g)
{
    e200_layout l;
    if (!e200_layout_compute(g, &l)) return;
    const e200_region c = l.content;
    e200_grid_fill(g, c.col, c.row, c.cols, c.rows, E200_ATTR_NORMAL);
    int rows = c.rows;
    ta->help_rows = rows;
    int last = HELP_LINES > rows ? HELP_LINES - rows : 0;
    if (ta->help_top > last) ta->help_top = last; /* the font may have grown */
    for (int i = 0; i < rows && ta->help_top + i < HELP_LINES; i++)
        e200_grid_put(g, c.col + 1, c.row + i, help_lines[ta->help_top + i], c.cols - 2,
                      E200_ATTR_NORMAL);
    char info[24];
    int shown = HELP_LINES < rows ? HELP_LINES : rows;
    snprintf(info, sizeof info, "%d-%d/%d", ta->help_top + 1, ta->help_top + shown, HELP_LINES);
    e200_status_draw(g, &l, "Terminal keys", info);
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Close", "",
    };
    e200_keybar_draw(g, &l, keys);
}

/* The answer to "End session?", asked when the program closes. */
static e200_term_app_result key_ask_end(e200_term_app *ta, const e200_key_event *ev)
{
    bool plain = !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
    uint32_t c = plain && ev->key == E200_KEY_CHAR ? (ev->ch | 0x20) : 0;
    e200_key k = plain ? ev->key : E200_KEY_NONE; /* Ctrl+F10 is not F10 */
    if (c == 'y' || k == E200_KEY_F10) {
        ta->ask_end = false;
        ta->msg[0] = '\0';
        end_session(ta);
        ta->mode = E200_TERM_APP_ENDED;
        return E200_TERM_APP_QUIT;
    }
    if (c == 'n' || k == E200_KEY_ESC || k == E200_KEY_F9) {
        ta->ask_end = false;
        ta->msg[0] = '\0';
        return E200_TERM_APP_STAY;
    }
    set_msg(ta, END_QUESTION); /* any other key: keep asking */
    return E200_TERM_APP_STAY;
}

e200_term_app_result e200_term_app_handle_key(e200_term_app *ta, const e200_key_event *ev)
{
    if (ta->ask_end) return key_ask_end(ta, ev);
    if (ev->key == E200_KEY_QUIT) {
        if (!ta->ssh) return E200_TERM_APP_QUIT;
        ta->ask_end = true;
        set_msg(ta, END_QUESTION);
        return E200_TERM_APP_STAY;
    }
    ta->msg[0] = '\0';
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool open = ta->mode == E200_TERM_APP_OPEN;

    /* The list of keys: Ctrl+F1 always, F1 alone while no shell runs. */
    if (ta->help) {
        if (ctrl && is_fkey(ev, E200_KEY_F1))
            ta->help = false;
        else
            key_help(ta, ev);
        return E200_TERM_APP_STAY;
    }
    if ((ctrl || !open) && is_fkey(ev, E200_KEY_F1)) {
        ta->help = true;
        ta->help_top = 0;
        return E200_TERM_APP_STAY;
    }

    /* The device's own commands: Ctrl and a function key always, and F3
     * alone while no shell runs. Ctrl+F10 (the app used last) is the
     * host's; here it only keeps the terminal usable without a host. */
    if (ctrl && is_fkey(ev, E200_KEY_F10)) return E200_TERM_APP_LEAVE;
    if ((ctrl || !open) && is_fkey(ev, E200_KEY_F3)) {
        change_font(ta);
        return E200_TERM_APP_STAY;
    }
    if (ctrl) {
        if (is_fkey(ev, E200_KEY_F8) && ta->ssh) {
            say(ta, "\r\n\033[mDisconnected.\r\n");
            end_session(ta);
            ta->mode = E200_TERM_APP_ENDED;
            set_msg(ta, "Disconnected");
            return E200_TERM_APP_STAY;
        }
    }

    switch (ta->mode) {
    case E200_TERM_APP_SETUP: return key_setup(ta, ev);
    case E200_TERM_APP_HOST: key_host(ta, ev); break;
    case E200_TERM_APP_SECRET: key_secret(ta, ev); break;
    case E200_TERM_APP_OPEN: key_open(ta, ev); break;
    case E200_TERM_APP_ENDED:
        if (ev->key == E200_KEY_ENTER || ev->key == E200_KEY_F10) {
            set_input(ta, ta->typed);
            load_aliases(ta);
            ta->mode = E200_TERM_APP_SETUP;
        } else if (ev->key == E200_KEY_F9 || ev->key == E200_KEY_ESC) {
            return E200_TERM_APP_LEAVE;
        } else if (ev->key == E200_KEY_PAGE_UP || ev->key == E200_KEY_PAGE_DOWN) {
            int rows = e200_term_rows(ta->term);
            int page = rows > 2 ? rows - 1 : 1;
            e200_term_scroll_view(ta->term, ev->key == E200_KEY_PAGE_UP ? page : -page);
        }
        break;
    case E200_TERM_APP_CONNECTING:
        if ((ev->key == E200_KEY_ESC || ev->key == E200_KEY_F9) && ta->ssh) {
            say(ta, "\033[mCancelled.\r\n");
            end_session(ta);
            ta->mode = E200_TERM_APP_ENDED;
            set_msg(ta, "Cancelled");
        }
        break;
    }
    return E200_TERM_APP_STAY;
}

/* ---- Drawing ------------------------------------------------------------- */

static int put_span(const e200_grid *g, int col, int row, const char *text, size_t n,
                    int max_cells, unsigned attrs)
{
    char buf[E200_IME_TEXT_MAX + 1];
    if (n == 0 || max_cells <= 0) return 0;
    if (n > sizeof buf - 1) n = sizeof buf - 1;
    memcpy(buf, text, n);
    buf[n] = '\0';
    return e200_grid_put(g, col, row, buf, max_cells, attrs);
}

/* The text being composed goes over the terminal at its cursor, underlined,
 * the phrase in focus inverse; the candidates go on the row below, or
 * above at the bottom. */
static void draw_preedit(e200_term_app *ta, const e200_grid *g, const e200_region *c)
{
    char pre[E200_IME_TEXT_MAX];
    size_t focus_from, focus_to;
    size_t n = e200_ime_preedit(&ta->ime, pre, sizeof pre, &focus_from, &focus_to);
    if (n == 0) return;
    int cx, cy;
    e200_term_cursor(ta->term, &cx, &cy, NULL);
    int col = c->col + cx, row = c->row + cy, avail = c->cols - cx;
    /* Start further left when the text would not fit. */
    pre[n < sizeof pre ? n : sizeof pre - 1] = '\0';
    int width = e200_text_cells(g->font, pre) + 1;
    if (width > avail) {
        int back = width - avail;
        if (back > cx) back = cx;
        col -= back;
        avail += back;
    }
    const size_t cuts[4] = {0, focus_from, focus_to, n};
    int used = 0;
    for (int i = 0; i < 3; i++) {
        if (cuts[i + 1] <= cuts[i]) continue;
        used += put_span(g, col + used, row, pre + cuts[i], cuts[i + 1] - cuts[i], avail - used,
                         i == 1 ? E200_ATTR_INVERSE : E200_ATTR_UNDERLINE);
    }
    if (used < avail && focus_from == focus_to)
        e200_grid_put(g, col + used, row, " ", 1, E200_ATTR_INVERSE);
    int cand_row = cy + 1 < c->rows ? row + 1 : row - 1;
    if (cand_row >= c->row) e200_cand_draw(&ta->ime, g, c->col, cand_row, c->cols);
}

static void draw_setup(e200_term_app *ta, const e200_grid *g, const e200_region *c)
{
    e200_grid_fill(g, c->col, c->row, c->cols, c->rows, E200_ATTR_NORMAL);
    int used = e200_grid_put(g, c->col, c->row, "SSH to: ", c->cols, E200_ATTR_BOLD);
    /* Show the end of a field longer than the row. */
    const char *p = ta->input;
    int avail = c->cols - used - 1;
    while ((int)strlen(p) > avail && *p) p++;
    used += e200_grid_put(g, c->col + used, c->row, p, avail, E200_ATTR_NORMAL);
    if (used < c->cols) e200_grid_put(g, c->col + used, c->row, " ", 1, E200_ATTR_INVERSE);

    static const char *const help[] = {
        "Type user@host or user@host:port,",
        "or a host name from the list.",
        "",
        "While connected, the function keys go",
        "to the remote program. Hold Ctrl for",
        "the device's: Ctrl+F1 lists them.",
        "Ctrl+Space switches Japanese input.",
    };
    int row = c->row + 2, last = c->row + c->rows;
    if (ta->aliases.count > 0) {
        /* The hosts, scrolled to keep the one picked in view, then help as
         * room allows. */
        int room = c->rows - 2;
        int shown = ta->aliases.count < room ? ta->aliases.count : room;
        int first = ta->sel >= shown ? ta->sel - shown + 1 : 0;
        for (int i = 0; i < shown; i++, row++) {
            const e200_ssh_alias *a = &ta->aliases.items[first + i];
            char line[E200_SSH_ALIAS_MAX + E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 16];
            const char *host = a->host[0] ? a->host : a->alias;
            if (a->proxy)
                snprintf(line, sizeof line, "%-12s (needs a proxy)", a->alias);
            else if (a->user[0])
                snprintf(line, sizeof line, "%-12s %s@%s", a->alias, a->user, host);
            else
                snprintf(line, sizeof line, "%-12s %s", a->alias, host);
            unsigned attrs = first + i == ta->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
            e200_grid_fill(g, c->col, row, c->cols, 1, attrs);
            e200_grid_put(g, c->col + 1, row, line, c->cols - 2, attrs);
        }
        row++;
    }
    for (int i = 0; i < (int)(sizeof help / sizeof help[0]) && row < last; i++, row++)
        e200_grid_put(g, c->col + 1, row, help[i], c->cols - 2, E200_ATTR_DIM);
}

void e200_term_app_render(e200_term_app *ta, e200_fb *fb)
{
    e200_fb_clear(fb);
    e200_grid g;
    e200_layout l;
    bool setup = ta->mode == E200_TERM_APP_SETUP || !ta->term;
    if (!screen_layout(ta, &g, &l, fb, setup)) {
        if (e200_grid_init(&g, fb, &e200_font_shinonome16) == 0)
            e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }
    int cols, rows;
    term_size(ta, &cols, &rows);
    fit_term(ta, cols, rows);

    if (setup) {
        draw_setup(ta, &g, &l.content);
    } else {
        bool cursor = ta->mode != E200_TERM_APP_ENDED && !e200_ime_active(&ta->ime);
        e200_term_draw(ta->term, &g, l.content.col, l.content.row, cursor);
        if (ta->mode == E200_TERM_APP_OPEN && e200_term_view_offset(ta->term) == 0)
            draw_preedit(ta, &g, &l.content);
    }

    char title[E200_SSH_HOST_MAX + E200_TERM_TITLE_MAX], info[48];
    const char *remote = ta->term ? e200_term_title(ta->term) : "";
    if (ta->mode == E200_TERM_APP_SETUP)
        snprintf(title, sizeof title, "Terminal");
    else if (remote[0])
        snprintf(title, sizeof title, "%s", remote);
    else
        snprintf(title, sizeof title, "%s", ta->target.host);
    int back = ta->term ? e200_term_view_offset(ta->term) : 0;
    const char *kana = ta->ime.on ? KANA_MARK " " : "";
    if (ta->msg[0])
        snprintf(info, sizeof info, "%s", ta->msg);
    else if (back > 0)
        snprintf(info, sizeof info, "Back %d", back);
    else if (ta->mode == E200_TERM_APP_OPEN)
        snprintf(info, sizeof info, "%sSSH", kana);
    else if (ta->mode == E200_TERM_APP_ENDED)
        snprintf(info, sizeof info, "Ended");
    else if (ta->mode == E200_TERM_APP_SETUP)
        snprintf(info, sizeof info, "%s", ta->ops ? "" : "No SSH");
    else
        snprintf(info, sizeof info, "Connecting");
    e200_status_draw(&g, &l, title, info);

    /* Only the setup screen has a key bar: once a session shows, the
     * function keys belong to the remote program. */
    static const char *const setup_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "", "Font", "", "", "", "", "", "Close", "Login",
    };
    /* The question when the program closes covers the bottom of the
     * terminal for as long as it waits. */
    static const char *const end_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "End",
    };
    if (ta->help && !ta->ask_end) {
        draw_help(ta, &g);
        return;
    }
    e200_layout bar;
    if (ta->ask_end && !setup && e200_layout_compute(&g, &bar))
        e200_keybar_draw(&g, &bar, end_keys);
    else if (setup)
        e200_keybar_draw(&g, &l, setup_keys);
}
