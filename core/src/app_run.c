#define _POSIX_C_SOURCE 200809L /* setenv, tzset */
/* The main loop: the editor and the terminal on the app host. Kept apart from app_editor.c so that programs which
 * only render (tests, screenshots) do not need a hardware layer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/app.h"
#include "e200/font.h"
#include "e200/calc_app.h"
#include "e200/capture_app.h"
#include "e200/datefmt.h"
#include "e200/lock.h"
#include "e200/recorder.h"
#include "e200/dict.h"
#include "e200/filer_app.h"
#include "e200/fs.h"
#include "e200/host.h"
#include "e200/indicator.h"
#include "e200/kkc.h"
#include "e200/launcher.h"
#include "e200/net.h"
#include "e200/settings.h"
#include "e200/setup_app.h"
#include "e200/speech.h"
#include "e200/term_app.h"

/* The longest the screen waits while keys are taken. */
#define BATCH_MS 100

static e200_app app;
static e200_term_app term_app;
static e200_calc_app calc_app;
static e200_filer_app filer_app;
static e200_capture_app capture_app;
static e200_setup_app setup_app;
static e200_host host;
static e200_launcher launcher;
static e200_lock lock;
static char owner_line[2 * E200_OWNER_MAX + 4];
static e200_fb fb; /* the panel's size, taken once for a whole run */
static uint8_t *fb_storage;
static e200_complete *ai;
static e200_reader *reader;
static e200_dict *dict;
static e200_kkc *kkc;
/* A panel that keeps its picture while the device sleeps (e-paper)
 * shows the sleep in the status row (indicator.h); others go dark. */
static bool keeps_picture;

/* The owner's name and how to reach them, on one line for the launcher. */
static void make_owner_line(const e200_settings *s)
{
    const char *name = s->owner[0], *contact = s->owner[1];
    snprintf(owner_line, sizeof owner_line, "%s%s%s", name, name[0] && contact[0] ? "  " : "",
             contact);
}

/* The screen: the lock's while it asks, else the app's. The display is
 * told when that changes from one to another (e200_hal_display_new_screen). */
static void draw(void)
{
    static int shown = -2; /* the app in front at the last draw, -1 the lock */
    int now = e200_lock_locked(&lock) ? -1 : host.front;
    if (shown != -2 && now != shown) e200_hal_display_new_screen();
    shown = now;
    if (e200_lock_locked(&lock))
        e200_lock_render(&lock, &fb, e200_hal_millis());
    else
        e200_host_render(&host, &fb);
    e200_hal_display_flush(&fb, e200_fb_take_dirty(&fb));
}

/* Ctrl+Alt+'+' and Ctrl+Alt+'-' make the display brighter and dimmer, in
 * any app and dialog, after the HP 200LX's ON with + and - (Ctrl+Alt
 * stands in for ON, which this keyboard has not got). '=' and '_' count
 * too, as a chord's character comes without Shift. True if `ev` was one. */
static bool brightness_key(const e200_key_event *ev)
{
    const uint8_t both = E200_MOD_CTRL | E200_MOD_ALT;
    if (ev->key != E200_KEY_CHAR || (ev->mods & both) != both) return false;
    int delta = 0;
    if (ev->ch == '+' || ev->ch == '=') delta = 1;
    if (ev->ch == '-' || ev->ch == '_') delta = -1;
    if (delta == 0) return false;
    e200_hal_brightness(delta);
    return true;
}

/* Ctrl+Alt+Up and Ctrl+Alt+Down make the sound louder and softer, beside
 * the brightness keys. The badge in the corner says the level, and a short
 * tone sounds at it (e200_hal_volume). True if `ev` was one. */
static bool volume_key(const e200_key_event *ev)
{
    const uint8_t both = E200_MOD_CTRL | E200_MOD_ALT;
    if ((ev->key != E200_KEY_UP && ev->key != E200_KEY_DOWN) || (ev->mods & both) != both)
        return false;
    int level = e200_hal_volume(ev->key == E200_KEY_UP ? 1 : -1);
    char text[24];
    if (level > 0) snprintf(text, sizeof text, "Volume %d/%d", level, E200_VOLUME_MAX);
    else snprintf(text, sizeof text, "%s", level == 0 ? "Sound off" : "No speaker");
    e200_capture_app_badge(&capture_app, text);
    return true;
}

/* Ctrl+Alt+R clears the traces on an e-paper panel, in any app and dialog
 * (e200_hal_display_refresh); the ESPuur200 keyboards send it for Fn+Space.
 * True if `ev` was it. */
