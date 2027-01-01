#define _POSIX_C_SOURCE 200809L /* localtime_r */
/* The Setup app (setup_app.h): a list of settings, edited in boxes,
 * written back to the settings file by e200_settings_update. */
#include "e200/setup_app.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/datefmt.h"
#include "e200/font.h"
#include "e200/hal.h" /* the e-paper styles only: the app calls no hardware */
#include "e200/tzones.h"
#include "e200/grid.h"
#include "e200/layout.h"

/* ---- What is listed --------------------------------------------------------- */

typedef enum {
    I_HEAD,   /* a heading, never chosen */
    I_WIFI,   /* a network: its name, and its password as a secret */
    I_CHOICE, /* one of a few values, stepped through */
    I_TEXT,   /* a line of text */
    I_SECRET, /* a key: never shown, only replaced or cleared */
    I_CLOCK,  /* the clock itself, set at once: not in the file */
    I_LEVEL,  /* brightness or volume, stepped at once: not in the file */
    I_BLE,    /* the Bluetooth keyboard, acted on at once: not in the file */
    I_VERSION, /* the firmware's version, only shown */
    I_BUILT    /* the day it was built, only shown */
} item_kind;

typedef struct {
    item_kind kind;
    const char *label;
    const char *key;            /* the name in the file; for a network its number */
    const char *const *values;  /* a choice's values in the file, NULL at the end */
    const char *const *names;   /* and as shown */
    const char *dflt;           /* shown for an empty text, or NULL: "Not set" */
    const char *hint;           /* why a value was refused; for a secret what it is */
} item;

static const char *const kbd_values[] = {"us", "jis", NULL};
static const char *const kbd_names[] = {"US", "JIS"};
static const char *const src_values[] = {"", "any", "i2c", "ble", "none", NULL};
static const char *const src_names[] = {"Default", "Any", "I2C", "BLE", "None"};
static const char *const switch_values[] = {"on", "off", NULL};
static const char *const switch_names[] = {"On", "Off"};
static const char *const date_values[] = {"YYYY-MM-DD", "YYYY/MM/DD", "DD/MM/YYYY", "MM/DD/YYYY",
                                          "DD.MM.YYYY", "DD-MMM-YYYY", NULL};
static const char *const time_values[] = {"24h", "12h", NULL};
static const char *const time_names[] = {"24 hour (14:03)", "12 hour (2:03 pm)"};
static const char *const off_values[] = {"30", "60", "120", "300", "600", "0", NULL};
static const char *const off_names[] = {"30 s", "1 min", "2 min", "5 min", "10 min", "Never"};
static const char *const standby_values[] = {"5", "15", "30", "60", "0", NULL};
static const char *const standby_names[] = {"5 min", "15 min", "30 min", "1 hour", "Never"};
static const char *const lock_values[] = {"0", "1", "5", "15", "30", "60", NULL};
static const char *const lock_names[] = {"At start only", "1 min", "5 min", "15 min", "30 min",
                                         "1 hour"};
static const char *const smooth_names[] = {"Smoothed", "Bitmap"};
static const char *const ink_values[] = {"crisp", "soft", NULL};
static const char *const ink_names[] = {"Crisp", "Soft"};
static const char *const rotation_values[] = {"0", "180", NULL};
static const char *const rotation_names[] = {"Normal", "Upside down"};

static const item items[] = {
    {I_HEAD, "Wi-Fi", NULL, NULL, NULL, NULL, NULL},
    {I_WIFI, "Network 1", "", NULL, NULL, NULL, NULL},
    {I_WIFI, "Network 2", "_2", NULL, NULL, NULL, NULL},
    {I_WIFI, "Network 3", "_3", NULL, NULL, NULL, NULL},
    {I_WIFI, "Network 4", "_4", NULL, NULL, NULL, NULL},
    {I_HEAD, "Clock", NULL, NULL, NULL, NULL, NULL},
    {I_CLOCK, "Date, time", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "Date format", "E200_DATE_FORMAT", date_values, date_values, NULL, NULL},
    {I_CHOICE, "Time format", "E200_TIME_FORMAT", time_values, time_names, NULL, NULL},
    {I_TEXT, "Time zone", "E200_TZ", NULL, NULL, "UTC", "Not a POSIX TZ rule"},
    {I_HEAD, "Keyboard", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "Layout", "E200_KEYBOARD", kbd_values, kbd_names, NULL, NULL},
    {I_CHOICE, "Source", "E200_KEYBOARD_SOURCE", src_values, src_names, NULL, NULL},
    /* Listed only while the target has a Bluetooth keyboard running. */
    {I_BLE, "Bluetooth", NULL, NULL, NULL, NULL, NULL},
    {I_HEAD, "Power", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "Screen off", "E200_SCREEN_OFF", off_values, off_names, NULL, NULL},
    {I_CHOICE, "Standby", "E200_STANDBY", standby_values, standby_names, NULL, NULL},
    {I_HEAD, "Lock", NULL, NULL, NULL, NULL, NULL},
    {I_SECRET, "Password", "E200_PASSWORD", NULL, NULL, NULL, "password"},
    {I_CHOICE, "Lock after", "E200_LOCK_AFTER", lock_values, lock_names, NULL, NULL},
    {I_HEAD, "Owner", NULL, NULL, NULL, NULL, NULL},
    {I_TEXT, "Name", "E200_OWNER_NAME", NULL, NULL, NULL, "Too long"},
    {I_TEXT, "Contact", "E200_OWNER_CONTACT", NULL, NULL, NULL, "Too long"},
    {I_TEXT, "Note", "E200_OWNER_NOTE", NULL, NULL, NULL, "Too long"},
    {I_HEAD, "Completion", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "Completion", "E200_COMPLETE", switch_values, switch_names, NULL, NULL},
    {I_SECRET, "API key", "OPENROUTER_API_KEY", NULL, NULL, NULL, "key"},
    {I_TEXT, "Model", "E200_MODEL", NULL, NULL, E200_DEFAULT_MODEL, "Not a model name"},
    {I_HEAD, "Hub", NULL, NULL, NULL, NULL, NULL},
    {I_TEXT, "URL", "E200_HUB_URL", NULL, NULL, NULL, "Not a URL"},
    {I_SECRET, "Key", "E200_HUB_KEY", NULL, NULL, NULL, "key"},
    {I_HEAD, "Tailnet", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "Tailnet", "E200_TAILNET", switch_values, switch_names, NULL, NULL},
    {I_SECRET, "Auth key", "E200_TAILNET_AUTH_KEY", NULL, NULL, NULL, "key"},
    {I_TEXT, "Name", "E200_TAILNET_NAME", NULL, NULL, "esp200", "Letters, digits and -"},
    {I_HEAD, "Display", NULL, NULL, NULL, NULL, NULL},
    /* Listed only on a target that can change it. */
    {I_LEVEL, "Brightness", NULL, NULL, NULL, NULL, NULL},
    {I_CHOICE, "16-dot font", "E200_FONT_SMOOTH", switch_values, smooth_names, NULL, NULL},
    /* Listed only on a target that can turn its picture. */
    {I_CHOICE, "Rotation", "E200_ROTATION", rotation_values, rotation_names, NULL, NULL},
    /* Listed only on an e-paper target. */
    {I_CHOICE, "E-paper", "E200_INK", ink_values, ink_names, NULL, NULL},
    /* Listed, heading and all, only on a target with a speaker. */
    {I_HEAD, "Sound", NULL, NULL, NULL, NULL, NULL},
    {I_LEVEL, "Volume", NULL, NULL, NULL, NULL, NULL},
    {I_TEXT, "Voice model", "E200_TTS_MODEL", NULL, NULL, E200_DEFAULT_TTS_MODEL,
     "Not a model name"},
    {I_TEXT, "Voice", "E200_TTS_VOICE", NULL, NULL, E200_DEFAULT_TTS_VOICE, "Not a voice"},
    /* Listed, heading and all, only on a target that is a firmware. */
    {I_HEAD, "Firmware", NULL, NULL, NULL, NULL, NULL},
    {I_VERSION, "Version", NULL, NULL, NULL, NULL, NULL},
    {I_BUILT, "Built", NULL, NULL, NULL, NULL, NULL},
};
#define N_ITEMS ((int)(sizeof items / sizeof items[0]))

