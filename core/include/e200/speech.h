/* Reading aloud: text goes to a speech model over the OpenAI-style
 * audio/speech endpoint (OpenRouter's), and the sound that comes back plays
 * as it arrives (docs/dev/software/Dev-Read-Aloud.md).
 *
 * The text is sent in pieces of some 25 seconds of speech, each asked for
 * when the one before it has arrived, so that a long text needs no more
 * memory than a short one and stopping wastes little. Two threads exist
 * only while something is read: one fetches into a buffer, one plays from
 * it. Nothing here waits: start, stop and poll return at once. */
#ifndef E200_SPEECH_H
#define E200_SPEECH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/hal.h"
#include "e200/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_READER_IDLE = 0,
    E200_READER_LOADING, /* asked for, or waiting for more sound */
    E200_READER_PLAYING,
    E200_READER_DONE,    /* read to the end; poll then says IDLE */
    E200_READER_FAILED   /* the reason is in `why`; poll then says IDLE */
} e200_reader_state;

typedef struct e200_reader e200_reader;

/* `spk` is the target's speaker; NULL gives no reader (NULL). The settings
 * are copied. Without an API key the reader is there, and says so when
 * asked to read. */
e200_reader *e200_reader_new(const e200_settings *s, const e200_speaker_ops *spk);
void e200_reader_free(e200_reader *r);

/* Read n bytes of Markdown, in place of what is being read. False, with a
 * short reason in why, if it cannot start. */
bool e200_reader_start(e200_reader *r, const char *text, size_t n, char *why, size_t why_cap);
void e200_reader_stop(e200_reader *r);
/* True while something is read (LOADING or PLAYING), without ending DONE
 * or FAILED as poll does. */
bool e200_reader_busy(const e200_reader *r);
e200_reader_state e200_reader_poll(e200_reader *r, char *why, size_t why_cap);

/* Called with true before the threads are made and false afterwards: the
 * device puts their stacks in its larger, slower memory
 * (e200_hal_slow_stacks). */
extern void (*e200_speech_stack_hint)(bool slow);

/* ---- Volume, for the targets' speakers --------------------------------- */

/* What to multiply samples by at a level of 0 to E200_VOLUME_MAX, as a part
 * of 32768: 4 dB a step, 0 at level 0. */
int e200_volume_gain(int level);
/* The short tone a change of volume sounds: n samples of it, faded in and
 * out, at a level. */
void e200_volume_tone(int16_t *buf, size_t n, int rate, int level);

/* ---- Parts, for the tests ---------------------------------------------- */

/* Markdown as it should be heard: without heading, list, quote and
 * checkbox marks, emphasis and code marks, fences and rules; a link by its
 * text, a bare address by its host. Writes at most n bytes to out and a
 * NUL after them (so out holds n + 1); returns how many. */
size_t e200_speech_plain(const char *text, size_t n, char *out);

/* How much of the text to send next: to the end of a paragraph or a
 * sentence where one comes in time, never within a character. */
size_t e200_speech_piece(const char *text, size_t n);

/* Readings whose threads have not ended yet. */
int e200_speech_live(void);

#ifdef __cplusplus
}
#endif

#endif
