#include "e200/ime.h"

#include <string.h>

void e200_ime_init(e200_ime *ime, e200_kkc *kkc)
{
    memset(ime, 0, sizeof *ime);
    ime->kkc = kkc;
}

void e200_ime_reset(e200_ime *ime)
{
    if (ime->kkc) e200_kkc_cancel(ime->kkc);
    ime->state = E200_IME_IDLE;
    ime->kana_len = 0;
    ime->pending[0] = '\0';
    ime->focus = 0;
    ime->list = false;
    ime->offer_kana_len = 0;
}

bool e200_ime_is_toggle(const e200_key_event *ev)
{
    return ev->key == E200_KEY_KANA || ev->key == E200_KEY_F9 ||
           (ev->key == E200_KEY_CHAR && ev->mods == E200_MOD_CTRL &&
            (ev->ch == ' ' || ev->ch == '\\'));
}

bool e200_ime_active(const e200_ime *ime)
{
    return ime->state != E200_IME_IDLE;
}

/* ---- Handing text back -------------------------------------------------- */

static void emit(e200_ime *ime, const char *text, size_t n)
{
    if (ime->out_len + n > sizeof ime->out) return;
    memcpy(ime->out + ime->out_len, text, n);
    ime->out_len += n;
}

/* Turn what is still pending into kana: a last "n" becomes ん. */
static void flush_pending(e200_ime *ime)
{
    e200_romaji_feed(ime->pending, ime->kana, E200_KKC_READING_MAX, &ime->kana_len, true);
    ime->pending[0] = '\0';
}

/* Hand back everything being composed, as it shows, and go idle. */
static void commit(e200_ime *ime)
{
    if (ime->state == E200_IME_COMPOSING) {
        flush_pending(ime);
        emit(ime, ime->kana, ime->kana_len);
    } else if (ime->state == E200_IME_CONVERTING) {
        for (int i = 0; i < e200_kkc_segments(ime->kkc); i++) {
            const char *text = e200_kkc_text(ime->kkc, i);
            emit(ime, text, strlen(text));
        }
        e200_kkc_commit(ime->kkc);
    }
    e200_ime_reset(ime);
}

/* Hand back the kana as katakana, and remember that choice. */
static void commit_katakana(e200_ime *ime)
{
    flush_pending(ime);
    char kata[E200_KKC_READING_MAX];
    size_t n = e200_kana_to_katakana(ime->kana, ime->kana_len, kata, sizeof kata);
    emit(ime, kata, n);
    if (n != ime->kana_len || memcmp(kata, ime->kana, n) != 0)
        e200_kkc_learn(ime->kkc, ime->kana, ime->kana_len, kata, n);
    e200_ime_reset(ime);
}

/* ---- Composing ---------------------------------------------------------- */

static bool starts_kana(uint32_t ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch < 0x80 && ch > ' ' && strchr("-,.[]/~!?", (int)ch));
}

static void type_char(e200_ime *ime, char c)
{
    size_t n = strlen(ime->pending);
    /* One key adds at most a small kana and a kana with a small one. */
    if (n + 2 > sizeof ime->pending || ime->kana_len + 12 > E200_KKC_READING_MAX) return;
    ime->pending[n] = c;
    ime->pending[n + 1] = '\0';
    e200_romaji_feed(ime->pending, ime->kana, E200_KKC_READING_MAX, &ime->kana_len, false);
    ime->state = E200_IME_COMPOSING;
}

static void erase_char(e200_ime *ime)
{
    size_t n = strlen(ime->pending);
    if (n > 0) {
        ime->pending[n - 1] = '\0';
    } else {
        while (ime->kana_len > 0) {
            unsigned char c = (unsigned char)ime->kana[--ime->kana_len];
            if ((c & 0xC0u) != 0x80u) break;
        }
    }
    if (ime->kana_len == 0 && ime->pending[0] == '\0') e200_ime_reset(ime);
}

