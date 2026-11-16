#define _POSIX_C_SOURCE 200809L /* clock_gettime */

#include "e200/dict.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/romaji.h"

#define HEADER_LEN 48
#define VERSION 1
#define BLOCK_LIMIT 65536u
#define SLOTS_MAX 65535u
#define NO_BLOCK 0xFFFFFFFFu
/* After the file could not be opened again, reads fail at once for this
 * long before the next try: opening a file on a card that is not there can
 * itself take seconds. */
#define RETRY_SECONDS 1

typedef struct {
    uint32_t block; /* NO_BLOCK when empty */
    unsigned long used;
    size_t len;
    uint8_t *data;
} block_slot;

typedef struct {
    uint32_t lid; /* NO_BLOCK when empty */
    unsigned long used;
    uint8_t *data;
} row_slot;

struct e200_dict {
    FILE *f;               /* NULL while the file cannot be read */
    char *path;
    uint8_t header[HEADER_LEN];
    bool other;            /* the file at path is now another dictionary */
    time_t failed_at;      /* when opening it again last failed */
    e200_dict_stats stats;
    unsigned ids, scale, noun;
    uint32_t n_blocks, conn_off, blocks_off, max_block, stamp, n_entries;
    uint8_t *flags;        /* one byte per id */
    uint32_t *offsets;     /* n_blocks + 1, from blocks_off */
    const uint8_t **keys;  /* first reading of each block: a length byte, then the bytes */
    uint8_t *index;        /* the index as it is in the file */
    unsigned long clock;   /* counts uses, for dropping the least recent */
    unsigned n_block_slots, n_row_slots;
    block_slot *blocks;
    row_slot *rows;
    uint16_t *block_map;   /* per block: its slot + 1, or 0 when not in memory */
    uint16_t *row_map;     /* per id: the slot + 1 of its row, or 0 */
    void *store;           /* one allocation behind the caches and their maps */
};

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static unsigned get16(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static bool read_at(FILE *f, uint32_t off, void *buf, size_t n)
{
    return fseek(f, (long)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}

/* Every read is a seek and a whole block or row, so a stream buffer would
 * only copy it twice; without one, a dead handle also shows at once. */
static FILE *open_unbuffered(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) setvbuf(f, NULL, _IONBF, 0);
    return f;
}

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000);
}

/* Open the file again after a read failed. On an SD card that was taken
 * out and put back, the old handle stays dead (FatFs mounts the volume
 * afresh), while the file itself is fine. It must still be the same
 * dictionary, header for header, as the ids and the index in memory
 * belong to it. */
static bool reopen(e200_dict *d)
{
    if (d->f) {
        fclose(d->f);
        d->f = NULL;
    } else if (d->other || time(NULL) - d->failed_at < RETRY_SECONDS) {
        return false;
    }
    FILE *f = open_unbuffered(d->path);
    uint8_t h[HEADER_LEN];
    if (f && read_at(f, 0, h, sizeof h) && memcmp(h, d->header, sizeof h) == 0) {
        d->f = f;
        d->stats.reopens++;
        return true;
    }
    if (f) {
        /* Readable but different: a new dictionary was put there. It is
         * used from the next start; this one stays without words. */
        d->other = read_at(f, 0, h, sizeof h);
        fclose(f);
    }
    d->failed_at = time(NULL);
    return false;
}

/* Read from the dictionary file, opening it again once if that fails. */
static bool dict_read(e200_dict *d, uint32_t off, void *buf, size_t n)
{
    uint64_t t0 = now_us();
    bool ok = (d->f && read_at(d->f, off, buf, n)) || (reopen(d) && read_at(d->f, off, buf, n));
    d->stats.read_us += now_us() - t0;
    if (ok)
        d->stats.bytes_read += n;
    else
        d->stats.failures++;
    return ok;
}

e200_dict *e200_dict_open(const char *path)
{
    return e200_dict_open_cached(path, E200_DICT_BLOCKS_DEFAULT, E200_DICT_ROWS_DEFAULT);
}

