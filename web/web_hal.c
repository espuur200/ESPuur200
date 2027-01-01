/* The hardware layer for a web page (Emscripten), and the calls app.js
 * makes. The page's own loop drives the program: web_step runs one turn of
 * the main loop (e200_app_step) and never waits. Files are in memory and
 * gone with the page; there is no network, no sound and no settings file. */
#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "e200/app.h"
#include "e200/hal.h"
#include "e200/host.h"
#include "e200/utf8.h"

#define NOTES     "/notes"
#define DICT_FILE "/dict.bin"
#define QUEUE_LEN 64

static e200_display_profile profile;
static uint8_t *rgba; /* the picture as a canvas takes it */

/* ---- Display ---------------------------------------------------------- */

EM_JS(void, page_show, (const uint8_t *px, int w, int h), { Module.show(px, w, h); });

const e200_display_profile *e200_hal_display_profile(void)
{
    return &profile;
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    (void)dirty; /* a canvas takes the whole picture quickly enough */
    uint8_t *p = rgba;
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++) {
            uint32_t c = e200_fb_get_pixel(fb, x, y);
            *p++ = (uint8_t)(c >> 16);
            *p++ = (uint8_t)(c >> 8);
            *p++ = (uint8_t)c;
            *p++ = 0xFF;
        }
    page_show(rgba, fb->width, fb->height);
}

void e200_hal_display_new_screen(void) {}
void e200_hal_display_refresh(void) {}
int e200_hal_brightness(int delta) { (void)delta; return -1; }
int e200_hal_ink_style(int style) { (void)style; return -1; }
int e200_hal_display_rotation(int degrees) { (void)degrees; return -1; }

/* ---- Keyboard --------------------------------------------------------- */

static e200_key_event queue[QUEUE_LEN];
static int q_head, q_count;

static void push(e200_key key, uint32_t ch, uint8_t mods)
{
    if (q_count == QUEUE_LEN) return; /* drop when full */
    queue[(q_head + q_count) % QUEUE_LEN] = (e200_key_event){key, ch, mods};
    q_count++;
}

/* Never waits: the page calls again when there is a key or time has passed. */
bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms)
{
    (void)timeout_ms;
    if (q_count == 0) return false;
    *ev = queue[q_head];
    q_head = (q_head + 1) % QUEUE_LEN;
    q_count--;
    return true;
}

/* KeyboardEvent.key of the keys that are not characters. F13-F24 are what
 * the ESPuur200 keyboards send for Fn and the digit row (hal.h). */
static const struct {
    const char *name;
    e200_key key;
} named[] = {
    {"Enter", E200_KEY_ENTER},       {"Escape", E200_KEY_ESC},
    {"Backspace", E200_KEY_BACKSPACE}, {"Tab", E200_KEY_TAB},
    {"Delete", E200_KEY_DELETE},     {"Insert", E200_KEY_INSERT},
    {"ArrowUp", E200_KEY_UP},        {"ArrowDown", E200_KEY_DOWN},
    {"ArrowLeft", E200_KEY_LEFT},    {"ArrowRight", E200_KEY_RIGHT},
    {"Home", E200_KEY_HOME},         {"End", E200_KEY_END},
    {"PageUp", E200_KEY_PAGE_UP},    {"PageDown", E200_KEY_PAGE_DOWN},
    {"ContextMenu", E200_KEY_MENU},
    {"F1", E200_KEY_F1},             {"F2", E200_KEY_F2},
    {"F3", E200_KEY_F3},             {"F4", E200_KEY_F4},
    {"F5", E200_KEY_F5},             {"F6", E200_KEY_F6},
    {"F7", E200_KEY_F7},             {"F8", E200_KEY_F8},
    {"F9", E200_KEY_F9},             {"F10", E200_KEY_F10},
    {"F13", E200_KEY_APP1},          {"F14", E200_KEY_APP2},
    {"F15", E200_KEY_APP3},          {"F16", E200_KEY_APP4},
    {"F17", E200_KEY_APP5},          {"F18", E200_KEY_APP6},
    {"F19", E200_KEY_APP7},          {"F20", E200_KEY_APPS},
    {"F21", E200_KEY_CAPTURE},       {"F22", E200_KEY_MEMO},
    {"F23", E200_KEY_REC_ON},        {"F24", E200_KEY_REC_OFF},
    {"KanaMode", E200_KEY_KANA},     {"HiraganaKatakana", E200_KEY_KANA},
    {"ZenkakuHankaku", E200_KEY_KANA}, {"Zenkaku", E200_KEY_KANA},
    {"Hankaku", E200_KEY_KANA},
};

