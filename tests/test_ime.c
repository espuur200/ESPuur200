/* Japanese input: romaji to kana, the dictionary file, conversion with
 * candidates and learning, the input method's keys, and the editor app
 * with the input method on. The dictionary is a small one built from
 * tests/data/dict. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/dict.h"
#include "e200/ime.h"
#include "e200/kkc.h"
#include "e200/llmconv.h"
#include "e200/romaji.h"

#ifndef E200_TEST_DICT
#error "E200_TEST_DICT must be defined by the build"
#endif

#define LEARN_FILE "ti_learn.tsv"
#define SESSION_FILE "ti_session.txt"

/* ---- Romaji ------------------------------------------------------------- */

/* Type `keys` one at a time and compare the kana and what is left pending. */
static void expect_romaji(const char *keys, bool flush, const char *kana, const char *pending)
{
    char pend[E200_ROMAJI_PENDING_MAX] = "", out[256];
    size_t n = 0;
    bool ok = true;
    for (const char *c = keys; *c && ok; c++) {
        size_t l = strlen(pend);
        ok = l + 2 <= sizeof pend;
        if (!ok) break;
        pend[l] = *c;
        pend[l + 1] = '\0';
        ok = e200_romaji_feed(pend, out, sizeof out - 1, &n, false);
    }
    if (ok && flush) ok = e200_romaji_feed(pend, out, sizeof out - 1, &n, true);
    out[n] = '\0';
    check_count++;
    if (!ok || strcmp(out, kana) != 0 || strcmp(pend, pending) != 0) {
        check_failures++;
        fprintf(stderr, "FAIL romaji \"%s\": got \"%s\" + \"%s\", expected \"%s\" + \"%s\"\n",
                keys, out, pend, kana, pending);
    }
}

static void test_romaji(void)
{
    expect_romaji("aiueo", true, "あいうえお", "");
    expect_romaji("kyouha", true, "きょうは", "");
    expect_romaji("gakkou", true, "がっこう", "");
    expect_romaji("shashinn", true, "しゃしん", "");
    expect_romaji("tsuduku", true, "つづく", "");
    expect_romaji("jisyo", true, "じしょ", "");
    expect_romaji("chotto", true, "ちょっと", "");
    expect_romaji("matcha", true, "まっちゃ", "");
    expect_romaji("ko-hi-", true, "こーひー", "");
    expect_romaji("fairu", true, "ふぁいる", "");
    expect_romaji("thi", true, "てぃ", "");
    expect_romaji("vaiorinn", true, "ゔぁいおりん", "");
    expect_romaji("xtuxya", true, "っゃ", "");

    /* "n" is ん before a consonant and at the end, "nn" and "n'" always. */
    expect_romaji("kanji", true, "かんじ", "");
    expect_romaji("kannji", true, "かんじ", "");
    expect_romaji("kani", true, "かに", "");
    expect_romaji("kan'i", true, "かんい", "");
    expect_romaji("konnnichiha", true, "こんにちは", "");
    expect_romaji("shinbun", true, "しんぶん", "");
    expect_romaji("nyanko", true, "にゃんこ", "");

    /* What may still become a kana waits; a flush settles it. */
    expect_romaji("k", false, "", "k");
    expect_romaji("ky", false, "", "ky");
    expect_romaji("kan", false, "か", "n");
    expect_romaji("kan", true, "かん", "");
    expect_romaji("xts", false, "", "xts");
    expect_romaji("k", true, "k", "");
    expect_romaji("kk", false, "っ", "k");

    /* Signs with a Japanese form, and text that is not romaji. */
    expect_romaji("a,i.[u]/~!?", true, "あ、い。「う」・〜！？", "");
    expect_romaji("n.", true, "ん。", "");
    expect_romaji("ESP200", true, "ESP200", "");
    expect_romaji("3nin", true, "3にん", "");
    expect_romaji("a b", true, "あ b", "");
    expect_romaji("q#", true, "q#", "");

    /* The output never overruns its buffer. */
    char pend[E200_ROMAJI_PENDING_MAX] = "ka", out[4];
    size_t n = 2;
    CHECK(!e200_romaji_feed(pend, out, sizeof out, &n, true));
    CHECK_EQ(n, 2);

    char kata[32];
    n = e200_kana_to_katakana("こーひーをnomu", strlen("こーひーをnomu"), kata, sizeof kata);
    CHECK(n == strlen("コーヒーヲnomu") && memcmp(kata, "コーヒーヲnomu", n) == 0);
    n = e200_kana_to_katakana("かな", 6, kata, 5); /* cut at a character */
    CHECK(n == 3 && memcmp(kata, "カ", 3) == 0);
}

/* ---- Dictionary --------------------------------------------------------- */

typedef struct {
    char text[512];
    int count;
    int stop_after; /* 0: never stop */
} collect;

static bool collect_visit(void *ctx, size_t reading_len, const e200_dict_entry *e)
{
    collect *c = ctx;
    size_t n = strlen(c->text);
    snprintf(c->text + n, sizeof c->text - n, "%d:%.*s ", (int)reading_len, (int)e->word_len,
             e->word);
    c->count++;
    return c->stop_after == 0 || c->count < c->stop_after;
}

static void expect_lookup(e200_dict *d, const char *key, bool exact, const char *want)
{
    collect c = {0};
    e200_dict_lookup(d, key, strlen(key), exact, collect_visit, &c);
    check_count++;
    if (strcmp(c.text, want) != 0) {
        check_failures++;
        fprintf(stderr, "FAIL lookup \"%s\": got \"%s\", expected \"%s\"\n", key, c.text, want);
    }
}