/* The cells before a value: the label's column. */
#define LABEL_COLS 12

/* What the app knows of an item. A secret's stored value is never here:
 * only whether there is one, and a new one typed. */
struct e200_setup_slot {
    char value[E200_SETTING_MAX];   /* a network's name, a choice's or a text's value */
    char secret[E200_DLG_TEXT_MAX]; /* a new key or password typed, not saved yet */
    bool set;                       /* a key or password is stored, or will be on saving */
    bool changed;                   /* the value (or the key) differs from the file */
    bool secret_changed;            /* a network's password differs from the file */
};

/* The boxes. */
enum { D_NONE, D_TEXT, D_SECRET, D_WIFI, D_QUIT, D_RESTART, D_CLOCK, D_BLE, D_BLE_FORGET };
/* What their buttons give. */
enum { B_OK = 1, B_CLEAR, B_YES, B_NO, B_RESTART, B_PAIR };

/* Menu commands. */
enum { SC_EDIT = 1, SC_SAVE, SC_REVERT, SC_LEAVE, SC_HELP, SC_HELP_HELP };

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static void set_msg(e200_setup_app *a, const char *msg)
{
    snprintf(a->msg, sizeof a->msg, "%s", msg);
}

void e200_setup_app_init(e200_setup_app *a, const e200_display_profile *profile,
                            const char *file)
{
    memset(a, 0, sizeof *a);
    a->profile = *profile;
    a->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    a->file = file;
    a->sel = 1;
    a->rows_shown = 1;
}

void e200_setup_app_set_ink(e200_setup_app *a, int (*ink)(int style))
{
    a->ink = ink;
}

void e200_setup_app_set_levels(e200_setup_app *a, int (*brightness)(int delta),
                               int (*volume)(int delta))
{
    a->brightness = brightness;
    a->volume = volume;
}

/* What steps an I_LEVEL row, or NULL where the target has no such thing. */
static int (*level_of(const e200_setup_app *a, const item *it))(int)
{
    int (*f)(int) = strcmp(it->label, "Volume") == 0 ? a->volume : a->brightness;
    return f && f(0) >= 0 ? f : NULL;
}

void e200_setup_app_set_rotation(e200_setup_app *a, int (*rotation)(int degrees))
{
    a->rotation = rotation;
}

void e200_setup_app_set_restart(e200_setup_app *a, void (*restart)(void *ctx), void *ctx)
{
    a->restart = restart;
    a->restart_ctx = ctx;
}

void e200_setup_app_set_clock(e200_setup_app *a, int64_t (*now)(void), bool (*set)(int64_t unix_s))
{
    a->now = now;
    a->set_time = set;
}

void e200_setup_app_set_firmware(e200_setup_app *a, const e200_firmware *firmware)
{
    a->firmware = firmware;
}

/* The day the firmware was built, in the date format in use. */
static void built_row(const char *built, char *out, size_t cap)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    for (int m = 0; m < 12; m++) {
        if (strncmp(built, months + 3 * m, 3) != 0) continue;
        char *end;
        long day = strtol(built + 3, &end, 10);
        long year = strtol(end, NULL, 10);
        if (day < 1 || day > 31 || year < 1970 || year > 9999) break;
        e200_datefmt_date(out, cap, (int)year, m + 1, (int)day);
        return;
    }
    snprintf(out, cap, "Not known");
}

/* ---- The Bluetooth keyboard ------------------------------------------------- */

/* Read its state: the row is listed while the target has one running. */
static void ble_read(e200_setup_app *a)
{
    a->ble_on = a->ble_state && a->ble_state(&a->ble);
    if (!a->ble_on) memset(&a->ble, 0, sizeof a->ble);
}

void e200_setup_app_set_ble(e200_setup_app *a, bool (*state)(e200_ble_kbd_state *st),
                            void (*forget)(void), void (*pair)(void))
{
    a->ble_state = state;
    a->ble_forget = forget;
    a->ble_pair = pair;
    ble_read(a);
}

static const char *ble_name(const e200_setup_app *a)
{
    return a->ble.name[0] ? a->ble.name : "A keyboard";
}

/* What its row shows, and whether that is dimmed (nothing typing). */
static bool ble_row(const e200_setup_app *a, char *out, size_t cap)
{
    const e200_ble_kbd_state *s = &a->ble;
    if (s->pairing_s > 0) {
        snprintf(out, cap, "Pairing...");
        return false;
    }
    if (s->paired <= 0) {
        snprintf(out, cap, "None paired");
        return true;
    }
    char more[16] = "";
    if (s->paired > 1) snprintf(more, sizeof more, " +%d", s->paired - 1);
    snprintf(out, cap, "%s%s%s", s->connected ? "" : "Away: ", ble_name(a), more);
    return !s->connected;
}

bool e200_setup_app_changed(const e200_setup_app *a)
{
    if (!a->slots) return false;
    for (int i = 0; i < N_ITEMS; i++)
        if (a->slots[i].changed || a->slots[i].secret_changed) return true;
    return false;
}

static void drop(e200_setup_app *a)
{
    if (a->slots) {
        wipe(a->slots, sizeof *a->slots * N_ITEMS);
        free(a->slots);
    }
    a->slots = NULL;
    a->loaded = false;
    e200_dialog_wipe(&a->dlg);
}

void e200_setup_app_close(e200_setup_app *a)
{
    drop(a);
    a->dlg_kind = D_NONE;
}

/* Into a slot's value or secret (both at least E200_DLG_TEXT_MAX), cut to
 * fit: a value from the file fits the value, a typed one the secret. */
static void copy_n(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}
#define copy(dst, src) copy_n((dst), sizeof(dst), (src))

/* Read the file into the slots: the values, and for each key only whether
 * one is set. What was read is wiped. */