e200_dict *e200_dict_open_cached(const char *path, unsigned blocks, unsigned rows)
{
    if (!path) return NULL;
    if (blocks < 1) blocks = 1;
    if (blocks > SLOTS_MAX) blocks = SLOTS_MAX;
    if (rows < 1) rows = 1;
    if (rows > SLOTS_MAX) rows = SLOTS_MAX;
    uint64_t t0 = now_us();
    FILE *f = open_unbuffered(path);
    if (!f) return NULL;
    e200_dict *d = calloc(1, sizeof *d);
    uint8_t *h = d ? d->header : NULL;
    if (!d || !read_at(f, 0, h, HEADER_LEN) || memcmp(h, "E2DC", 4) != 0 ||
        get16(h + 4) != VERSION)
        goto fail;
    d->f = f;
    d->path = malloc(strlen(path) + 1);
    if (!d->path) goto fail;
    strcpy(d->path, path);
    d->ids = get16(h + 6);
    d->scale = get16(h + 8);
    d->noun = get16(h + 10);
    d->n_blocks = get32(h + 12);
    uint32_t flags_off = get32(h + 16);
    d->conn_off = get32(h + 20);
    uint32_t index_off = get32(h + 24), index_len = get32(h + 28);
    d->blocks_off = get32(h + 32);
    d->max_block = get32(h + 36);
    d->stamp = get32(h + 40);
    d->n_entries = get32(h + 44);
    if (d->ids == 0 || d->ids > 4096 || d->noun >= d->ids || d->scale == 0 ||
        d->n_blocks > 0x00FFFFFFu || d->max_block > BLOCK_LIMIT ||
        index_len < (d->n_blocks + 1) * 4u || index_len > 0x04000000u)
        goto fail;

    d->flags = malloc(d->ids);
    d->index = malloc(index_len ? index_len : 1);
    d->offsets = malloc((d->n_blocks + 1) * sizeof *d->offsets);
    d->keys = malloc((d->n_blocks ? d->n_blocks : 1) * sizeof *d->keys);
    size_t block_cap = d->max_block ? d->max_block : 1;
    if (blocks > d->n_blocks) blocks = d->n_blocks ? d->n_blocks : 1;
    if (rows > d->ids) rows = d->ids;
    d->n_block_slots = blocks;
    d->n_row_slots = rows;
    /* One allocation, so that on a target where large ones go to slower,
     * plentiful memory (PSRAM on the ESP32-S3) the small parts go there too. */
    size_t slots_len = blocks * sizeof *d->blocks + rows * sizeof *d->rows;
    size_t maps_len = ((size_t)(d->n_blocks ? d->n_blocks : 1) + d->ids) * sizeof *d->block_map;
    size_t data_len = blocks * block_cap + rows * (size_t)d->ids;
    d->store = malloc(slots_len + maps_len + data_len);
    if (d->store) {
        uint8_t *at = d->store;
        memset(at, 0, slots_len + maps_len); /* the cached data needs no clearing */
        d->blocks = (block_slot *)(void *)at;
        d->rows = (row_slot *)(void *)(at + blocks * sizeof *d->blocks);
        d->block_map = (uint16_t *)(void *)(at + slots_len);
        d->row_map = d->block_map + (d->n_blocks ? d->n_blocks : 1);
    }
    uint8_t *data = d->store ? (uint8_t *)d->store + slots_len + maps_len : NULL;
    if (!d->flags || !d->index || !d->offsets || !d->keys || !d->store ||
        !read_at(f, flags_off, d->flags, d->ids) || !read_at(f, index_off, d->index, index_len))
        goto fail;

    for (uint32_t i = 0; i <= d->n_blocks; i++) {
        d->offsets[i] = get32(d->index + 4 * i);
        if (i > 0 && (d->offsets[i] < d->offsets[i - 1] ||
                      d->offsets[i] - d->offsets[i - 1] > d->max_block))
            goto fail;
    }
    const uint8_t *p = d->index + 4 * (d->n_blocks + 1), *end = d->index + index_len;
    for (uint32_t i = 0; i < d->n_blocks; i++) {
        if (p >= end || p + 1 + p[0] > end) goto fail;
        d->keys[i] = p;
        p += 1 + p[0];
    }
    for (unsigned i = 0; i < blocks; i++) {
        d->blocks[i].block = NO_BLOCK;
        d->blocks[i].data = data + (size_t)i * block_cap;
    }
    for (unsigned i = 0; i < rows; i++) {
        d->rows[i].lid = NO_BLOCK;
        d->rows[i].data = data + blocks * block_cap + (size_t)i * d->ids;
    }
#ifdef E200_KKC_TRACE
    fprintf(stderr,
            "[e200-dict] opened in %lu ms: %lu entries, %lu blocks, index %lu bytes;"
            " cache %u blocks and %u rows, %lu KB\n",
            (unsigned long)((now_us() - t0) / 1000), (unsigned long)d->n_entries,
            (unsigned long)d->n_blocks, (unsigned long)index_len, blocks, rows,
            (unsigned long)((slots_len + maps_len + data_len) / 1024));
#else
    (void)t0;
#endif
    return d;

fail:
    fclose(f);
    if (d) {
        d->f = NULL;
        e200_dict_close(d);
    }
    return NULL;
}

