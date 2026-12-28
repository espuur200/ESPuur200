#define _POSIX_C_SOURCE 200809L /* clock_gettime, for E200_KKC_TRACE */

#include "e200/kkc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef E200_KKC_TRACE
#include <time.h>
#endif

#include "e200/romaji.h"
#include "e200/safefile.h"
#include "e200/utf8.h"

#define NODE_MAX 6000       /* words considered in one conversion */
#define POOL_MAX 65536u     /* bytes of their text */
#define POOL_RESERVE 512u   /* kept for the words that stand in for unknown text */
#define PER_READING 48      /* dictionary words taken for one reading at one place */
#define SEG_WORDS 12
#define HEADS_MAX 400
#define CAND_POOL 8192u
#define INF 0x3FFFFFFF

#define UNKNOWN_COST 5000       /* a character or a run of letters and digits */
#define UNKNOWN_KANA_COST 12000 /* a kana that no word accounts for */
#define LEARN_BONUS 2500        /* taken off the cost of a remembered word */
#define LEARN_READING_MAX 96u
#define LEARN_TEXT_MAX 160u

#define NODE_UNKNOWN 0x01u
#define NODE_LEARNED 0x02u
#define NODE_SIGN    0x04u /* an unknown character that is neither kana, letter nor digit */

/* One word at one place in the reading. */
typedef struct {
    uint16_t start, end; /* bytes of the reading it covers */
    uint16_t lid, rid;
    int32_t cost;        /* the word's cost, less the bonus if it is remembered */
    int32_t back;        /* cheapest cost from here to the end of the range solved */
    uint32_t text;       /* in the pool */
    uint8_t text_len;
    uint8_t flags;
    int16_t next;        /* the word that follows on that cheapest way, or -1 */
    int16_t next_end;    /* next word that ends where this one does, or -1 */
} node;

typedef struct {
    uint16_t start, end;
    uint16_t lid, rid; /* of its first and last word */
    int32_t cost;      /* of its words and the joins between them */
    int16_t words[SEG_WORDS];
    int n_words;       /* 0 when the text does not come from words of this conversion */
    bool words_lost;   /* more words than the list holds */
    bool chosen;       /* the user picked the text or set the length */
    char text[E200_KKC_TEXT_MAX];
} segment;

typedef struct {
    uint32_t text; /* in the candidate pool, NUL-terminated */
    int16_t head;  /* first word, when the text is that word and what follows it; or -1 */
    uint16_t lid, rid;
    int32_t cost;
} candidate;

typedef struct {
    char *reading; /* one allocation: the reading, then the text, each with a NUL */
    char *text;
    size_t reading_len, text_len;
    uint16_t lid, rid;
    int32_t cost;
} learned;

struct e200_kkc {
    e200_dict *dict;
    unsigned noun;

    char reading[E200_KKC_READING_MAX + 1];
    size_t len;
    node *nodes;
    int n_nodes, node_limit;
    char *pool;
    size_t pool_len, pool_limit;
    int16_t first[E200_KKC_READING_MAX + 1]; /* words starting at p: first[p] up to stop[p] */
    int16_t stop[E200_KKC_READING_MAX + 1];
    int16_t ending[E200_KKC_READING_MAX + 1]; /* a word ending at p, or -1 */
    size_t cut; /* no word may run across this place; 0 for none */

    segment segs[E200_KKC_SEGMENTS_MAX];
    int n_segs;

    candidate cands[E200_KKC_CANDIDATES_MAX];
    int n_cands, cand_seg, cand_sel;
    char *cand_pool;
    size_t cand_pool_len;

    learned *learned; /* oldest first */
    int n_learned;
    bool learned_dirty;
    char *learn_path;
};

/* ---- Lifetime ----------------------------------------------------------- */

e200_kkc *e200_kkc_new(e200_dict *dict)
{
    e200_kkc *k = calloc(1, sizeof *k);
    if (!k) return NULL;
    k->dict = dict;
    k->noun = dict ? e200_dict_noun_id(dict) : 0;
    k->nodes = malloc(NODE_MAX * sizeof *k->nodes);
    k->pool = malloc(POOL_MAX);
    k->cand_pool = malloc(CAND_POOL);
    k->learned = calloc(E200_KKC_LEARNED_MAX, sizeof *k->learned);
    k->cand_seg = -1;
    if (!k->nodes || !k->pool || !k->cand_pool || !k->learned) {
        e200_kkc_free(k);
        return NULL;
    }
    return k;
}

void e200_kkc_free(e200_kkc *k)
{
    if (!k) return;
    for (int i = 0; i < k->n_learned; i++) free(k->learned[i].reading);
    free(k->learned);
    free(k->nodes);
    free(k->pool);
    free(k->cand_pool);
    free(k->learn_path);
    free(k);
}

