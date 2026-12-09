/* Raw deflate data unpacked whole into a buffer of a known size: miniz's
 * inflater (third_party/miniz), for the smoothed fonts' glyphs. Private to
 * the core. */
#ifndef E200_INFLATE_H
#define E200_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Bytes of the inflater's state, about 11 KB: too much for a task's
 * stack, so the caller allocates it once and reuses it. */
size_t e200_inflate_state_size(void);

/* Unpack in (raw deflate, no zlib header) into out, which it must fill
 * exactly. Returns 0, or -1 for data that is broken, ends early or makes
 * more or fewer than out_len bytes. One state serves one call at a time. */
int e200_inflate_raw(void *state, const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len);

#endif