void e200_dict_close(e200_dict *d)
{
    if (!d) return;
    if (d->f) fclose(d->f);
    free(d->flags);
    free(d->index);
    free(d->offsets);
    free(d->keys);
    free(d->store);
    free(d->path);
    free(d);
}

void e200_dict_get_stats(const e200_dict *d, e200_dict_stats *out)
{
    *out = d->stats;
}

unsigned e200_dict_ids(const e200_dict *d) { return d->ids; }
unsigned e200_dict_noun_id(const e200_dict *d) { return d->noun; }
uint32_t e200_dict_stamp(const e200_dict *d) { return d->stamp; }
uint32_t e200_dict_entries(const e200_dict *d) { return d->n_entries; }
int e200_dict_scale(const e200_dict *d) { return (int)d->scale; }

unsigned e200_dict_flags(const e200_dict *d, unsigned id)
{
    return id < d->ids ? d->flags[id] : 0;
}

/* ---- Connection costs --------------------------------------------------- */

const uint8_t *e200_dict_connection_row(e200_dict *d, unsigned lid)
{
    if (lid >= d->ids) return NULL;
    if (d->row_map[lid]) {
        row_slot *s = &d->rows[d->row_map[lid] - 1];
        s->used = ++d->clock;
        d->stats.row_hits++;
        return s->data;
    }
    unsigned oldest = 0;
    for (unsigned i = 1; i < d->n_row_slots; i++)
        if (d->rows[i].used < d->rows[oldest].used) oldest = i;
    row_slot *s = &d->rows[oldest];
    if (s->lid != NO_BLOCK) d->row_map[s->lid] = 0;
    s->lid = NO_BLOCK;
    d->stats.row_reads++;
    if (!dict_read(d, d->conn_off + (uint32_t)lid * d->ids, s->data, d->ids)) return NULL;
    s->lid = lid;
    s->used = ++d->clock;
    d->row_map[lid] = (uint16_t)(oldest + 1);
    return s->data;
}

int e200_dict_connection(e200_dict *d, unsigned rid, unsigned lid)
{
    const uint8_t *row = rid < d->ids ? e200_dict_connection_row(d, lid) : NULL;
    return row ? (int)(row[rid] * d->scale) : 0;
}

/* ---- Lookup ------------------------------------------------------------- */

static const block_slot *load_block(e200_dict *d, uint32_t block)
{
    if (d->block_map[block]) {
        block_slot *s = &d->blocks[d->block_map[block] - 1];
        s->used = ++d->clock;
        d->stats.block_hits++;
        return s;
    }
    unsigned oldest = 0;
    for (unsigned i = 1; i < d->n_block_slots; i++)
        if (d->blocks[i].used < d->blocks[oldest].used) oldest = i;
    block_slot *s = &d->blocks[oldest];
    if (s->block != NO_BLOCK) d->block_map[s->block] = 0;
    size_t len = d->offsets[block + 1] - d->offsets[block];
    s->block = NO_BLOCK;
    d->stats.block_reads++;
    if (!dict_read(d, d->blocks_off + d->offsets[block], s->data, len)) return NULL;
    s->block = block;
    s->len = len;
    s->used = ++d->clock;
    d->block_map[block] = (uint16_t)(oldest + 1);
    return s;
}