static bool load(e200_setup_app *a)
{
    if (a->loaded) return true;
    if (!a->file) return false;
    e200_settings *s = malloc(sizeof *s);
    e200_setup_slot *slots = calloc((size_t)N_ITEMS, sizeof *slots);
    if (!s || !slots) {
        free(s);
        free(slots);
        set_msg(a, "Out of memory");
        return false;
    }
    e200_settings_defaults(s);
    e200_settings_load(s, a->file); /* a missing file: the defaults */
    int net = 0;
    for (int i = 0; i < N_ITEMS; i++) {
        const item *it = &items[i];
        e200_setup_slot *sl = &slots[i];
        const char *k = it->key;
        switch (it->kind) {
        case I_HEAD:
        case I_CLOCK:
        case I_LEVEL:
        case I_BLE:
        case I_VERSION:
        case I_BUILT: break;
        case I_WIFI:
            copy(sl->value, s->wifi[net].ssid);
            sl->set = s->wifi[net].password[0] != '\0';
            net++;
            break;
        case I_CHOICE:
            if (strcmp(k, "E200_KEYBOARD") == 0) copy(sl->value, s->keyboard);
            if (strcmp(k, "E200_KEYBOARD_SOURCE") == 0) copy(sl->value, s->keyboard_source);
            if (strcmp(k, "E200_COMPLETE") == 0) copy(sl->value, s->complete ? "on" : "off");
            if (strcmp(k, "E200_TAILNET") == 0) copy(sl->value, s->tailnet ? "on" : "off");
            if (strcmp(k, "E200_DATE_FORMAT") == 0) copy(sl->value, s->date_format);
            if (strcmp(k, "E200_TIME_FORMAT") == 0) copy(sl->value, s->clock_12h ? "12h" : "24h");
            if (strcmp(k, "E200_SCREEN_OFF") == 0)
                snprintf(sl->value, sizeof sl->value, "%d", s->screen_off_s);
            if (strcmp(k, "E200_STANDBY") == 0)
                snprintf(sl->value, sizeof sl->value, "%d", s->standby_min);
            if (strcmp(k, "E200_LOCK_AFTER") == 0)
                snprintf(sl->value, sizeof sl->value, "%d", s->lock_after_min);
            if (strcmp(k, "E200_FONT_SMOOTH") == 0) copy(sl->value, s->font_smooth ? "on" : "off");
            if (strcmp(k, "E200_INK") == 0) copy(sl->value, s->ink_soft ? "soft" : "crisp");
            if (strcmp(k, "E200_ROTATION") == 0)
                copy(sl->value, s->rotation == 180 ? "180" : "0");
            break;
        case I_TEXT:
            if (strcmp(k, "E200_MODEL") == 0) copy(sl->value, s->model);
            if (strcmp(k, "E200_TTS_MODEL") == 0) copy(sl->value, s->tts_model);
            if (strcmp(k, "E200_TTS_VOICE") == 0) copy(sl->value, s->tts_voice);
            if (strcmp(k, "E200_HUB_URL") == 0) copy(sl->value, s->hub_url);
            if (strcmp(k, "E200_TAILNET_NAME") == 0) copy(sl->value, s->tailnet_name);
            if (strcmp(k, "E200_TZ") == 0) copy(sl->value, s->tz);
            if (strcmp(k, "E200_OWNER_NAME") == 0) copy(sl->value, s->owner[0]);
            if (strcmp(k, "E200_OWNER_CONTACT") == 0) copy(sl->value, s->owner[1]);
            if (strcmp(k, "E200_OWNER_NOTE") == 0) copy(sl->value, s->owner[2]);
            break;
        case I_SECRET:
            if (strcmp(k, "OPENROUTER_API_KEY") == 0) sl->set = s->api_key[0] != '\0';
            if (strcmp(k, "E200_HUB_KEY") == 0) sl->set = s->hub_key[0] != '\0';
            if (strcmp(k, "E200_TAILNET_AUTH_KEY") == 0) sl->set = s->tailnet_auth_key[0] != '\0';
            if (strcmp(k, "E200_PASSWORD") == 0) sl->set = s->password[0] != '\0';
            break;
        }
    }
    wipe(s, sizeof *s);
    free(s);
    a->slots = slots;
    a->loaded = true;
    return true;
}

/* The file's name for a network's name or password. */
static void wifi_key(char *out, size_t cap, const item *it, bool password)
{
    snprintf(out, cap, "%s%s", password ? "E200_WIFI_PASSWORD" : "E200_WIFI_SSID", it->key);
}

/* True if the settings take `value` for `key` (an empty value always: it
 * takes the name out of the file). */
static bool valid(const char *key, const char *value)
{
    if (!value[0]) return true;
    e200_settings *s = malloc(sizeof *s);
    if (!s) return false;
    e200_settings_defaults(s);
    bool ok = e200_settings_set(s, key, value);
    wipe(s, sizeof *s);
    free(s);
    return ok;
}

/* ---- Saving ----------------------------------------------------------------- */

/* Write the changes. False, with a message, if they could not be. */
static bool save(e200_setup_app *a)
{
    if (!a->slots) return true;
    e200_setting_change ch[2 * N_ITEMS];
    char names[2 * N_ITEMS][32];
    int n = 0;
    for (int i = 0; i < N_ITEMS; i++) {
        const item *it = &items[i];
        e200_setup_slot *sl = &a->slots[i];
        if (it->kind == I_WIFI) {
            bool forget = sl->changed && !sl->value[0];
            if (sl->changed) {
                wifi_key(names[n], sizeof names[n], it, false);
                ch[n].key = names[n];
                ch[n].value = sl->value[0] ? sl->value : NULL;
                n++;
            }
            if (sl->secret_changed || forget) {
                wifi_key(names[n], sizeof names[n], it, true);
                ch[n].key = names[n];
                ch[n].value = !forget && sl->secret[0] ? sl->secret : NULL;
                n++;
            }
        } else if (sl->changed) {
            ch[n].key = it->key;
            if (it->kind == I_SECRET)
                ch[n].value = sl->set ? sl->secret : NULL;
            else
                ch[n].value = sl->value[0] ? sl->value : NULL;
            n++;
        }
    }
    if (n == 0) {
        set_msg(a, "Nothing to save");
        return true;
    }
    if (!e200_settings_update(a->file, ch, n)) {
        set_msg(a, "Could not save");
        return false;
    }
    /* The 16-dot font, the e-paper style and the rotation are used at
     * once; the next draw clears the whole screen, which puts it all up
     * turned. */
    for (int k = 0; k < n; k++)
        if (strcmp(ch[k].key, "E200_FONT_SMOOTH") == 0)
            e200_font_set_smooth16(ch[k].value && strcmp(ch[k].value, "on") == 0);
    for (int k = 0; k < n; k++)
        if (a->ink && strcmp(ch[k].key, "E200_INK") == 0)
            a->ink(ch[k].value && strcmp(ch[k].value, "soft") == 0 ? E200_INK_SOFT
                                                                    : E200_INK_CRISP);
    for (int k = 0; k < n; k++)
        if (a->rotation && strcmp(ch[k].key, "E200_ROTATION") == 0)
            a->rotation(ch[k].value && strcmp(ch[k].value, "180") == 0 ? 180 : 0);
    /* Saved: the keys typed are no longer needed, and the file is what the
     * list shows. */
    for (int i = 0; i < N_ITEMS; i++) {
        e200_setup_slot *sl = &a->slots[i];
        wipe(sl->secret, sizeof sl->secret);
        sl->changed = sl->secret_changed = false;
    }
    return true;
}

/* ---- Moving ----------------------------------------------------------------- */