static void test_dict(void)
{
    CHECK(e200_dict_open(NULL) == NULL);
    CHECK(e200_dict_open("no-such-dictionary.bin") == NULL);
    FILE *f = fopen("ti_bad.bin", "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("E2DC this is not a dictionary, though it starts like one. 0123456789", f);
        fclose(f);
        CHECK(e200_dict_open("ti_bad.bin") == NULL);
        remove("ti_bad.bin");
    }

    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    CHECK(d != NULL);
    if (!d) return;
    CHECK_EQ(e200_dict_ids(d), 17);
    CHECK_EQ(e200_dict_noun_id(d), 1);
    CHECK_EQ(e200_dict_entries(d), 45);
    CHECK_EQ(e200_dict_flags(d, 1), 0);
    CHECK_EQ(e200_dict_flags(d, 2), E200_DICT_SAHEN);
    CHECK_EQ(e200_dict_flags(d, 4), E200_DICT_FUNCTION);
    CHECK_EQ(e200_dict_flags(d, 7), E200_DICT_SURU);
    CHECK_EQ(e200_dict_flags(d, 10), E200_DICT_PREFIX);
    CHECK_EQ(e200_dict_flags(d, 11), E200_DICT_FUNCTION);
    CHECK_EQ(e200_dict_flags(d, 13), E200_DICT_NUMBER);
    CHECK_EQ(e200_dict_flags(d, 14), E200_DICT_FUNCTION);
    CHECK_EQ(e200_dict_flags(d, 999), 0);

    /* Every reading that begins the key, shortest first; within a reading
     * the cheapest word first. The number is the reading's length. */
    expect_lookup(d, "きしゃが", false, "9:記者 9:汽車 9:帰社 9:貴社 ");
    expect_lookup(d, "にほんごを", false, "3:に 3:二 9:日本 12:日本語 ");
    expect_lookup(d, "はし", true, "6:橋 6:箸 6:端 ");
    expect_lookup(d, "はしを", true, "");
    expect_lookup(d, "は", true, "3:は 3:歯 ");
    expect_lookup(d, "ん", false, "");
    expect_lookup(d, "", false, "");
    expect_lookup(d, "abc", false, "");
    /* Words stored as "the reading itself" and "the reading in katakana". */
    expect_lookup(d, "ここ", true, "6:ここ ");
    expect_lookup(d, "こーひーを", false, "12:コーヒー ");
    /* The first and the last reading of the file. */
    expect_lookup(d, "、", true, "3:、 ");
    expect_lookup(d, "を", true, "3:を ");

    collect c = {.stop_after = 2};
    e200_dict_lookup(d, "きしゃ", 9, true, collect_visit, &c);
    CHECK_EQ(c.count, 2);

    /* Costs are stored as a byte times the scale, so they come back rounded. */
    int scale = e200_dict_scale(d);
    CHECK(scale > 0);
    CHECK(abs(e200_dict_connection(d, 1, 4) - 300) <= scale / 2);  /* noun, particle */
    CHECK(abs(e200_dict_connection(d, 0, 4) - 8000) <= scale / 2); /* start, particle */
    CHECK(abs(e200_dict_connection(d, 16, 9) - 100) <= scale / 2);
    CHECK(abs(e200_dict_connection(d, 9, 16) - 4000) <= scale / 2);
    const uint8_t *row = e200_dict_connection_row(d, 4);
    CHECK(row != NULL && row[1] * scale == e200_dict_connection(d, 1, 4));
    CHECK(e200_dict_connection_row(d, 17) == NULL);
    CHECK_EQ(e200_dict_connection(d, 99, 4), 0);
    e200_dict_close(d);

    /* With one block and one row in memory everything is read again and
     * again, and comes out the same. */
    d = e200_dict_open_cached(E200_TEST_DICT, 1, 1);
    CHECK(d != NULL);
    if (!d) return;
    for (int i = 0; i < 2; i++) {
        expect_lookup(d, "きしゃが", false, "9:記者 9:汽車 9:帰社 9:貴社 ");
        expect_lookup(d, "を", true, "3:を ");
        expect_lookup(d, "、", true, "3:、 ");
        CHECK(abs(e200_dict_connection(d, 1, 4) - 300) <= scale / 2);
        CHECK(abs(e200_dict_connection(d, 9, 16) - 4000) <= scale / 2);
    }
    e200_dict_stats st;
    e200_dict_get_stats(d, &st);
    CHECK(st.row_reads == 4 && st.row_hits == 0);
    CHECK(st.block_reads >= 4);
    e200_dict_close(d);
}

/* Write `n` bytes to `path`, replacing what it held (in place, so a file
 * open on it sees the change), with byte `at` changed to `poke` if at < n. */
static bool write_file(const char *path, const char *data, size_t n, size_t at, char poke)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    if (at < n) ok = ok && fseek(f, (long)at, SEEK_SET) == 0 && fputc(poke, f) != EOF;
    return fclose(f) == 0 && ok;
}

/* A read that fails opens the file again, as after an SD card was taken
 * out and put back; while that fails the dictionary finds nothing. */
static void test_dict_reopen(void)
{
    FILE *f = fopen(E200_TEST_DICT, "rb");
    CHECK(f != NULL);
    if (!f) return;
    static char data[1 << 16];
    size_t n = fread(data, 1, sizeof data, f);
    fclose(f);
    CHECK(n > 48 && n < sizeof data);
    const char *path = "ti_reopen.bin", *held = "ti_reopen_held.bin";
    remove(path);
    remove(held);
    CHECK(write_file(path, data, n, n, 0));
    CHECK(link(path, held) == 0); /* a second name for the file the dictionary holds */
    e200_dict *d = e200_dict_open(path);
    CHECK(d != NULL);
    if (!d) return;
    e200_dict_stats st;

    /* The held file goes bad and a good copy is put at the path: the first
     * read fails, and the copy is used at once. */
    CHECK(remove(path) == 0);
    CHECK(write_file(path, data, n, n, 0));
    CHECK(truncate(held, 0) == 0);
    expect_lookup(d, "はし", true, "6:橋 6:箸 6:端 ");
    e200_dict_get_stats(d, &st);
    CHECK_EQ(st.reopens, 1);
    CHECK_EQ(st.failures, 0);
    CHECK(st.block_reads >= 1);

    /* Now the path is empty too: nothing comes back, without a crash. */
    CHECK(truncate(path, 0) == 0);
    CHECK_EQ(e200_dict_connection(d, 1, 4), 0);
    e200_dict_get_stats(d, &st);
    CHECK_EQ(st.failures, 1);

    /* The file comes back: after a second, it is used again. */
    CHECK(write_file(path, data, n, n, 0));
    sleep(1);
    CHECK(abs(e200_dict_connection(d, 1, 4) - 300) <= e200_dict_scale(d) / 2);
    e200_dict_get_stats(d, &st);
    CHECK_EQ(st.reopens, 2);

    /* Another dictionary at the path (here the stamp differs) is never
     * used by this one, whose ids and index are of the first. */
    CHECK(truncate(path, 0) == 0);
    CHECK_EQ(e200_dict_connection(d, 1, 5), 0);
    CHECK(write_file(path, data, n, 40, (char)(data[40] ^ 1)));
    sleep(1);
    CHECK_EQ(e200_dict_connection(d, 1, 5), 0);
    sleep(1);
    CHECK_EQ(e200_dict_connection(d, 1, 6), 0);
    e200_dict_get_stats(d, &st);
    CHECK_EQ(st.reopens, 2);
    CHECK_EQ(st.failures, 4);
    e200_dict_close(d);
    remove(path);
    remove(held);
}

/* ---- Conversion --------------------------------------------------------- */

/* The phrases of the current conversion, as "text|text|". */
static const char *phrases(const e200_kkc *k)
{
    static char buf[1024];
    buf[0] = '\0';
    for (int i = 0; i < e200_kkc_segments(k); i++) {
        strcat(buf, e200_kkc_text(k, i));
        strcat(buf, "|");
    }
    return buf;
}

static void expect_convert(e200_kkc *k, const char *reading, const char *want)
{
    bool ok = e200_kkc_convert(k, reading, strlen(reading));
    check_count++;
    if (!ok || strcmp(phrases(k), want) != 0) {
        check_failures++;
        fprintf(stderr, "FAIL convert \"%s\": got \"%s\", expected \"%s\"\n", reading, phrases(k),
                want);
    }
}

/* The first `limit` candidates of a phrase, as "a b c ". */
static const char *candidates(e200_kkc *k, int seg, int limit)
{
    static char buf[2048];
    buf[0] = '\0';
    int n = e200_kkc_candidates(k, seg);
    for (int i = 0; i < n && i < limit; i++) {
        strcat(buf, e200_kkc_candidate(k, i));
        strcat(buf, " ");
    }
    return buf;
}

/* Index of a candidate by its text, or -1. */
static int find_candidate(e200_kkc *k, int seg, const char *text)
{
    int n = e200_kkc_candidates(k, seg);
    for (int i = 0; i < n; i++)
        if (strcmp(e200_kkc_candidate(k, i), text) == 0) return i;
    return -1;
}

