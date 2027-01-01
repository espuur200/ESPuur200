#define _XOPEN_SOURCE 700 /* realpath, besides POSIX */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "e200/app.h"
#include "e200/demo.h"
#include "e200/dict.h"
#include "e200/font.h"
#include "e200/host.h"
#include "e200/indicator.h"
#include "e200/kkc.h"
#include "e200/calc_app.h"
#include "e200/capture_app.h"
#include "e200/vault.h"
#include "e200/filer_app.h"
#include "e200/launcher.h"
#include "e200/net.h"
#include "e200/datefmt.h"
#include "e200/lock.h"
#include "e200/settings.h"
#include "e200/setup_app.h"
#include "e200/term_app.h"
#include "e200/utf8.h"
#include "png.h"
#include "sim.h"

static void usage(const char *argv0)
{
    printf("Usage: %s [options] [FILE]\n"
           "\n"
           "Opens FILE in the editor. Without FILE, opens untitled.md in the\n"
           "storage root. A file that does not exist is created on first save.\n"
           "\n"
           "  --display NAME|WxH   panel to simulate (default 640x200)\n"
           "  --font 8|10|12|14|16 font size, overriding the panel's default\n"
           "  --scale N            window pixels per panel pixel, 1-8 (default 2)\n"
           "  --root DIR           vault folder: links, the file browser and the\n"
           "                       quick switcher work inside it (default .)\n"
           "  --config FILE        settings file with the API key and the model for\n"
           "                       text completion (default\n"
           "                       ~/.config/esp200/settings.env)\n"
           "  --no-config          read no settings file; completion stays off\n"
           "                       unless OPENROUTER_API_KEY is in the environment\n"
           "  --dict FILE          dictionary for Japanese input (default\n"
           "                       ~/.local/share/esp200/dict.bin, or else the one\n"
           "                       in the build folder)\n"
           "  --no-dict            no dictionary: Japanese input gives kana only\n"
           "  --fonts FILE         smoothed fonts (default\n"
           "                       ~/.local/share/esp200/fonts.bin, or else the one\n"
           "                       in the build folder): sizes above 16 in\n"
           "                       Character Size, and Setup's 16-dot font\n"
           "  --no-fonts           the bitmap fonts only\n"
           "  --learn FILE         where chosen conversions are remembered (default\n"
           "                       ~/.local/share/esp200/learn.tsv; none with\n"
           "                       --screenshot)\n"
           "  --no-learn           remember them only until the simulator exits\n"
           "  --session FILE       where the open note, the cursor and a recovery copy\n"
           "                       of unsaved text are kept between runs (default one\n"
           "                       file per vault in ~/.local/share/esp200; none\n"
           "                       with --screenshot)\n"
           "  --no-session         keep no session: start at the note given\n"
           "  --ssh-config FILE    SSH host aliases, in OpenSSH's config form (default\n"
           "                       ~/.config/esp200/ssh_config)\n"
           "  --known-hosts FILE   SSH host keys trusted in the terminal (default\n"
           "                       ~/.local/share/esp200/known_hosts; none with\n"
           "                       --screenshot)\n"
           "  --demo               show the display demo instead of the editor\n"
           "  --colour             a full-colour (RGB565) framebuffer, as on a board\n"
           "                       built in colour, instead of the four shades\n"
           "  --screenshot OUT     write the first frame as an image and exit; opens\n"
           "                       no window. OUT.png has the screen's shades (or\n"
           "                       colours with --colour); any other name is a PBM\n"
           "                       in black and white, the greys as patterns\n"
           "",
           argv0);
    printf("  --keys SCRIPT        with --screenshot: press these keys first, then\n"
           "                       write the frame that results; without it, press\n"
           "                       them in the window, one every 30 ms, where Wait\n"
           "                       is a pause of a second. SCRIPT is words\n"
           "                       separated by spaces:\n"
           "                         F4, Enter, PgDn...   a key, named as in --help\n"
           "                         Ctrl+S, Shift+Down   a key with modifiers\n"
           "                         a, Space             one character\n"
           "                         \"some text\"          a run of characters\n"
           "                         Down*5               the same key five times\n"
           "                         Wait                 no key: wait for a suggestion\n"
           "                                              or an answer to arrive (uses\n"
           "                                              the network)\n"
           "                       The keys act for real: saving writes the file.\n"           "  E200_SIM_MIC=FILE    (environment) the microphone plays this 16 kHz\n"
           "                       mono 16-bit WAV in real time, then silence\n"
           "  E200_SIM_FLUSH_LOG=1 (environment) log each flush that changes pixels,\n"
           "                       with its rows: what an e-paper panel refreshes\n"
           "  E200_SIM_BLE=NAME    (environment) a pretend Bluetooth keyboard, paired\n"
           "                       and connected, for Setup's Bluetooth row\n"
           "  E200_SIM_FIRMWARE=VERSION (environment) a pretend firmware version, for\n"
           "                       Setup's Firmware part\n"
           "  --net WIFI[:DBM][,TAILNET]\n"
           "                       what the status row shows of the network\n"
           "                       (default up:-50): WIFI is up, connecting,\n"
           "                       lost, off or none; DBM the signal while up;\n"
           "                       TAILNET is up, joining or failed. The host's\n"
           "                       network is used either way, but the editor is\n"
           "                       offline unless WIFI is up\n"
           "  --exit-after-ms N    quit after N milliseconds (for automated tests)\n"
           "  --list               list the built-in panels\n"
           "  --help               show this help\n"
           "\n");
    printf("Editor keys:\n"
           "  Arrows, PgUp, PgDn   move; hold Shift to select\n"
           "  Home, End            start and end of the paragraph\n"
           "  Ctrl+Home, Ctrl+End  start and end of the document\n"
           "  F1                   list of keys\n"
           "  Alt (alone) or Menu  the menus (Alt and a letter: that menu);\n"
           "                       text completion, the font size, the file\n"
           "                       browser and Japanese input are there\n"
           "  F2, F3               bold, underline (** and _ in Markdown)\n"
           "  F7, F8               promote, demote a heading or list item\n"
           "  Ctrl+Z, Ctrl+Y       undo, redo\n"
           "  Ctrl+X, C, V, A      cut, copy, paste, select all\n"
           "  Tab                  accept the suggestion shown after the cursor\n"
           "  Ctrl+Right           accept its next word\n"
           "  Esc                  dismiss it (so does any other key)\n"
           "  Ctrl+Enter or F6     follow the link under the cursor\n"
           "  Alt+Left, Alt+Right  back, forward\n"
           "  Ctrl+Q               close: to Applications (the launcher)\n"
           "  Ctrl+O or F9         quick switcher: type part of a note's name\n"
           "  Ctrl+S or F10        save\n"
           "  Ctrl+F10             the app used last (the SSH terminal, below)\n"
           "  Ctrl+Alt+8           Applications (the launcher; F20, Fn+8 or\n"
           "                       Sym+& on the device)\n"
           "  Ctrl+Alt+1, 2, 3     Notes, Terminal, Calc (F13-F15; Fn+1-3)\n"
           "  Ctrl+Alt+R           clear an e-paper screen (Fn+Space on the device;\n"
           "                       here only noted with E200_SIM_FLUSH_LOG)\n"
           "  Ctrl+\\ or Ctrl+Space Japanese input on or off (also the Hankaku/\n"
           "                       Zenkaku key; \"Kana\" in a key script)\n"
           "In menus, lists and questions F10 (or Enter) is OK and F9 (or Esc)\n"
           "Cancel. \"Alt\" alone in a key script is Alt pressed and let go.\n"
           "\n");
    printf("Japanese input: type romaji; Space converts and steps through the\n"
           "candidates (1-9 pick one, PgUp and PgDn show more), Left and Right\n"
           "move between phrases, Shift+Left and Shift+Right change a phrase's\n"
           "length, Enter accepts, Esc goes back to the kana. F6 gives hiragana\n"
           "and F7 katakana.\n"
           "\n"
           "Applications (Ctrl+Alt+8): the apps as icons, with the date, the\n"
           "time and the device's battery, Wi-Fi and memory. The arrows choose,\n"
           "Enter or F5 opens, the first letter of a name opens that app, F6\n"
           "closes one, Esc goes back. A closed app starts afresh.\n"
           "\n"
           "Terminal: type user@host[:port] or an alias from --ssh-config (Up\n"
           "and Down pick one) and press Enter. A new host key is\n"
           "asked about once and kept; a changed one is refused. While the shell\n"
           "runs, all keys go to the remote side, F1-F10 too; Ctrl+F3 changes\n"
           "the font, Ctrl+F8 ends the session and Ctrl+F10 goes to the app\n"
           "used last. Shift+PgUp and Shift+PgDn scroll back. Ctrl+Space switches\n"
           "Japanese input (Ctrl+\\ goes to the remote side). The\n"
           "settings E200_SSH_HOST and E200_SSH_KEY give the host offered first\n"
           "and a private key file to log in with.\n"
           "\n"
           "Moving to another note saves the current one first.\n"
           "\n"
           "Text completion needs OPENROUTER_API_KEY in the settings file or the\n"
           "environment. After a pause in typing at the end of a line, the text\n"
           "before the cursor is sent to OpenRouter and the suggested continuation\n"
           "is shown dimmed.\n");
}