bool e200_kkc_has_dict(const e200_kkc *k)
{
    return k->dict != NULL;
}

/* ---- Measurements ------------------------------------------------------- */

/* With E200_KKC_TRACE defined, one line to stderr per conversion and per
 * candidate list: its time, the reading's length and the dictionary's work
 * (blocks and connection rows found in memory or read, the bytes read and
 * the time spent reading). Never the text. */
#ifdef E200_KKC_TRACE
typedef struct {
    uint64_t t0;
    e200_dict_stats st;
} trace_mark;

static uint64_t trace_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000);
}

static void trace_begin(const e200_kkc *k, trace_mark *m)
{
    memset(m, 0, sizeof *m);
    if (k->dict) e200_dict_get_stats(k->dict, &m->st);
    m->t0 = trace_us();
}

static void trace_end(const e200_kkc *k, const trace_mark *m, const char *what, size_t len)
{
    uint64_t us = trace_us() - m->t0;
    e200_dict_stats a = m->st, b = m->st;
    if (k->dict) e200_dict_get_stats(k->dict, &b);
    fprintf(stderr,
            "[e200-kkc] %s %lu bytes: %lu us, %d words; blocks %lu read %lu cached,"
            " rows %lu read %lu cached, %lu bytes in %lu us, %lu failed\n",
            what, (unsigned long)len, (unsigned long)us, k->n_nodes,
            (unsigned long)(b.block_reads - a.block_reads),
            (unsigned long)(b.block_hits - a.block_hits),
            (unsigned long)(b.row_reads - a.row_reads), (unsigned long)(b.row_hits - a.row_hits),
            (unsigned long)(b.bytes_read - a.bytes_read), (unsigned long)(b.read_us - a.read_us),
            (unsigned long)(b.failures - a.failures));
}
#define TRACE_BEGIN(k) \
    trace_mark trace_m; \
    trace_begin(k, &trace_m)
#define TRACE_END(k, what, len) trace_end(k, &trace_m, what, len)
#else
#define TRACE_BEGIN(k) ((void)0)
#define TRACE_END(k, what, len) ((void)0)
#endif

/* ---- Small helpers ------------------------------------------------------ */

static size_t next_char(const e200_kkc *k, size_t p)
{
    p++;
    while (p < k->len && ((unsigned char)k->reading[p] & 0xC0u) == 0x80u) p++;
    return p;
}

static size_t prev_char(const e200_kkc *k, size_t p)
{
    p--;
    while (p > 0 && ((unsigned char)k->reading[p] & 0xC0u) == 0x80u) p--;
    return p;
}

static int join_cost(e200_kkc *k, unsigned rid, unsigned lid)
{
    return k->dict ? e200_dict_connection(k->dict, rid, lid) : 0;
}

static unsigned id_flags(const e200_kkc *k, unsigned id)
{
    return k->dict ? e200_dict_flags(k->dict, id) : 0;
}

/* A word's cost as the dictionary has it. */
static int32_t plain_cost(const node *n)
{
    return n->cost + ((n->flags & NODE_LEARNED) ? LEARN_BONUS : 0);
}

/* ---- Remembered choices ------------------------------------------------- */

static bool clean_text(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20) return false;
    return true;
}

static void remember(e200_kkc *k, const char *reading, size_t reading_len, const char *text,
                     size_t text_len, unsigned lid, unsigned rid, int32_t cost)
{
    if (reading_len == 0 || reading_len > LEARN_READING_MAX || text_len == 0 ||
        text_len > LEARN_TEXT_MAX || !clean_text(reading, reading_len) ||
        !clean_text(text, text_len))
        return;
    char *copy = malloc(reading_len + text_len + 2);
    if (!copy) return;
    memcpy(copy, reading, reading_len);
    copy[reading_len] = '\0';
    memcpy(copy + reading_len + 1, text, text_len);
    copy[reading_len + 1 + text_len] = '\0';

    /* The same choice made before moves to the end; a full list loses its
     * oldest entry. */
    int drop = -1;
    for (int i = 0; i < k->n_learned && drop < 0; i++) {
        const learned *l = &k->learned[i];
        if (l->reading_len == reading_len && l->text_len == text_len &&
            memcmp(l->reading, reading, reading_len) == 0 && memcmp(l->text, text, text_len) == 0)
            drop = i;
    }
    if (drop < 0 && k->n_learned == E200_KKC_LEARNED_MAX) drop = 0;
    if (drop >= 0) {
        free(k->learned[drop].reading);
        memmove(k->learned + drop, k->learned + drop + 1,
                (size_t)(k->n_learned - drop - 1) * sizeof *k->learned);
        k->n_learned--;
    }
    learned *l = &k->learned[k->n_learned++];
    l->reading = copy;
    l->text = copy + reading_len + 1;
    l->reading_len = reading_len;
    l->text_len = text_len;
    l->lid = (uint16_t)lid;
    l->rid = (uint16_t)rid;
    l->cost = cost;
    k->learned_dirty = true;
}

