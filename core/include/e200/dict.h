/* The conversion dictionary: words by reading, with the costs used to pick
 * between them. It is a file made by tools/mkdict.py, and it stays on
 * storage: lookups read the few blocks they need, so the dictionary may be
 * far larger than memory. */
#ifndef E200_DICT_H
#define E200_DICT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What an id says about how a word joins its neighbours in a phrase. */
#define E200_DICT_FUNCTION 0x01u /* attaches to the word before: particles, endings */
#define E200_DICT_PREFIX   0x02u /* attaches to the word after */
#define E200_DICT_SAHEN    0x04u /* a noun that takes "suru" */
#define E200_DICT_SURU     0x08u /* a form of "suru" */
#define E200_DICT_NUMBER   0x10u

#define E200_DICT_WORD_MAX 255

typedef struct e200_dict e200_dict;

typedef struct {
    uint16_t lid, rid; /* ids for joining the word before and the word after */
    uint16_t cost;
    const char *word;  /* not NUL-terminated; valid only during the callback */
    size_t word_len;
} e200_dict_entry;

/* Called for one entry whose reading is the first reading_len bytes of the
 * key. Return false to see no more entries of this reading. It must not
 * call back into the dictionary. */
typedef bool (*e200_dict_visit)(void *ctx, size_t reading_len, const e200_dict_entry *entry);

/* Open a dictionary file. Returns NULL if it is missing, damaged or of
 * another version, or if memory ran out.
 *
 * The file stays open. If a read fails (an SD card taken out and put
 * back leaves the old handle dead), the file is opened again by its path
 * and used if its header is the same; while that fails, lookups find
 * nothing and connections cost 0, and it is tried again at most about once
 * a second. A different dictionary put at the path is not used until the
 * next open. */
e200_dict *e200_dict_open(const char *path);
void e200_dict_close(e200_dict *d);

/* The same, keeping up to `blocks` blocks (about 4 KB each) and `rows`
 * rows of the connection table (one byte per id each, 2.6 KB with Mozc's
 * ids) in memory; e200_dict_open keeps the defaults below. The memory is
 * taken here, at once. */
#define E200_DICT_BLOCKS_DEFAULT 8
#define E200_DICT_ROWS_DEFAULT 48
e200_dict *e200_dict_open_cached(const char *path, unsigned blocks, unsigned rows);

/* Counts since the dictionary was opened, for measurements. */
typedef struct {
    uint32_t block_hits, block_reads; /* blocks found in memory, read from the file */
    uint32_t row_hits, row_reads;     /* the same for connection rows */
    uint64_t bytes_read, read_us;     /* read from the file, and the time it took */
    uint32_t failures;                /* reads that failed, even after opening it again */
    uint32_t reopens;                 /* times the file was opened again and used */
} e200_dict_stats;
void e200_dict_get_stats(const e200_dict *d, e200_dict_stats *out);

/* Visit every entry whose reading is a beginning of `key`, shorter readings
 * first and, within a reading, cheaper entries first. With exact_only, only
 * entries whose reading is the whole key. */
void e200_dict_lookup(e200_dict *d, const char *key, size_t key_len, bool exact_only,
                      e200_dict_visit visit, void *ctx);

/* Cost of a word with left id `lid` following one with right id `rid`.
 * Id 0 stands for the start and the end of the text. */
int e200_dict_connection(e200_dict *d, unsigned rid, unsigned lid);

/* The costs of following every right id with `lid`, one byte each, to be
 * multiplied by e200_dict_scale. Valid until the next call on this
 * dictionary. NULL if the file cannot be read. */
const uint8_t *e200_dict_connection_row(e200_dict *d, unsigned lid);
int e200_dict_scale(const e200_dict *d);

unsigned e200_dict_ids(const e200_dict *d);
unsigned e200_dict_flags(const e200_dict *d, unsigned id); /* E200_DICT_* */
unsigned e200_dict_noun_id(const e200_dict *d);  /* id for a word not in the dictionary */
uint32_t e200_dict_stamp(const e200_dict *d);    /* changes when the dictionary does */
uint32_t e200_dict_entries(const e200_dict *d);

#ifdef __cplusplus
}
#endif

#endif