static void list_profiles(void)
{
    for (size_t i = 0; i < e200_profile_count(); i++) {
        const e200_display_profile *p = e200_profile_at(i);
        printf("%-10s %4ux%-4u  default font %u%s\n", p->name, (unsigned)p->width,
               (unsigned)p->height, (unsigned)p->default_font_px,
               (p->flags & E200_DISPLAY_SLOW_REFRESH) ? "  slow refresh" : "");
    }
}

/* ---- Key scripts for --keys ------------------------------------------- */

typedef struct {
    e200_key_event *items;
    size_t count, cap;
} key_list;

static bool key_list_add(key_list *l, e200_key_event ev, long times)
{
    for (long i = 0; i < times; i++) {
        if (l->count == l->cap) {
            size_t cap = l->cap ? l->cap * 2 : 64;
            e200_key_event *items = realloc(l->items, cap * sizeof *items);
            if (!items) return false;
            l->items = items;
            l->cap = cap;
        }
        l->items[l->count++] = ev;
    }
    return true;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* True if the n bytes at s are `word`, ignoring ASCII letter case. */
static bool word_is(const char *s, size_t n, const char *word)
{
    if (strlen(word) != n) return false;
    for (size_t i = 0; i < n; i++)
        if (lower(s[i]) != lower(word[i])) return false;
    return true;
}

static e200_key key_by_name(const char *s, size_t n)
{
    static const struct {
        const char *name;
        e200_key key;
    } aliases[] = {
        {"Return", E200_KEY_ENTER},      {"Escape", E200_KEY_ESC},
        {"Del", E200_KEY_DELETE},        {"Ins", E200_KEY_INSERT},
        {"PageUp", E200_KEY_PAGE_UP},    {"PageDown", E200_KEY_PAGE_DOWN},
        {"Alt", E200_KEY_MENU}, /* Alt alone, pressed and let go */
    };
    for (int k = E200_KEY_ENTER; k <= E200_KEY_KANA; k++)
        if (word_is(s, n, e200_key_name((e200_key)k))) return (e200_key)k;
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++)
        if (word_is(s, n, aliases[i].name)) return aliases[i].key;
    return E200_KEY_NONE;
}

