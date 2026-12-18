#include "e200/hidkbd.h"

#include <string.h>

/* Modifier byte of a boot report. */
#define HID_LCTRL  0x01u
#define HID_LSHIFT 0x02u
#define HID_LALT   0x04u
#define HID_LGUI   0x08u
#define HID_RCTRL  0x10u
#define HID_RSHIFT 0x20u
#define HID_RALT   0x40u
#define HID_RGUI   0x80u

/* Usages (HID Usage Tables, Keyboard/Keypad page). */
#define U_A           0x04
#define U_Z           0x1D
#define U_1           0x1E
#define U_ENTER       0x28
#define U_ESC         0x29
#define U_BACKSPACE   0x2A
#define U_TAB         0x2B
#define U_SPACE       0x2C
#define U_GRAVE       0x35 /* Hankaku/Zenkaku on a JIS keyboard */
#define U_SLASH       0x38
#define U_CAPS        0x39
#define U_F1          0x3A
#define U_F10         0x43
#define U_F13         0x68 /* to F19: the app keys */
#define U_F19         0x6E
#define U_F20         0x6F /* the launcher */
#define U_F21         0x70 /* the capture key */
#define U_F22         0x71 /* the memo key */
#define U_F23         0x72 /* recording on */
#define U_F24         0x73 /* recording off */
#define U_INSERT      0x49
#define U_HOME        0x4A
#define U_PAGE_UP     0x4B
#define U_DELETE      0x4C
#define U_END         0x4D
#define U_PAGE_DOWN   0x4E
#define U_RIGHT       0x4F
#define U_LEFT        0x50
#define U_DOWN        0x51
#define U_UP          0x52
#define U_KP_SLASH    0x54
#define U_KP_ENTER    0x58
#define U_KP_1        0x59
#define U_KP_DOT      0x63
#define U_NON_US_BSL  0x64
#define U_APPLICATION 0x65
#define U_POWER       0x66 /* the screen off now */
#define U_STANDBY     0xA5 /* reserved in the HID tables: the ESPuur200's deep standby */
#define U_INTL1       0x87 /* JIS: \ _ (ro) */
#define U_INTL2       0x88 /* JIS: Katakana/Hiragana */
#define U_INTL3       0x89 /* JIS: yen | */
#define U_LANG1       0x90 /* Kana on a Mac keyboard */
#define U_LANG5       0x94 /* Hankaku/Zenkaku */

bool e200_hid_layout_parse(const char *name, e200_hid_layout *out)
{
    if (strcmp(name, "us") == 0 || strcmp(name, "US") == 0) {
        *out = E200_HID_LAYOUT_US;
        return true;
    }
    if (strcmp(name, "jis") == 0 || strcmp(name, "JIS") == 0 || strcmp(name, "jp") == 0) {
        *out = E200_HID_LAYOUT_JIS;
        return true;
    }
    return false;
}

/* Usages 0x1E (1) to 0x38 (/), unshifted and shifted; 0 is no character.
 * Enter, Esc, Backspace, Tab and Space (0x28-0x2C) are not read from here. */