/* Listed: in the list for this target. */
static bool listed(const e200_setup_app *a, int i)
{
    if (i < 0 || i >= N_ITEMS) return false;
    const item *it = &items[i];
    if (it->kind == I_BLE) return a->ble_on;
    if (it->kind == I_LEVEL) return level_of(a, it) != NULL;
    if ((it->kind == I_HEAD && items[i + 1].kind == I_LEVEL && strcmp(it->label, "Sound") == 0) ||
        (it->key && strncmp(it->key, "E200_TTS_", 9) == 0))
        return a->volume && a->volume(0) >= 0;
    if (it->kind == I_VERSION || it->kind == I_BUILT ||
        (it->kind == I_HEAD && items[i + 1].kind == I_VERSION))
        return a->firmware != NULL;
    if (it->key && strcmp(it->key, "E200_ROTATION") == 0)
        return a->rotation && a->rotation(-1) >= 0;
    if (it->key && strcmp(it->key, "E200_INK") == 0) return a->ink && a->ink(-1) >= 0;
    return true;
}

bool e200_setup_app_choose(e200_setup_app *a, const char *name)
{
    ble_read(a);
    for (int i = 0; i < N_ITEMS; i++)
        if (items[i].kind != I_HEAD && listed(a, i) &&
            ((items[i].key && items[i].key[0] && strcmp(items[i].key, name) == 0) ||
             strcmp(items[i].label, name) == 0)) {
            a->sel = i;
            return true;
        }
    return false;
}

static bool choosable(const e200_setup_app *a, int i)
{
    return listed(a, i) && items[i].kind != I_HEAD;
}

/* Move the choice by `step` rows (or to an end), past the headings. */
static void move(e200_setup_app *a, int step)
{
    int dir = step < 0 ? -1 : 1;
    int i = a->sel;
    for (int left = step < 0 ? -step : step; left > 0; left--) {
        int j = i + dir;
        while (j >= 0 && j < N_ITEMS && !choosable(a, j)) j += dir;
        if (!choosable(a, j)) break;
        i = j;
    }
    a->sel = i;
}

/* ---- Boxes ------------------------------------------------------------------ */

static void box_begin(e200_setup_app *a, const char *title, int kind, int item_i, int dflt)
{
    snprintf(a->dlg_title, sizeof a->dlg_title, "%s", title);
    a->dlg_spec.title = a->dlg_title;
    a->dlg_spec.controls = a->dlg_controls;
    a->dlg_spec.count = 0;
    a->dlg_spec.default_cmd = dflt;
    a->dlg_spec.bottom = false;
    a->dlg_kind = kind;
    a->dlg_item = item_i;
}

static int box_add(e200_setup_app *a, e200_dlg_kind kind, const char *label, e200_key key,
                   int cmd)
{
    if (a->dlg_spec.count >= E200_DLG_MAX_CONTROLS) return -1;
    a->dlg_controls[a->dlg_spec.count] = (e200_dlg_control){kind, label, key, cmd};
    return a->dlg_spec.count++;
}

static void box_open(e200_setup_app *a)
{
    e200_dialog_open(&a->dlg, &a->dlg_spec);
}

static void box_close(e200_setup_app *a)
{
    e200_dialog_wipe(&a->dlg);
    a->dlg_kind = D_NONE;
}

static bool is_zone(const item *it)
{
    return it->key && strcmp(it->key, "E200_TZ") == 0;
}

/* The box for a line of text. */
static void text_box(e200_setup_app *a, int i)
{
    const item *it = &items[i];
    box_begin(a, it->label, D_TEXT, i, B_OK);
    box_add(a, E200_DLG_FIELD, "&Value", E200_KEY_NONE, 0);
    if (is_zone(it)) {
        box_add(a, E200_DLG_TEXT, "A POSIX TZ rule, such as", E200_KEY_NONE, 0);
        box_add(a, E200_DLG_TEXT, "CET-1CEST,M3.5.0,M10.5.0/3", E200_KEY_NONE, 0);
    } else if (it->dflt) {
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "Empty: %.50s", it->dflt);
        box_add(a, E200_DLG_TEXT, a->dlg_line[0], E200_KEY_NONE, 0);
    }
    box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    box_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
    box_open(a);
    e200_dialog_set_text(&a->dlg, 0, a->slots[i].value);
}

/* The Bluetooth keyboard's box: what it is, Forget and Pair new. */
static void ble_box(e200_setup_app *a)
{
    ble_read(a);
    const e200_ble_kbd_state *s = &a->ble;
    box_begin(a, "Bluetooth keyboard", D_BLE, a->sel, B_PAIR);
    if (s->pairing_s > 0)
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "Pairing: %d:%02d left.",
                 s->pairing_s / 60, s->pairing_s % 60);
    else if (s->paired <= 0)
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "No keyboard is paired.");
    else
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "%.40s, %s.", ble_name(a),
                 s->connected ? "connected" : "not connected");
    box_add(a, E200_DLG_TEXT, a->dlg_line[0], E200_KEY_NONE, 0);
    if (s->paired > 1) {
        snprintf(a->dlg_line[1], sizeof a->dlg_line[1], "%d keyboards are paired.", s->paired);
        box_add(a, E200_DLG_TEXT, a->dlg_line[1], E200_KEY_NONE, 0);
    }
    box_add(a, E200_DLG_TEXT, "Pair new: within 2 minutes, put", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_TEXT, "the new keyboard in pairing mode.", E200_KEY_NONE, 0);
    if (s->connected)
        box_add(a, E200_DLG_TEXT, "This one is let go meanwhile.", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    int forget = box_add(a, E200_DLG_BUTTON, "&Forget", E200_KEY_NONE, B_CLEAR);
    box_add(a, E200_DLG_BUTTON, "&Pair new", E200_KEY_NONE, B_PAIR);
    box_open(a);
    if (s->paired <= 0 || !a->ble_forget) a->dlg.disabled[forget] = true;
    a->ble_boxed = *s;
}

static bool ble_same(const e200_ble_kbd_state *x, const e200_ble_kbd_state *y)
{
    return x->paired == y->paired && x->connected == y->connected &&
           x->pairing_s == y->pairing_s && strcmp(x->name, y->name) == 0;
}

/* The box open while the keyboard comes or goes, or the pairing time runs
 * down: built again from the new state, the focus on the same button
 * (Cancel if that one is now disabled). */
static void ble_box_again(e200_setup_app *a)
{
    int cmd = a->dlg.focus >= 0 && a->dlg.focus < a->dlg_spec.count
                  ? a->dlg_controls[a->dlg.focus].cmd : E200_DLG_CANCEL;
    ble_box(a);
    for (int i = 0; i < a->dlg_spec.count; i++)
        if (a->dlg_controls[i].cmd == cmd && !a->dlg.disabled[i]) a->dlg.focus = i;
}

/* Forget asks first: the keyboard may be the one typing. */
static void ble_forget_box(e200_setup_app *a)
{
    box_begin(a, "Forget", D_BLE_FORGET, a->sel, B_YES);
    if (a->ble.paired > 1)
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "Forget the %d keyboards?", a->ble.paired);
    else
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "Forget %.40s?",
                 a->ble.name[0] ? a->ble.name : "the keyboard");
    box_add(a, E200_DLG_TEXT, a->dlg_line[0], E200_KEY_NONE, 0);
    box_add(a, E200_DLG_TEXT, "Clear it on the keyboard too,", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_TEXT, "or it may pair again at a start.", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    box_add(a, E200_DLG_BUTTON, "&Forget", E200_KEY_NONE, B_YES);
    box_open(a);
}