/* Parse one word of a key script, such as "Ctrl+S", "F4" or "Down*5". */
static bool parse_key_word(const char *s, size_t n, key_list *out)
{
    static const struct {
        const char *name;
        uint8_t mod;
    } mods[] = {{"Shift", E200_MOD_SHIFT}, {"Ctrl", E200_MOD_CTRL},
                {"Alt", E200_MOD_ALT},     {"Fn", E200_MOD_FN}};

    /* A trailing *N repeats the key. A lone "*" is the character itself. */
    long times = 1;
    size_t digits = 0;
    while (digits < n && s[n - 1 - digits] >= '0' && s[n - 1 - digits] <= '9') digits++;
    if (digits > 0 && digits <= 4 && n >= digits + 2 && s[n - 1 - digits] == '*') {
        times = strtol(s + n - digits, NULL, 10);
        n -= digits + 1;
    }

    e200_key_event ev = {E200_KEY_NONE, 0, 0};
    for (bool found = true; found;) {
        found = false;
        for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++) {
            size_t len = strlen(mods[i].name);
            if (n > len + 1 && s[len] == '+' && word_is(s, len, mods[i].name)) {
                ev.mods |= mods[i].mod;
                s += len + 1;
                n -= len + 1;
                found = true;
                break;
            }
        }
    }

    /* "Wait" is not a key: it is passed on as an event with no key in it. */
    if (ev.mods == 0 && word_is(s, n, "Wait")) return key_list_add(out, ev, times);

    ev.key = key_by_name(s, n);
    if (ev.key == E200_KEY_NONE) {
        const char *p = s;
        uint32_t cp = word_is(s, n, "Space") ? ' ' : e200_utf8_next(&p, s + n);
        if (cp == ' ') p = s + n;
        if (p != s + n || cp < 0x20 || cp == E200_REPLACEMENT_CHAR) return false;
        /* The simulator reports Ctrl and Alt chords in lower case. */
        if ((ev.mods & (E200_MOD_CTRL | E200_MOD_ALT)) && cp < 0x80) cp = (uint32_t)lower((char)cp);
        ev.key = E200_KEY_CHAR;
        ev.ch = cp;
    }
    return key_list_add(out, ev, times);
}