/* The character of a chord: the key's own when it is ASCII, or else (Option
 * on a Mac makes other letters of them) the one a US keyboard has at that
 * place, `code` being KeyboardEvent.code. Letters come without Shift, as
 * the other targets give them. 0 if there is none. */
static uint32_t chord_char(const char *key, const char *code)
{
    static const struct {
        const char *code;
        char ch;
    } places[] = {{"Space", ' '},        {"Minus", '-'},     {"Equal", '='},
                  {"BracketLeft", '['},  {"BracketRight", ']'}, {"Backslash", '\\'},
                  {"Semicolon", ';'},    {"Quote", '\''},    {"Backquote", '`'},
                  {"Comma", ','},        {"Period", '.'},    {"Slash", '/'}};
    if (strncmp(code, "Digit", 5) == 0 && code[5]) return (uint8_t)code[5];
    if (key[0] >= 0x20 && key[0] < 0x7F && !key[1])
        return key[0] >= 'A' && key[0] <= 'Z' ? (uint8_t)(key[0] + 32) : (uint8_t)key[0];
    if (strncmp(code, "Key", 3) == 0 && code[3]) return (uint8_t)(code[3] + 32);
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++)
        if (strcmp(code, places[i].code) == 0) return (uint8_t)places[i].ch;
    return 0;
}

/* A keydown, by KeyboardEvent.key and .code, `mods` as E200_MOD_*. Returns
 * whether it was taken; the browser keeps the others. */
EMSCRIPTEN_KEEPALIVE int web_key(const char *key, const char *code, int mods)
{
    const uint8_t m = (uint8_t)mods;
    for (size_t i = 0; i < sizeof named / sizeof named[0]; i++)
        if (strcmp(key, named[i].name) == 0) {
            push(named[i].key, 0, m);
            return 1;
        }
    if (strcmp(code, "Lang1") == 0) { /* Kana on a Mac's Japanese keyboard */
        push(E200_KEY_KANA, 0, m);
        return 1;
    }
    if (m & (E200_MOD_CTRL | E200_MOD_ALT)) {
        uint32_t ch = chord_char(key, code);
        if (!ch) return 0;
        /* Ctrl+Alt and the digit row stand in for Fn and the digit row, as
         * in the simulator (sim_hal.c). */
        if ((m & E200_MOD_CTRL) && (m & E200_MOD_ALT)) {
            static const char row[] = "1234567890[]";
            const char *at = strchr(row, (int)ch);
            if (at) {
                static const e200_key apps[] = {
                    E200_KEY_APP1, E200_KEY_APP2, E200_KEY_APP3,    E200_KEY_APP4,
                    E200_KEY_APP5, E200_KEY_APP6, E200_KEY_APP7,    E200_KEY_APPS,
                    E200_KEY_CAPTURE, E200_KEY_MEMO, E200_KEY_REC_ON, E200_KEY_REC_OFF};
                push(apps[at - row], 0, 0);
                return 1;
            }
        }
        push(E200_KEY_CHAR, ch, m);
        return 1;
    }
    /* A character: exactly one in the string ("Shift" and "Dead" are names). */
    const char *p = key, *end = key + strlen(key);
    if (p == end) return 0;
    uint32_t cp = e200_utf8_next(&p, end);
    if (p != end || cp < 0x20 || cp == E200_REPLACEMENT_CHAR) return 0;
    push(E200_KEY_CHAR, cp, 0);
    return 1;
}

/* The menu key: Alt pressed and let go alone, or the page's button. */
EMSCRIPTEN_KEEPALIVE void web_menu(void)
{
    push(E200_KEY_MENU, 0, 0);
}

/* A click or tap, in the panel's pixels. */
EMSCRIPTEN_KEEPALIVE void web_pointer(int x, int y)
{
    if (x < 0 || y < 0 || x >= profile.width || y >= profile.height) return;
    push(E200_KEY_POINTER, (uint32_t)x | ((uint32_t)y << 16), 0);
}

/* ---- The page's loop -------------------------------------------------- */

static bool running;

/* Start on a panel such as "792x272" (e200_profile_parse) with the note
 * `path`. Returns whether it could. */
EMSCRIPTEN_KEEPALIVE int web_start(const char *display, const char *path)
{
    static char note[256];
    if (running || !e200_profile_parse(display, &profile)) return 0;
    snprintf(note, sizeof note, "%s", path);
    free(rgba);
    rgba = malloc((size_t)profile.width * profile.height * 4);
    if (!rgba) return 0;
    e200_tryout = true; /* Terminal, Hermes and recordings: "needs the device" */
    running = e200_app_start(note);
    return running;
}

/* One turn: the keys waiting, the timers, the drawing. Quitting starts it
 * again, as on the device, where there is nothing else to go to. Returns
 * false if it cannot. */