static void test_convert(void)
{
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    CHECK(e200_kkc_has_dict(k));

    /* A phrase is a word with the particles and endings after it. */
    expect_convert(k, "わたしのなまえ", "私の|名前|");
    expect_convert(k, "てがみをかきました。", "手紙を|書きました。|");
    expect_convert(k, "てがみをかいた", "手紙を|書いた|");
    expect_convert(k, "きしゃがきしゃできしゃする", "記者が|記者で|帰社する|");
    expect_convert(k, "あたらしいはしをかきます", "新しい|橋を|書きます|");
    /* A noun and "suru", a prefix and its noun, a number and its counter. */
    expect_convert(k, "べんきょうする", "勉強する|");
    expect_convert(k, "おちゃ", "お茶|");
    expect_convert(k, "おてがみ", "お手紙|");
    expect_convert(k, "にじゅうさんほん", "二十三本|");
    expect_convert(k, "とうきょうにほんがに", "東京に|本が|二|");
    /* Words kept as kana, and kept as katakana. */
    expect_convert(k, "ここでこーひーを", "ここで|コーヒーを|");
    /* Text the dictionary does not know stays as typed, in one phrase,
     * with the particle after it and a sign that closes it. */
    expect_convert(k, "ぐぐるを", "ぐぐるを|");
    expect_convert(k, "ESP200をかきます！", "ESP200を|書きます！|");
    expect_convert(k, "2024ほん", "2024本|");

    size_t len;
    expect_convert(k, "わたしのなまえ", "私の|名前|");
    CHECK_EQ(e200_kkc_segments(k), 2);
    const char *r = e200_kkc_reading(k, 1, &len);
    CHECK(len == 9 && memcmp(r, "なまえ", 9) == 0);
    CHECK(strcmp(e200_kkc_text(k, 5), "") == 0);

    CHECK(!e200_kkc_convert(k, "", 0));
    CHECK_EQ(e200_kkc_segments(k), 0);
    char big[E200_KKC_READING_MAX + 4];
    memset(big, 'a', sizeof big);
    CHECK(!e200_kkc_convert(k, big, E200_KKC_READING_MAX + 1));
    CHECK(e200_kkc_convert(k, big, E200_KKC_READING_MAX));
    CHECK_EQ(e200_kkc_segments(k), 1);

    /* Candidates: what shows comes first, then the other words by cost,
     * then the reading in hiragana and katakana. */
    expect_convert(k, "きしゃが", "記者が|");
    CHECK(strcmp(candidates(k, 0, 99), "記者が 汽車が 帰社が 貴社が きしゃが キシャガ ") == 0);
    CHECK_EQ(e200_kkc_selected(k), 0);
    e200_kkc_select(k, 1);
    CHECK(strcmp(e200_kkc_text(k, 0), "汽車が") == 0);
    CHECK_EQ(e200_kkc_selected(k), 1);
    e200_kkc_select(k, 99); /* ignored */
    CHECK(strcmp(e200_kkc_text(k, 0), "汽車が") == 0);
    CHECK(strcmp(e200_kkc_candidate(k, 99), "") == 0);
    e200_kkc_cancel(k);
    CHECK_EQ(e200_kkc_segments(k), 0);

    /* The phrases on either side count: after "wo", "kaki" is the verb. */
    expect_convert(k, "かき", "柿|");
    expect_convert(k, "てがみをかきます", "手紙を|書きます|");
    CHECK(strncmp(candidates(k, 1, 3), "書きます 柿ます 牡蠣ます ", 30) == 0);
    /* A candidate list for another phrase replaces the first one. */
    CHECK(strncmp(candidates(k, 0, 2), "手紙を てがみを ", 20) == 0);

    /* Changing a phrase's length converts what follows again. */
    expect_convert(k, "にほんごを", "日本語を|");
    CHECK(e200_kkc_resize(k, 0, -2));
    CHECK(strcmp(phrases(k), "日本|ごを|") == 0);
    CHECK(e200_kkc_resize(k, 0, -1));
    CHECK(strcmp(phrases(k), "二ほ|んごを|") == 0);
    CHECK(e200_kkc_resize(k, 0, 5));
    CHECK(strcmp(phrases(k), "日本語を|") == 0);
    CHECK(!e200_kkc_resize(k, 0, 1));  /* nothing left to take in */
    CHECK(!e200_kkc_resize(k, 3, 1));
    expect_convert(k, "を", "を|");
    CHECK(!e200_kkc_resize(k, 0, -1)); /* a phrase keeps one character */
    /* The phrases before the one resized stay as they were chosen. */
    expect_convert(k, "きしゃがてがみをかきます", "記者が|手紙を|書きます|");
    e200_kkc_select(k, find_candidate(k, 0, "汽車が"));
    CHECK(e200_kkc_resize(k, 1, -1));
    CHECK(strcmp(phrases(k), "汽車が|手紙|を|書きます|") == 0);
    e200_kkc_cancel(k);

    e200_kkc_free(k);
    e200_dict_close(d);
}

static void test_learning(void)
{
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    remove(LEARN_FILE);
    e200_kkc_set_learn_file(k, LEARN_FILE);
    CHECK_EQ(e200_kkc_learned(k), 0);

    /* A conversion accepted as it came teaches nothing. */
    expect_convert(k, "きしゃが", "記者が|");
    e200_kkc_commit(k);
    CHECK_EQ(e200_kkc_learned(k), 0);
    CHECK_EQ(e200_kkc_segments(k), 0);

    /* A candidate that was picked comes first the next time, for the same
     * phrase and, by its word, in other phrases. */
    expect_convert(k, "きしゃが", "記者が|");
    e200_kkc_select(k, find_candidate(k, 0, "汽車が"));
    e200_kkc_commit(k);
    CHECK_EQ(e200_kkc_learned(k), 2); /* the phrase and the word in it */
    expect_convert(k, "きしゃが", "汽車が|");
    CHECK(strncmp(candidates(k, 0, 2), "汽車が 記者が ", 20) == 0);
    expect_convert(k, "きしゃできしゃする", "汽車で|帰社する|");
    expect_convert(k, "きしゃ", "汽車|");

    /* A later choice for the same reading wins; the earlier one stays near
     * the top of the list. */
    expect_convert(k, "きしゃが", "汽車が|");
    e200_kkc_select(k, find_candidate(k, 0, "貴社が"));
    e200_kkc_commit(k);
    expect_convert(k, "きしゃが", "貴社が|");
    CHECK(strncmp(candidates(k, 0, 3), "貴社が 汽車が 記者が ", 30) == 0);
    expect_convert(k, "きしゃを", "貴社を|");

    /* Kana chosen for a phrase is remembered like any other candidate. */
    expect_convert(k, "はしを", "橋を|");
    e200_kkc_select(k, find_candidate(k, 0, "ハシヲ"));
    e200_kkc_commit(k);
    expect_convert(k, "はしを", "ハシヲ|");
    expect_convert(k, "はしが", "橋が|");

    /* So is a choice made in a phrase whose length the user set. */
    expect_convert(k, "にほんごを", "日本語を|");
    CHECK(e200_kkc_resize(k, 0, -2));
    e200_kkc_select(k, find_candidate(k, 0, "二本"));
    CHECK(strcmp(phrases(k), "二本|ごを|") == 0);
    e200_kkc_commit(k);
    expect_convert(k, "にほんが", "二本が|");
    e200_kkc_learn(k, "ぐぐる", 9, "ググる", 9);
    expect_convert(k, "ぐぐるを", "ググるを|");

    /* The choices are written to the file and read back by a new converter. */
    int count = e200_kkc_learned(k);
    CHECK(count >= 6);
    CHECK(e200_kkc_save_learned(k));
    e200_kkc_free(k);

    k = e200_kkc_new(d);
    CHECK(k != NULL);
    if (!k) return;
    expect_convert(k, "きしゃが", "記者が|");
    e200_kkc_set_learn_file(k, LEARN_FILE);
    CHECK_EQ(e200_kkc_learned(k), count);
    expect_convert(k, "きしゃが", "貴社が|");
    expect_convert(k, "はしを", "ハシヲ|");
    expect_convert(k, "ぐぐるを", "ググるを|");
    CHECK(e200_kkc_save_learned(k)); /* nothing changed: nothing to write */
    e200_kkc_free(k);

    /* A file made with another dictionary keeps its words but not its ids;
     * lines that make no sense are skipped. */
    FILE *f = fopen(LEARN_FILE, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("#e200-learn\t1\t00000000\n"
              "はし\t端\t9999\t9999\t123\n"
              "no tab here\n"
              "\tempty reading\n"
              "かき\t牡蠣\n",
              f);
        for (int i = 0; i < 400; i++) fputc('x', f); /* an overlong line */
        fputs("\nてがみ\tテガミ\t1\t1\t100\n", f);
        fclose(f);
    }
    k = e200_kkc_new(d);
    CHECK(k != NULL);
    if (!k) return;
    e200_kkc_set_learn_file(k, LEARN_FILE);
    CHECK_EQ(e200_kkc_learned(k), 3);
    expect_convert(k, "はしをかきてがみ", "端を|牡蠣|テガミ|");

    /* The list is bounded: the oldest choices drop out. */
    for (int i = 0; i < E200_KKC_LEARNED_MAX + 10; i++) {
        char reading[32];
        snprintf(reading, sizeof reading, "よみ%d", i);
        e200_kkc_learn(k, reading, strlen(reading), "x", 1);
    }
    CHECK_EQ(e200_kkc_learned(k), E200_KKC_LEARNED_MAX);
    expect_convert(k, "はしを", "橋を|");
    /* Text with a tab or a line break in it is never remembered. */
    e200_kkc_learn(k, "たぶ", 6, "a\tb", 3);
    e200_kkc_learn(k, "", 0, "x", 1);
    CHECK_EQ(e200_kkc_learned(k), E200_KKC_LEARNED_MAX);
    e200_kkc_free(k);
    remove(LEARN_FILE);

    /* No file: the choices live as long as the converter. */
    k = e200_kkc_new(d);
    CHECK(k != NULL);
    if (!k) return;
    e200_kkc_set_learn_file(k, NULL);
    e200_kkc_learn(k, "はし", 6, "箸", 3);
    CHECK(e200_kkc_save_learned(k));
    e200_kkc_set_learn_file(k, "no-such-folder/learn.tsv");
    e200_kkc_learn(k, "はし", 6, "端", 3);
    CHECK(!e200_kkc_save_learned(k));
    e200_kkc_free(k);
    e200_dict_close(d);
}