static bool refresh_key(const e200_key_event *ev)
{
    const uint8_t both = E200_MOD_CTRL | E200_MOD_ALT;
    return ev->key == E200_KEY_CHAR && (ev->mods & both) == both &&
           (ev->ch == 'r' || ev->ch == 'R');
}

void e200_launcher_device_status(e200_launcher_status *out)
{
    memset(out, 0, sizeof *out);
    out->time = e200_hal_unix_time();
    out->battery = e200_hal_battery(&out->charging);
    e200_hal_net_status(&out->net);
    out->has_net = true;
    out->has_memory = e200_hal_memory(&out->free_bytes, &out->total_bytes);
}

/* Settings saved are read at start: keep every app's state, then restart. */
static void restart(void *ctx)
{
    e200_host_checkpoint(ctx);
    e200_hal_restart();
}

/* The editor's dictation is the capture app's (the states are the same). */
static bool dict_start(void *ctx, const char *where)
{
    return e200_capture_app_dictate(ctx, where);
}

static void dict_stop(void *ctx)
{
    e200_capture_app_dictate_stop(ctx);
}

static int dict_poll(void *ctx, char **text, char *why, size_t why_cap)
{
    return (int)e200_capture_app_dictation(ctx, text, why, why_cap);
}

/* Filer asks whether the editor has unsaved changes to a note (rnote.h). */
static bool editing(void *ctx, const char *path)
{
    return e200_app_editing(ctx, path);
}

/* The dictionary the target names, or none. */
static e200_dict *open_dict(void)
{
    unsigned blocks, rows;
    e200_hal_dict_cache(&blocks, &rows);
    return e200_dict_open_cached(e200_hal_dict_file(), blocks, rows);
}