/* Parse a whole key script. Prints a message and returns false on error. */
static bool parse_keys(const char *script, key_list *out)
{
    const char *p = script;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) return true;

        if (*p == '"') {
            const char *end = strchr(p + 1, '"');
            if (!end) {
                fprintf(stderr, "--keys: missing closing quote\n");
                return false;
            }
            for (const char *t = p + 1; t < end;) {
                uint32_t cp = e200_utf8_next(&t, end);
                if (cp < 0x20 || cp == E200_REPLACEMENT_CHAR) {
                    fprintf(stderr, "--keys: quoted text must be printable UTF-8\n");
                    return false;
                }
                if (!key_list_add(out, (e200_key_event){E200_KEY_CHAR, cp, 0}, 1)) return false;
            }
            p = end + 1;
            continue;
        }

        size_t n = strcspn(p, " \t\n");
        if (!parse_key_word(p, n, out)) {
            fprintf(stderr, "--keys: cannot understand '%.*s'\n", (int)n, p);
            return false;
        }
        p += n;
    }
}

static uint64_t clock_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

/* The "Wait" of a key script: let time pass until the editor is neither
 * about to ask for a suggestion nor receiving one. */
static void wait_for_suggestion(e200_host *host)
{
    uint64_t start = clock_ms();
    for (;;) {
        uint64_t now = clock_ms();
        e200_host_tick(host, now, true);
        if (!e200_host_wants_tick(host) || now - start > 30000) return;
        nanosleep(&(struct timespec){0, 5000000}, NULL);
    }
}

