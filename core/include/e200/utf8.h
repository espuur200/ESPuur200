/* Strict UTF-8 decoding. */
#ifndef E200_UTF8_H
#define E200_UTF8_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_REPLACEMENT_CHAR 0xFFFDu

/* Decode one code point from [*p, end) and advance *p past it. Malformed
 * input (stray or missing continuation bytes, overlong forms, surrogates,
 * values above U+10FFFF) yields U+FFFD and advances by one byte, so a caller
 * always makes progress. Returns 0 only when *p == end. */
uint32_t e200_utf8_next(const char **p, const char *end);

/* Encode a code point. Writes 1 to 4 bytes to out and returns the count, or
 * 0 if cp is not a Unicode scalar value. */
int e200_utf8_encode(uint32_t cp, char out[4]);

#ifdef __cplusplus
}
#endif

#endif
