/* Romaji to kana, as typed on a QWERTY keyboard. */
#ifndef E200_ROMAJI_H
#define E200_ROMAJI_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Longest run of typed characters that can still be waiting for more. */
#define E200_ROMAJI_PENDING_MAX 8

/* Convert what is decided of the typed characters in `pending` (a
 * NUL-terminated string, changed in place) and append the kana to `out`,
 * which holds *out_len bytes of at most out_cap. What may still grow into a
 * kana ("k", "sh", a single "n") stays in `pending`, unless `flush` is set:
 * then a last "n" becomes ん and anything else is passed through as typed.
 *
 * Characters that are not romaji are passed through too, except the signs
 * that have a Japanese form: - , . [ ] / ~ ! ? become ー 、 。 「 」 ・ 〜 ！ ？.
 * Returns false, leaving `pending` as far as it got, if `out` is full. */
bool e200_romaji_feed(char *pending, char *out, size_t out_cap, size_t *out_len, bool flush);

/* Copy text, turning hiragana into katakana. Returns the length written,
 * which never exceeds `cap`; text that does not fit is cut at a character
 * boundary. The result is not NUL-terminated. */
size_t e200_kana_to_katakana(const char *in, size_t n, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
