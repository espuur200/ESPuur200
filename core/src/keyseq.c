/* Keys from a terminal's byte stream. See keyseq.h.
 *
 * What is understood, as xterm, the Linux console and most terminal
 * programs send it:
 *   printable ASCII and UTF-8      the character
 *   CR, LF, CR LF                  Enter (CR LF is one Enter)
 *   Tab, BS, DEL                   Tab, Backspace, Backspace
 *   0x00, 0x01-0x1A, 0x1C-0x1F     Ctrl+Space, Ctrl+A..Z, Ctrl+\ ] ^ _
 *   Esc, then a key                Alt and that key
 *   CSI A B C D H F, SS3 the same  arrows, Home, End
 *   SS3 P Q R S, CSI P Q R S       F1-F4
 *   CSI n ~                        Home, Insert, Delete, End, PgUp, PgDn,
 *                                  F1-F10
 *   CSI [ A..E                     F1-F5 (Linux console)
 *   CSI Z                          Shift+Tab
 *   CSI code ; mod u               any key by its code point (the "CSI u"
 *                                  form of fixterms and kitty), for chords
 *                                  that have no byte of their own, such as
 *                                  Ctrl+Alt+= (CSI 61;7u) or Ctrl+Enter;
 *                                  57363 is the Menu key, as kitty sends it
 * and xterm's modifier parameter (CSI 1;5A is Ctrl+Up). */
#include <stddef.h>

#include "e200/keyseq.h"
#include "e200/utf8.h"

#define ESC 0x1Bu
#define LF  0x0Au
#define CR  0x0Du
#define KITTY_MENU 57363u /* the Menu key's code in kitty's keyboard protocol */
#define KITTY_F21 57384u  /* F21, the capture key, there */
#define KITTY_F22 57385u  /* F22, the memo key */
#define KITTY_F23 57386u  /* F23 and F24: recording on and off */
#define KITTY_F24 57387u

void e200_keyseq_init(e200_keyseq *ks)
{
    ks->len = 0;
    ks->after_cr = false;
}

bool e200_keyseq_pending(const e200_keyseq *ks)
{
    return ks->len > 0;
}

static bool emit(e200_key_event *ev, e200_key key, uint32_t ch, uint8_t mods)
{
    ev->key = key;
    ev->ch = ch;
    ev->mods = mods;
    return true;
}

/* One byte below 0x80, other than Esc, that is a key by itself. */
static bool single(e200_keyseq *ks, uint8_t b, e200_key_event *ev)
{
    switch (b) {
    case CR: ks->after_cr = true; return emit(ev, E200_KEY_ENTER, 0, 0);
    case LF: return emit(ev, E200_KEY_ENTER, 0, 0);
    case '\t': return emit(ev, E200_KEY_TAB, 0, 0);
    case 0x08: case 0x7F: return emit(ev, E200_KEY_BACKSPACE, 0, 0);
    case 0x00: return emit(ev, E200_KEY_CHAR, ' ', E200_MOD_CTRL);
    default: break;
    }
    if (b <= 0x1A) return emit(ev, E200_KEY_CHAR, (uint32_t)('a' + b - 1), E200_MOD_CTRL);
    if (b >= 0x1C && b <= 0x1F) return emit(ev, E200_KEY_CHAR, "\\]^_"[b - 0x1C], E200_MOD_CTRL);
    return emit(ev, E200_KEY_CHAR, b, 0);
}

/* Esc and then the byte b: Alt with whatever b is alone. A chord names its
 * letter in lower case, as the other targets do, with Shift for capitals. */
static bool with_alt(e200_keyseq *ks, uint8_t b, e200_key_event *ev)
{
    single(ks, b, ev);
    ev->mods |= E200_MOD_ALT;
    if (ev->key == E200_KEY_CHAR && ev->ch >= 'A' && ev->ch <= 'Z') {
        ev->ch += 'a' - 'A';
        ev->mods |= E200_MOD_SHIFT;
    }
    return true;
}

/* Begin a key with byte b. */
static bool start(e200_keyseq *ks, uint8_t b, e200_key_event *ev)
{
    ks->len = 0;
    if (b == ESC || (b >= 0xC2 && b <= 0xF4)) {
        ks->buf[ks->len++] = b;
        return false;
    }
    if (b < 0x80) return single(ks, b, ev);
    return false; /* a stray continuation byte, or one UTF-8 never uses */
}

static size_t utf8_length(uint8_t lead)
{
    return lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
}