static void edit(e200_setup_app *a, int step)
{
    if (!a->slots || !choosable(a, a->sel)) return;
    const item *it = &items[a->sel];
    e200_setup_slot *sl = &a->slots[a->sel];
    a->msg[0] = '\0';
    switch (it->kind) {
    case I_HEAD: break;
    case I_LEVEL: {
        int (*f)(int) = level_of(a, it);
        if (f) f(step);
        break;
    }
    case I_BLE: ble_box(a); break;
    case I_VERSION:
    case I_BUILT: set_msg(a, "Not a setting"); break;
    case I_CLOCK: {
        if (!a->set_time) {
            set_msg(a, "This clock cannot be set");
            break;
        }
        box_begin(a, "Date and time", D_CLOCK, a->sel, B_OK);
        box_add(a, E200_DLG_FIELD, "&Date", E200_KEY_NONE, 0);
        box_add(a, E200_DLG_FIELD, "&Time", E200_KEY_NONE, 0);
        snprintf(a->dlg_line[0], sizeof a->dlg_line[0], "As %s and %s",
                 e200_datefmt_name(e200_datefmt_style()), e200_datefmt_time_pattern());
        box_add(a, E200_DLG_TEXT, a->dlg_line[0], E200_KEY_NONE, 0);
        box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
        box_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
        box_open(a);
        /* Now's, to change what is wrong. */
        int64_t now = a->now ? a->now() : 0;
        time_t t = (time_t)now;
        struct tm tm;
        if (now > 0 && localtime_r(&t, &tm)) {
            /* The time typed is in the zone set: say which. */
            char zone[16];
            size_t len = strlen(a->dlg_line[0]);
            if (strftime(zone, sizeof zone, "%Z", &tm) > 0)
                snprintf(a->dlg_line[0] + len, sizeof a->dlg_line[0] - len, ", %s", zone);
            char d[24], h[16];
            e200_datefmt_date(d, sizeof d, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            e200_datefmt_time(h, sizeof h, tm.tm_hour, tm.tm_min);
            e200_dialog_set_text(&a->dlg, 0, d);
            e200_dialog_set_text(&a->dlg, 1, h);
        }
        break;
    }
    case I_CHOICE: {
        int n = 0, at = 0;
        while (it->values[n]) {
            if (strcmp(it->values[n], sl->value) == 0) at = n;
            n++;
        }
        at = ((at + step) % n + n) % n;
        copy(sl->value, it->values[at]);
        sl->changed = true;
        break;
    }
    case I_TEXT:
        if (is_zone(it)) {
            /* The list of places; Other... comes back to the box. */
            a->picking = true;
            int at = e200_tzone_find(sl->value);
            a->pick_sel = at >= 0 ? at : (sl->value[0] ? e200_tzone_count : 0);
            a->pick_top = 0;
            break;
        }
        text_box(a, a->sel);
        break;
    case I_SECRET: {
        box_begin(a, it->label, D_SECRET, a->sel, B_OK);
        const char *what = it->hint ? it->hint : "key";
        if (sl->set)
            snprintf(a->dlg_line[1], sizeof a->dlg_line[1], "A %s is set. It is not shown.", what);
        else
            snprintf(a->dlg_line[1], sizeof a->dlg_line[1], "No %s is set.", what);
        box_add(a, E200_DLG_TEXT, a->dlg_line[1], E200_KEY_NONE, 0);
        box_add(a, E200_DLG_FIELD, "&New", E200_KEY_NONE, 0);
        if (sl->set) box_add(a, E200_DLG_TEXT, "Empty keeps it.", E200_KEY_NONE, 0);
        box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
        int clear = box_add(a, E200_DLG_BUTTON, "C&lear", E200_KEY_NONE, B_CLEAR);
        box_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
        box_open(a);
        a->dlg.secret[1] = true;
        a->dlg.focus = 1;
        if (!sl->set) a->dlg.disabled[clear] = true;
        break;
    }
    case I_WIFI: {
        box_begin(a, it->label, D_WIFI, a->sel, B_OK);
        box_add(a, E200_DLG_FIELD, "&Name", E200_KEY_NONE, 0);
        box_add(a, E200_DLG_FIELD, "&Password", E200_KEY_NONE, 0);
        box_add(a, E200_DLG_TEXT,
                sl->set ? "A password is set; empty keeps it." : "Empty: an open network.",
                E200_KEY_NONE, 0);
        box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
        int forget = box_add(a, E200_DLG_BUTTON, "&Forget", E200_KEY_NONE, B_CLEAR);
        box_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
        box_open(a);
        e200_dialog_set_text(&a->dlg, 0, sl->value);
        a->dlg.secret[1] = true;
        if (!sl->value[0]) a->dlg.disabled[forget] = true;
        break;
    }
    }
}

static void ask_quit(e200_setup_app *a)
{
    box_begin(a, "Setup", D_QUIT, -1, B_YES);
    box_add(a, E200_DLG_TEXT, "Save the changes?", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_BUTTON, "&Yes", E200_KEY_NONE, B_YES);
    box_add(a, E200_DLG_BUTTON, "&No", E200_KEY_NONE, B_NO);
    box_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    box_open(a);
}

/* Saved: offer to restart where the target can. */
static void saved(e200_setup_app *a)
{
    if (!a->restart) {
        set_msg(a, "Saved; restart to use");
        return;
    }
    box_begin(a, "Saved", D_RESTART, -1, B_RESTART);
    box_add(a, E200_DLG_TEXT, "They are used after a restart.", E200_KEY_NONE, 0);
    box_add(a, E200_DLG_BUTTON, "&Later", E200_KEY_NONE, E200_DLG_CANCEL);
    box_add(a, E200_DLG_BUTTON, "&Restart", E200_KEY_NONE, B_RESTART);
    box_open(a);
}

/* A box was answered; returns what the host is to do. */
static e200_host_result answer(e200_setup_app *a, int cmd)
{
    int kind = a->dlg_kind;
    if (kind == D_QUIT) {
        box_close(a);
        if (cmd == B_YES) {
            if (!save(a)) return E200_HOST_STAY;
            drop(a);
            return E200_HOST_EXIT;
        }
        if (cmd == B_NO) {
            drop(a);
            return E200_HOST_EXIT;
        }
        return E200_HOST_STAY;
    }
    if (kind == D_RESTART) {
        box_close(a);
        if (cmd == B_RESTART && a->restart)
            a->restart(a->restart_ctx);
        else
            set_msg(a, "Used after a restart");
        return E200_HOST_STAY;
    }
    if (cmd == E200_DLG_CANCEL) {
        box_close(a);
        return E200_HOST_STAY;
    }
    if (kind == D_BLE) {
        box_close(a);
        if (cmd == B_PAIR && a->ble_pair) {
            a->ble_pair();
            ble_read(a);
            set_msg(a, "Pairing: 2 min");
        } else if (cmd == B_CLEAR) {
            ble_forget_box(a);
        }
        return E200_HOST_STAY;
    }
    if (kind == D_BLE_FORGET) {
        box_close(a);
        if (cmd == B_YES && a->ble_forget) {
            a->ble_forget();
            ble_read(a);
            set_msg(a, "Forgotten");
        }
        return E200_HOST_STAY;
    }
    if (kind == D_CLOCK) {
        int y, mo, d, h, mi;
        if (!e200_datefmt_parse_date(e200_dialog_text(&a->dlg, 0), &y, &mo, &d)) {
            snprintf(a->msg, sizeof a->msg, "Date: as %s", e200_datefmt_name(e200_datefmt_style()));
            return E200_HOST_STAY;
        }
        if (!e200_datefmt_parse_time(e200_dialog_text(&a->dlg, 1), &h, &mi)) {
            snprintf(a->msg, sizeof a->msg, "Time: as %s", e200_datefmt_time_pattern());
            return E200_HOST_STAY;
        }
        struct tm tm = {0};
        tm.tm_year = y - 1900;
        tm.tm_mon = mo - 1;
        tm.tm_mday = d;
        tm.tm_hour = h;
        tm.tm_min = mi;
        tm.tm_isdst = -1; /* the time zone says */
        time_t t = mktime(&tm);
        box_close(a);
        if (t == (time_t)-1 || !a->set_time((int64_t)t))
            set_msg(a, "The clock was not set");
        else
            set_msg(a, "Clock set");
        return E200_HOST_STAY;
    }

    const item *it = &items[a->dlg_item];
    e200_setup_slot *sl = &a->slots[a->dlg_item];
    if (kind == D_TEXT) {
        const char *v = e200_dialog_text(&a->dlg, 0);
        if (!valid(it->key, v)) {
            set_msg(a, it->hint ? it->hint : "Not a valid value");
            return E200_HOST_STAY;
        }
        if (strcmp(v, sl->value) != 0) {
            copy(sl->value, v);
            sl->changed = true;
        }
    } else if (kind == D_SECRET) {
        const char *v = e200_dialog_text(&a->dlg, 1);
        if (cmd == B_CLEAR) {
            wipe(sl->secret, sizeof sl->secret);
            sl->set = false;
            sl->changed = true;
        } else if (v[0]) {
            if (!valid(it->key, v)) {
                set_msg(a, strcmp(it->key, "E200_PASSWORD") == 0 ? "Letters, digits, signs only"
                                                                 : "Too long");
                return E200_HOST_STAY;
            }
            copy(sl->secret, v);
            sl->set = true;
            sl->changed = true;
        }
    } else if (kind == D_WIFI) {
        if (cmd == B_CLEAR) {
            sl->value[0] = '\0';
            wipe(sl->secret, sizeof sl->secret);
            sl->set = false;
            sl->changed = true;
            sl->secret_changed = true;
        } else {
            char ssid_key[32], pw_key[32];
            wifi_key(ssid_key, sizeof ssid_key, it, false);
            wifi_key(pw_key, sizeof pw_key, it, true);
            const char *name = e200_dialog_text(&a->dlg, 0);
            const char *pw = e200_dialog_text(&a->dlg, 1);
            if (!name[0] && !sl->value[0]) {
                box_close(a); /* nothing there, nothing typed */
                return E200_HOST_STAY;
            }
            if (!name[0] || !valid(ssid_key, name)) {
                set_msg(a, "Name: 1 to 32 bytes");
                return E200_HOST_STAY;
            }
            if (!valid(pw_key, pw)) {
                set_msg(a, "8-63 characters or 64 hex");
                return E200_HOST_STAY;
            }
            bool renamed = strcmp(name, sl->value) != 0;
            if (renamed) {
                copy(sl->value, name);
                sl->changed = true;
            }
            /* An empty password keeps the one stored, unless the network
             * changed: a new network without one is an open network. */
            if (pw[0] || (renamed && sl->set)) {
                copy(sl->secret, pw);
                sl->set = pw[0] != '\0';
                sl->secret_changed = true;
            }
        }
    }
    box_close(a);
    return E200_HOST_STAY;
}

/* ---- Menus ------------------------------------------------------------------ */

static const e200_menu_item setup_items[] = {
    {"&Edit", "Enter", SC_EDIT},
    {"&Save", "F10", SC_SAVE},
    {"&Revert", "F8", SC_REVERT},
    {NULL, NULL, 0},
    {"E&xit", "Esc", SC_LEAVE},
};
static const e200_menu_item help_items[] = {
    {"&Index...", "F1", SC_HELP},
    {"How to Use &Help...", NULL, SC_HELP_HELP},
};
static const e200_menu settings_menus[] = {
    {"&Setup", setup_items, (int)(sizeof setup_items / sizeof setup_items[0]), 0},
    {"&Help", help_items, (int)(sizeof help_items / sizeof help_items[0]), 0},
};

static e200_menu_bar settings_bar(void)
{
    e200_menu_bar bar = {settings_menus,
                         (int)(sizeof settings_menus / sizeof settings_menus[0]), NULL, NULL};
    return bar;
}

static e200_host_result run_cmd(e200_setup_app *a, int cmd)
{
    switch (cmd) {
    case SC_EDIT: edit(a, 1); break;
    case SC_SAVE:
        if (!a->slots) break;
        if (!e200_setup_app_changed(a)) {
            set_msg(a, "Nothing to save");
            break;
        }
        if (save(a)) saved(a);
        break;
    case SC_REVERT:
        if (!e200_setup_app_changed(a)) break;
        drop(a);
        load(a);
        set_msg(a, "Changes dropped");
        break;
    case SC_LEAVE: return E200_HOST_LEAVE;
    case SC_HELP:
    case SC_HELP_HELP:
        e200_help_open(&a->help, &e200_setup_help, cmd == SC_HELP ? NULL : "help");
        a->helping = true;
        break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- Keys ------------------------------------------------------------------- */

/* ---- The time zone's list ---------------------------------------------------- */

/* Its rows: the places, then Other... for a rule typed. */
#define PICK_ROWS (e200_tzone_count + 1)

static void pick(e200_setup_app *a)
{
    a->picking = false;
    if (a->pick_sel >= e200_tzone_count) {
        text_box(a, a->sel);
        return;
    }
    e200_setup_slot *sl = &a->slots[a->sel];
    const char *rule = e200_tzones[a->pick_sel].rule;
    if (strcmp(sl->value, rule) != 0) {
        copy(sl->value, rule);
        sl->changed = true;
    }
}

static e200_host_result pick_key(e200_setup_app *a, const e200_key_event *ev)
{
    int page = a->rows_shown > 1 ? a->rows_shown - 1 : 1;
    int to = a->pick_sel;
    switch (ev->key) {
    case E200_KEY_UP: to--; break;
    case E200_KEY_DOWN: to++; break;
    case E200_KEY_PAGE_UP: to -= page; break;
    case E200_KEY_PAGE_DOWN: to += page; break;
    case E200_KEY_HOME: to = 0; break;
    case E200_KEY_END: to = PICK_ROWS - 1; break;
    case E200_KEY_ENTER:
    case E200_KEY_F10: pick(a); return E200_HOST_STAY;
    case E200_KEY_ESC:
    case E200_KEY_F9: a->picking = false; return E200_HOST_STAY;
    case E200_KEY_CHAR: {
        /* A letter: the next place that starts with it. */
        if (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT) || ev->ch > 0x7F) break;
        int c = tolower((int)ev->ch);
        for (int k = 1; k <= e200_tzone_count; k++) {
            int i = (a->pick_sel + k) % e200_tzone_count;
            if (tolower((unsigned char)e200_tzones[i].place[0]) == c) {
                to = i;
                break;
            }
        }
        break;
    }
    default: break;
    }
    if (to < 0) to = 0;
    if (to > PICK_ROWS - 1) to = PICK_ROWS - 1;
    a->pick_sel = to;
    return E200_HOST_STAY;
}

static void pick_draw(e200_setup_app *a, const e200_grid *g, const e200_layout *lay)
{
    e200_status_draw(g, lay, "Time zone", "Enter: choose");
    int top = lay->content.row, rows = lay->content.rows;
    a->rows_shown = rows;
    if (a->pick_sel < a->pick_top) a->pick_top = a->pick_sel;
    if (a->pick_sel >= a->pick_top + rows) a->pick_top = a->pick_sel - rows + 1;
    for (int r = 0; r < rows && a->pick_top + r < PICK_ROWS; r++) {
        int i = a->pick_top + r, row = top + r;
        unsigned attrs = i == a->pick_sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        if (i == a->pick_sel) e200_grid_fill(g, 0, row, g->cols, 1, attrs);
        if (i == e200_tzone_count) {
            e200_grid_put(g, 2, row, "Other (a POSIX TZ rule)...", g->cols - 3, attrs);
            continue;
        }
        const char *off = e200_tzones[i].offset;
        int ow = e200_text_cells(g->font, off);
        e200_grid_put(g, 2, row, e200_tzones[i].place, g->cols - ow - 4, attrs);
        e200_grid_put(g, g->cols - 1 - ow, row, off, ow, attrs);
    }
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    e200_keybar_draw(g, lay, keys);
}

static e200_host_result key(void *self, const e200_key_event *ev)
{
    e200_setup_app *a = self;
    if (a->dlg_kind != D_NONE) {
        if (ev->key == E200_KEY_QUIT) {
            /* Closing over a box: drop the box, then ask as usual. */
            box_close(a);
        } else {
            int cmd = e200_dialog_key(&a->dlg, ev);
            return cmd ? answer(a, cmd) : E200_HOST_STAY;
        }
    }
    if (ev->key == E200_KEY_QUIT) {
        a->menu.open = false;
        a->helping = false;
        a->picking = false;
        if (!e200_setup_app_changed(a)) {
            drop(a);
            return E200_HOST_EXIT;
        }
        ask_quit(a);
        return E200_HOST_STAY;
    }
    if (a->helping) {
        a->helping = e200_help_key(&a->help, ev);
        return E200_HOST_STAY;
    }
    if (a->picking) return pick_key(a, ev);
    if (a->menu.open) {
        e200_menu_bar bar = settings_bar();
        int cmd = e200_menu_key(&bar, &a->menu, ev);
        return cmd ? run_cmd(a, cmd) : E200_HOST_STAY;
    }
    load(a);
    ble_read(a);
    bool plain = !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
    int page = a->rows_shown > 1 ? a->rows_shown - 1 : 1;
    if (ev->key != E200_KEY_NONE) a->msg[0] = '\0';
    switch (ev->key) {
    case E200_KEY_MENU: e200_menu_open(&a->menu); break;
    case E200_KEY_UP: move(a, -1); break;
    case E200_KEY_DOWN: move(a, 1); break;
    case E200_KEY_PAGE_UP: move(a, -page); break;
    case E200_KEY_PAGE_DOWN: move(a, page); break;
    case E200_KEY_HOME: move(a, -N_ITEMS); break;
    case E200_KEY_END: move(a, N_ITEMS); break;
    case E200_KEY_ENTER:
    case E200_KEY_F5:
        if (plain) edit(a, 1);
        break;
    case E200_KEY_RIGHT:
    case E200_KEY_LEFT:
        if (plain && choosable(a, a->sel) &&
            (items[a->sel].kind == I_CHOICE || items[a->sel].kind == I_LEVEL))
            edit(a, ev->key == E200_KEY_LEFT ? -1 : 1);
        break;
    case E200_KEY_F1:
        if (plain) return run_cmd(a, SC_HELP);
        break;
    case E200_KEY_F8:
        if (plain) return run_cmd(a, SC_REVERT);
        break;
    case E200_KEY_F10:
        if (plain) return run_cmd(a, SC_SAVE);
        break;
    case E200_KEY_ESC:
    case E200_KEY_F9:
        if (plain) return E200_HOST_LEAVE;
        break;
    case E200_KEY_CHAR:
        if ((ev->mods & E200_MOD_ALT) && !(ev->mods & E200_MOD_CTRL)) {
            e200_menu_bar bar = settings_bar();
            e200_menu_open_letter(&bar, &a->menu, ev->ch);
        } else if (plain && ev->ch == ' ' && choosable(a, a->sel) &&
                   items[a->sel].kind == I_CHOICE) {
            edit(a, 1);
        }
        break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- Drawing ---------------------------------------------------------------- */

/* What a row shows after its label. */
static const char *shown_value(const e200_setup_app *a, int i)
{
    const item *it = &items[i];
    const e200_setup_slot *sl = &a->slots[i];
    switch (it->kind) {
    case I_HEAD: return "";
    case I_WIFI: return sl->value[0] ? sl->value : "Not set";
    case I_CHOICE:
        for (int k = 0; it->values[k]; k++)
            if (strcmp(it->values[k], sl->value) == 0) return it->names[k];
        return sl->value;
    case I_TEXT:
        if (is_zone(it) && sl->value[0]) {
            int z = e200_tzone_find(sl->value);
            return z >= 0 ? e200_tzones[z].place : sl->value;
        }
        if (sl->value[0]) return sl->value;
        return it->dflt ? it->dflt : "Not set";
    case I_SECRET: return sl->set ? "Set (hidden)" : "Not set";
    case I_CLOCK: return a->clock_text;
    case I_LEVEL: return a->level_text[strcmp(it->label, "Volume") == 0];
    case I_BLE: return a->ble_text;
    case I_VERSION: return a->firmware ? a->firmware->version : "";
    case I_BUILT: return a->built_text;
    }
    return "";
}

static void render(void *self, e200_fb *fb)
{
    e200_setup_app *a = self;
    e200_fb_clear(fb);
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &lay)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }
    if (a->helping) {
        e200_help_draw(&a->help, &g, &lay);
        return;
    }
    load(a);
    if (a->picking && a->slots) {
        pick_draw(a, &g, &lay);
        return;
    }

    /* The clock's row, as it is now. */
    int64_t now = a->now ? a->now() : 0;
    a->clock_known = now > 0;
    if (now > 0) {
        /* With the zone's name, as the time is in it. */
        e200_datefmt_when(a->clock_text, sizeof a->clock_text, now);
        time_t t = (time_t)now;
        struct tm tm;
        char zone[16];
        size_t n = strlen(a->clock_text);
        if (localtime_r(&t, &tm) && strftime(zone, sizeof zone, "%Z", &tm) > 0)
            snprintf(a->clock_text + n, sizeof a->clock_text - n, " %s", zone);
    }
    else
        snprintf(a->clock_text, sizeof a->clock_text, "Not known");
    a->shown_minute = now / 60;
    /* The levels, which their keys change too. */
    if (a->brightness) snprintf(a->level_text[0], sizeof a->level_text[0], "%d", a->brightness(0));
    if (a->volume) {
        int level = a->volume(0);
        if (level == 0) snprintf(a->level_text[1], sizeof a->level_text[1], "Off");
        else snprintf(a->level_text[1], sizeof a->level_text[1], "%d", level);
    }
    /* The Bluetooth keyboard's row, as it is now. */
    ble_read(a);
    bool ble_dim = ble_row(a, a->ble_text, sizeof a->ble_text);
    if (a->firmware) built_row(a->firmware->built, a->built_text, sizeof a->built_text);
    if (a->slots && !choosable(a, a->sel)) move(a, -1);

    const char *info = a->msg;
    if (!info[0] && e200_setup_app_changed(a)) info = "Not saved";
    e200_status_draw(&g, &lay, "Setup", info);

    int top = lay.content.row, rows = lay.content.rows;
    if (!a->slots) {
        e200_grid_put(&g, 1, top + 1, a->file ? "The settings cannot be read." : "No settings file.",
                      g.cols - 2, E200_ATTR_NORMAL);
    } else {
        /* Keep the choice in sight, with its heading when it is the first
         * of its part. */
        a->rows_shown = rows;
        /* The rows listed, and where the choice is among them; top counts
         * rows listed. */
        int vis[N_ITEMS], nv = 0, at = 0;
        for (int i = 0; i < N_ITEMS; i++)
            if (listed(a, i)) {
                if (i == a->sel) at = nv;
                vis[nv++] = i;
            }
        if (at < a->top) a->top = at;
        if (at - 1 >= 0 && items[vis[at - 1]].kind == I_HEAD && at - 1 < a->top) a->top = at - 1;
        if (at >= a->top + rows) a->top = at - rows + 1;
        if (a->top < 0) a->top = 0;
        int label_cols = LABEL_COLS;
        if (label_cols > g.cols / 3) label_cols = g.cols / 3;
        for (int r = 0; r < rows && a->top + r < nv; r++) {
            int i = vis[a->top + r];
            int row = top + r;
            const item *it = &items[i];
            if (it->kind == I_HEAD) {
                e200_grid_put(&g, 1, row, it->label, g.cols - 2, E200_ATTR_BOLD);
                continue;
            }
            const e200_setup_slot *sl = &a->slots[i];
            unsigned attrs = i == a->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
            if (i == a->sel) e200_grid_fill(&g, 0, row, g.cols, 1, attrs);
            /* A change not saved yet is marked. */
            if (sl->changed || sl->secret_changed) e200_grid_put(&g, 1, row, "*", 1, attrs);
            e200_grid_put(&g, 3, row, it->label, label_cols - 1, attrs);
            bool plain_value = (it->kind == I_TEXT && sl->value[0]) ||
                               (it->kind == I_WIFI && sl->value[0]) || it->kind == I_CHOICE ||
                               (it->kind == I_CLOCK && a->clock_known) || it->kind == I_LEVEL ||
                               (it->kind == I_BLE && !ble_dim) || it->kind == I_VERSION ||
                               it->kind == I_BUILT;
            e200_grid_put(&g, 3 + label_cols, row, shown_value(a, i), g.cols - 4 - label_cols,
                          plain_value ? attrs : attrs | E200_ATTR_DIM);
        }
    }

    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "", "", "", "Edit", "", "", "Revert", "Back", "Save",
    };
    static const char *const box_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    e200_keybar_draw(&g, &lay, (a->menu.open || a->dlg_kind != D_NONE) ? box_keys : keys);
    if (a->dlg_kind != D_NONE) e200_dialog_draw(&a->dlg, &g, &lay, NULL, NULL);
    if (a->menu.open) {
        e200_menu_bar bar = settings_bar();
        e200_menu_draw(&bar, &a->menu, &g, 0, lay.keys.rows ? lay.keys.row : g.rows);
    }
}

/* ---- On the host ------------------------------------------------------------ */

/* Drawn again when the clock's minute moves on, or the Bluetooth
 * keyboard's row changes (paired, connected, gone), or what its open box
 * shows (the pairing time left, too). */
static bool tick(void *self, uint64_t now_ms, bool online)
{
    e200_setup_app *a = self;
    (void)now_ms;
    (void)online;
    if (!a->slots) return false;
    bool again = a->now && a->now() / 60 != a->shown_minute;
    if (a->ble_state) {
        bool was_on = a->ble_on;
        ble_read(a);
        char row[sizeof a->ble_text];
        ble_row(a, row, sizeof row);
        if (was_on != a->ble_on || strcmp(row, a->ble_text) != 0) again = true;
        if (a->dlg_kind == D_BLE && !ble_same(&a->ble, &a->ble_boxed)) {
            ble_box_again(a);
            again = true;
        }
    }
    return again;
}

static bool wants_tick(const void *self)
{
    (void)self;
    return false;
}

static bool asking(const void *self)
{
    const e200_setup_app *a = self;
    return a->dlg_kind == D_QUIT;
}

/* Come to the front: read the file again, as it may have been copied over
 * the console since, unless there are changes waiting. */
static void shown(void *self)
{
    e200_setup_app *a = self;
    if (!e200_setup_app_changed(a)) drop(a);
    load(a);
}

static void reopen(void *self)
{
    e200_setup_app *a = self;
    e200_setup_app_close(a);
    a->sel = 1;
    a->top = 0;
    a->msg[0] = '\0';
    a->helping = false;
    a->picking = false;
}

static const uint8_t settings_icon[E200_HOST_ICON_PX * 4] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x03, 0xC0, 0x00, 0x00, 0x03, 0xC0, 0x00,
    0x01, 0x03, 0xC0, 0x80, 0x03, 0x07, 0xE0, 0xC0,
    0x07, 0xBF, 0xFD, 0xE0, 0x0F, 0xFF, 0xFF, 0xF0,
    0x03, 0xFF, 0xFF, 0xC0, 0x01, 0xFF, 0xFF, 0x80,
    0x03, 0xFF, 0xFF, 0xC0, 0x03, 0xFF, 0xFF, 0xC0,
    0x03, 0xF8, 0x1F, 0xC0, 0x07, 0xF0, 0x0F, 0xE0,
    0x3F, 0xF0, 0x0F, 0xFC, 0x3F, 0xF0, 0x0F, 0xFC,
    0x3F, 0xF0, 0x0F, 0xFC, 0x3F, 0xF0, 0x0F, 0xFC,
    0x07, 0xF0, 0x0F, 0xE0, 0x03, 0xF8, 0x1F, 0xC0,
    0x03, 0xFF, 0xFF, 0xC0, 0x03, 0xFF, 0xFF, 0xC0,
    0x01, 0xFF, 0xFF, 0x80, 0x03, 0xFF, 0xFF, 0xC0,
    0x0F, 0xFF, 0xFF, 0xF0, 0x07, 0xBF, 0xFD, 0xE0,
    0x03, 0x07, 0xE0, 0xC0, 0x01, 0x03, 0xC0, 0x80,
    0x00, 0x03, 0xC0, 0x00, 0x00, 0x03, 0xC0, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const e200_host_app e200_setup_host_app = {
    .name = "Setup",
    .key = key,
    .render = render,
    .tick = tick,
    .wants_tick = wants_tick,
    .asking = asking,
    .reopen = reopen,
    .icon = settings_icon,
    .shown = shown,
    .no_app_key = true,
};