/* The newest remembered choice for exactly this reading, looking only at
 * entries older than `before`; -1 if there is none. */
static int learned_for(const e200_kkc *k, const char *reading, size_t len, int before)
{
    for (int i = before - 1; i >= 0; i--)
        if (k->learned[i].reading_len == len && memcmp(k->learned[i].reading, reading, len) == 0)
            return i;
    return -1;
}

void e200_kkc_learn(e200_kkc *k, const char *reading, size_t reading_len, const char *text,
                    size_t text_len)
{
    remember(k, reading, reading_len, text, text_len, k->noun, k->noun, UNKNOWN_COST);
}

int e200_kkc_learned(const e200_kkc *k)
{
    return k->n_learned;
}

void e200_kkc_set_learn_file(e200_kkc *k, const char *path)
{
    free(k->learn_path);
    k->learn_path = NULL;
    if (!path) return;
    size_t n = strlen(path) + 1;
    k->learn_path = malloc(n);
    if (!k->learn_path) return;
    memcpy(k->learn_path, path, n);

    e200_safe_recover(path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[LEARN_READING_MAX + LEARN_TEXT_MAX + 64];
    /* Ids and costs mean something only with the dictionary they came from. */
    bool same_dict = false;
    unsigned ids = k->dict ? e200_dict_ids(k->dict) : 0;
    while (fgets(line, sizeof line, f)) {
        size_t n_line = strcspn(line, "\r\n");
        if (line[n_line] == '\0' && !feof(f)) {
            /* Too long to be one of ours: skip the rest of it. */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        line[n_line] = '\0';
        if (line[0] == '#') {
            unsigned long stamp = 0;
            if (k->dict && sscanf(line, "#e200-learn\t1\t%lx", &stamp) == 1)
                same_dict = stamp == e200_dict_stamp(k->dict);
            continue;
        }
        char *text = strchr(line, '\t');
        if (!text) continue;
        *text++ = '\0';
        char *rest = strchr(text, '\t');
        unsigned lid = 0, rid = 0;
        long cost = 0;
        bool ids_ok = false;
        if (rest) {
            *rest++ = '\0';
            ids_ok = same_dict && sscanf(rest, "%u\t%u\t%ld", &lid, &rid, &cost) == 3 &&
                     lid < ids && rid < ids && cost > -100000 && cost < 100000;
        }
        if (ids_ok)
            remember(k, line, strlen(line), text, strlen(text), lid, rid, (int32_t)cost);
        else
            e200_kkc_learn(k, line, strlen(line), text, strlen(text));
    }
    fclose(f);
    k->learned_dirty = false;
}

bool e200_kkc_save_learned(e200_kkc *k)
{
    if (!k->learned_dirty || !k->learn_path) return true;
    FILE *f = e200_safe_begin(k->learn_path);
    if (!f) return false;
    fprintf(f, "#e200-learn\t1\t%08lx\n", k->dict ? (unsigned long)e200_dict_stamp(k->dict) : 0ul);
    for (int i = 0; i < k->n_learned; i++) {
        const learned *l = &k->learned[i];
        fprintf(f, "%s\t%s\t%u\t%u\t%ld\n", l->reading, l->text, (unsigned)l->lid,
                (unsigned)l->rid, (long)l->cost);
    }
    bool ok = e200_safe_finish(f, k->learn_path, !ferror(f));
    if (ok) k->learned_dirty = false;
    return ok;
}

/* ---- The words that fit the reading -------------------------------------- */

static bool add_node(e200_kkc *k, size_t start, size_t end, unsigned lid, unsigned rid,
                     int32_t cost, const char *text, size_t text_len, unsigned flags)
{
    if (k->n_nodes >= k->node_limit || text_len > 255 || k->pool_len + text_len > k->pool_limit)
        return false;
    node *n = &k->nodes[k->n_nodes];
    n->start = (uint16_t)start;
    n->end = (uint16_t)end;
    n->lid = (uint16_t)lid;
    n->rid = (uint16_t)rid;
    n->cost = cost;
    n->back = INF;
    n->text = (uint32_t)k->pool_len;
    n->text_len = (uint8_t)text_len;
    n->flags = (uint8_t)flags;
    n->next = -1;
    n->next_end = k->ending[end];
    k->ending[end] = (int16_t)k->n_nodes;
    memcpy(k->pool + k->pool_len, text, text_len);
    k->pool_len += text_len;
    k->n_nodes++;
    return true;
}

static bool is_alnum(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* Words that stand in for text the dictionary may not cover, so that every
 * reading can be converted: each character by itself, and a run of letters
 * and digits as one word. */
static void add_unknown(e200_kkc *k, size_t p)
{
    const char *at = k->reading + p, *q = at;
    uint32_t cp = e200_utf8_next(&q, k->reading + k->len);
    bool kana = (cp >= 0x3041 && cp <= 0x309F) || (cp >= 0x30A1 && cp <= 0x30FF);
    unsigned flags = NODE_UNKNOWN | ((kana || is_alnum(*at)) ? 0 : NODE_SIGN);
    add_node(k, p, next_char(k, p), k->noun, k->noun, kana ? UNKNOWN_KANA_COST : UNKNOWN_COST, at,
             next_char(k, p) - p, flags);
    if (is_alnum(*at)) {
        size_t e = p + 1;
        while (e < k->len && is_alnum(k->reading[e])) e++;
        if (e > p + 1) add_node(k, p, e, k->noun, k->noun, UNKNOWN_COST, at, e - p, NODE_UNKNOWN);
    }
}

/* Remembered choices whose reading starts at p. Only the newest for each
 * reading takes part, at a reduced cost. */
static void add_learned(e200_kkc *k, size_t p)
{
    unsigned ids = k->dict ? e200_dict_ids(k->dict) : 1;
    for (int i = k->n_learned - 1; i >= 0; i--) {
        const learned *l = &k->learned[i];
        if (l->reading_len > k->len - p || memcmp(l->reading, k->reading + p, l->reading_len) != 0)
            continue;
        if (l->lid >= ids || l->rid >= ids) continue;
        if (learned_for(k, l->reading, l->reading_len, k->n_learned) != i) continue;
        add_node(k, p, p + l->reading_len, l->lid, l->rid, l->cost - LEARN_BONUS, l->text,
                 l->text_len, NODE_LEARNED);
    }
}

typedef struct {
    e200_kkc *k;
    size_t p, reading_len;
    int count;
} word_ctx;

static bool visit_word(void *ctx_, size_t reading_len, const e200_dict_entry *e)
{
    word_ctx *ctx = ctx_;
    if (reading_len != ctx->reading_len) {
        ctx->reading_len = reading_len;
        ctx->count = 0;
    }
    if (++ctx->count > PER_READING) return false;
    return add_node(ctx->k, ctx->p, ctx->p + reading_len, e->lid, e->rid, e->cost, e->word,
                    e->word_len, 0);
}

static void build_lattice(e200_kkc *k)
{
    k->n_nodes = 0;
    k->pool_len = 0;
    int left = 0; /* characters still to come */
    for (size_t p = 0; p <= k->len; p++) {
        k->first[p] = k->stop[p] = 0;
        k->ending[p] = -1;
        if (p < k->len && ((unsigned char)k->reading[p] & 0xC0u) != 0x80u) left++;
    }
    for (size_t p = 0; p < k->len; p = next_char(k, p)) {
        left--;
        k->first[p] = (int16_t)k->n_nodes;
        k->node_limit = NODE_MAX;
        k->pool_limit = POOL_MAX;
        add_unknown(k, p);
        /* Leave room for the stand-in words of the places after this one. */
        k->node_limit = NODE_MAX - 2 * left;
        k->pool_limit = POOL_MAX - POOL_RESERVE;
        add_learned(k, p);
        if (k->dict) {
            word_ctx ctx = {k, p, 0, 0};
            e200_dict_lookup(k->dict, k->reading + p, k->len - p, false, visit_word, &ctx);
        }
        k->stop[p] = (int16_t)k->n_nodes;
    }
}

/* ---- The cheapest way through ------------------------------------------- */

static bool in_scope(const e200_kkc *k, const node *n, size_t from, size_t to)
{
    return n->start >= from && n->end <= to && !(k->cut > n->start && k->cut < n->end);
}

/* For every word inside [from, to), find the cheapest way from it to `to`,
 * where a word with left id right_lid follows (0 for the end of the text).
 * Works backwards, so each word's way is known before the words that may
 * precede it are looked at. */
static void solve(e200_kkc *k, size_t from, size_t to, unsigned right_lid)
{
    int scale = k->dict ? e200_dict_scale(k->dict) : 0;
    k->cand_seg = -1; /* a candidate list rests on the previous solution */
    for (size_t p = to; p > from; p--) {
        if (k->ending[p] < 0) continue;
        if (p == to) {
            const uint8_t *row = k->dict ? e200_dict_connection_row(k->dict, right_lid) : NULL;
            for (int i = k->ending[p]; i >= 0; i = k->nodes[i].next_end) {
                node *n = &k->nodes[i];
                n->next = -1;
                n->back = in_scope(k, n, from, to) ? n->cost + (row ? row[n->rid] * scale : 0)
                                                   : INF;
            }
            continue;
        }
        for (int i = k->ending[p]; i >= 0; i = k->nodes[i].next_end) {
            k->nodes[i].back = INF;
            k->nodes[i].next = -1;
        }
        for (int j = k->first[p]; j < k->stop[p]; j++) {
            const node *m = &k->nodes[j];
            if (!in_scope(k, m, from, to) || m->back >= INF) continue;
            const uint8_t *row = k->dict ? e200_dict_connection_row(k->dict, m->lid) : NULL;
            for (int i = k->ending[p]; i >= 0; i = k->nodes[i].next_end) {
                node *n = &k->nodes[i];
                if (!in_scope(k, n, from, to)) continue;
                int32_t c = m->back + (row ? row[n->rid] * scale : 0);
                if (c < n->back) {
                    n->back = c;
                    n->next = (int16_t)j;
                }
            }
        }
        for (int i = k->ending[p]; i >= 0; i = k->nodes[i].next_end)
            if (k->nodes[i].back < INF) k->nodes[i].back += k->nodes[i].cost;
    }
}

/* Whether word b belongs to the same phrase as the word a before it. */
static bool joins(const e200_kkc *k, const node *a, const node *b)
{
    if ((a->flags & NODE_UNKNOWN) && (b->flags & NODE_UNKNOWN)) return true;
    if (b->flags & NODE_SIGN) return true; /* a sign such as "？" closes the phrase before it */
    unsigned fa = id_flags(k, a->rid), fb = id_flags(k, b->lid);
    return (fa & E200_DICT_PREFIX) || (fb & E200_DICT_FUNCTION) ||
           ((fa & E200_DICT_SAHEN) && (fb & E200_DICT_SURU)) ||
           ((fa & E200_DICT_NUMBER) && (fb & E200_DICT_NUMBER));
}

/* A remembered choice for exactly this phrase's reading replaces what the
 * dictionary would put first. */
static void apply_learned(e200_kkc *k, segment *s)
{
    int i = learned_for(k, k->reading + s->start, (size_t)(s->end - s->start), k->n_learned);
    if (i < 0) return;
    const learned *l = &k->learned[i];
    if (strcmp(l->text, s->text) == 0 || l->text_len >= sizeof s->text) return;
    memcpy(s->text, l->text, l->text_len + 1);
    s->lid = l->lid;
    s->rid = l->rid;
    s->cost = l->cost;
    s->n_words = 0;
    s->words_lost = false;
}

/* Turn the solution for [from, len) into phrases, starting at phrase
 * number seg_at. left_rid is the right id of the word before `from`. */
static void make_segments(e200_kkc *k, int seg_at, size_t from, unsigned left_rid)
{
    int head = -1;
    int32_t best = INF;
    for (int j = k->first[from]; j < k->stop[from]; j++) {
        const node *m = &k->nodes[j];
        if (!in_scope(k, m, from, k->len) || m->back >= INF) continue;
        int32_t c = m->back + join_cost(k, left_rid, m->lid);
        if (c < best) {
            best = c;
            head = j;
        }
    }

    k->n_segs = seg_at;
    segment *s = NULL;
    const node *prev = NULL;
    for (int i = head; i >= 0; i = k->nodes[i].next) {
        const node *n = &k->nodes[i];
        bool join;
        if (!s)
            join = false;
        else if (k->n_segs == E200_KKC_SEGMENTS_MAX)
            join = true; /* no room for more phrases: the last one takes the rest */
        else if (k->cut && n->start < k->cut)
            join = true; /* inside the phrase whose length the user set */
        else if (k->cut && n->start == k->cut)
            join = false;
        else
            join = joins(k, prev, n);

        if (!join) {
            s = &k->segs[k->n_segs++];
            memset(s, 0, sizeof *s);
            s->start = n->start;
            s->lid = n->lid;
        } else {
            s->cost += join_cost(k, prev->rid, n->lid);
        }
        size_t have = strlen(s->text);
        if (have + n->text_len < sizeof s->text) {
            memcpy(s->text + have, k->pool + n->text, n->text_len);
            s->text[have + n->text_len] = '\0';
        }
        s->end = n->end;
        s->rid = n->rid;
        s->cost += plain_cost(n);
        if (s->n_words < SEG_WORDS)
            s->words[s->n_words++] = (int16_t)i;
        else
            s->words_lost = true;
        prev = n;
    }
    for (int i = seg_at; i < k->n_segs; i++) apply_learned(k, &k->segs[i]);
}

/* ---- Conversions -------------------------------------------------------- */

void e200_kkc_cancel(e200_kkc *k)
{
    k->n_segs = 0;
    k->n_cands = 0;
    k->cand_seg = -1;
    k->len = 0;
}

bool e200_kkc_set_dict(e200_kkc *k, e200_dict *dict)
{
    if (k->dict || !dict || k->len > 0) return false;
    k->dict = dict;
    k->noun = e200_dict_noun_id(dict);
    for (int i = 0; i < k->n_learned; i++) free(k->learned[i].reading);
    k->n_learned = 0;
    k->learned_dirty = false;
    char *path = k->learn_path; /* set_learn_file makes its own copy */
    k->learn_path = NULL;
    e200_kkc_set_learn_file(k, path);
    free(path);
    return true;
}

bool e200_kkc_convert(e200_kkc *k, const char *reading, size_t len)
{
    e200_kkc_cancel(k);
    if (len == 0 || len > E200_KKC_READING_MAX) return false;
    TRACE_BEGIN(k);
    memcpy(k->reading, reading, len);
    k->reading[len] = '\0';
    k->len = len;
    build_lattice(k);
    k->cut = 0;
    solve(k, 0, len, 0);
    make_segments(k, 0, 0, 0);
    TRACE_END(k, "convert", len);
    return k->n_segs > 0;
}

int e200_kkc_segments(const e200_kkc *k)
{
    return k->n_segs;
}

const char *e200_kkc_text(const e200_kkc *k, int seg)
{
    return (seg >= 0 && seg < k->n_segs) ? k->segs[seg].text : "";
}

const char *e200_kkc_reading(const e200_kkc *k, int seg, size_t *len)
{
    if (seg < 0 || seg >= k->n_segs) {
        *len = 0;
        return "";
    }
    *len = (size_t)(k->segs[seg].end - k->segs[seg].start);
    return k->reading + k->segs[seg].start;
}

bool e200_kkc_resize(e200_kkc *k, int seg, int chars)
{
    if (seg < 0 || seg >= k->n_segs) return false;
    size_t from = k->segs[seg].start, end = k->segs[seg].end;
    for (; chars > 0 && end < k->len; chars--) end = next_char(k, end);
    for (; chars < 0 && prev_char(k, end) > from; chars++) end = prev_char(k, end);
    if (end == k->segs[seg].end) return false;

    k->cut = end;
    solve(k, from, k->len, 0);
    make_segments(k, seg, from, seg > 0 ? k->segs[seg - 1].rid : 0);
    k->cut = 0;
    if (seg < k->n_segs) k->segs[seg].chosen = true;
    return true;
}

/* ---- A sentence from outside ------------------------------------------- */

#define MATCH_BUDGET 4000 /* words tried when matching a phrase to words */

typedef struct {
    e200_kkc *k;
    const char *text;
    size_t text_len, end;
    int16_t words[SEG_WORDS];
    int n_words;
    int budget;
} word_match;

/* Find words that run from reading place p to m->end and spell
 * m->text[at..]. Dictionary and remembered words are tried before the
 * stand-ins for unknown text, so that particles are found as particles. */
static bool match_words(word_match *m, size_t p, size_t at)
{
    if (p == m->end) return at == m->text_len;
    if (m->n_words == SEG_WORDS || at == m->text_len) return false;
    e200_kkc *k = m->k;
    for (int pass = 0; pass < 2; pass++) {
        for (int j = k->first[p]; j < k->stop[p]; j++) {
            const node *n = &k->nodes[j];
            if (((n->flags & NODE_UNKNOWN) != 0) != (pass == 1)) continue;
            if (--m->budget < 0) return false;
            if (n->end > m->end || n->text_len > m->text_len - at ||
                memcmp(k->pool + n->text, m->text + at, n->text_len) != 0)
                continue;
            m->words[m->n_words++] = (int16_t)j;
            if (match_words(m, n->end, at + n->text_len)) return true;
            m->n_words--;
        }
    }
    return false;
}

bool e200_kkc_use_sentence(e200_kkc *k, const e200_kkc_sentence *s)
{
    if (k->n_segs == 0 || s->n <= 0 || s->n > E200_KKC_SEGMENTS_MAX) return false;
    size_t total = 0, text_total = 0;
    for (int i = 0; i < s->n; i++) {
        size_t r = s->reading_len[i];
        if (r == 0 || s->text_len[i] == 0 || s->text_len[i] >= E200_KKC_TEXT_MAX) return false;
        total += r;
        if (total > k->len || (total < k->len && ((unsigned char)k->reading[total] & 0xC0u) == 0x80u))
            return false; /* not on a character boundary */
        text_total += s->text_len[i];
    }
    if (total != k->len || text_total > s->len) return false;

    /* A phrase counts as chosen unless the converter had it already. */
    bool chosen[E200_KKC_SEGMENTS_MAX];
    size_t start = 0, at = 0;
    for (int i = 0; i < s->n; i++) {
        size_t end = start + s->reading_len[i];
        chosen[i] = true;
        for (int j = 0; j < k->n_segs; j++) {
            const segment *o = &k->segs[j];
            if (o->start == start && o->end == end && strlen(o->text) == s->text_len[i] &&
                memcmp(o->text, s->text + at, s->text_len[i]) == 0)
                chosen[i] = o->chosen;
        }
        start = end;
        at += s->text_len[i];
    }

    start = at = 0;
    for (int i = 0; i < s->n; i++) {
        segment *g = &k->segs[i];
        memset(g, 0, sizeof *g);
        g->start = (uint16_t)start;
        g->end = (uint16_t)(start + s->reading_len[i]);
        memcpy(g->text, s->text + at, s->text_len[i]);
        g->text[s->text_len[i]] = '\0';
        g->chosen = chosen[i];

        word_match m = {k, g->text, s->text_len[i], g->end, {0}, 0, MATCH_BUDGET};
        if (match_words(&m, start, 0)) {
            const node *prev = NULL;
            for (int w = 0; w < m.n_words; w++) {
                const node *n = &k->nodes[m.words[w]];
                g->cost += plain_cost(n) + (prev ? join_cost(k, prev->rid, n->lid) : 0);
                g->words[w] = m.words[w];
                prev = n;
            }
            g->n_words = m.n_words;
            g->lid = k->nodes[m.words[0]].lid;
            g->rid = prev->rid;
        } else {
            g->lid = g->rid = (uint16_t)k->noun;
            g->cost = UNKNOWN_COST;
        }

        start = g->end;
        at += s->text_len[i];
    }
    k->n_segs = s->n;
    k->n_cands = 0;
    k->cand_seg = -1;
    return true;
}

/* ---- Candidates --------------------------------------------------------- */

/* Add a candidate unless the list has that text already. Returns its
 * place in the list, or -1 if the list is full. */
static int add_candidate(e200_kkc *k, const char *text, size_t len, int head, unsigned lid,
                         unsigned rid, int32_t cost)
{
    for (int i = 0; i < k->n_cands; i++) {
        const char *have = k->cand_pool + k->cands[i].text;
        if (strlen(have) == len && memcmp(have, text, len) == 0) {
            /* The same text reached by way of words: keep the words. */
            if (k->cands[i].head < 0 && head >= 0) k->cands[i].head = (int16_t)head;
            return i;
        }
    }
    if (len == 0 || len >= E200_KKC_TEXT_MAX || k->n_cands == E200_KKC_CANDIDATES_MAX ||
        k->cand_pool_len + len + 1 > CAND_POOL)
        return -1;
    candidate *c = &k->cands[k->n_cands];
    c->text = (uint32_t)k->cand_pool_len;
    c->head = (int16_t)head;
    c->lid = (uint16_t)lid;
    c->rid = (uint16_t)rid;
    c->cost = cost;
    memcpy(k->cand_pool + k->cand_pool_len, text, len);
    k->cand_pool[k->cand_pool_len + len] = '\0';
    k->cand_pool_len += len + 1;
    return k->n_cands++;
}

typedef struct {
    int16_t node;
    int32_t total;
} head_rank;

static int compare_heads(const void *a, const void *b)
{
    const head_rank *x = a, *y = b;
    if (x->total != y->total) return x->total < y->total ? -1 : 1;
    return x->node - y->node;
}

static bool visit_exact(void *ctx, size_t reading_len, const e200_dict_entry *e)
{
    (void)reading_len;
    e200_kkc *k = ctx;
    add_candidate(k, e->word, e->word_len, -1, e->lid, e->rid, e->cost);
    return k->n_cands < E200_KKC_CANDIDATES_MAX - 2; /* room for the kana forms */
}

int e200_kkc_candidates(e200_kkc *k, int seg)
{
    if (seg < 0 || seg >= k->n_segs) return 0;
    if (k->cand_seg == seg) return k->n_cands;
    TRACE_BEGIN(k);
    segment *s = &k->segs[seg];
    const char *reading = k->reading + s->start;
    size_t reading_len = (size_t)(s->end - s->start);
    k->n_cands = 0;
    k->cand_pool_len = 0;

    /* What is showing now comes first. */
    add_candidate(k, s->text, strlen(s->text), -1, s->lid, s->rid, s->cost);

    /* Then what the user chose for this reading before, newest first. */
    for (int i = learned_for(k, reading, reading_len, k->n_learned); i >= 0;
         i = learned_for(k, reading, reading_len, i)) {
        const learned *l = &k->learned[i];
        add_candidate(k, l->text, l->text_len, -1, l->lid, l->rid, l->cost);
    }

    /* Then each word that can begin the phrase, followed by the cheapest
     * way to finish it, in order of cost given the phrases on either side. */
    unsigned left_rid = seg > 0 ? k->segs[seg - 1].rid : 0;
    unsigned right_lid = seg + 1 < k->n_segs ? k->segs[seg + 1].lid : 0;
    k->cut = 0;
    solve(k, s->start, s->end, right_lid);
    head_rank heads[HEADS_MAX];
    int n_heads = 0;
    for (int j = k->first[s->start]; j < k->stop[s->start] && n_heads < HEADS_MAX; j++) {
        const node *m = &k->nodes[j];
        if (!in_scope(k, m, s->start, s->end) || m->back >= INF) continue;
        heads[n_heads].node = (int16_t)j;
        heads[n_heads].total = m->back + join_cost(k, left_rid, m->lid);
        n_heads++;
    }
    qsort(heads, (size_t)n_heads, sizeof heads[0], compare_heads);
    for (int h = 0; h < n_heads; h++) {
        char text[E200_KKC_TEXT_MAX];
        size_t len = 0;
        int32_t cost = 0;
        const node *prev = NULL;
        bool fits = true;
        for (int i = heads[h].node; i >= 0 && fits; i = k->nodes[i].next) {
            const node *n = &k->nodes[i];
            fits = len + n->text_len < sizeof text;
            if (!fits) break;
            memcpy(text + len, k->pool + n->text, n->text_len);
            len += n->text_len;
            cost += plain_cost(n) + (prev ? join_cost(k, prev->rid, n->lid) : 0);
            prev = n;
        }
        if (fits && prev)
            add_candidate(k, text, len, heads[h].node, k->nodes[heads[h].node].lid, prev->rid,
                          cost);
    }

    /* Then every dictionary word with exactly this reading, and the kana. */
    if (k->dict) e200_dict_lookup(k->dict, reading, reading_len, true, visit_exact, k);
    add_candidate(k, reading, reading_len, -1, k->noun, k->noun, UNKNOWN_COST);
    char kata[E200_KKC_READING_MAX];
    size_t kata_len = e200_kana_to_katakana(reading, reading_len, kata, sizeof kata);
    add_candidate(k, kata, kata_len, -1, k->noun, k->noun, UNKNOWN_COST);

    k->cand_seg = seg;
    k->cand_sel = 0;
    TRACE_END(k, "candidates", reading_len);
    return k->n_cands;
}

const char *e200_kkc_candidate(const e200_kkc *k, int index)
{
    return (index >= 0 && index < k->n_cands) ? k->cand_pool + k->cands[index].text : "";
}

int e200_kkc_selected(const e200_kkc *k)
{
    return k->cand_sel;
}

void e200_kkc_select(e200_kkc *k, int index)
{
    if (k->cand_seg < 0 || k->cand_seg >= k->n_segs || index < 0 || index >= k->n_cands) return;
    segment *s = &k->segs[k->cand_seg];
    const candidate *c = &k->cands[index];
    strcpy(s->text, k->cand_pool + c->text);
    s->lid = c->lid;
    s->rid = c->rid;
    s->cost = c->cost;
    s->n_words = 0;
    s->words_lost = false;
    for (int i = c->head; i >= 0; i = k->nodes[i].next) {
        if (s->n_words < SEG_WORDS)
            s->words[s->n_words++] = (int16_t)i;
        else
            s->words_lost = true;
    }
    s->chosen = true;
    k->cand_sel = index;
}

void e200_kkc_commit(e200_kkc *k)
{
    for (int i = 0; i < k->n_segs; i++) {
        const segment *s = &k->segs[i];
        if (!s->chosen) continue;
        remember(k, k->reading + s->start, (size_t)(s->end - s->start), s->text, strlen(s->text),
                 s->lid, s->rid, s->cost);
        /* The words in it are remembered too, so that the choice carries
         * over to other phrases: not particles and endings, and not single
         * kana, which would turn up everywhere. */
        if (s->n_words < 2 || s->words_lost) continue;
        for (int w = 0; w < s->n_words; w++) {
            const node *n = &k->nodes[s->words[w]];
            if ((n->flags & NODE_UNKNOWN) || (id_flags(k, n->lid) & E200_DICT_FUNCTION)) continue;
            if (next_char(k, n->start) >= n->end) continue;
            remember(k, k->reading + n->start, (size_t)(n->end - n->start), k->pool + n->text,
                     n->text_len, n->lid, n->rid, plain_cost(n));
        }
    }
    e200_kkc_cancel(k);
}