/* Without a dictionary a reading converts to itself, with katakana as the
 * other candidate. */
static void test_no_dict(void)
{
    e200_kkc *k = e200_kkc_new(NULL);
    CHECK(k != NULL);
    if (!k) return;
    CHECK(!e200_kkc_has_dict(k));
    expect_convert(k, "てがみをかきます", "てがみをかきます|");
    CHECK(strcmp(candidates(k, 0, 9), "てがみをかきます テガミヲカキマス ") == 0);
    CHECK(e200_kkc_resize(k, 0, -3));
    CHECK(strcmp(phrases(k), "てがみをか|きます|") == 0);
    e200_kkc_select(k, find_candidate(k, 0, "テガミヲカ"));
    e200_kkc_commit(k);
    expect_convert(k, "てがみをか", "テガミヲカ|");
    e200_kkc_free(k);
}

/* A dictionary that comes after the start (e200_kkc_set_dict): not while a
 * conversion is open, and what was learned without it is dropped. */
static void test_late_dict(void)
{
    e200_kkc *k = e200_kkc_new(NULL);
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    CHECK(k != NULL && d != NULL);
    if (k && d) {
        e200_kkc_learn(k, "はし", 6, "ハシ", 6);
        expect_convert(k, "はし", "ハシ|");
        CHECK(!e200_kkc_set_dict(k, d)); /* the conversion is open */
        CHECK(!e200_kkc_has_dict(k));
        e200_kkc_cancel(k);
        CHECK(!e200_kkc_set_dict(k, NULL));
        CHECK(e200_kkc_set_dict(k, d));
        CHECK(e200_kkc_has_dict(k));
        CHECK(!e200_kkc_set_dict(k, d)); /* it has one */
        /* As a converter that had the dictionary from the start. */
        e200_kkc *k2 = e200_kkc_new(d);
        CHECK(k2 != NULL);
        if (k2) {
            CHECK(e200_kkc_convert(k2, "はし", 6));
            char want[256];
            snprintf(want, sizeof want, "%s", phrases(k2));
            CHECK(strcmp(want, "ハシ|") != 0);
            expect_convert(k, "はし", want);
            e200_kkc_free(k2);
        }
    }
    e200_kkc_free(k);
    e200_dict_close(d);
}

/* Random readings, made of pieces the dictionary knows and pieces it does
 * not: every conversion must cover the reading exactly, and resizing and
 * choosing must keep it so. */
static void test_random(void)
{
    static const char *const pieces[] = {
        "わたし", "の", "は", "が", "を", "に", "で", "きしゃ", "かき", "かい", "ます", "ました",
        "た", "する", "べんきょう", "お", "ちゃ", "。", "、", "さん", "じゅう", "ほん", "にほん",
        "ご", "はし", "てがみ", "あたらしい", "こーひー", "ここ", "ん", "っ", "ぐ", "A", "7", "！",
        "\xFF", "é",
    };
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    srand(200);
    int bad = 0;
    for (int round = 0; round < 400; round++) {
        char reading[E200_KKC_READING_MAX + 1];
        size_t len = 0;
        int want = 1 + rand() % 24;
        for (int i = 0; i < want; i++) {
            const char *p = pieces[(size_t)rand() % (sizeof pieces / sizeof pieces[0])];
            if (len + strlen(p) > E200_KKC_READING_MAX) break;
            memcpy(reading + len, p, strlen(p));
            len += strlen(p);
        }
        if (!e200_kkc_convert(k, reading, len)) {
            bad++;
            continue;
        }
        for (int step = 0; step < 6; step++) {
            int segs = e200_kkc_segments(k);
            int seg = rand() % segs;
            switch (rand() % 3) {
            case 0: e200_kkc_resize(k, seg, rand() % 5 - 2); break;
            case 1: {
                int n = e200_kkc_candidates(k, seg);
                if (n < 1) bad++;
                else e200_kkc_select(k, rand() % n);
                break;
            }
            default: break;
            }
            /* The readings of the phrases, joined, are the reading. */
            size_t at = 0;
            segs = e200_kkc_segments(k);
            if (segs < 1 || segs > E200_KKC_SEGMENTS_MAX) bad++;
            for (int i = 0; i < segs; i++) {
                size_t n;
                const char *r = e200_kkc_reading(k, i, &n);
                if (n == 0 || memcmp(r, reading + at, n) != 0) bad++;
                if (e200_kkc_text(k, i)[0] == '\0') bad++;
                at += n;
            }
            if (at != len) bad++;
        }
        if (round % 3 == 0) e200_kkc_commit(k);
    }
    CHECK_EQ(bad, 0);
    e200_kkc_free(k);
    e200_dict_close(d);
}

/* ---- A sentence from a language model ---------------------------------- */

static bool parses(const char *reply, const char *kana, e200_kkc_sentence *out)
{
    return e200_llmconv_parse(reply, strlen(reply), kana, strlen(kana), out);
}