bool e200_app_start(const char *path)
{
    const e200_display_profile *profile = e200_hal_display_profile();
    if (!profile) return false;
    size_t need = e200_fb_storage_size(profile->width, profile->height);
    fb_storage = need ? malloc(need) : NULL;
    if (!fb_storage ||
        e200_fb_init(&fb, fb_storage, need, profile->width, profile->height) != 0) {
        free(fb_storage);
        return false;
    }

    const char *root = e200_hal_storage_root();
    char fallback[E200_PATH_MAX];
    bool asked = path != NULL;
    if (!path) {
        if (!e200_path_join(fallback, sizeof fallback, root, "untitled.md")) {
            free(fb_storage);
            return false;
        }
        path = fallback;
    }
    if (!e200_app_open(&app, profile, root, path)) {
        fprintf(stderr, "%s: %s\n", path, app.msg);
        free(fb_storage);
        return false;
    }

    /* Completion is there when the settings hold an API key. */
    static e200_settings settings;
    e200_settings_read(&settings, e200_hal_settings_file());
    e200_net_set_tls(e200_hal_tls());
    /* The launcher's clock in the time zone the settings give. */
    if (settings.tz[0]) {
        setenv("TZ", settings.tz, 1);
        tzset();
    }
    /* Dates and times as Setup has them (datefmt.h), the power timeouts,
     * and the lock, which asks at once when there is a password. */
    e200_date_style style = E200_DF_ISO;
    e200_datefmt_parse_style(settings.date_format, &style);
    e200_datefmt_set(style, settings.clock_12h);
    e200_hal_power_timeouts(settings.screen_off_s, settings.standby_min);
    e200_hal_ink_style(settings.ink_soft ? E200_INK_SOFT : E200_INK_CRISP);
    e200_hal_display_rotation(settings.rotation);
    e200_font_set_smooth16(settings.font_smooth);
    e200_lock_init(&lock, profile, &settings, e200_hal_unix_time, e200_hal_millis());
    make_owner_line(&settings);
    ai = settings.complete ? e200_complete_new(&settings) : NULL;
    e200_app_set_completion(&app, ai, settings.complete_delay_ms);
    app.wrap_cols = settings.wrap_column;

    /* The terminal, on Ctrl+F10. */
    e200_term_app_init(&term_app, profile, e200_hal_ssh(), settings.ssh_host, settings.ssh_key,
                       e200_hal_known_hosts_file());
    e200_term_app_set_aliases(&term_app, e200_hal_ssh_config_file());
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &term_app);
    e200_calc_app_init(&calc_app, profile);
    e200_calc_app_set_file(&calc_app, e200_hal_calc_file());
    /* The Solver's equations, on the card where Notes can open them. */
    static char eqn_file[E200_PATH_MAX];
    if (root && e200_path_join(eqn_file, sizeof eqn_file, root, "calc/equations.txt"))
        e200_calc_app_set_solver_file(&calc_app, eqn_file);
    /* Cash Flows' and List Stat's lists, there too. */
    static char cflow_file[E200_PATH_MAX], stat_file[E200_PATH_MAX];
    if (root && e200_path_join(cflow_file, sizeof cflow_file, root, "calc/cashflow.txt") &&
        e200_path_join(stat_file, sizeof stat_file, root, "calc/stat.txt"))
        e200_calc_app_set_list_files(&calc_app, cflow_file, stat_file);
    /* Currency's rates from the net (a copy: the settings are wiped below). */
    static char fx_url[E200_SETTING_MAX];
    snprintf(fx_url, sizeof fx_url, "%s", settings.fx_url);
    e200_calc_app_set_fx_url(&calc_app, fx_url);
    e200_host_add(&host, &e200_calc_host_app, &calc_app);
    e200_fs_local_free = e200_hal_storage_free;
    e200_filer_app_init(&filer_app, profile, &host, root);
    e200_filer_app_set_ssh(&filer_app, e200_hal_ssh(), settings.ssh_key,
                           e200_hal_known_hosts_file(), e200_hal_ssh_config_file());
    e200_host_add(&host, &e200_filer_host_app, &filer_app);
    /* Notes on a server: the editor saves their copies, Filer sends them. */
    e200_app_set_remote(&app, e200_filer_app_notes(&filer_app));
    e200_filer_app_set_editing(&filer_app, editing, &app);
    /* Setup, after the apps with app keys (it takes none). */
    e200_setup_app_init(&setup_app, profile, e200_hal_settings_file());
    if (e200_hal_can_restart()) e200_setup_app_set_restart(&setup_app, restart, &host);
    e200_setup_app_set_clock(&setup_app, e200_hal_unix_time, e200_hal_set_time);
    e200_setup_app_set_ink(&setup_app, e200_hal_ink_style);
    e200_setup_app_set_rotation(&setup_app, e200_hal_display_rotation);
    e200_setup_app_set_levels(&setup_app, e200_hal_brightness, e200_hal_volume);
    e200_setup_app_set_ble(&setup_app, e200_hal_ble_kbd_state, e200_hal_ble_kbd_forget,
                           e200_hal_ble_kbd_pair);
    e200_setup_app_set_firmware(&setup_app, e200_hal_firmware());
    e200_host_add(&host, &e200_setup_host_app, &setup_app);
    e200_launcher_init(&launcher, &host, profile, e200_launcher_device_status);
    e200_launcher_set_owner(&launcher, owner_line);
    e200_host_add(&host, &e200_launcher_host_app, &launcher);
    /* The capture box, over any app by the capture key (capture_app.h). */
    e200_capture_app_init(&capture_app, profile, root);
    e200_capture_app_set_env(&capture_app, e200_hal_unix_time, e200_hal_millis, e200_hal_random,
                             settings.tz, settings.device[0] ? settings.device : settings.tailnet_name);
    e200_capture_app_set_hub(&capture_app, settings.hub_url, settings.hub_key);
    e200_capture_app_set_audio(&capture_app, e200_hal_audio());
    e200_recorder_stack_hint = e200_hal_slow_stacks;
    e200_host_add(&host, &e200_capture_host_app, &capture_app);
    static const e200_app_dictation dictation = {&capture_app, dict_start, dict_stop, dict_poll};
    e200_app_set_dictation(&app, &dictation);
    /* Reading aloud, where there is a speaker. */
    reader = e200_reader_new(&settings, e200_hal_speaker());
    e200_speech_stack_hint = e200_hal_slow_stacks;
    e200_app_set_reader(&app, reader);
    /* The conversation with Hermes beside the note, through the Hub. */
    e200_app_set_chat(&app, settings.hub_url, settings.hub_key, e200_hal_unix_time,
                      e200_hal_random);
    memset(&settings, 0, sizeof settings); /* the client has its own copy */

    /* Japanese input. Without a dictionary it still gives kana. */
    dict = open_dict();
    kkc = e200_kkc_new(dict);
    if (kkc) e200_kkc_set_learn_file(kkc, e200_hal_learn_file());
    e200_app_set_japanese(&app, kkc);
    e200_term_app_set_japanese(&term_app, kkc);
    e200_capture_app_set_japanese(&capture_app, kkc);
    e200_capture_app_resume(&capture_app);

    /* Back where the last run left off; unsaved text comes back even when
     * another note was asked for. */
    e200_app_set_session(&app, e200_hal_session_file());
    e200_app_resume(&app, asked);
    /* And to the app that was in front, unless a note was asked for. */
    e200_host_set_front_file(&host, e200_hal_front_file());
    if (!asked) e200_host_resume(&host);

    e200_net_status net;
    e200_hal_net_status(&net);
    e200_indicator_update(&net, e200_hal_millis());
    e200_ble_kbd_state kbd;
    e200_indicator_keyboard(e200_hal_ble_kbd_state(&kbd) && kbd.connected);
    draw();
    keeps_picture = (profile->flags & E200_DISPLAY_SLOW_REFRESH) != 0;
    return true;
}

