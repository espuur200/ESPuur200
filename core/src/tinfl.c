/* miniz's inflater, built into the core (third_party/miniz/README.md).
 * Only tinfl is compiled, under e200_ names: the ESP32-S3's ROM has an
 * older tinfl_decompress at a fixed address, which ESP-IDF's linker script
 * defines. */
#include "inflate.h"

#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_DEFLATE_APIS
#define MINIZ_NO_ZLIB_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_MALLOC

#define tinfl_decompress e200_tinfl_decompress
#define tinfl_decompress_mem_to_heap e200_tinfl_decompress_mem_to_heap
#define tinfl_decompress_mem_to_mem e200_tinfl_decompress_mem_to_mem
#define tinfl_decompress_mem_to_callback e200_tinfl_decompress_mem_to_callback
#define tinfl_decompressor_alloc e200_tinfl_decompressor_alloc
#define tinfl_decompressor_free e200_tinfl_decompressor_free

/* Upstream's code, unchanged, is not held to the core's warnings. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wpedantic"
#include "../../third_party/miniz/miniz_tinfl.c"
#pragma GCC diagnostic pop

size_t e200_inflate_state_size(void)
{
    return sizeof(tinfl_decompressor);
}

int e200_inflate_raw(void *state, const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len)
{
    if (!state || !in || !out) return -1;
    tinfl_decompressor *d = state;
    tinfl_init(d);
    size_t in_size = in_len, out_size = out_len;
    tinfl_status st = tinfl_decompress(d, in, &in_size, out, out, &out_size,
                                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    return st == TINFL_STATUS_DONE && out_size == out_len ? 0 : -1;
}