static void test_llmconv_parse(void)
{
    static e200_kkc_sentence s;
    CHECK(parses("私の|わたしの\n名前|なまえ\n", "わたしのなまえ", &s));
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.reading_len[0], 12);
    CHECK_EQ(s.reading_len[1], 9);
    CHECK_EQ(s.text_len[0], 6);
    CHECK(strcmp(s.text, "私の名前") == 0 && s.len == 12);

    /* Katakana and full-width forms in a reading still match the kana;
     * the text keeps them as written. */
    CHECK(parses("コーヒーを|コーヒーを\n２杯|２はい\n飲んだ！|のんだ!", "こーひーを2はいのんだ！", &s));
    CHECK_EQ(s.n, 3);
    CHECK(strcmp(s.text, "コーヒーを２杯飲んだ！") == 0);
    CHECK_EQ(s.reading_len[1], 7); /* "2" and two kana */

    /* Spaces, CR LF, blank lines, a code fence and a full-width bar are
     * taken in stride. */
    CHECK(parses("```\n 私の | わたしの \r\n\n名前｜なまえ\n```", "わたしのなまえ", &s));
    CHECK_EQ(s.n, 2);
    CHECK(strcmp(s.text, "私の名前") == 0);

    /* The readings must give the kana exactly. */
    CHECK(!parses("私の名前", "わたしのなまえ", &s));              /* no reading */
    CHECK(!parses("私の|わたしの\n名前|なま", "わたしのなまえ", &s)); /* a kana dropped */
    CHECK(!parses("私の|わたしの\n名前|なまええ", "わたしのなまえ", &s));
    CHECK(!parses("私が|わたしが\n名前|なまえ", "わたしのなまえ", &s)); /* a kana changed */
    CHECK(!parses("|わたしの\n名前|なまえ", "わたしのなまえ", &s)); /* no text */
    CHECK(!parses("私の|\n名前|わたしのなまえ", "わたしのなまえ", &s)); /* no reading */
    CHECK(!parses("", "わたしのなまえ", &s));
    CHECK(!parses("私の|わたしの", "わたしのなまえ", &s));

    /* Phrases past the most a conversion holds join the last one. */
    char reply[1024] = "", kana[256] = "";
    for (int i = 0; i < 30; i++) {
        strcat(reply, "亜|あ\n");
        strcat(kana, "あ");
    }
    CHECK(parses(reply, kana, &s));
    CHECK_EQ(s.n, E200_KKC_SEGMENTS_MAX);
    CHECK_EQ(s.reading_len[E200_KKC_SEGMENTS_MAX - 1], 7 * 3);
    CHECK_EQ(s.text_len[E200_KKC_SEGMENTS_MAX - 1], 7 * 3);
}

static void test_use_sentence(void)
{
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    static e200_kkc_sentence s;

    /* Nothing to replace without a conversion. */
    CHECK(parses("汽車が|きしゃが\n帰社で|きしゃで", "きしゃがきしゃで", &s));
    CHECK(!e200_kkc_use_sentence(k, &s));

    expect_convert(k, "きしゃがきしゃで", "記者が|記者で|");
    CHECK(e200_kkc_use_sentence(k, &s));
    CHECK(strcmp(phrases(k), "汽車が|帰社で|") == 0);
    size_t len;
    const char *r = e200_kkc_reading(k, 1, &len);
    CHECK(len == 12 && memcmp(r, "きしゃで", 12) == 0);
    /* Each phrase keeps its candidates, the sentence's text first. */
    CHECK(strncmp(candidates(k, 0, 2), "汽車が 記者が ", 20) == 0);
    CHECK(find_candidate(k, 1, "記者で") > 0);
    /* And can be resized: the phrases after it are converted again. */
    CHECK(e200_kkc_resize(k, 0, -1));
    r = e200_kkc_reading(k, 0, &len);
    CHECK(len == 9 && memcmp(r, "きしゃ", 9) == 0);
    e200_kkc_cancel(k);

    /* The readings must cover this conversion. */
    expect_convert(k, "わたしのなまえ", "私の|名前|");
    CHECK(!e200_kkc_use_sentence(k, &s));
    CHECK(strcmp(phrases(k), "私の|名前|") == 0);

    /* A sentence that says what the converter said teaches nothing. */
    CHECK(parses("私の|わたしの\n名前|なまえ", "わたしのなまえ", &s));
    CHECK(e200_kkc_use_sentence(k, &s));
    e200_kkc_commit(k);
    CHECK_EQ(e200_kkc_learned(k), 0);

    /* A phrase that differs is remembered, and the words found in it, so
     * the converter writes it that way next time. */
    expect_convert(k, "きしゃがきしゃで", "記者が|記者で|");
    CHECK(parses("汽車が|きしゃが\n記者で|きしゃで", "きしゃがきしゃで", &s));
    CHECK(e200_kkc_use_sentence(k, &s));
    e200_kkc_commit(k);
    CHECK_EQ(e200_kkc_learned(k), 2); /* 汽車が, and 汽車 */
    expect_convert(k, "きしゃが", "汽車が|");
    expect_convert(k, "きしゃは", "汽車は|");

    /* Text the dictionary cannot spell is still used, as one piece. */
    CHECK(parses("ワタシの|わたしの\n名前|なまえ", "わたしのなまえ", &s));
    expect_convert(k, "わたしのなまえ", "私の|名前|");
    CHECK(e200_kkc_use_sentence(k, &s));
    CHECK(strcmp(phrases(k), "ワタシの|名前|") == 0);
    CHECK(strncmp(candidates(k, 0, 1), "ワタシの ", 13) == 0);
    e200_kkc_cancel(k);

    e200_kkc_free(k);
    e200_dict_close(d);
}

/* ---- Input method keys -------------------------------------------------- */

static bool ime_press(e200_ime *ime, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    return e200_ime_key(ime, &ev);
}

static void ime_type(e200_ime *ime, const char *text)
{
    for (const char *c = text; *c; c++) ime_press(ime, E200_KEY_CHAR, (uint32_t)*c, 0);
}

static const char *ime_shown(const e200_ime *ime)
{
    static char buf[E200_IME_TEXT_MAX + 8];
    size_t from, to;
    size_t n = e200_ime_preedit(ime, buf, E200_IME_TEXT_MAX, &from, &to);
    buf[n] = '\0';
    /* Mark the phrase in focus with brackets. */
    if (to > from) {
        memmove(buf + to + 1, buf + to, n - to + 1);
        buf[to] = ']';
        memmove(buf + from + 1, buf + from, n + 1 - from + 1);
        buf[from] = '[';
    }
    return buf;
}

/* The text the last key handed back; it is taken, as the app would. */
static const char *ime_out(e200_ime *ime)
{
    static char buf[E200_IME_TEXT_MAX + 1];
    memcpy(buf, ime->out, ime->out_len);
    buf[ime->out_len] = '\0';
    ime->out_len = 0;
    return buf;
}