static void start_conversion(e200_ime *ime)
{
    flush_pending(ime);
    if (ime->kana_len == 0) {
        e200_ime_reset(ime);
    } else if (e200_kkc_convert(ime->kkc, ime->kana, ime->kana_len)) {
        ime->state = E200_IME_CONVERTING;
        ime->focus = 0;
        ime->list = false;
    }
}

static bool key_composing(e200_ime *ime, const e200_key_event *ev)
{
    bool chord = (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) != 0;
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (chord) {
            commit(ime);
            return false;
        }
        if (ev->ch == ' ')
            start_conversion(ime);
        else if (ev->ch > ' ' && ev->ch < 0x7F)
            type_char(ime, (char)ev->ch);
        return true;
    case E200_KEY_ENTER:
    case E200_KEY_F6:
        commit(ime);
        return true;
    case E200_KEY_F7:
        commit_katakana(ime);
        return true;
    case E200_KEY_BACKSPACE:
        erase_char(ime);
        return true;
    case E200_KEY_ESC:
        e200_ime_reset(ime);
        return true;
    case E200_KEY_QUIT:
        commit(ime);
        return false;
    default:
        return true; /* other keys wait until the text is settled */
    }
}

/* ---- Converting --------------------------------------------------------- */

static void step_candidate(e200_ime *ime, int by)
{
    int count = e200_kkc_candidates(ime->kkc, ime->focus);
    if (count <= 0) return;
    int sel = (e200_kkc_selected(ime->kkc) + by + count) % count;
    e200_kkc_select(ime->kkc, sel);
    ime->list = true;
}

/* Show the phrase in focus as its reading, in hiragana or katakana. */
static void pick_kana(e200_ime *ime, bool katakana)
{
    size_t len;
    const char *reading = e200_kkc_reading(ime->kkc, ime->focus, &len);
    char want[E200_KKC_READING_MAX];
    if (katakana)
        len = e200_kana_to_katakana(reading, len, want, sizeof want);
    else
        memcpy(want, reading, len);
    int count = e200_kkc_candidates(ime->kkc, ime->focus);
    for (int i = 0; i < count; i++) {
        const char *c = e200_kkc_candidate(ime->kkc, i);
        if (strlen(c) == len && memcmp(c, want, len) == 0) {
            e200_kkc_select(ime->kkc, i);
            return;
        }
    }
}

/* ---- An offered sentence ------------------------------------------------ */

void e200_ime_offer(e200_ime *ime, const char *kana, size_t len, const e200_kkc_sentence *s)
{
    ime->offer_kana_len = 0;
    if (!s || len == 0 || len > sizeof ime->offer_kana) return;
    memcpy(ime->offer_kana, kana, len);
    ime->offer_kana_len = len;
    ime->offer = *s;
}

bool e200_ime_offered(const e200_ime *ime)
{
    return ime->state != E200_IME_IDLE && ime->offer_kana_len > 0 &&
           ime->offer_kana_len == ime->kana_len &&
           memcmp(ime->offer_kana, ime->kana, ime->kana_len) == 0;
}

const char *e200_ime_offer_text(const e200_ime *ime)
{
    if (ime->state != E200_IME_CONVERTING || !e200_ime_offered(ime)) return NULL;
    /* Nothing to offer if the phrases already say the same. */
    const char *want = ime->offer.text;
    for (int i = 0; i < e200_kkc_segments(ime->kkc); i++) {
        const char *text = e200_kkc_text(ime->kkc, i);
        size_t n = strlen(text);
        if (strncmp(want, text, n) != 0) return ime->offer.text;
        want += n;
    }
    return *want ? ime->offer.text : NULL;
}

static bool key_idle(e200_ime *ime, const e200_key_event *ev);