static int screenshot(const sim_config *cfg, bool demo, const char *file, const char *out,
                      const key_list *keys)
{
    static e200_app app;
    size_t need = e200_fb_storage_size(cfg->profile.width, cfg->profile.height);
    uint8_t *storage = malloc(need ? need : 1);
    e200_fb fb;
    if (!storage || e200_fb_init(&fb, storage, need, cfg->profile.width, cfg->profile.height)) {
        fprintf(stderr, "cannot create a %ux%u framebuffer\n", (unsigned)cfg->profile.width,
                (unsigned)cfg->profile.height);
        free(storage);
        return 1;
    }

    if (demo) {
        e200_demo_state st;
        e200_demo_state_init(&st, &cfg->profile);
        size_t done = 0;
        while (done < keys->count && (keys->items[done].key == E200_KEY_NONE ||
                                      e200_demo_handle_key(&st, &keys->items[done])))
            done++;
        if (done < keys->count)
            fprintf(stderr, "note: the demo quit at key %zu of %zu\n", done + 1, keys->count);
        e200_demo_render(&fb, &cfg->profile, &st);
    } else {
        if (!e200_app_open(&app, &cfg->profile, cfg->root, file)) {
            fprintf(stderr, "%s: %s\n", file, app.msg);
            free(storage);
            return 1;
        }
        /* Setup's formats, its owner's card and its lock, as on the device;
         * the keys go through the lock first. */
        static e200_settings look;
        e200_settings_read(&look, cfg->settings);
        if (look.tz[0]) {
            setenv("TZ", look.tz, 1);
            tzset();
        }
        e200_date_style style = E200_DF_ISO;
        e200_datefmt_parse_style(look.date_format, &style);
        e200_datefmt_set(style, look.clock_12h);
        e200_font_set_smooth16(look.font_smooth);
        static e200_lock lock;
        e200_lock_init(&lock, &cfg->profile, &look, e200_hal_unix_time, 0);
        static char owner[2 * E200_OWNER_MAX + 4];
        snprintf(owner, sizeof owner, "%s%s%s", look.owner[0],
                 look.owner[0][0] && look.owner[1][0] ? "  " : "", look.owner[1]);
        memset(&look, 0, sizeof look);
        unsigned dict_blocks, dict_rows;
        e200_hal_dict_cache(&dict_blocks, &dict_rows);
        e200_dict *dict = e200_dict_open_cached(cfg->dict, dict_blocks, dict_rows);
        e200_kkc *kkc = e200_kkc_new(dict);
        if (kkc) e200_kkc_set_learn_file(kkc, cfg->learn);
        e200_app_set_japanese(&app, kkc);
        /* The terminal never connects in a screenshot. */
        static e200_term_app term_app;
        e200_term_app_init(&term_app, &cfg->profile, NULL, "user@example.org", NULL, NULL);
        e200_term_app_set_japanese(&term_app, kkc);
        e200_term_app_set_aliases(&term_app, cfg->ssh_config);
        static e200_host host;
        e200_host_init(&host);
        e200_host_add(&host, &e200_editor_host_app, &app);
        e200_host_add(&host, &e200_term_host_app, &term_app);
        /* The calculator starts empty and is never kept in a screenshot. */
        static e200_calc_app calc_app;
        e200_calc_app_init(&calc_app, &cfg->profile);
        /* The Solver's equations are a file of the vault, as notes are. */
        static char eqn_file[E200_PATH_MAX];
        if (e200_path_join(eqn_file, sizeof eqn_file, cfg->root, "calc/equations.txt"))
            e200_calc_app_set_solver_file(&calc_app, eqn_file);
        static char cflow_file[E200_PATH_MAX], stat_file[E200_PATH_MAX];
        if (e200_path_join(cflow_file, sizeof cflow_file, cfg->root, "calc/cashflow.txt") &&
            e200_path_join(stat_file, sizeof stat_file, cfg->root, "calc/stat.txt"))
            e200_calc_app_set_list_files(&calc_app, cflow_file, stat_file);
        e200_host_add(&host, &e200_calc_host_app, &calc_app);
        /* Filer on the root given; the room left is not shown, so that a
         * screenshot does not depend on the disk. */
        static e200_filer_app filer_app;
        e200_filer_app_init(&filer_app, &cfg->profile, &host, cfg->root);
        /* No SSH, as for the terminal; the hosts are listed for Connect. */
        e200_filer_app_set_ssh(&filer_app, NULL, NULL, NULL, cfg->ssh_config);
        e200_host_add(&host, &e200_filer_host_app, &filer_app);
        e200_app_set_remote(&app, e200_filer_app_notes(&filer_app));
        /* Setup on the file the simulator reads (none with --no-config). */
        static e200_setup_app setup_app;
        e200_setup_app_init(&setup_app, &cfg->profile, cfg->settings);
        e200_setup_app_set_clock(&setup_app, e200_hal_unix_time, e200_hal_set_time);
        /* Listed as in the window; the image saved is never turned. */
        e200_setup_app_set_rotation(&setup_app, e200_hal_display_rotation);
        e200_setup_app_set_levels(&setup_app, e200_hal_brightness, e200_hal_volume);
        e200_setup_app_set_ble(&setup_app, e200_hal_ble_kbd_state, e200_hal_ble_kbd_forget,
                               e200_hal_ble_kbd_pair);
        e200_setup_app_set_firmware(&setup_app, e200_hal_firmware());
        e200_host_add(&host, &e200_setup_host_app, &setup_app);
        static e200_launcher launcher;
        e200_launcher_init(&launcher, &host, &cfg->profile, e200_launcher_device_status);
        e200_launcher_set_owner(&launcher, owner);
        e200_host_add(&host, &e200_launcher_host_app, &launcher);
        /* The capture box; a capture saved by the keys goes into the root's
         * .esp200/captures, as a save goes into the note. Nothing is sent. */
        static e200_capture_app capture_app;
        e200_capture_app_init(&capture_app, &cfg->profile, cfg->root);
        e200_capture_app_set_env(&capture_app, e200_hal_unix_time, e200_hal_millis, e200_hal_random,
                                 "", "esp200-sim");
        e200_capture_app_set_japanese(&capture_app, kkc);
        e200_host_add(&host, &e200_capture_host_app, &capture_app);
        /* A reader with no key: its keys and labels show, nothing is sent. */
        static e200_settings mute;
        e200_settings_defaults(&mute);
        e200_reader *reader = e200_reader_new(&mute, e200_hal_speaker());
        e200_app_set_reader(&app, reader);
        /* Completion is set up only for a script that waits for it, so that
         * other screenshots never touch the network. */
        e200_complete *ai = NULL;
        bool waits = false;
        for (size_t i = 0; i < keys->count; i++) waits |= keys->items[i].key == E200_KEY_NONE;
        if (waits) {
            static e200_settings settings;
            e200_settings_read(&settings, cfg->settings);
            e200_net_set_tls(e200_hal_tls());
            ai = settings.complete ? e200_complete_new(&settings) : NULL;
            e200_app_set_completion(&app, ai, settings.complete_delay_ms);
            /* A question in the conversation pane goes to the Hub too. */
            e200_app_set_chat(&app, settings.hub_url, settings.hub_key, e200_hal_unix_time,
                              e200_hal_random);
            memset(&settings, 0, sizeof settings);
            if (!ai) fprintf(stderr, "note: completion is not set up, so Wait does nothing\n");
        }
        size_t done = 0;
        for (; done < keys->count; done++) {
            if (keys->items[done].key == E200_KEY_NONE)
                wait_for_suggestion(&host);
            else if (e200_lock_key(&lock, &keys->items[done], clock_ms()))
                continue;
            else if (!e200_host_handle_key(&host, &keys->items[done]))
                break;
        }
        if (done < keys->count)
            fprintf(stderr, "note: the editor quit at key %zu of %zu\n", done + 1, keys->count);
        e200_indicator_update(&cfg->net, 0);
        e200_ble_kbd_state kbd;
        e200_indicator_keyboard(e200_hal_ble_kbd_state(&kbd) && kbd.connected);
        if (e200_lock_locked(&lock))
            e200_lock_render(&lock, &fb, clock_ms());
        else
            e200_host_render(&host, &fb);
        e200_lock_wipe(&lock);
        e200_app_close(&app);
        e200_term_app_close(&term_app);
        e200_filer_app_close(&filer_app);
        e200_capture_app_close(&capture_app);
        e200_complete_free(ai);
        e200_reader_free(reader);
        e200_kkc_free(kkc);
        e200_dict_close(dict);
    }

    /* PNG with the screen's shades or colours; anything else a PBM in
     * black and white, the greys as the boards' patterns. */
    int rc = 1;
    size_t n = strlen(out);
    if (n > 4 && strcasecmp(out + n - 4, ".png") == 0) {
        rc = e200_png_write(&fb, out) == 0 ? 0 : 1;
        if (rc) fprintf(stderr, "failed to write %s\n", out);
    } else {
        FILE *f = fopen(out, "wb");
        if (!f) {
            perror(out);
        } else {
            rc = e200_fb_write_pbm(&fb, f) == 0 ? 0 : 1;
            if (fclose(f) != 0) rc = 1;
            if (rc) fprintf(stderr, "failed to write %s\n", out);
        }
    }
    free(storage);
    return rc;
}