static void test_ime_keys(void)
{
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    e200_ime ime;

    /* Not set up: every key passes through, the switch included. */
    e200_ime_init(&ime, NULL);
    CHECK(!ime_press(&ime, E200_KEY_KANA, 0, 0));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 'a', 0));

    e200_ime_init(&ime, k);
    CHECK(!ime.on);
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 'a', 0)); /* off: keys pass through */
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', E200_MOD_CTRL));
    CHECK(ime.on && !e200_ime_active(&ime));
    CHECK(ime_press(&ime, E200_KEY_KANA, 0, 0));
    CHECK(!ime.on);
    CHECK(!ime_press(&ime, E200_KEY_F9, 0, 0)); /* Cancel in dialogs, not a switch */
    CHECK(!ime.on);
    CHECK(ime_press(&ime, E200_KEY_KANA, 0, 0));
    CHECK(ime.on);
    CHECK(ime_press(&ime, E200_KEY_CHAR, '\\', E200_MOD_CTRL));
    CHECK(!ime.on);
    CHECK(!ime_press(&ime, E200_KEY_CHAR, '\\', 0));
    ime_press(&ime, E200_KEY_KANA, 0, 0);

    /* Idle: only what can begin kana is taken. */
    CHECK(!ime_press(&ime, E200_KEY_CHAR, ' ', 0));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, '1', 0));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 'A', 0));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, '#', 0));
    CHECK(!ime_press(&ime, E200_KEY_ENTER, 0, 0));
    CHECK(!ime_press(&ime, E200_KEY_LEFT, 0, 0));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 's', E200_MOD_CTRL));
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 0x3042, 0));
    CHECK(!e200_ime_active(&ime) && ime.out_len == 0);

    /* Composing. */
    CHECK(ime_press(&ime, E200_KEY_CHAR, 'k', 0));
    CHECK(e200_ime_active(&ime));
    CHECK(strcmp(ime_shown(&ime), "k") == 0);
    ime_type(&ime, "ishan");
    CHECK(strcmp(ime_shown(&ime), "きしゃn") == 0);
    CHECK(ime_press(&ime, E200_KEY_BACKSPACE, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "きしゃ") == 0);
    CHECK(ime_press(&ime, E200_KEY_BACKSPACE, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "きし") == 0);
    CHECK(ime_press(&ime, E200_KEY_LEFT, 0, 0)); /* swallowed */
    CHECK(ime_press(&ime, E200_KEY_F4, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "きし") == 0 && ime.out_len == 0);
    ime_type(&ime, "n");
    CHECK(ime_press(&ime, E200_KEY_ENTER, 0, 0)); /* the kana as it is */
    CHECK(strcmp(ime_out(&ime), "きしん") == 0);
    CHECK(!e200_ime_active(&ime));

    ime_type(&ime, "ka");
    CHECK(ime_press(&ime, E200_KEY_BACKSPACE, 0, 0));
    CHECK(!e200_ime_active(&ime)); /* nothing left */
    CHECK(!ime_press(&ime, E200_KEY_BACKSPACE, 0, 0));
    ime_type(&ime, "ka");
    CHECK(ime_press(&ime, E200_KEY_ESC, 0, 0));
    CHECK(!e200_ime_active(&ime) && ime.out_len == 0);

    /* Digits and capitals join text that is already being composed. */
    ime_type(&ime, "kiA1");
    CHECK(strcmp(ime_shown(&ime), "きA1") == 0);
    ime_press(&ime, E200_KEY_ESC, 0, 0);

    /* F7 gives katakana at once and remembers it; F6 gives hiragana. */
    ime_type(&ime, "hashi");
    CHECK(ime_press(&ime, E200_KEY_F7, 0, 0));
    CHECK(strcmp(ime_out(&ime), "ハシ") == 0);
    ime_type(&ime, "hashi");
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', 0));
    CHECK(strcmp(ime_shown(&ime), "[ハシ]") == 0);
    CHECK(ime_press(&ime, E200_KEY_F6, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "[はし]") == 0);
    CHECK(ime_press(&ime, E200_KEY_F7, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "[ハシ]") == 0);
    ime_press(&ime, E200_KEY_ESC, 0, 0);
    ime_press(&ime, E200_KEY_ESC, 0, 0);
    ime_type(&ime, "kaki");
    CHECK(ime_press(&ime, E200_KEY_F6, 0, 0));
    CHECK(strcmp(ime_out(&ime), "かき") == 0);

    /* A chord settles the text and is then the app's key. */
    ime_type(&ime, "kaki");
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 's', E200_MOD_CTRL));
    CHECK(strcmp(ime_out(&ime), "かき") == 0);
    CHECK(!e200_ime_active(&ime));
    ime_type(&ime, "kaki");
    CHECK(!ime_press(&ime, E200_KEY_QUIT, 0, 0));
    CHECK(strcmp(ime_out(&ime), "かき") == 0);

    /* Converting: Space converts, then steps through the candidates. */
    ime_type(&ime, "kishagategamiwokakimasu.");
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', 0));
    CHECK(ime.state == E200_IME_CONVERTING);
    CHECK(strcmp(ime_shown(&ime), "[記者が]手紙を書きます。") == 0);
    CHECK_EQ(e200_ime_candidates(&ime, NULL), 0); /* no list yet */
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', 0));
    int sel = -1;
    CHECK_EQ(e200_ime_candidates(&ime, &sel), 6);
    CHECK_EQ(sel, 1);
    CHECK(strcmp(e200_ime_candidate(&ime, 1), "汽車が") == 0);
    CHECK(strcmp(ime_shown(&ime), "[汽車が]手紙を書きます。") == 0);
    CHECK(ime_press(&ime, E200_KEY_DOWN, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "[帰社が]手紙を書きます。") == 0);
    CHECK(ime_press(&ime, E200_KEY_UP, 0, 0));
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', E200_MOD_SHIFT));
    CHECK(strcmp(ime_shown(&ime), "[記者が]手紙を書きます。") == 0);
    CHECK(ime_press(&ime, E200_KEY_UP, 0, 0)); /* wraps to the last one */
    CHECK(strcmp(ime_shown(&ime), "[キシャガ]手紙を書きます。") == 0);
    e200_ime_pick(&ime, 1);
    CHECK(strcmp(ime_shown(&ime), "[汽車が]手紙を書きます。") == 0);
    e200_ime_pick(&ime, 77); /* ignored */

    /* Left and Right move between phrases; the list closes. */
    CHECK(ime_press(&ime, E200_KEY_RIGHT, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "汽車が[手紙を]書きます。") == 0);
    CHECK_EQ(e200_ime_candidates(&ime, NULL), 0);
    CHECK(ime_press(&ime, E200_KEY_RIGHT, 0, 0));
    CHECK(ime_press(&ime, E200_KEY_RIGHT, 0, 0)); /* stays on the last */
    CHECK(strcmp(ime_shown(&ime), "汽車が手紙を[書きます。]") == 0);
    CHECK(ime_press(&ime, E200_KEY_LEFT, 0, 0));
    /* Shift+Left and Shift+Right change the phrase's length. */
    CHECK(ime_press(&ime, E200_KEY_LEFT, 0, E200_MOD_SHIFT));
    CHECK(strcmp(ime_shown(&ime), "汽車が[手紙]を書きます。") == 0);
    CHECK(ime_press(&ime, E200_KEY_RIGHT, 0, E200_MOD_SHIFT));
    CHECK(strcmp(ime_shown(&ime), "汽車が[手紙を]書きます。") == 0);
    CHECK(ime_press(&ime, E200_KEY_F4, 0, 0)); /* swallowed */
    CHECK(ime.out_len == 0);

    /* Esc goes back to the kana; Enter after converting again accepts. */
    CHECK(ime_press(&ime, E200_KEY_ESC, 0, 0));
    CHECK(ime.state == E200_IME_COMPOSING);
    CHECK(strcmp(ime_shown(&ime), "きしゃがてがみをかきます。") == 0);
    ime_press(&ime, E200_KEY_BACKSPACE, 0, 0);
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(ime_press(&ime, E200_KEY_ENTER, 0, 0));
    CHECK(strcmp(ime_out(&ime), "汽車が手紙を書きます") == 0);
    CHECK(!e200_ime_active(&ime));

    /* The choice was learned. Typing on accepts what shows and starts the
     * next text; a key that cannot start kana passes through after it. */
    ime_type(&ime, "kishaga ");
    CHECK(strcmp(ime_shown(&ime), "[汽車が]") == 0);
    CHECK(ime_press(&ime, E200_KEY_CHAR, 'k', 0));
    CHECK(strcmp(ime_out(&ime), "汽車が") == 0);
    CHECK(strcmp(ime_shown(&ime), "k") == 0);
    ime_type(&ime, "aki ");
    CHECK(!ime_press(&ime, E200_KEY_CHAR, '1', 0));
    CHECK(strcmp(ime_out(&ime), "柿") == 0);
    CHECK(!e200_ime_active(&ime));
    ime_type(&ime, "kaki ");
    CHECK(!ime_press(&ime, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK(strcmp(ime_out(&ime), "柿") == 0);

    /* Space with only "n" typed converts ん; turning the mode off accepts
     * what is being composed. */
    ime_type(&ime, "hon ");
    CHECK(strcmp(ime_shown(&ime), "[本]") == 0);
    CHECK(ime_press(&ime, E200_KEY_KANA, 0, 0));
    CHECK(strcmp(ime_out(&ime), "本") == 0);
    CHECK(!ime.on);
    ime_press(&ime, E200_KEY_KANA, 0, 0);

    /* More kana than one conversion holds is not taken. */
    for (int i = 0; i < 200; i++) ime_type(&ime, "a");
    CHECK(ime.kana_len <= E200_KKC_READING_MAX);
    size_t before = ime.kana_len;
    ime_type(&ime, "kya");
    CHECK_EQ(ime.kana_len, before);
    CHECK(ime_press(&ime, E200_KEY_CHAR, ' ', 0));
    CHECK(ime.state == E200_IME_CONVERTING);
    CHECK(ime_press(&ime, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(ime.out_len, before);
    e200_ime_reset(&ime);

    e200_kkc_free(k);
    e200_dict_close(d);
}

/* An offered sentence: shown on Tab while its kana is being converted. */
static void test_ime_offer(void)
{
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    e200_ime ime;
    e200_ime_init(&ime, k);
    ime_press(&ime, E200_KEY_KANA, 0, 0);
    static e200_kkc_sentence s;
    CHECK(parses("汽車が|きしゃが\n帰社で|きしゃで", "きしゃがきしゃで", &s));

    ime_type(&ime, "kishagakishade");
    e200_ime_offer(&ime, ime.kana, ime.kana_len, &s);
    CHECK(e200_ime_offered(&ime));
    CHECK(e200_ime_offer_text(&ime) == NULL); /* not while composing */
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(strcmp(ime_shown(&ime), "[記者が]記者で") == 0);
    CHECK(e200_ime_offer_text(&ime) != NULL && strcmp(e200_ime_offer_text(&ime), "汽車が帰社で") == 0);
    ime_press(&ime, E200_KEY_RIGHT, 0, 0);
    CHECK(ime_press(&ime, E200_KEY_TAB, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "[汽車が]帰社で") == 0);
    CHECK_EQ(ime.focus, 0);
    CHECK(e200_ime_offer_text(&ime) == NULL); /* it is what shows now */
    /* Changing a phrase brings the offer back. */
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(e200_ime_offer_text(&ime) != NULL);
    ime_press(&ime, E200_KEY_TAB, 0, 0);
    CHECK(strcmp(ime_shown(&ime), "[汽車が]帰社で") == 0);
    ime_press(&ime, E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(ime_out(&ime), "汽車が帰社で") == 0);
    CHECK(!e200_ime_offered(&ime)); /* gone with the conversion */

    /* The sentence taken was remembered. An offer for other kana does
     * nothing, and Tab is swallowed. */
    ime_type(&ime, "kishagakishade");
    e200_ime_offer(&ime, "きしゃが", strlen("きしゃが"), &s);
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(strcmp(ime_shown(&ime), "[汽車が]帰社で") == 0);
    CHECK(!e200_ime_offered(&ime) && e200_ime_offer_text(&ime) == NULL);
    CHECK(ime_press(&ime, E200_KEY_TAB, 0, 0));
    CHECK(strcmp(ime_shown(&ime), "[汽車が]帰社で") == 0);
    /* Back to the kana and converted again: the offer still applies. */
    CHECK(parses("貴社が|きしゃが\n記者で|きしゃで", "きしゃがきしゃで", &s));
    e200_ime_offer(&ime, ime.kana, ime.kana_len, &s);
    ime_press(&ime, E200_KEY_ESC, 0, 0);
    CHECK(e200_ime_offered(&ime));
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(e200_ime_offer_text(&ime) != NULL && strcmp(e200_ime_offer_text(&ime), "貴社が記者で") == 0);
    /* Not once the kana changes. */
    ime_press(&ime, E200_KEY_ESC, 0, 0);
    ime_type(&ime, "a");
    ime_press(&ime, E200_KEY_CHAR, ' ', 0);
    CHECK(!e200_ime_offered(&ime));
    e200_ime_offer(&ime, NULL, 0, NULL);
    e200_ime_reset(&ime);

    e200_kkc_free(k);
    e200_dict_close(d);
}

/* ---- The editor app with Japanese input --------------------------------- */

#define TV "ti_vault"

static e200_app app;

static void press(e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    e200_app_handle_key(&app, &ev);
}

/* The file browser, from the menus: File, Files. */
static void open_files(void)
{
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 'f', 0);
    press(E200_KEY_CHAR, 'f', 0);
}

static void type(const char *text)
{
    for (const char *c = text; *c; c++) press(E200_KEY_CHAR, (uint32_t)*c, 0);
}

static const char *doc(void)
{
    static char buf[1024];
    size_t n = e200_buf_len(&app.ed.buf);
    if (n >= sizeof buf) n = sizeof buf - 1;
    e200_buf_copy(&app.ed.buf, 0, n, buf);
    buf[n] = '\0';
    return buf;
}

static void render(void)
{
    static uint8_t storage[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    if (e200_fb_init(&fb, storage, sizeof storage, 640, 200) == 0) e200_app_render(&app, &fb);
}

static void test_app(void)
{
    remove(TV "/Home.md");
    remove(TV "/手紙.md");
    rmdir(TV);
    mkdir(TV, 0777);
    remove(LEARN_FILE);
    e200_display_profile profile;
    CHECK(e200_profile_parse("640x200", &profile));
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(d != NULL && k != NULL);
    if (!d || !k) return;
    e200_kkc_set_learn_file(k, LEARN_FILE);

    CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));

    /* Without a converter the switch says so and typing is unchanged. */
    press(E200_KEY_KANA, 0, 0);
    CHECK(strcmp(app.msg, "No kana input") == 0);
    type("ka");
    CHECK(strcmp(doc(), "ka") == 0);

    e200_app_set_japanese(&app, k);
    type(" ");
    press(E200_KEY_CHAR, ' ', E200_MOD_CTRL);
    CHECK(app.ime.on);
    CHECK(app.msg[0] == '\0');

    /* What is being composed is not in the note, even right after a draw
     * that shows it there. */
    type("tegamiwo");
    render();
    CHECK(strcmp(doc(), "ka ") == 0);
    CHECK(!app.ed.modified || app.ed.edits == 3);
    unsigned long edits = app.ed.edits;
    size_t cursor = app.ed.cursor;
    type(" ");
    render();
    type(" ");
    render(); /* with the candidate list */
    CHECK(strcmp(doc(), "ka ") == 0);
    CHECK_EQ(app.ed.edits, edits);
    CHECK_EQ(app.ed.cursor, cursor);
    CHECK_EQ(app.ed.pre_to, 0);

    /* Enter puts it in, as one undo step. */
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(doc(), "ka てがみを") == 0);
    type("kakimasu.");
    press(E200_KEY_CHAR, ' ', 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(doc(), "ka てがみを書きます。") == 0);
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    CHECK(strcmp(doc(), "ka てがみを") == 0);
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    CHECK(strcmp(doc(), "ka ") == 0);
    press(E200_KEY_CHAR, 'y', E200_MOD_CTRL);
    CHECK(strcmp(doc(), "ka てがみを") == 0);

    /* Space, digits, capitals and Enter act as usual when nothing is being
     * composed. */
    type(" 12 AB");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(doc(), "ka てがみを 12 AB\n") == 0);

    /* A digit picks from the candidate row; PgDn and PgUp change the row. */
    type("kisha  ");
    CHECK(e200_ime_candidates(&app.ime, NULL) > 0);
    type("3");
    CHECK(strcmp(ime_shown(&app.ime), "[帰社]") == 0);
    type("9"); /* no such candidate on the row: nothing happens */
    CHECK(strcmp(ime_shown(&app.ime), "[帰社]") == 0);
    press(E200_KEY_PAGE_DOWN, 0, 0); /* one row holds them all: back to the first */
    CHECK(strcmp(ime_shown(&app.ime), "[記者]") == 0);
    press(E200_KEY_PAGE_UP, 0, 0);
    CHECK(strcmp(ime_shown(&app.ime), "[キシャ]") == 0);
    type("2");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(doc(), "ka てがみを 12 AB\n汽車") == 0);

    /* A chord settles the text first: here it is saved with the note, and
     * so is what was learned. */
    type("ga");
    press(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK(strcmp(doc(), "ka てがみを 12 AB\n汽車が") == 0);
    CHECK(strcmp(app.msg, "Saved") == 0);
    CHECK(!app.ed.modified);
    FILE *f = fopen(LEARN_FILE, "rb");
    CHECK(f != NULL);
    if (f) {
        char text[1024];
        size_t n = fread(text, 1, sizeof text - 1, f);
        text[n] = '\0';
        fclose(f);
        CHECK(strncmp(text, "#e200-learn\t1\t", 14) == 0);
        CHECK(strstr(text, "\nきしゃ\t汽車\t1\t1\t3600\n") != NULL);
    }

    /* Keys the input method swallows do not reach the editor. */
    type("ha");
    open_files();
    press(E200_KEY_LEFT, 0, 0);
    CHECK(app.mode == E200_APP_EDIT);
    press(E200_KEY_ESC, 0, 0);
    CHECK(strcmp(doc(), "ka てがみを 12 AB\n汽車が") == 0);
    CHECK(!e200_ime_active(&app.ime));

    /* The mode stays on in the name fields: a note named in Japanese. */
    open_files();
    CHECK(app.mode == E200_APP_BROWSER);
    type("n"); /* the browser's own key, not kana */
    CHECK(app.mode == E200_APP_NEW_NAME);
    type("tegami");
    render();
    CHECK(strcmp(app.input, "") == 0);
    press(E200_KEY_CHAR, ' ', 0);
    press(E200_KEY_CHAR, ' ', 0);
    render();
    press(E200_KEY_UP, 0, 0); /* a candidate key here, not a list key */
    CHECK(strcmp(ime_shown(&app.ime), "[手紙]") == 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(app.input, "手紙") == 0);
    CHECK(app.mode == E200_APP_NEW_NAME);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(app.mode == E200_APP_EDIT);
    CHECK(strcmp(app.name, "手紙.md") == 0);

    /* And in the quick switcher, where the list follows what is settled. */
    press(E200_KEY_F9, 0, 0);
    CHECK(app.mode == E200_APP_SWITCHER);
    CHECK_EQ(app.match_count, 2);
    type("tegami");
    CHECK_EQ(app.match_count, 2);
    type(" ");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(app.input, "手紙") == 0);
    CHECK_EQ(app.match_count, 1);
    press(E200_KEY_ESC, 0, 0);
    CHECK(app.mode == E200_APP_EDIT);

    /* A question is answered in plain letters whatever the mode. */
    type("ha");
    press(E200_KEY_ENTER, 0, 0);
    press(E200_KEY_QUIT, 0, 0);
    CHECK(app.mode == E200_APP_CONFIRM_QUIT);
    press(E200_KEY_CHAR, 'n', 0);
    CHECK(!e200_ime_active(&app.ime));

    /* Closing the window while composing keeps the text. */
    e200_app_close(&app);
    CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));
    e200_app_set_japanese(&app, k);
    press(E200_KEY_KANA, 0, 0);
    type("hon");
    press(E200_KEY_QUIT, 0, 0);
    CHECK(app.mode == E200_APP_CONFIRM_QUIT);
    CHECK(strstr(doc(), "ほん") != NULL);
    e200_app_close(&app);

    /* Without a dictionary the mode still gives kana, and says so once. */
    e200_kkc *plain = e200_kkc_new(NULL);
    CHECK(plain != NULL);
    if (plain) {
        CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));
        e200_app_set_japanese(&app, plain);
        press(E200_KEY_CHAR, 'a', E200_MOD_CTRL);
        press(E200_KEY_DELETE, 0, 0);
        press(E200_KEY_KANA, 0, 0);
        CHECK(strcmp(app.msg, "Kana only") == 0);
        type("kana ");
        press(E200_KEY_ENTER, 0, 0);
        CHECK(strcmp(doc(), "かな") == 0);
        CHECK(app.msg[0] == '\0');
        e200_app_close(&app);

        /* The input mode is kept in the session: switching it alone
         * writes the file after the pause, and the next start has it. */
        remove(SESSION_FILE);
        CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));
        e200_app_set_japanese(&app, plain);
        e200_app_set_session(&app, SESSION_FILE);
        CHECK(!e200_app_resume(&app, false));
        CHECK(!app.ime.on);
        press(E200_KEY_KANA, 0, 0);
        CHECK(app.ime.on);
        e200_app_tick(&app, 1000, false);
        e200_app_tick(&app, 1000 + E200_APP_SESSION_PAUSE_MS, false);
        e200_app_close(&app);
        CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));
        e200_app_set_japanese(&app, plain);
        e200_app_set_session(&app, SESSION_FILE);
        CHECK(e200_app_resume(&app, false));
        CHECK(app.ime.on);
        /* Off again, kept by a checkpoint (deep standby, the power key). */
        press(E200_KEY_KANA, 0, 0);
        CHECK(e200_app_checkpoint(&app));
        e200_app_close(&app);
        CHECK(e200_app_open(&app, &profile, TV, TV "/Home.md"));
        e200_app_set_japanese(&app, plain);
        e200_app_set_session(&app, SESSION_FILE);
        e200_app_resume(&app, false);
        CHECK(!app.ime.on);
        e200_app_close(&app);
        remove(SESSION_FILE);
        e200_kkc_free(plain);
    }

    e200_kkc_free(k);
    e200_dict_close(d);
    remove(LEARN_FILE);
    remove(TV "/Home.md");
    remove(TV "/手紙.md");
    rmdir(TV);
}

int main(void)
{
    test_romaji();
    test_dict();
    test_dict_reopen();
    test_convert();
    test_learning();
    test_no_dict();
    test_late_dict();
    test_random();
    test_llmconv_parse();
    test_use_sentence();
    test_ime_keys();
    test_ime_offer();
    test_app();
    return check_report("test_ime");
}
