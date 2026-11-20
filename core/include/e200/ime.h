/* Japanese input method: typed romaji becomes kana, Space converts the kana
 * into phrases of kanji and kana, and the user picks among candidates.
 *
 * It needs no hardware layer and does no drawing. The owner passes it key
 * presses, inserts the text it hands back, and draws the text being
 * composed and the candidate list from what the functions below report. */
#ifndef E200_IME_H
#define E200_IME_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/hal.h"
#include "e200/kkc.h"
#include "e200/romaji.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Longest text one key can hand back, and longest text being composed. */
#define E200_IME_TEXT_MAX 1024

typedef enum {
    E200_IME_IDLE,      /* nothing is being composed */
    E200_IME_COMPOSING, /* kana being typed */
    E200_IME_CONVERTING /* phrases shown; candidates being chosen */
} e200_ime_state;

typedef struct {
    e200_kkc *kkc; /* not owned; NULL when Japanese input is not set up */
    bool on;       /* Japanese mode; off passes every key through */
    e200_ime_state state;
    char kana[E200_KKC_READING_MAX + 1];
    size_t kana_len;
    char pending[E200_ROMAJI_PENDING_MAX]; /* typed, not yet a kana */
    int focus;  /* the phrase the keys act on, while converting */
    bool list;  /* the candidate list is showing */
    char out[E200_IME_TEXT_MAX]; /* text for the document, from the last key */
    size_t out_len;

    /* A whole sentence for the kana, made elsewhere (by a language model)
     * and offered in place of the converter's phrases. */
    e200_kkc_sentence offer;
    char offer_kana[E200_KKC_READING_MAX];
    size_t offer_kana_len; /* 0 when nothing is offered */
} e200_ime;

void e200_ime_init(e200_ime *ime, e200_kkc *kkc);

/* True for a key that switches Japanese mode: Ctrl+Space, Ctrl+\\ or the
 * Kana key. F9 is not one: it is Cancel in every dialog, as on the HP 200LX.
 * The desktop input methods take Ctrl+Space, so Ctrl+\\ is the one that
 * reaches the simulator there. */
bool e200_ime_is_toggle(const e200_key_event *ev);

/* Apply one key. Returns true if the key was used up. Either way, when
 * ime->out_len is not 0 afterwards, ime->out holds text to insert first;
 * the caller sets out_len back to 0 once it has. A key that is not used
 * up is the caller's to act on as usual. */
bool e200_ime_key(e200_ime *ime, const e200_key_event *ev);

/* True while text is being composed or converted. */
bool e200_ime_active(const e200_ime *ime);

/* The text being composed, as it should appear at the cursor: up to cap
 * bytes, not NUL-terminated. While converting, [*focus_from, *focus_to) is
 * the phrase in focus; otherwise the two are equal. Returns the length. */
size_t e200_ime_preedit(const e200_ime *ime, char *buf, size_t cap, size_t *focus_from,
                        size_t *focus_to);

/* The candidate list for the phrase in focus: its length, or 0 when the
 * list is not showing. *selected receives the one in use. */
int e200_ime_candidates(const e200_ime *ime, int *selected);
const char *e200_ime_candidate(const e200_ime *ime, int index);
/* Use candidate `index` for the phrase in focus. */
void e200_ime_pick(e200_ime *ime, int index);

/* Offer sentence `s` for kana[0..len). It applies while that kana is
 * being converted: Tab then shows it in place of the phrases. NULL takes
 * the offer back. */
void e200_ime_offer(e200_ime *ime, const char *kana, size_t len, const e200_kkc_sentence *s);

/* True if an offer was made for the kana being composed or converted. */
bool e200_ime_offered(const e200_ime *ime);

/* The offered sentence, NUL-terminated, while it applies and differs from
 * what is showing; otherwise NULL. */
const char *e200_ime_offer_text(const e200_ime *ime);

/* Drop whatever is being composed. */
void e200_ime_reset(e200_ime *ime);

#ifdef __cplusplus
}
#endif

#endif
