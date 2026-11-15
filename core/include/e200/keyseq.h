/* Keys from a terminal's byte stream: UTF-8 text, control characters and
 * the escape sequences that xterm-style terminals send for arrows,
 * function keys and modifiers. The device uses it to take keys from a
 * serial console before a real keyboard works; it needs no HAL.
 *
 * Feed the bytes one at a time. A lone Esc cannot be told from the start of
 * a sequence until nothing more arrives, so the caller waits a short time
 * while e200_keyseq_pending is true and then calls e200_keyseq_flush. */
#ifndef E200_KEYSEQ_H
#define E200_KEYSEQ_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t buf[16]; /* bytes of the key being read */
    uint8_t len;
    bool after_cr;   /* an LF straight after a CR is the same Enter */
} e200_keyseq;

void e200_keyseq_init(e200_keyseq *ks);

/* Take one byte. Returns true and fills *ev when it completes a key; a byte
 * gives at most one key. Bytes that make no key (an unknown sequence, broken
 * UTF-8) are dropped. */
bool e200_keyseq_feed(e200_keyseq *ks, uint8_t byte, e200_key_event *ev);

/* True while the bytes so far may be the start of a longer key. */
bool e200_keyseq_pending(const e200_keyseq *ks);

/* Nothing more came: end the key being read. Returns true and fills *ev if
 * the bytes so far make a key on their own (Esc, or Alt with a character). */
bool e200_keyseq_flush(e200_keyseq *ks, e200_key_event *ev);

#ifdef __cplusplus
}
#endif

#endif