static bool utf8_byte(e200_keyseq *ks, uint8_t b, e200_key_event *ev)
{
    if ((b & 0xC0u) != 0x80u) return start(ks, b, ev); /* the character broke off */
    ks->buf[ks->len++] = b;
    size_t need = utf8_length(ks->buf[0]);
    if (ks->len < need) return false;
    const char *p = (const char *)ks->buf, *end = p + need;
    uint32_t cp = e200_utf8_next(&p, end);
    ks->len = 0;
    if (p != end) return false; /* overlong, a surrogate or out of range */
    return emit(ev, E200_KEY_CHAR, cp, 0);
}

/* xterm's modifier parameter: 1 + Shift 1, Alt 2, Ctrl 4, Meta 8. */
static uint8_t xterm_mods(unsigned m)
{
    if (m < 2) return 0;
    m -= 1;
    uint8_t out = 0;
    if (m & 1u) out |= E200_MOD_SHIFT;
    if (m & (2u | 8u)) out |= E200_MOD_ALT;
    if (m & 4u) out |= E200_MOD_CTRL;
    return out;
}

static e200_key letter_key(uint8_t f)
{
    switch (f) {
    case 'A': return E200_KEY_UP;
    case 'B': return E200_KEY_DOWN;
    case 'C': return E200_KEY_RIGHT;
    case 'D': return E200_KEY_LEFT;
    case 'H': return E200_KEY_HOME;
    case 'F': return E200_KEY_END;
    case 'P': return E200_KEY_F1;
    case 'Q': return E200_KEY_F2;
    case 'R': return E200_KEY_F3;
    case 'S': return E200_KEY_F4;
    default: return E200_KEY_NONE;
    }
}

static e200_key tilde_key(unsigned n)
{
    switch (n) {
    case 1: case 7: return E200_KEY_HOME;
    case 2: return E200_KEY_INSERT;
    case 3: return E200_KEY_DELETE;
    case 4: case 8: return E200_KEY_END;
    case 5: return E200_KEY_PAGE_UP;
    case 6: return E200_KEY_PAGE_DOWN;
    case 11: return E200_KEY_F1;
    case 12: return E200_KEY_F2;
    case 13: return E200_KEY_F3;
    case 14: return E200_KEY_F4;
    case 15: return E200_KEY_F5;
    case 17: return E200_KEY_F6;
    case 18: return E200_KEY_F7;
    case 19: return E200_KEY_F8;
    case 20: return E200_KEY_F9;
    case 21: return E200_KEY_F10;
    /* F13 to F19 are the app keys and F20 the launcher (hal.h). */
    case 25: return E200_KEY_APP1;
    case 26: return E200_KEY_APP2;
    case 28: return E200_KEY_APP3;
    case 29: return E200_KEY_APP4;
    case 31: return E200_KEY_APP5;
    case 32: return E200_KEY_APP6;
    case 33: return E200_KEY_APP7;
    case 34: return E200_KEY_APPS;
    default: return E200_KEY_NONE; /* F11, F12 and others have no key here */
    }
}

/* CSI code ; mod u: the key whose code point is `code`. A chord names its
 * letter in lower case with Shift for capitals, as with_alt does; without
 * Ctrl or Alt, Shift and a letter give the capital. */