static const char us_keys[][2] = {
    {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'},
    {'7', '&'}, {'8', '*'}, {'9', '('}, {'0', ')'}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {'-', '_'}, {'=', '+'}, {'[', '{'}, {']', '}'}, {'\\', '|'},
    {'#', '~'}, {';', ':'}, {'\'', '"'}, {'`', '~'}, {',', '<'}, {'.', '>'},
    {'/', '?'},
};

/* A JIS keyboard: Shift+0 gives nothing, 0x31 and 0x32 are both the ] key
 * (keyboards differ in which they send), and 0x35 is Hankaku/Zenkaku. */
static const char jis_keys[][2] = {
    {'1', '!'}, {'2', '"'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '&'},
    {'7', '\''}, {'8', '('}, {'9', ')'}, {'0', 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {'-', '='}, {'^', '~'}, {'@', '`'}, {'[', '{'}, {']', '}'},
    {']', '}'}, {';', '+'}, {':', '*'}, {0, 0}, {',', '<'}, {'.', '>'},
    {'/', '?'},
};

static const char keypad[] = "/*-+\0" "1234567890.";

static e200_key special(uint8_t u)
{
    if (u >= U_F1 && u <= U_F10) return (e200_key)(E200_KEY_F1 + (u - U_F1));
    if (u >= U_F13 && u <= U_F19) return (e200_key)(E200_KEY_APP1 + (u - U_F13));
    if (u == U_F20) return E200_KEY_APPS;
    if (u == U_F21) return E200_KEY_CAPTURE;
    if (u == U_F22) return E200_KEY_MEMO;
    if (u == U_F23) return E200_KEY_REC_ON;
    if (u == U_F24) return E200_KEY_REC_OFF;
    if (u == U_POWER) return E200_KEY_SCREEN_OFF;
    if (u == U_STANDBY) return E200_KEY_STANDBY;
    switch (u) {
    case U_ENTER:
    case U_KP_ENTER: return E200_KEY_ENTER;
    case U_ESC: return E200_KEY_ESC;
    case U_BACKSPACE: return E200_KEY_BACKSPACE;
    case U_TAB: return E200_KEY_TAB;
    case U_INSERT: return E200_KEY_INSERT;
    case U_HOME: return E200_KEY_HOME;
    case U_PAGE_UP: return E200_KEY_PAGE_UP;
    case U_DELETE: return E200_KEY_DELETE;
    case U_END: return E200_KEY_END;
    case U_PAGE_DOWN: return E200_KEY_PAGE_DOWN;
    case U_RIGHT: return E200_KEY_RIGHT;
    case U_LEFT: return E200_KEY_LEFT;
    case U_DOWN: return E200_KEY_DOWN;
    case U_UP: return E200_KEY_UP;
    case U_APPLICATION: return E200_KEY_MENU;
    /* The keys that switch input on a Japanese or Mac keyboard. */
    case U_INTL2:
    case U_LANG1:
    case U_LANG5: return E200_KEY_KANA;
    default: return E200_KEY_NONE;
    }
}

/* The character a key gives, unshifted or shifted, or 0. */
static uint32_t character(e200_hid_layout layout, uint8_t u, bool shift)
{
    if (u == U_SPACE) return ' ';
    if (u >= U_1 && u <= U_SLASH) {
        const char(*t)[2] = layout == E200_HID_LAYOUT_JIS ? jis_keys : us_keys;
        return (uint8_t)t[u - U_1][shift ? 1 : 0];
    }
    if (u >= U_KP_SLASH && u <= U_KP_DOT) return (uint8_t)keypad[u - U_KP_SLASH];
    if (u == U_NON_US_BSL) return shift ? '|' : '\\';
    /* Only JIS keyboards have these; the yen key gives a backslash, which
     * a Japanese font draws as the yen sign. */
    if (u == U_INTL1) return shift ? '_' : '\\';
    if (u == U_INTL3) return shift ? '|' : '\\';
    return 0;
}

bool e200_hidkbd_key(e200_hid_layout layout, uint8_t usage, uint8_t mods, bool caps,
                     e200_key_event *ev)
{
    uint8_t m = 0;
    if (mods & (HID_LSHIFT | HID_RSHIFT)) m |= E200_MOD_SHIFT;
    if (mods & (HID_LCTRL | HID_RCTRL)) m |= E200_MOD_CTRL;
    if (mods & (HID_LALT | HID_RALT)) m |= E200_MOD_ALT;
    bool shift = (m & E200_MOD_SHIFT) != 0;

    if (layout == E200_HID_LAYOUT_JIS && usage == U_GRAVE) {
        *ev = (e200_key_event){E200_KEY_KANA, 0, m};
        return true;
    }
    e200_key k = special(usage);
    if (k != E200_KEY_NONE) {
        *ev = (e200_key_event){k, 0, m};
        return true;
    }
    /* With the Windows or Command key held a key is a command for the host
     * it was made for, not text. */
    if (mods & (HID_LGUI | HID_RGUI)) return false;

    uint32_t ch;
    bool chord = (m & (E200_MOD_CTRL | E200_MOD_ALT)) != 0;
    if (usage >= U_A && usage <= U_Z) {
        uint32_t lower = (uint32_t)('a' + (usage - U_A));
        /* A chord names the key, as the simulator reports it: Ctrl+Shift+S
         * is 's' with both modifiers. */
        ch = !chord && (shift != caps) ? lower - 32 : lower;
    } else {
        ch = character(layout, usage, shift && !chord);
        if (ch == 0) return false;
    }
    /* Plain typing comes without modifiers, Shift already applied, as
     * text does from the simulator and from a terminal. */
    *ev = (e200_key_event){E200_KEY_CHAR, ch, chord ? m : 0};
    return true;
}

void e200_hidkbd_init(e200_hidkbd *k, e200_hid_layout layout)
{
    memset(k, 0, sizeof *k);
    k->layout = layout;
}

void e200_hidkbd_release(e200_hidkbd *k)
{
    k->mods = 0;
    memset(k->keys, 0, sizeof k->keys);
    k->repeat_usage = 0;
    k->alt_alone = false;
}

static bool held(const uint8_t *keys, uint8_t u)
{
    for (int i = 0; i < E200_HIDKBD_KEYS; i++)
        if (keys[i] == u) return true;
    return false;
}

bool e200_hidkbd_report(e200_hidkbd *k, const uint8_t *report, size_t len, uint64_t now_ms)
{
    if (len < 2 + E200_HIDKBD_KEYS) return false;
    const uint8_t mods = report[0];
    const uint8_t *keys = report + 2;
    /* Too many keys down (phantom state): the keyboard cannot say which,
     * so keep what was known. */
    if (keys[0] == 0x01) return true;

    for (int i = 0; i < E200_HIDKBD_KEYS; i++) {
        uint8_t u = keys[i];
        if (u < U_A || held(k->keys, u)) continue;
        if (u == U_CAPS) {
            k->caps = !k->caps;
            continue;
        }
        e200_key_event ev;
        if (!e200_hidkbd_key(k->layout, u, mods, k->caps, &ev)) continue;
        if (k->queue_len < E200_HIDKBD_QUEUE) k->queue[k->queue_len++] = ev;
        if (ev.key != E200_KEY_KANA) {
            k->repeat_usage = u;
            k->repeat_ev = ev;
            k->repeat_at = now_ms + E200_HIDKBD_REPEAT_DELAY_MS;
        }
    }
    if (k->repeat_usage && !held(keys, k->repeat_usage)) k->repeat_usage = 0;

    /* Alt alone, pressed and let go: the menu key. */
    const uint8_t alt = HID_LALT | HID_RALT;
    bool any_key = false;
    for (int i = 0; i < E200_HIDKBD_KEYS; i++) any_key = any_key || keys[i] != 0;
    if ((mods & alt) && !(k->mods & alt))
        k->alt_alone = !any_key && !(mods & ~alt);
    else if (any_key || (mods & ~alt))
        k->alt_alone = false;
    if (!(mods & alt) && (k->mods & alt)) {
        if (k->alt_alone && !any_key && mods == 0 && k->queue_len < E200_HIDKBD_QUEUE)
            k->queue[k->queue_len++] = (e200_key_event){E200_KEY_MENU, 0, 0};
        k->alt_alone = false;
    }
    k->mods = mods;
    memcpy(k->keys, keys, sizeof k->keys);
    return true;
}

bool e200_hidkbd_next(e200_hidkbd *k, e200_key_event *ev, uint64_t now_ms)
{
    if (k->queue_len > 0) {
        *ev = k->queue[0];
        k->queue_len--;
        memmove(k->queue, k->queue + 1, k->queue_len * sizeof k->queue[0]);
        return true;
    }
    if (k->repeat_usage && now_ms >= k->repeat_at) {
        *ev = k->repeat_ev;
        k->repeat_at += E200_HIDKBD_REPEAT_RATE_MS;
        /* A caller that fell behind gets one repeat, not a burst. */
        if (k->repeat_at <= now_ms) k->repeat_at = now_ms + E200_HIDKBD_REPEAT_RATE_MS;
        return true;
    }
    return false;
}

int e200_hidkbd_wait_ms(const e200_hidkbd *k, uint64_t now_ms)
{
    if (k->queue_len > 0) return 0;
    if (!k->repeat_usage) return -1;
    return k->repeat_at > now_ms ? (int)(k->repeat_at - now_ms) : 0;
}