EMSCRIPTEN_KEEPALIVE int web_step(void)
{
    if (!running) return 0;
    do {
        if (!e200_app_step()) {
            e200_app_stop();
            running = e200_app_start(NULL);
        }
    } while (running && q_count > 0);
    return running;
}

/* Go on with another panel, as when a phone is turned: the program starts
 * again on it where it was, unsaved text included. False, with nothing
 * changed, if it cannot; the undo history does not come along. */
EMSCRIPTEN_KEEPALIVE int web_resize(const char *display)
{
    e200_display_profile next;
    if (!running || !e200_profile_parse(display, &next)) return 0;
    uint8_t *picture = malloc((size_t)next.width * next.height * 4);
    if (!picture) return 0;
    if (!e200_app_save_session()) {
        free(picture);
        return 0;
    }
    e200_app_stop();
    free(rgba);
    rgba = picture;
    profile = next;
    running = e200_app_start(NULL);
    return running;
}

/* The dictionary has been written to DICT_FILE. False: ask again later. */
EMSCRIPTEN_KEEPALIVE int web_add_dict(void)
{
    return running && e200_app_add_dict();
}

int main(void)
{
    return 0; /* the page calls web_start when its files are there */
}

/* ---- Clock, storage --------------------------------------------------- */

uint64_t e200_hal_millis(void) { return (uint64_t)emscripten_get_now(); }

static int64_t clock_offset; /* Setup's clock moves the page's own time only */

int64_t e200_hal_unix_time(void) { return (int64_t)time(NULL) + clock_offset; }

bool e200_hal_set_time(int64_t unix_s)
{
    clock_offset = unix_s - (int64_t)time(NULL);
    return true;
}

void e200_hal_random(void *buf, size_t n)
{
    uint8_t *p = buf;
    while (n > 0) {
        size_t k = n < 256 ? n : 256; /* getentropy's limit */
        if (getentropy(p, k) != 0) memset(p, 0, k);
        p += k;
        n -= k;
    }
}

const char *e200_hal_storage_root(void) { return NOTES; }

bool e200_hal_storage_free(const char *path, uint64_t *out)
{
    (void)path;
    (void)out;
    return false;
}

const char *e200_hal_settings_file(void) { return NULL; }
const char *e200_hal_dict_file(void) { return DICT_FILE; }

void e200_hal_dict_cache(unsigned *blocks, unsigned *rows)
{
    *blocks = 384; /* as on the device */
    *rows = 640;
}

const char *e200_hal_learn_file(void) { return "/learn.tsv"; }
const char *e200_hal_session_file(void) { return "/session.txt"; }
const char *e200_hal_front_file(void) { return "/session-front.txt"; }
const char *e200_hal_calc_file(void) { return "/session-calc.txt"; }

/* ---- What a page has not got ------------------------------------------ */

const e200_firmware *e200_hal_firmware(void) { return NULL; }

bool e200_hal_ble_kbd_state(e200_ble_kbd_state *st)
{
    memset(st, 0, sizeof *st);
    return false;
}
void e200_hal_ble_kbd_forget(void) {}
void e200_hal_ble_kbd_pair(void) {}

int e200_hal_battery(bool *charging)
{
    *charging = false;
    return -1;
}
bool e200_hal_memory(size_t *free_bytes, size_t *total_bytes)
{
    (void)free_bytes;
    (void)total_bytes;
    return false;
}

bool e200_hal_power_down_due(void) { return false; }
void e200_hal_power_down(bool saved) { (void)saved; }
bool e200_hal_power_idle(void) { return false; }
void e200_hal_power_timeouts(int screen_off_s, int standby_min)
{
    (void)screen_off_s;
    (void)standby_min;
}
bool e200_hal_can_restart(void) { return false; }
void e200_hal_restart(void) {}

const e200_audio_ops *e200_hal_audio(void) { return NULL; }
const e200_speaker_ops *e200_hal_speaker(void) { return NULL; }
int e200_hal_volume(int delta)
{
    (void)delta;
    return -1;
}
void e200_hal_slow_stacks(bool slow) { (void)slow; }

e200_net_state e200_hal_net_state(void) { return E200_NET_DOWN; }
void e200_hal_net_status(e200_net_status *out)
{
    *out = (e200_net_status){E200_WIFI_NONE, 0, E200_TAILNET_NONE};
}
const e200_tls_ops *e200_hal_tls(void) { return NULL; }
const e200_ssh_ops *e200_hal_ssh(void) { return NULL; }
const char *e200_hal_known_hosts_file(void) { return NULL; }
const char *e200_hal_ssh_config_file(void) { return NULL; }