/* Compare a reading with the first n bytes of the key, as byte strings. */
static int compare(const uint8_t *a, size_t a_len, const char *key, size_t n)
{
    int c = memcmp(a, key, a_len < n ? a_len : n);
    if (c != 0) return c;
    return a_len < n ? -1 : a_len > n ? 1 : 0;
}

/* The first block whose first reading is not below the first n bytes of the
 * key; n_blocks if there is none. */
static uint32_t first_block_from(const e200_dict *d, const char *key, size_t n)
{
    uint32_t lo = 0, hi = d->n_blocks;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (compare(d->keys[mid] + 1, d->keys[mid][0], key, n) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* Visit the entries of one record. Returns the position after the record,
 * or NULL if the block is damaged. */
static const uint8_t *walk_entries(e200_dict *d, const uint8_t *p, const uint8_t *end,
                                   const char *reading, size_t reading_len, e200_dict_visit visit,
                                   void *ctx)
{
    if (p >= end) return NULL;
    unsigned count = *p++;
    bool more = visit != NULL;
    char kata[E200_DICT_WORD_MAX];
    for (unsigned i = 0; i < count; i++) {
        if (end - p < 4) return NULL;
        unsigned head = get16(p);
        p += 2;
        e200_dict_entry e;
        e.lid = (uint16_t)(head & 0x0FFFu);
        e.rid = e.lid;
        if (head & 0x1000u) {
            e.rid = (uint16_t)get16(p);
            p += 2;
            if (end - p < 2) return NULL;
        }
        e.cost = (uint16_t)get16(p);
        p += 2;
        unsigned kind = (head >> 13) & 3u;
        if (kind == 0) {
            if (p >= end || end - p < 1 + p[0]) return NULL;
            e.word = (const char *)p + 1;
            e.word_len = p[0];
            p += 1 + p[0];
        } else if (kind == 1) {
            e.word = reading;
            e.word_len = reading_len;
        } else {
            e.word = kata;
            e.word_len = e200_kana_to_katakana(reading, reading_len, kata, sizeof kata);
        }
        if (more && e.lid < d->ids && e.rid < d->ids) more = visit(ctx, reading_len, &e);
    }
    return p;
}

/* Look for the reading that is the first n bytes of the key. *beyond is set
 * when some reading in the dictionary is longer and begins with those
 * bytes, which is when a longer beginning of the key is worth trying. */
static void lookup_one(e200_dict *d, const char *key, size_t n, e200_dict_visit visit, void *ctx,
                       bool *beyond)
{
    *beyond = false;
    uint32_t block = first_block_from(d, key, n);
    /* The reading may also sit in the block before, after its first one. */
    if (block > 0) block--;
    uint8_t reading[256];
    for (; block < d->n_blocks; block++) {
        const block_slot *s = load_block(d, block);
        if (!s) return;
        const uint8_t *p = s->data, *end = p + s->len;
        size_t len = 0;
        while (p < end) {
            if (end - p < 2) return;
            size_t shared = p[0], rest = p[1];
            p += 2;
            if (shared > len || shared + rest > 255 || (size_t)(end - p) < rest) return;
            memcpy(reading + shared, p, rest);
            len = shared + rest;
            p += rest;
            int c = compare(reading, len, key, n);
            if (c > 0) {
                *beyond = len > n && memcmp(reading, key, n) == 0;
                return;
            }
            p = walk_entries(d, p, end, (const char *)reading, len, c == 0 ? visit : NULL, ctx);
            if (!p) return;
        }
    }
}

void e200_dict_lookup(e200_dict *d, const char *key, size_t key_len, bool exact_only,
                      e200_dict_visit visit, void *ctx)
{
    if (key_len > 255) key_len = 255;
    bool beyond;
    if (exact_only) {
        lookup_one(d, key, key_len, visit, ctx, &beyond);
        return;
    }
    size_t n = 0;
    while (n < key_len) {
        n++;
        while (n < key_len && ((unsigned char)key[n] & 0xC0u) == 0x80u) n++;
        lookup_one(d, key, n, visit, ctx, &beyond);
        if (!beyond) break;
    }
}
