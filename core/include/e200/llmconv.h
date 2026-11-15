/* Kana-kanji conversion by a language model: the request that asks for a
 * whole sentence, and the reading of its answer.
 *
 * The model is given the reading in kana and the text before the cursor,
 * and answers with the sentence cut into phrases, each with its reading.
 * An answer whose readings do not give back exactly the kana that was
 * typed is not used, so what is offered always has the sounds the user
 * typed. The request is sent by the completion client (complete.h). */
#ifndef E200_LLMCONV_H
#define E200_LLMCONV_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/kkc.h"
#include "e200/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most text of the note sent with the reading, counted back from the
 * cursor. It helps the model choose between words that sound alike. */
#define E200_LLMCONV_CONTEXT_MAX 1000

/* The JSON body of a request to convert kana[0..kana_len), which follows
 * context[0..context_len) in the note. Returns a string to free(), or NULL
 * if memory ran out. */
char *e200_llmconv_request(const e200_settings *s, const char *context, size_t context_len,
                           const char *kana, size_t kana_len);

/* Read the model's answer into phrases of `kana`. Readings are compared
 * with the kana after katakana is turned into hiragana and full-width
 * letters, digits and signs into ASCII. Returns false if the answer is not
 * in the form asked for or its readings do not add up to the kana. */
bool e200_llmconv_parse(const char *reply, size_t len, const char *kana, size_t kana_len,
                        e200_kkc_sentence *out);

#ifdef __cplusplus
}
#endif

#endif