/* Where the settings file is when --config does not say: in the user's
 * configuration folder, never in the vault. Returns NULL if that cannot be
 * worked out. */
static const char *config_file(char *path, size_t cap, const char *name)
{
    const char *base = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    int n = -1;
    if (base && *base)
        n = snprintf(path, cap, "%s/esp200/%s", base, name);
    else if (home && *home)
        n = snprintf(path, cap, "%s/.config/esp200/%s", home, name);
    return (n > 0 && (size_t)n < cap) ? path : NULL;
}

static const char *default_settings(void)
{
    static char path[1024];
    return config_file(path, sizeof path, "settings.env");
}

/* SSH host aliases, beside the settings. */
static const char *default_ssh_config(void)
{
    static char path[1024];
    return config_file(path, sizeof path, "ssh_config");
}

/* The simulator's own data folder, where the dictionary and the remembered
 * conversions are when no option says otherwise. Returns false if it
 * cannot be worked out. */
static bool data_file(char *path, size_t cap, const char *name)
{
    const char *base = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    int n = -1;
    if (base && *base)
        n = snprintf(path, cap, "%s/esp200/%s", base, name);
    else if (home && *home)
        n = snprintf(path, cap, "%s/.local/share/esp200/%s", home, name);
    return n > 0 && (size_t)n < cap;
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* The dictionary to use when --dict does not say: the one in the data
 * folder, or else the one this build made. NULL if there is neither. */
static const char *default_dict(void)
{
    static char path[1024];
    if (data_file(path, sizeof path, "dict.bin") && file_exists(path)) return path;
#ifdef E200_SIM_DICT
    if (file_exists(E200_SIM_DICT)) return E200_SIM_DICT;
#endif
    return NULL;
}

/* The smoothed fonts when --fonts does not say: the data folder's, or
 * else the ones this build made. NULL if there are neither. */
static const char *default_fonts(void)
{
    static char path[1024];
    if (data_file(path, sizeof path, "fonts.bin") && file_exists(path)) return path;
#ifdef E200_SIM_FONTS
    if (file_exists(E200_SIM_FONTS)) return E200_SIM_FONTS;
#endif
    return NULL;
}

/* Read a fonts file and offer its sizes (font.h). It stays loaded until
 * the simulator exits. A file that cannot be read or is refused leaves
 * the bitmap fonts, with a word on stderr. */
static void use_fonts(const char *path)
{
    static e200_fonts fonts;
    static void *blob;
    if (!path) return;
    FILE *f = fopen(path, "rb");
    long len = -1;
    if (f && fseek(f, 0, SEEK_END) == 0) len = ftell(f);
    if (f && len > 0 && fseek(f, 0, SEEK_SET) == 0) {
        blob = malloc((size_t)len); /* aligned for any type, as the loader needs */
        if (blob && fread(blob, 1, (size_t)len, f) != (size_t)len) {
            free(blob);
            blob = NULL;
        }
    }
    if (f) fclose(f);
    if (!blob || e200_fonts_load(&fonts, blob, (size_t)len, E200_FONTS_CHECK_CRC, 0) != 0) {
        fprintf(stderr, "warning: %s: %s; only the bitmap fonts\n", path,
                blob ? "not a fonts file this build reads" : "cannot read it");
        free(blob);
        blob = NULL;
        return;
    }
    e200_font_use(&fonts);
}

/* The file holds an API key, so say so if other users can read it. */
static void check_settings_mode(const char *path)
{
    struct stat st;
    if (path && stat(path, &st) == 0 && (st.st_mode & (S_IRWXG | S_IRWXO)))
        fprintf(stderr, "warning: %s can be read by other users; run: chmod 600 %s\n", path,
                path);
}

/* Parse a whole decimal number. Returns false on anything else. */
static bool parse_int(const char *s, int *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < -1000000 || v > 1000000) return false;
    *out = (int)v;
    return true;
}