static bool csi_u(unsigned code, uint8_t mods, e200_key_event *ev)
{
    switch (code) {
    case CR: return emit(ev, E200_KEY_ENTER, 0, mods);
    case '\t': return emit(ev, E200_KEY_TAB, 0, mods);
    case 0x08: case 0x7F: return emit(ev, E200_KEY_BACKSPACE, 0, mods);
    case ESC: return emit(ev, E200_KEY_ESC, 0, mods);
    case KITTY_MENU: return emit(ev, E200_KEY_MENU, 0, mods);
    case KITTY_F21: return emit(ev, E200_KEY_CAPTURE, 0, mods);
    case KITTY_F22: return emit(ev, E200_KEY_MEMO, 0, mods);
    case KITTY_F23: return emit(ev, E200_KEY_REC_ON, 0, mods);
    case KITTY_F24: return emit(ev, E200_KEY_REC_OFF, 0, mods);
    default: break;
    }
    if (code < 0x20 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
    bool chord = (mods & (E200_MOD_CTRL | E200_MOD_ALT)) != 0;
    if (code >= 'A' && code <= 'Z') {
        mods |= E200_MOD_SHIFT;
        if (chord) code += 'a' - 'A';
    } else if (code >= 'a' && code <= 'z' && (mods & E200_MOD_SHIFT) && !chord) {
        code -= 'a' - 'A';
    }
    return emit(ev, E200_KEY_CHAR, code, mods);
}

/* The whole sequence is in buf (Esc, '[' or 'O', parameters) and f is its
 * final byte. */
static bool finish(e200_keyseq *ks, uint8_t f, e200_key_event *ev)
{
    bool ss3 = ks->buf[1] == 'O';
    bool overflow = ks->len == sizeof ks->buf;
    unsigned p[3] = {0, 0, 0};
    size_t np = 0;
    for (size_t i = 2; i < ks->len && !overflow; i++) {
        uint8_t c = ks->buf[i];
        if (c >= '0' && c <= '9') {
            if (np < 3 && p[np] < 0x110000u) p[np] = p[np] * 10 + (unsigned)(c - '0');
        } else if (c == ';') {
            np++;
        } else {
            overflow = true; /* a private marker or an intermediate byte: not a key */
        }
    }
    ks->len = 0;
    if (overflow) return false;

    if (ss3) {
        /* Some terminals put the modifier straight after O. */
        uint8_t mods = xterm_mods(p[0]);
        if (f == 'M') return emit(ev, E200_KEY_ENTER, 0, mods);
        e200_key k = letter_key(f);
        return k != E200_KEY_NONE && emit(ev, k, 0, mods);
    }
    /* A touch, from the port: Esc [ 57420 ; x ; y u. */
    if (f == 'u' && p[0] == 57420)
        return emit(ev, E200_KEY_POINTER, (p[1] & 0xFFFFu) | (p[2] << 16), 0);
    uint8_t mods = xterm_mods(p[1]);
    if (f == '~') {
        e200_key k = tilde_key(p[0]);
        return k != E200_KEY_NONE && emit(ev, k, 0, mods);
    }
    if (f == 'Z') return emit(ev, E200_KEY_TAB, 0, E200_MOD_SHIFT);
    if (f == 'u') return csi_u(p[0], mods, ev);
    e200_key k = letter_key(f);
    return k != E200_KEY_NONE && emit(ev, k, 0, mods);
}

static bool esc_byte(e200_keyseq *ks, uint8_t b, e200_key_event *ev)
{
    if (ks->len == 1) {
        if (b == '[' || b == 'O') {
            ks->buf[ks->len++] = b;
            return false;
        }
        if (b == ESC) return emit(ev, E200_KEY_ESC, 0, 0); /* the second one waits */
        ks->len = 0;
        if (b < 0x80) return with_alt(ks, b, ev);
        start(ks, b, ev); /* Esc, then a character outside ASCII */
        return emit(ev, E200_KEY_ESC, 0, 0);
    }

    /* The Linux console's F1-F5: Esc [ [ A..E. */
    if (ks->buf[1] == '[' && ks->len == 2 && b == '[') {
        ks->buf[ks->len++] = b;
        return false;
    }
    if (ks->buf[1] == '[' && ks->len == 3 && ks->buf[2] == '[') {
        ks->len = 0;
        if (b >= 'A' && b <= 'E') return emit(ev, (e200_key)(E200_KEY_F1 + (b - 'A')), 0, 0);
        return start(ks, b, ev);
    }

    if (b >= 0x20 && b <= 0x3F) {
        /* Parameter and intermediate bytes. Past the buffer's end they are
         * still taken, so that the rest is not typed as text; finish then
         * drops the sequence. */
        if (ks->len < sizeof ks->buf) ks->buf[ks->len++] = b;
        return false;
    }
    if (b >= 0x40 && b <= 0x7E) return finish(ks, b, ev);
    return start(ks, b, ev); /* a control byte cuts the sequence off */
}

bool e200_keyseq_feed(e200_keyseq *ks, uint8_t byte, e200_key_event *ev)
{
    if (ks->after_cr) {
        ks->after_cr = false;
        if (byte == LF && ks->len == 0) return false;
    }
    if (ks->len == 0) return start(ks, byte, ev);
    if (ks->buf[0] == ESC) return esc_byte(ks, byte, ev);
    return utf8_byte(ks, byte, ev);
}

bool e200_keyseq_flush(e200_keyseq *ks, e200_key_event *ev)
{
    if (ks->len == 0) return false;
    size_t len = ks->len;
    uint8_t first = ks->buf[0], second = ks->buf[1];
    ks->len = 0;
    if (first != ESC) return false; /* a character cut short */
    if (len == 1) return emit(ev, E200_KEY_ESC, 0, 0);
    if (len == 2) return with_alt(ks, second, ev); /* Alt+[ or Alt+Shift+O */
    return false;
}