bool e200_app_add_dict(void)
{
    if (dict || !kkc) return true;
    e200_dict *d = open_dict();
    if (!d) return true;
    if (!e200_kkc_set_dict(kkc, d)) {
        e200_dict_close(d);
        return false;
    }
    dict = d;
    return true;
}

bool e200_app_save_session(void)
{
    return e200_host_checkpoint(&host);
}

bool e200_app_step(void)
{
    /* Wake often only while a suggestion is due or arriving. */
    e200_key_event ev;
    bool redraw = false;
    bool quit = false;
    bool refresh = false;
    if (e200_hal_key_wait(&ev, e200_host_wants_tick(&host) ? 20 : 250)) {
        /* Keys that came in while the last screen was drawn are all
         * taken before the next one, so the editor keeps up with any
         * rate of typing: drawing takes longer than a key. The limit
         * keeps the screen moving through a long run of keys. */
        uint64_t until = e200_hal_millis() + BATCH_MS;
        do {
            if (brightness_key(&ev) || volume_key(&ev)) continue;
            if (refresh_key(&ev)) {
                refresh = true;
                continue;
            }
            if (e200_lock_key(&lock, &ev, e200_hal_millis())) continue;
            if (!e200_host_handle_key(&host, &ev)) {
                quit = true;
                break;
            }
        } while (e200_hal_millis() < until && e200_hal_key_wait(&ev, 0));
        redraw = true;
    }
    if (quit) return false;
    if (e200_host_tick(&host, e200_hal_millis(), e200_hal_net_state() == E200_NET_UP))
        redraw = true;
    if (e200_lock_tick(&lock, e200_hal_millis())) redraw = true;
    /* A locked device keeps quiet about the note. */
    if (reader && e200_lock_locked(&lock)) e200_reader_stop(reader);
    /* The status row's network icons (indicator.h). */
    e200_net_status net;
    e200_ble_kbd_state kbd;
    e200_hal_net_status(&net);
    if (e200_indicator_update(&net, e200_hal_millis())) redraw = true;
    if (e200_indicator_keyboard(e200_hal_ble_kbd_state(&kbd) && kbd.connected)) redraw = true;
    /* Short idle's icon: drawn now, and the target puts the panel to
     * sleep at the next wait, so the glass keeps it. */
    if (keeps_picture &&
        e200_indicator_power(e200_hal_power_idle() ? E200_POWER_IDLE : E200_POWER_AWAKE))
        redraw = true;
    /* Deep standby: the session first, with the cursor where it is;
     * then, on a panel that keeps its picture, the standby icon, which
     * the target puts on the glass before its supplies go off. When
     * the target stays on (the write failed), the editor goes on and
     * says why. */
    if (e200_hal_power_down_due()) {
        e200_reader_stop(reader);
        const bool saved = e200_host_checkpoint(&host);
        if (saved && keeps_picture && e200_indicator_power(E200_POWER_STANDBY)) draw();
        e200_hal_power_down(saved);
        if (keeps_picture)
            e200_indicator_power(e200_hal_power_idle() ? E200_POWER_IDLE : E200_POWER_AWAKE);
        redraw = true;
    }
    if (redraw) draw();
    /* After the draw, so that it takes the keys before it along. */
    if (refresh) e200_hal_display_refresh();
    return true;
}

void e200_app_stop(void)
{
    e200_calc_app_save(&calc_app);
    e200_app_close(&app);
    e200_term_app_close(&term_app);
    e200_filer_app_close(&filer_app);
    e200_capture_app_close(&capture_app);
    e200_setup_app_close(&setup_app);
    e200_lock_wipe(&lock);
    e200_complete_free(ai);
    e200_reader_free(reader);
    e200_kkc_free(kkc);
    e200_dict_close(dict);
    free(fb_storage);
    ai = NULL;
    reader = NULL;
    kkc = NULL;
    dict = NULL;
    fb_storage = NULL;
}

int e200_app_run(const char *path)
{
    if (!e200_app_start(path)) return 1;
    while (e200_app_step()) {}
    e200_app_stop();
    return 0;
}