/* --net WIFI[:DBM][,TAILNET]. Returns false on anything else. */
static bool parse_net(const char *spec, e200_net_status *out)
{
    static const char *const wifi[] = {"none", "off", "connecting", "lost", "up"};
    static const char *const tail[] = {"none", "joining", "up", "failed"};
    char buf[64];
    if (strlen(spec) >= sizeof buf) return false;
    strcpy(buf, spec);
    char *comma = strchr(buf, ',');
    if (comma) *comma++ = '\0';
    char *colon = strchr(buf, ':');
    if (colon) *colon++ = '\0';
    e200_net_status n = {E200_WIFI_NONE, -50, E200_TAILNET_NONE};
    size_t i;
    for (i = 0; i < sizeof wifi / sizeof wifi[0] && strcmp(buf, wifi[i]) != 0; i++) {}
    if (i == sizeof wifi / sizeof wifi[0]) return false;
    n.wifi = (e200_wifi_state)i;
    if (colon && (!parse_int(colon, &n.rssi) || n.rssi > 0 || n.rssi < -120)) return false;
    if (comma) {
        for (i = 0; i < sizeof tail / sizeof tail[0] && strcmp(comma, tail[i]) != 0; i++) {}
        if (i == sizeof tail / sizeof tail[0]) return false;
        n.tailnet = (e200_tailnet_state)i;
    }
    *out = n;
    return true;
}

