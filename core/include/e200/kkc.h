/* Kana-kanji conversion: turns a reading in kana into phrases, each with a
 * list of candidates, and remembers what the user chose.
 *
 * A conversion picks the cheapest way through all the dictionary words
 * that fit the reading, counting each word's cost and the cost of joining
 * it to the word before. The result is cut into phrases: a word together
 * with the particles and endings that follow it. */
#ifndef E200_KKC_H
#define E200_KKC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/dict.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_KKC_READING_MAX 192   /* bytes of kana in one conversion (64 kana) */
#define E200_KKC_SEGMENTS_MAX 24   /* phrases in one conversion */
#define E200_KKC_TEXT_MAX 256      /* bytes of one phrase or candidate, with its NUL */
#define E200_KKC_CANDIDATES_MAX 100
#define E200_KKC_LEARNED_MAX 1000  /* choices remembered; the oldest are dropped */
#define E200_KKC_SENTENCE_MAX 768  /* bytes of a sentence given from outside, with its NUL */

typedef struct e200_kkc e200_kkc;

/* `dict` may be NULL: then a reading converts only to hiragana and
 * katakana. The dictionary is not owned and must outlive the converter.
 * Returns NULL if memory ran out. */
e200_kkc *e200_kkc_new(e200_dict *dict);
void e200_kkc_free(e200_kkc *k);
bool e200_kkc_has_dict(const e200_kkc *k);

/* Give a converter made without a dictionary one that came later. What it
 * had learned by then is dropped, as its ids meant nothing, and the learn
 * file, if one is set, is read again. Returns false, with nothing changed,
 * while a conversion is open or when it has a dictionary already. */
bool e200_kkc_set_dict(e200_kkc *k, e200_dict *dict);

/* Convert a reading. Returns false, with no phrases, if it is empty or
 * longer than E200_KKC_READING_MAX. */
bool e200_kkc_convert(e200_kkc *k, const char *reading, size_t len);

/* The phrases of the current conversion, in order. */
int e200_kkc_segments(const e200_kkc *k);
const char *e200_kkc_text(const e200_kkc *k, int seg); /* as converted, NUL-terminated */
const char *e200_kkc_reading(const e200_kkc *k, int seg, size_t *len); /* not terminated */

/* Make phrase `seg` longer (chars > 0) or shorter by that many characters
 * of its reading. The phrases after it are converted again; the ones before
 * it stay. Returns false if the phrase cannot change that way. */
bool e200_kkc_resize(e200_kkc *k, int seg, int chars);

/* The candidates for a phrase, the one showing first. The list is kept
 * until another phrase's list is asked for or the phrases change; the
 * indexes below refer to it. Returns the number of candidates. */
int e200_kkc_candidates(e200_kkc *k, int seg);
const char *e200_kkc_candidate(const e200_kkc *k, int index);
int e200_kkc_selected(const e200_kkc *k); /* index of the one showing */
void e200_kkc_select(e200_kkc *k, int index);

/* A whole sentence for the current reading, made elsewhere (by a language
 * model): its phrases in order, each a stretch of the reading and the text
 * written for it. The texts follow one another in `text`. */
typedef struct {
    int n;
    uint16_t reading_len[E200_KKC_SEGMENTS_MAX];
    uint16_t text_len[E200_KKC_SEGMENTS_MAX]; /* each less than E200_KKC_TEXT_MAX */
    char text[E200_KKC_SENTENCE_MAX];         /* NUL-terminated */
    size_t len;
} e200_kkc_sentence;

/* Show `s` in place of the current phrases. Each phrase keeps its own
 * candidates and can be resized as usual, and a phrase that differs from
 * what the converter had for that stretch counts as chosen, so it is
 * remembered on commit. Returns false, changing nothing, if there is no
 * conversion or the readings do not add up to its reading. */
bool e200_kkc_use_sentence(e200_kkc *k, const e200_kkc_sentence *s);

/* Finish the conversion: remember the phrases the user chose or resized,
 * so that they come first next time. No phrases remain afterwards. */
void e200_kkc_commit(e200_kkc *k);
/* Drop the conversion without remembering anything. */
void e200_kkc_cancel(e200_kkc *k);

/* Remember that `reading` was written as `text`. */
void e200_kkc_learn(e200_kkc *k, const char *reading, size_t reading_len, const char *text,
                    size_t text_len);
int e200_kkc_learned(const e200_kkc *k); /* number of choices remembered */

/* Name the file that keeps the remembered choices and read it if it
 * exists. NULL keeps them in memory only. */
void e200_kkc_set_learn_file(e200_kkc *k, const char *path);
/* Write the remembered choices if they changed since they were read or
 * written. Returns false if the file could not be written. */
bool e200_kkc_save_learned(e200_kkc *k);

#ifdef __cplusplus
}
#endif

#endif