static bool key_converting(e200_ime *ime, const e200_key_event *ev)
{
    bool chord = (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    int segs = e200_kkc_segments(ime->kkc);
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (!chord && ev->ch == ' ') {
            step_candidate(ime, shift ? -1 : 1);
            return true;
        }
        /* Anything else settles the text and is then a key of its own. */
        commit(ime);
        return chord ? false : key_idle(ime, ev);
    case E200_KEY_DOWN:
        step_candidate(ime, 1);
        return true;
    case E200_KEY_UP:
        step_candidate(ime, -1);
        return true;
    case E200_KEY_LEFT:
    case E200_KEY_RIGHT: {
        int by = ev->key == E200_KEY_RIGHT ? 1 : -1;
        if (shift) {
            e200_kkc_resize(ime->kkc, ime->focus, by);
        } else if (ime->focus + by >= 0 && ime->focus + by < segs) {
            ime->focus += by;
        }
        ime->list = false;
        return true;
    }
    case E200_KEY_F6:
    case E200_KEY_F7:
        pick_kana(ime, ev->key == E200_KEY_F7);
        ime->list = false;
        return true;
    case E200_KEY_TAB:
        if (!chord && e200_ime_offer_text(ime) && e200_kkc_use_sentence(ime->kkc, &ime->offer)) {
            ime->focus = 0;
            ime->list = false;
        }
        return true;
    case E200_KEY_ENTER:
        commit(ime);
        return true;
    case E200_KEY_ESC:
    case E200_KEY_BACKSPACE:
        /* Back to the kana, to correct it or convert again. */
        e200_kkc_cancel(ime->kkc);
        ime->state = E200_IME_COMPOSING;
        ime->list = false;
        return true;
    case E200_KEY_QUIT:
        commit(ime);
        return false;
    default:
        return true;
    }
}

static bool key_idle(e200_ime *ime, const e200_key_event *ev)
{
    if (ev->key == E200_KEY_CHAR && !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) &&
        starts_kana(ev->ch)) {
        type_char(ime, (char)ev->ch);
        return true;
    }
    return false; /* digits, capitals, other signs and all other keys pass through */
}

bool e200_ime_key(e200_ime *ime, const e200_key_event *ev)
{
    if (!ime->kkc) return false;
    if (e200_ime_is_toggle(ev)) {
        commit(ime);
        ime->on = !ime->on;
        return true;
    }
    if (!ime->on) return false;
    switch (ime->state) {
    case E200_IME_COMPOSING: return key_composing(ime, ev);
    case E200_IME_CONVERTING: return key_converting(ime, ev);
    default: return key_idle(ime, ev);
    }
}

/* ---- What to draw ------------------------------------------------------- */

size_t e200_ime_preedit(const e200_ime *ime, char *buf, size_t cap, size_t *focus_from,
                        size_t *focus_to)
{
    size_t len = 0;
    *focus_from = *focus_to = 0;
    if (ime->state == E200_IME_COMPOSING) {
        size_t pend = strlen(ime->pending);
        if (ime->kana_len + pend > cap) return 0;
        memcpy(buf, ime->kana, ime->kana_len);
        memcpy(buf + ime->kana_len, ime->pending, pend);
        len = ime->kana_len + pend;
        *focus_from = *focus_to = len;
    } else if (ime->state == E200_IME_CONVERTING) {
        for (int i = 0; i < e200_kkc_segments(ime->kkc); i++) {
            const char *text = e200_kkc_text(ime->kkc, i);
            size_t n = strlen(text);
            if (len + n > cap) break;
            if (i == ime->focus) *focus_from = len;
            memcpy(buf + len, text, n);
            len += n;
            if (i == ime->focus) *focus_to = len;
        }
    }
    return len;
}

int e200_ime_candidates(const e200_ime *ime, int *selected)
{
    if (ime->state != E200_IME_CONVERTING || !ime->list) return 0;
    if (selected) *selected = e200_kkc_selected(ime->kkc);
    return e200_kkc_candidates(ime->kkc, ime->focus);
}

const char *e200_ime_candidate(const e200_ime *ime, int index)
{
    return e200_kkc_candidate(ime->kkc, index);
}

void e200_ime_pick(e200_ime *ime, int index)
{
    if (ime->state != E200_IME_CONVERTING) return;
    if (index >= 0 && index < e200_kkc_candidates(ime->kkc, ime->focus))
        e200_kkc_select(ime->kkc, index);
}