int main(int argc, char **argv)
{
    sim_config cfg = {.scale = 2, .root = ".", .exit_after_ms = 0};
    cfg.settings = default_settings();
    cfg.net = (e200_net_status){E200_WIFI_UP, -50, E200_TAILNET_NONE};
    cfg.ssh_config = default_ssh_config();
    cfg.dict = default_dict();
    const char *fonts = default_fonts();
    bool learn_set = false, known_set = false, session_set = false;
    const char *display = "640x200";
    const char *shot = NULL;
    const char *script = NULL;
    const char *file = NULL;
    bool demo = false;
    int font_px = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(a, "--list") == 0) {
            list_profiles();
            return 0;
        } else if (strcmp(a, "--demo") == 0) {
            demo = true;
        } else if (strcmp(a, "--colour") == 0 || strcmp(a, "--color") == 0) {
            if (e200_fb_use_format(E200_FB_FORMAT_RGB565) != 0) {
                fprintf(stderr, "this build has no full-colour framebuffer\n");
                return 2;
            }
        } else if (strcmp(a, "--display") == 0 && v) {
            display = v;
            i++;
        } else if (strcmp(a, "--font") == 0 && v) {
            if (!parse_int(v, &font_px) || font_px > E200_FONT_BITMAP_MAX ||
                !e200_font_by_px(font_px)) {
                fprintf(stderr, "--font must be 8, 10, 12, 14 or 16\n");
                return 2;
            }
            i++;
        } else if (strcmp(a, "--scale") == 0 && v) {
            if (!parse_int(v, &cfg.scale) || cfg.scale < 1 || cfg.scale > 8) {
                fprintf(stderr, "--scale must be between 1 and 8\n");
                return 2;
            }
            i++;
        } else if (strcmp(a, "--root") == 0 && v) {
            cfg.root = v;
            i++;
        } else if (strcmp(a, "--config") == 0 && v) {
            cfg.settings = v;
            i++;
        } else if (strcmp(a, "--no-config") == 0) {
            cfg.settings = NULL;
        } else if (strcmp(a, "--dict") == 0 && v) {
            cfg.dict = v;
            i++;
        } else if (strcmp(a, "--no-dict") == 0) {
            cfg.dict = NULL;
        } else if (strcmp(a, "--fonts") == 0 && v) {
            fonts = v;
            i++;
        } else if (strcmp(a, "--no-fonts") == 0) {
            fonts = NULL;
        } else if (strcmp(a, "--learn") == 0 && v) {
            cfg.learn = v;
            learn_set = true;
            i++;
        } else if (strcmp(a, "--no-learn") == 0) {
            cfg.learn = NULL;
            learn_set = true;
        } else if (strcmp(a, "--session") == 0 && v) {
            cfg.session = v;
            session_set = true;
            i++;
        } else if (strcmp(a, "--no-session") == 0) {
            cfg.session = NULL;
            session_set = true;
        } else if (strcmp(a, "--ssh-config") == 0 && v) {
            cfg.ssh_config = v;
            i++;
        } else if (strcmp(a, "--known-hosts") == 0 && v) {
            cfg.known_hosts = v;
            known_set = true;
            i++;
        } else if (strcmp(a, "--screenshot") == 0 && v) {
            shot = v;
            i++;
        } else if (strcmp(a, "--keys") == 0 && v) {
            script = v;
            i++;
        } else if (strcmp(a, "--net") == 0 && v) {
            if (!parse_net(v, &cfg.net)) {
                fprintf(stderr, "--net takes WIFI[:DBM][,TAILNET], such as up:-70,joining\n");
                return 2;
            }
            i++;
        } else if (strcmp(a, "--exit-after-ms") == 0 && v) {
            if (!parse_int(v, &cfg.exit_after_ms) || cfg.exit_after_ms < 1) {
                fprintf(stderr, "--exit-after-ms must be a positive number\n");
                return 2;
            }
            i++;
        } else if (a[0] != '-' && !file) {
            file = a;
        } else {
            fprintf(stderr, "unknown or incomplete option: %s\n\n", a);
            usage(argv[0]);
            return 2;
        }
    }

    if (!e200_profile_parse(display, &cfg.profile)) {
        fprintf(stderr, "unknown display '%s'; use --list or WIDTHxHEIGHT\n", display);
        return 2;
    }
    if (cfg.profile.width > 1024 || cfg.profile.height > 768) {
        fprintf(stderr, "display is larger than the supported 1024x768\n");
        return 2;
    }
    if (font_px) cfg.profile.default_font_px = (uint8_t)font_px;
    if (demo && file) {
        fprintf(stderr, "--demo does not take a file\n");
        return 2;
    }

    char fallback[1024];
    if (!demo && !file) {
        int n = snprintf(fallback, sizeof fallback, "%s/untitled.md", cfg.root);
        if (n < 0 || (size_t)n >= sizeof fallback) {
            fprintf(stderr, "--root is too long\n");
            return 2;
        }
        file = fallback;
    }

    check_settings_mode(cfg.settings);
    use_fonts(fonts);

    sim_set_net(&cfg.net);
    /* Without --screenshot the keys are pressed in the window's run. */
    static key_list run_keys;
    if (script && !shot) {
        if (!parse_keys(script, &run_keys)) return 2;
        cfg.script = run_keys.items;
        cfg.script_count = run_keys.count;
    }
    if (shot) {
        key_list keys = {0};
        if (script && !parse_keys(script, &keys)) {
            free(keys.items);
            return 2;
        }
        int rc = screenshot(&cfg, demo, file, shot, &keys);
        free(keys.items);
        return rc;
    }

    /* Remembered conversions go to the data folder, which is made here if
     * it is missing. A screenshot run never gets here, so it leaves the
     * user's file alone unless --learn names one. */
    static char learn_path[1024], learn_dir[1024];
    if (!learn_set && !demo && data_file(learn_dir, sizeof learn_dir, "") &&
        data_file(learn_path, sizeof learn_path, "learn.tsv")) {
        mkdir(learn_dir, 0700); /* fails harmlessly if it exists or cannot be made */
        cfg.learn = learn_path;
    }
    static char known_path[1024];
    if (!known_set && !demo && data_file(learn_dir, sizeof learn_dir, "") &&
        data_file(known_path, sizeof known_path, "known_hosts")) {
        mkdir(learn_dir, 0700);
        cfg.known_hosts = known_path;
    }

    /* One session per vault, since it names its note relative to the
     * vault: session-<hash of the vault's real path>.txt. */
    static char session_path[1024];
    char real_root[4096];
    if (!session_set && !demo && realpath(cfg.root, real_root) &&
        data_file(learn_dir, sizeof learn_dir, "")) {
        uint32_t h = 2166136261u;
        for (const char *c = real_root; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
        char name[32];
        snprintf(name, sizeof name, "session-%08x.txt", (unsigned)h);
        if (data_file(session_path, sizeof session_path, name)) {
            mkdir(learn_dir, 0700);
            cfg.session = session_path;
        }
    }

    if (!sim_init(&cfg)) {
        sim_shutdown();
        return 1;
    }
    int rc = demo ? e200_demo_run() : e200_app_run(file);
    sim_shutdown();
    return rc;
}
