#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "e200/app.h"
#include "e200/buf.h"
#include "e200/editor.h"
#include "e200/fb.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/safefile.h"
#include "e200/vault.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* Small deterministic generator, so failures are reproducible. */
static unsigned long rng_state = 12345;
static unsigned rnd(unsigned n)
{
    rng_state = rng_state * 6364136223846793005UL + 1442695040888963407UL;
    return (unsigned)((rng_state >> 33) % n);
}

#define KANJI_NI "\xE6\x97\xA5" /* U+65E5 */
#define KANJI_HON "\xE6\x9C\xAC" /* U+672C */
#define KANJI_GO "\xE8\xAA\x9E" /* U+8A9E */

static char *buf_dup(const e200_buf *b, size_t *len)
{
    size_t n = e200_buf_len(b);
    char *s = malloc(n + 1);
    e200_buf_copy(b, 0, n, s);
    s[n] = '\0';
    if (len) *len = n;
    return s;
}

static bool buf_equals(const e200_buf *b, const char *expect, size_t n)
{
    size_t len;
    char *s = buf_dup(b, &len);
    bool same = len == n && memcmp(s, expect, n) == 0;
    free(s);
    return same;
}

/* ---- Buffer ------------------------------------------------------------- */

static void test_buf_basic(void)
{
    e200_buf b;
    e200_buf_init(&b);
    CHECK_EQ(e200_buf_len(&b), 0);
    CHECK_EQ(e200_buf_at(&b, 0), 0);
    CHECK(e200_buf_insert(&b, 0, "hello", 5));
    CHECK(e200_buf_insert(&b, 5, " world", 6));
    CHECK(e200_buf_insert(&b, 0, ">> ", 3));
    CHECK(buf_equals(&b, ">> hello world", 14));
    CHECK(!e200_buf_insert(&b, 99, "x", 1)); /* past the end */
    e200_buf_delete(&b, 0, 3);
    CHECK(buf_equals(&b, "hello world", 11));
    e200_buf_delete(&b, 5, 100); /* clamped */
    CHECK(buf_equals(&b, "hello", 5));
    e200_buf_delete(&b, 5, 1); /* nothing there */
    CHECK_EQ(e200_buf_len(&b), 5);
    CHECK_EQ(e200_buf_at(&b, 1), 'e');

    char out[8] = {0};
    CHECK_EQ(e200_buf_copy(&b, 3, 100, out), 2);
    CHECK(memcmp(out, "lo", 2) == 0);
    CHECK_EQ(e200_buf_copy(&b, 5, 1, out), 0);

    e200_buf_free(&b);
    CHECK_EQ(e200_buf_len(&b), 0);
}

/* Random inserts and deletes, compared with a plain array after every step. */
static void test_buf_model(void)
{
    enum { MAX = 20000 };
    static char model[MAX];
    size_t mlen = 0;
    e200_buf b;
    e200_buf_init(&b);
    int mismatches = 0;

    for (int step = 0; step < 4000; step++) {
        if (rnd(3) != 0 && mlen < MAX - 64) {
            char text[32];
            size_t n = 1 + rnd(30);
            for (size_t i = 0; i < n; i++) text[i] = (char)('a' + rnd(26));
            size_t pos = rnd((unsigned)mlen + 1);
            memmove(model + pos + n, model + pos, mlen - pos);
            memcpy(model + pos, text, n);
            mlen += n;
            if (!e200_buf_insert(&b, pos, text, n)) mismatches++;
        } else if (mlen > 0) {
            size_t pos = rnd((unsigned)mlen);
            size_t n = 1 + rnd(40);
            size_t real = n > mlen - pos ? mlen - pos : n;
            memmove(model + pos, model + pos + real, mlen - pos - real);
            mlen -= real;
            e200_buf_delete(&b, pos, n);
        }
        if (e200_buf_len(&b) != mlen) mismatches++;
        if (step % 50 == 0 && !buf_equals(&b, model, mlen)) mismatches++;
        if (mlen > 0) {
            size_t p = rnd((unsigned)mlen);
            if (e200_buf_at(&b, p) != model[p]) mismatches++;
        }
    }
    CHECK_EQ(mismatches, 0);
    CHECK(buf_equals(&b, model, mlen));

    /* Counting across the gap. */
    size_t expect = 0;
    for (size_t i = 0; i < mlen; i++) expect += model[i] == 'e';
    CHECK_EQ(e200_buf_count(&b, 0, mlen, 'e'), expect);
    CHECK_EQ(e200_buf_count(&b, 5, 5, 'e'), 0);
    e200_buf_free(&b);
}

/* Forward and backward stepping visit the same positions, including through
 * malformed bytes and a literal U+FFFD. */
static void test_buf_stepping(void)
{
    static const char text[] = "a" KANJI_NI "\x80" "\xC3\xA9" "\xE3\x81" "b"
                               "\xEF\xBF\xBD" "\xF0\x9F\x98\x80" "\xFF" "z";
    size_t len = sizeof text - 1;
    e200_buf b;
    e200_buf_init(&b);
    CHECK(e200_buf_insert(&b, 0, text, len));

    size_t fwd[64], nf = 0;
    for (size_t p = 0;; p = e200_buf_next(&b, p)) {
        fwd[nf++] = p;
        if (p == len) break;
    }
    /* a, kanji, bad, e-acute, bad, bad, b, U+FFFD, emoji, bad, z, end */
    CHECK_EQ(nf, 12);
    CHECK_EQ(e200_buf_next(&b, len), len);

    size_t p = len;
    for (size_t i = nf; i-- > 0;) {
        CHECK_EQ(p, fwd[i]);
        p = e200_buf_prev(&b, p);
    }
    CHECK_EQ(e200_buf_prev(&b, 0), 0);

    /* The same holds wherever the gap happens to be. */
    for (size_t g = 0; g <= len; g++) {
        e200_buf_insert(&b, g, "x", 1);
        e200_buf_delete(&b, g, 1);
        size_t q = len;
        int bad = 0;
        for (size_t i = nf; i-- > 0;) {
            if (q != fwd[i]) bad = 1;
            q = e200_buf_prev(&b, q);
        }
        CHECK_EQ(bad, 0);
    }

    size_t next;
    CHECK_EQ(e200_buf_decode(&b, 1, &next), 0x65E5);
    CHECK_EQ(next, 4);
    CHECK_EQ(e200_buf_decode(&b, len, &next), 0);
    CHECK_EQ(next, len);
    e200_buf_free(&b);
}

static void test_buf_lines(void)
{
    e200_buf b;
    e200_buf_init(&b);
    e200_buf_insert(&b, 0, "ab\ncd\n\nef", 9);
    CHECK_EQ(e200_buf_line_start(&b, 0), 0);
    CHECK_EQ(e200_buf_line_start(&b, 2), 0);
    CHECK_EQ(e200_buf_line_start(&b, 3), 3);
    CHECK_EQ(e200_buf_line_start(&b, 6), 6);
    CHECK_EQ(e200_buf_line_start(&b, 9), 7);
    CHECK_EQ(e200_buf_line_end(&b, 0), 2);
    CHECK_EQ(e200_buf_line_end(&b, 6), 6);
    CHECK_EQ(e200_buf_line_end(&b, 7), 9);
    CHECK_EQ(e200_buf_count(&b, 0, 9, '\n'), 3);
    e200_buf_free(&b);
}

static void write_file(const char *path, const char *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(data, 1, n, f);
        fclose(f);
    }
}

static size_t read_file(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return (size_t)-1;
    size_t n = fread(out, 1, cap, f);
    fclose(f);
    return n;
}

static void test_buf_files(void)
{
    const char *path = "test_editor_tmp.txt";
    char back[256];
    e200_buf b;
    e200_buf_init(&b);
    bool crlf = true;

    remove(path);
    CHECK_EQ(e200_buf_load(&b, path, &crlf), E200_BUF_NOT_FOUND);
    CHECK(!crlf);
    CHECK_EQ(e200_buf_len(&b), 0);

    /* LF text with invalid bytes and a lone CR survives unchanged. */
    static const char lf[] = "one\ntwo " KANJI_NI "\xFF\x80 x\rz\n";
    write_file(path, lf, sizeof lf - 1);
    CHECK_EQ(e200_buf_load(&b, path, &crlf), E200_BUF_OK);
    CHECK(!crlf);
    CHECK(buf_equals(&b, lf, sizeof lf - 1));
    CHECK_EQ(e200_buf_save(&b, path, crlf), E200_BUF_OK);
    CHECK_EQ(read_file(path, back, sizeof back), sizeof lf - 1);
    CHECK(memcmp(back, lf, sizeof lf - 1) == 0);

    /* CR LF is edited as LF and written back as CR LF. */
    static const char dos[] = "one\r\ntwo\r\n\r\nend";
    write_file(path, dos, sizeof dos - 1);
    CHECK_EQ(e200_buf_load(&b, path, &crlf), E200_BUF_OK);
    CHECK(crlf);
    CHECK(buf_equals(&b, "one\ntwo\n\nend", 12));
    CHECK_EQ(e200_buf_save(&b, path, crlf), E200_BUF_OK);
    CHECK_EQ(read_file(path, back, sizeof back), sizeof dos - 1);
    CHECK(memcmp(back, dos, sizeof dos - 1) == 0);

    /* An empty file and an empty buffer. */
    write_file(path, "", 0);
    CHECK_EQ(e200_buf_load(&b, path, &crlf), E200_BUF_OK);
    CHECK_EQ(e200_buf_len(&b), 0);
    CHECK_EQ(e200_buf_save(&b, path, false), E200_BUF_OK);
    CHECK_EQ(read_file(path, back, sizeof back), 0);

    /* A failed save reports an error and leaves the target alone. */
    e200_buf_insert(&b, 0, "data", 4);
    CHECK_EQ(e200_buf_save(&b, "no_such_dir_e200/x.txt", false), E200_BUF_IO_ERROR);
    CHECK_EQ(read_file("no_such_dir_e200/x.txt" E200_SAFE_NEW, back, sizeof back), (size_t)-1);

    /* No temporary file is left behind after a good save. */
    CHECK_EQ(e200_buf_save(&b, path, false), E200_BUF_OK);
    CHECK_EQ(read_file("test_editor_tmp.txt" E200_SAFE_NEW, back, sizeof back), (size_t)-1);

    remove(path);
    e200_buf_free(&b);
}

/* ---- Wrapping ----------------------------------------------------------- */

/* rename as FAT does it: never onto an existing file. */
static int fat_rename(const char *from, const char *to)
{
    struct stat st;
    if (stat(to, &st) == 0) {
        errno = EEXIST;
        return -1;
    }
    return rename(from, to);
}

/* A rename that fails after `renames_left` calls, to stop a save
 * part way as a power cut would. */
static int renames_left;
static int cut_rename(const char *from, const char *to)
{
    if (renames_left-- <= 0) {
        errno = EIO;
        return -1;
    }
    return fat_rename(from, to);
}

static bool file_is(const char *path, const char *expect)
{
    char back[256];
    size_t n = read_file(path, back, sizeof back);
    return n == strlen(expect) && memcmp(back, expect, n) == 0;
}

static bool missing(const char *path)
{
    struct stat st;
    return stat(path, &st) != 0;
}

static void test_safe_save(void)
{
    const char *path = "test_safe.txt";
    const char *nw = "test_safe.txt" E200_SAFE_NEW;
    const char *od = "test_safe.txt" E200_SAFE_OLD;
    remove(path);
    remove(nw);
    remove(od);

    /* Repeated overwrites where rename will not replace a file. */
    e200_safe_rename = fat_rename;
    e200_buf b;
    e200_buf_init(&b);
    char text[32];
    for (int i = 0; i < 20; i++) {
        snprintf(text, sizeof text, "version %d", i);
        e200_buf_free(&b);
        e200_buf_insert(&b, 0, text, strlen(text));
        CHECK_EQ(e200_buf_save(&b, path, false), E200_BUF_OK);
        CHECK(file_is(path, text));
        CHECK(missing(nw));
        CHECK(missing(od));
    }

    /* A save stopped at each rename leaves the previous or the new note
     * once recovered, and no leftovers. With FAT's rename the sequence is
     * new -> path (refused), path -> old, new -> path, remove old. */
    for (int cut = 0; cut < 4; cut++) {
        write_file(path, "before", 6);
        e200_buf_free(&b);
        e200_buf_insert(&b, 0, "after", 5);
        e200_safe_rename = cut_rename;
        renames_left = cut;
        CHECK_EQ(e200_buf_save(&b, path, false), cut >= 3 ? E200_BUF_OK : E200_BUF_IO_ERROR);
        e200_safe_rename = fat_rename;
        e200_safe_recover(path);
        CHECK(file_is(path, "before") || file_is(path, "after"));
        CHECK(missing(nw));
        CHECK(missing(od));
    }

    /* The states an interruption can leave, recovered when the note opens. */
    /* 1. The new file was written but not renamed: the old note stays. */
    write_file(path, "old", 3);
    write_file(nw, "half", 4);
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "old", 3));
    CHECK(missing(nw));
    /* 2. The note was moved aside and the new one is complete. */
    remove(path);
    write_file(od, "old", 3);
    write_file(nw, "new", 3);
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "new", 3));
    CHECK(missing(nw));
    CHECK(missing(od));
    /* 3. Only the moved-aside note: it comes back. */
    remove(path);
    write_file(od, "old", 3);
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "old", 3));
    CHECK(missing(od));
    /* 4. The note was moved into place, but the old one not yet removed. */
    write_file(od, "old", 3);
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "old", 3));
    CHECK(missing(od));
    /* 5. A first save interrupted: what reached storage is kept. */
    remove(path);
    write_file(nw, "fir", 3);
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "fir", 3));
    CHECK(missing(nw));

    /* 6. Recovery that cannot move the leftover into place (a storage
     * error) makes the load fail, not report a missing note. */
    remove(path);
    write_file(od, "old", 3);
    write_file(nw, "new", 3);
    e200_safe_rename = cut_rename;
    renames_left = 0;
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_IO_ERROR);
    e200_safe_rename = fat_rename;
    CHECK(!missing(nw));
    CHECK_EQ(e200_buf_load(&b, path, NULL), E200_BUF_OK);
    CHECK(buf_equals(&b, "new", 3));
    CHECK(missing(od));

    /* A folder listing hides leftovers and recovers their notes first. */
    mkdir("test_safe_dir", 0777);
    remove("test_safe_dir/a.md");
    write_file("test_safe_dir/a.md" E200_SAFE_OLD, "a", 1);
    write_file("test_safe_dir/b.md", "b", 1);
    write_file("test_safe_dir/b.md" E200_SAFE_NEW, "bb", 2);
    e200_dir_list list;
    CHECK(e200_dir_read("test_safe_dir", &list));
    CHECK_EQ(list.count, 2);
    if (list.count == 2) {
        CHECK(strcmp(list.items[0].name, "a.md") == 0);
        CHECK(strcmp(list.items[1].name, "b.md") == 0);
    }
    e200_dir_free(&list);
    CHECK(file_is("test_safe_dir/a.md", "a"));
    CHECK(file_is("test_safe_dir/b.md", "b"));
    CHECK(missing("test_safe_dir/b.md" E200_SAFE_NEW));
    remove("test_safe_dir/a.md");
    remove("test_safe_dir/b.md");
    rmdir("test_safe_dir");

    e200_safe_rename = rename;
    remove(path);
    e200_buf_free(&b);
}

static void set_text(e200_editor *e, const char *text)
{
    e200_editor_free(e);
    e200_editor_init(e);
    e200_buf_insert(&e->buf, 0, text, strlen(text));
}

static void expect_rows(const char *text, int cols, const size_t *ends, size_t n)
{
    e200_editor e;
    e200_editor_init(&e);
    set_text(&e, text);
    e200_edit_view v = {e200_font_by_px(16), cols, 10};
    e200_row r;
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        e200_editor_row_from(&e, &v, start, &r);
        CHECK_EQ(r.start, start);
        CHECK_EQ(r.end, ends[i]);
        if (i + 1 < n) {
            CHECK(r.next != E200_NO_ROW);
            start = r.next;
        } else {
            CHECK(r.next == E200_NO_ROW);
            CHECK(r.ends_line);
        }
    }
    e200_editor_free(&e);
}

static void test_wrap_cases(void)
{
    /* Words wrap at spaces; the space stays on the upper row. */
    expect_rows("hello world foo", 8, (size_t[]){6, 12, 15}, 3);
    /* A word longer than the row is cut wherever it runs out. */
    expect_rows("abcdefghijkl", 5, (size_t[]){5, 10, 12}, 3);
    /* Full-width characters are never split: two fit in five cells. */
    expect_rows(KANJI_NI KANJI_HON KANJI_GO KANJI_NI KANJI_HON, 5, (size_t[]){6, 12, 15}, 3);
    /* A line may break before a full-width character. */
    expect_rows("ab" KANJI_NI, 3, (size_t[]){2, 5}, 2);
    /* And between a full-width character and a following word. */
    expect_rows(KANJI_NI KANJI_HON "abcd", 6, (size_t[]){6, 10}, 2);
    /* A row that is exactly full puts the line end on a row of its own. */
    expect_rows("abcde", 5, (size_t[]){5, 5}, 2);
    expect_rows("abcd", 5, (size_t[]){4}, 1);
    /* Newlines end rows; an empty last line is a row too. */
    expect_rows("ab\ncd", 10, (size_t[]){2, 5}, 2);
    expect_rows("ab\n", 10, (size_t[]){2, 3}, 2);
    expect_rows("", 10, (size_t[]){0}, 1);
    /* A tab advances to the next multiple of four. "a<tab>bcd" is 7 cells. */
    expect_rows("a\tbcd", 7, (size_t[]){5, 5}, 2);
    expect_rows("a\tbcd", 8, (size_t[]){5}, 1);
}

/* The rows `text` wraps to, each ended by '|' but the last. */
static void expect_wrapped(const char *text, int cols, bool markdown, const char *expect)
{
    e200_editor e;
    e200_editor_init(&e);
    set_text(&e, text);
    e.markdown = markdown;
    e200_edit_view v = {e200_font_by_px(16), cols, 10};
    char got[512];
    size_t n = 0;
    e200_row r;
    e200_editor_row_from(&e, &v, 0, &r);
    for (;;) {
        n += e200_buf_copy(&e.buf, r.start, r.end - r.start, got + n);
        if (r.next == E200_NO_ROW || n > sizeof got / 2) break;
        got[n++] = '|';
        e200_editor_row_from(&e, &v, r.next, &r);
    }
    got[n] = '\0';
    if (strcmp(got, expect) != 0) printf("%d cells: got %s, expected %s\n", cols, got, expect);
    CHECK(strcmp(got, expect) == 0);
    e200_editor_free(&e);
}

/* Japanese line breaking (kinsoku). */
static void test_wrap_kinsoku(void)
{
    /* The paragraph the rule was asked for with, at the width it showed. */
    expect_wrapped("日記は、いつも三日で終わる。四日目になると、書くことがなくなる。"
                   "でも今日は、日記のほうが、私を待っていた。", 45, true,
                   "日記は、いつも三日で終わる。四日目になると、|"
                   "書くことがなくなる。でも今日は、日記のほう|"
                   "が、私を待っていた。");
    /* Closing signs, one by one: the character before goes down with it. */
    static const char *const closing[] = {
        "、", "。", "，", "．", "・", "？", "！", "：", "；", "」", "』", "）", "】", "〕", "］",
        "｝", "〉", "》", "ー", "々", "ゝ", "〜", "っ", "ゃ", "ぁ", "ッ", "ョ", "ィ", "ヶ",
    };
    for (size_t i = 0; i < sizeof closing / sizeof closing[0]; i++) {
        char text[64], expect[64];
        snprintf(text, sizeof text, "日本語%s日本", closing[i]);
        snprintf(expect, sizeof expect, "日本|語%s日|本", closing[i]);
        expect_wrapped(text, 6, false, expect);
        expect_wrapped(text, 7, false, expect); /* a cell to spare does not help */
        /* With room for it the row is filled. */
        snprintf(expect, sizeof expect, "日本語%s|日本", closing[i]);
        expect_wrapped(text, 8, false, expect);
    }
    static const char *const opening[] = {"「", "『", "（", "【", "〔", "［", "｛", "〈", "《"};
    for (size_t i = 0; i < sizeof opening / sizeof opening[0]; i++) {
        char text[64], expect[64];
        snprintf(text, sizeof text, "日本%s語日本", opening[i]);
        snprintf(expect, sizeof expect, "日本|%s語日|本", opening[i]);
        expect_wrapped(text, 6, false, expect);
        expect_wrapped(text, 7, false, expect);
    }
    /* Runs of them go down together. */
    expect_wrapped("日本語です。」と", 12, false, "日本語で|す。」と");
    expect_wrapped("日本「『語", 8, false, "日本|「『語");
    expect_wrapped("日本シャッター", 8, false, "日本|シャッ|ター");
    /* Plain kana and kanji still break anywhere. */
    expect_wrapped("つやあツヤア", 4, false, "つや|あツ|ヤア|");
    /* A word before the sign goes down whole; so does one in brackets. */
    expect_wrapped("日本 word、日", 9, false, "日本 |word、日");
    expect_wrapped("日本（word）", 10, false, "日本|（word）");
    /* English signs against full-width text follow the rules too. */
    expect_wrapped("日本語, 日", 6, false, "日本|語, 日|");
    expect_wrapped("日本(語)日", 5, false, "日本|(語)|日");
    /* English by itself wraps as it did: signs may follow a space. */
    expect_wrapped("see .profile", 6, false, "see |.profi|le");
    expect_wrapped("abcdef.gh", 6, false, "abcdef|.gh");
    expect_wrapped("ab (cd", 4, false, "ab |(cd");
    /* A word too long for the row is cut early rather than before a sign
     * or after an opening bracket. */
    expect_wrapped("abcdef、", 6, false, "abcde|f、");
    expect_wrapped("「abcdefg", 4, false, "「ab|cdef|g");
    /* Where the rules cannot be met, a plain break. */
    expect_wrapped("日、本", 2, false, "日|、|本|");
    expect_wrapped("日、本", 3, false, "日|、|本");
    expect_wrapped("「日」", 2, false, "「|日|」|");
    expect_wrapped("日。。。。。本", 6, false, "日。。|。。。|本");
    expect_wrapped("日、", 1, false, "日|、|");
    /* The end of a line on a full row still gets a row of its own, and a
     * line break before a sign is the writer's. */
    expect_wrapped("日本。", 6, false, "日本。|");
    expect_wrapped("日本\n。", 6, false, "日本|。");
    /* A hanging row keeps the rules in the cells it has. */
    expect_wrapped("- 日本語、日本語、日", 8, true, "- 日本|語、日|本語、|日");
}

/* The cursor over rows broken by the rules: the blank cells left at the
 * end of a row are not a place to be, and Up and Down keep the column. */
static void test_kinsoku_cursor(void)
{
    e200_editor e;
    e200_editor_init(&e);
    set_text(&e, "日本語、日本語"); /* 日本 | 語、日 | 本語 */
    e200_edit_view v = {e200_font_by_px(16), 6, 5};
    e200_row r;
    e200_editor_row_of(&e, &v, 6, &r); /* 語, which went down */
    CHECK_EQ(r.start, 6);
    CHECK_EQ(r.end, 15);
    e.cursor = 12; /* 日, at cell 4 */
    e200_editor_move(&e, &v, E200_MOVE_UP, false);
    CHECK_EQ(e.cursor, 3); /* the row above ends before cell 4 */
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 12);
    /* Selecting down takes the characters between, across the break. */
    e.cursor = 3;
    e.goal_col = -1;
    e200_editor_move(&e, &v, E200_MOVE_DOWN, true);
    size_t from, to;
    CHECK(e200_editor_selection(&e, &from, &to));
    CHECK_EQ(from, 3);
    CHECK_EQ(to, 9);
    /* Typing the sign at the end of a full row takes the character before
     * the cursor down with it, and the cursor along. */
    set_text(&e, "日本語");
    e.cursor = 9;
    CHECK(e200_editor_insert(&e, "。", 3));
    e200_editor_row_of(&e, &v, e.cursor, &r);
    CHECK_EQ(r.start, 6);
    CHECK_EQ(e.cursor, 12);
    e200_editor_free(&e);
}

static char *random_text(size_t *len)
{
    static const char *const pieces[] = {
        "a", "bc", " ", " ", "word", "\n", "\t", KANJI_NI, KANJI_HON, KANJI_GO,
        "\xEF\xBD\xB6" /* half-width katakana */, "\xFF" /* malformed */, "longerword",
        "、", "。", "」", "「", "（", "ー", "っ", ",", ")", "(",
    };
    size_t n = rnd(120);
    char *s = malloc(n * 12 + 1);
    size_t at = 0;
    for (size_t i = 0; i < n; i++) {
        const char *p = pieces[rnd(sizeof pieces / sizeof pieces[0])];
        size_t l = strlen(p);
        memcpy(s + at, p, l);
        at += l;
    }
    s[at] = '\0';
    *len = at;
    return s;
}

static int row_width(const e200_editor *e, const e200_edit_view *v, const e200_row *r)
{
    int col = 0;
    for (size_t p = r->start; p < r->end;) {
        size_t nx;
        uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
        int w = cp == '\t' ? E200_TAB_WIDTH - col % E200_TAB_WIDTH : e200_font_cells(v->font, cp);
        col += w > 0 ? w : 1;
        p = nx;
    }
    return col;
}

/* Whether the line-breaking rules let a row end before p, for the pieces
 * random_text is made of. */
static bool kinsoku_ok(const e200_editor *e, size_t p)
{
    size_t nx;
    uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
    uint32_t prev = e200_buf_decode(&e->buf, e200_buf_prev(&e->buf, p), &nx);
    bool closing = cp == 0x3001 || cp == 0x3002 || cp == 0x300D || cp == 0x30FC || cp == 0x3063;
    bool opening = prev == 0x300C || prev == 0xFF08;
    if (prev >= 0x3000 && prev < 0xFF61 && (cp == ',' || cp == ')')) closing = true;
    if (cp >= 0x3000 && cp < 0xFF61 && prev == '(') opening = true;
    return !closing && !opening;
}

/* Properties that must hold for any text and any width. */
static void test_wrap_properties(void)
{
    int bad_width = 0, bad_chain = 0, bad_empty = 0, bad_rowof = 0, bad_end = 0;
    int bad_kinsoku = 0, fallbacks = 0;
    for (int round = 0; round < 600; round++) {
        size_t len;
        char *text = random_text(&len);
        e200_editor e;
        e200_editor_init(&e);
        e200_buf_insert(&e.buf, 0, text, len);
        /* Narrow windows too, where the rules cannot always be met. */
        e200_edit_view v = {e200_font_by_px(16), 2 + (int)rnd(32), 5};

        e200_row r;
        size_t start = 0, guard = 0;
        for (;;) {
            e200_editor_row_from(&e, &v, start, &r);
            /* No wider than the window, but for one character that is. */
            if (row_width(&e, &v, &r) > v.cols && r.end != e200_buf_next(&e.buf, r.start))
                bad_width++;
            if (r.end < r.start) bad_chain++;
            /* Only a row holding nothing but a line end may be empty. */
            if (r.end == r.start && !r.ends_line) bad_empty++;
            /* Every position shown on this row maps back to it. */
            for (size_t p = r.start; p < r.end; p = e200_buf_next(&e.buf, p)) {
                e200_row q;
                e200_editor_row_of(&e, &v, p, &q);
                if (q.start != r.start) bad_rowof++;
            }
            if (r.ends_line) {
                e200_row q;
                e200_editor_row_of(&e, &v, r.end, &q);
                if (q.start != r.start) bad_rowof++;
            }
            /* A row breaks against the rules only when no shorter one would
             * have kept them. */
            if (!r.ends_line && r.end < len && e200_buf_at(&e.buf, r.end) != '\n' &&
                !kinsoku_ok(&e, r.end)) {
                fallbacks++;
                for (size_t p = e200_buf_next(&e.buf, r.start); p < r.end;
                     p = e200_buf_next(&e.buf, p))
                    if (kinsoku_ok(&e, p)) bad_kinsoku++;
            }
            if (r.next == E200_NO_ROW) break;
            /* Rows are contiguous: the next starts at this row's end, or just
             * past the newline that ended it. */
            if (r.next != (r.ends_line ? r.end + 1 : r.end)) bad_chain++;
            start = r.next;
            if (++guard > len + 10) {
                bad_chain++;
                break;
            }
        }
        if (r.end != len) bad_end++;
        e200_editor_free(&e);
        free(text);
    }
    CHECK_EQ(bad_width, 0);
    CHECK_EQ(bad_chain, 0);
    CHECK_EQ(bad_empty, 0);
    CHECK_EQ(bad_rowof, 0);
    CHECK_EQ(bad_end, 0);
    CHECK_EQ(bad_kinsoku, 0);
    CHECK(fallbacks > 0); /* the narrow windows were tried */
}

/* ---- Movement and editing ----------------------------------------------- */

static bool text_is(const e200_editor *e, const char *expect)
{
    return buf_equals(&e->buf, expect, strlen(expect));
}

static void test_movement(void)
{
    e200_editor e;
    e200_editor_init(&e);
    e200_edit_view v = {e200_font_by_px(16), 20, 5};

    set_text(&e, "abcdef\nab\nabcdef");
    e.cursor = 4;
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 9); /* short line: its end */
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 14); /* the remembered column comes back */
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 14); /* last row: stays */
    e200_editor_move(&e, &v, E200_MOVE_UP, false);
    e200_editor_move(&e, &v, E200_MOVE_UP, false);
    CHECK_EQ(e.cursor, 4);
    e200_editor_move(&e, &v, E200_MOVE_UP, false);
    CHECK_EQ(e.cursor, 4); /* first row: stays */

    /* A horizontal move forgets the remembered column. */
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    e200_editor_move(&e, &v, E200_MOVE_LEFT, false);
    CHECK_EQ(e.cursor, 8);
    e200_editor_move(&e, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 11);

    e200_editor_move(&e, &v, E200_MOVE_LINE_START, false);
    CHECK_EQ(e.cursor, 10);
    e200_editor_move(&e, &v, E200_MOVE_LINE_END, false);
    CHECK_EQ(e.cursor, 16);
    e200_editor_move(&e, &v, E200_MOVE_DOC_START, false);
    CHECK_EQ(e.cursor, 0);
    e200_editor_move(&e, &v, E200_MOVE_LEFT, false);
    CHECK_EQ(e.cursor, 0);
    e200_editor_move(&e, &v, E200_MOVE_DOC_END, false);
    CHECK_EQ(e.cursor, 16);
    e200_editor_move(&e, &v, E200_MOVE_RIGHT, false);
    CHECK_EQ(e.cursor, 16);

    /* Left and right step over a whole full-width character. */
    set_text(&e, "a" KANJI_NI "b");
    e200_editor_move(&e, &v, E200_MOVE_RIGHT, false);
    e200_editor_move(&e, &v, E200_MOVE_RIGHT, false);
    CHECK_EQ(e.cursor, 4);
    e200_editor_move(&e, &v, E200_MOVE_LEFT, false);
    CHECK_EQ(e.cursor, 1);

    /* Up and down through wrapped rows, landing on a full-width character
     * whose cells contain the remembered column. */
    e200_edit_view narrow = {e200_font_by_px(16), 6, 5};
    set_text(&e, "abcdef" KANJI_NI KANJI_HON KANJI_GO "xy");
    e.cursor = 3; /* column 3 of row "abcdef" */
    e200_editor_move(&e, &narrow, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 9); /* second kanji covers columns 2-3 */
    e200_editor_move(&e, &narrow, E200_MOVE_DOWN, false);
    CHECK_EQ(e.cursor, 17); /* "xy" is shorter: its end */
    e200_editor_move(&e, &narrow, E200_MOVE_UP, false);
    CHECK_EQ(e.cursor, 9);

    /* Page moves go rows - 1 rows and stop at the ends. */
    set_text(&e, "1\n2\n3\n4\n5\n6\n7\n8\n9");
    e200_editor_move(&e, &v, E200_MOVE_PAGE_DOWN, false);
    CHECK_EQ(e.cursor, 8); /* line 5 */
    e200_editor_move(&e, &v, E200_MOVE_PAGE_DOWN, false);
    e200_editor_move(&e, &v, E200_MOVE_PAGE_DOWN, false);
    CHECK_EQ(e.cursor, 16);
    e200_editor_move(&e, &v, E200_MOVE_PAGE_UP, false);
    CHECK_EQ(e.cursor, 8);

    size_t line;
    int col;
    set_text(&e, "ab\n" KANJI_NI "c");
    e.cursor = 7;
    e200_editor_position(&e, v.font, &line, &col);
    CHECK_EQ(line, 2);
    CHECK_EQ(col, 4); /* a full-width character and one more, then 1-based */

    e200_editor_free(&e);
}

static void test_editing_and_undo(void)
{
    e200_editor e;
    e200_editor_init(&e);
    e200_edit_view v = {e200_font_by_px(16), 20, 5};
    size_t from, to;

    CHECK(!e200_editor_undo(&e));
    CHECK(!e200_editor_redo(&e));
    CHECK(!e.modified);

    /* Typing merges into word-sized undo steps. */
    const char *typed = "hello world";
    for (size_t i = 0; typed[i]; i++) CHECK(e200_editor_insert(&e, &typed[i], 1));
    CHECK(text_is(&e, "hello world"));
    CHECK(e.modified);
    CHECK_EQ(e.undo.count, 2);
    CHECK(e200_editor_undo(&e));
    CHECK(text_is(&e, "hello"));
    CHECK_EQ(e.cursor, 5);
    CHECK(e200_editor_undo(&e));
    CHECK(text_is(&e, ""));
    CHECK(!e200_editor_undo(&e));
    CHECK(e200_editor_redo(&e));
    CHECK(e200_editor_redo(&e));
    CHECK(text_is(&e, "hello world"));
    CHECK_EQ(e.cursor, 11);
    CHECK(!e200_editor_redo(&e));

    /* A cursor move ends the run, so later typing is a separate step. */
    e200_editor_move(&e, &v, E200_MOVE_LEFT, false);
    e200_editor_move(&e, &v, E200_MOVE_RIGHT, false);
    CHECK(e200_editor_insert(&e, "!", 1));
    CHECK(e200_editor_undo(&e));
    CHECK(text_is(&e, "hello world"));

    /* A new edit discards the redo history. */
    CHECK(e200_editor_insert(&e, "?", 1));
    CHECK(!e200_editor_redo(&e));
    CHECK(text_is(&e, "hello world?"));

    /* Backspace and delete remove whole characters. */
    set_text(&e, "a" KANJI_NI "b");
    e.cursor = 4;
    CHECK(e200_editor_backspace(&e));
    CHECK(text_is(&e, "ab"));
    CHECK_EQ(e.cursor, 1);
    CHECK(e200_editor_undo(&e));
    CHECK(text_is(&e, "a" KANJI_NI "b"));
    CHECK_EQ(e.cursor, 4);
    e.cursor = 1;
    CHECK(e200_editor_delete(&e));
    CHECK(text_is(&e, "ab"));
    e.cursor = 2;
    CHECK(e200_editor_delete(&e)); /* at the end: nothing happens */
    e.cursor = 0;
    CHECK(e200_editor_backspace(&e)); /* at the start: nothing happens */
    CHECK(text_is(&e, "ab"));

    /* Selecting with extend, then typing, replaces the selection. One undo
     * restores it. */
    set_text(&e, "one two three");
    e.cursor = 4;
    CHECK(!e200_editor_selection(&e, &from, &to));
    for (int i = 0; i < 3; i++) e200_editor_move(&e, &v, E200_MOVE_RIGHT, true);
    CHECK(e200_editor_selection(&e, &from, &to));
    CHECK(from == 4 && to == 7);
    CHECK(e200_editor_insert(&e, "2", 1));
    CHECK(text_is(&e, "one 2 three"));
    CHECK(!e200_editor_selection(&e, &from, &to));
    CHECK(e200_editor_undo(&e));
    CHECK(text_is(&e, "one two three"));
    CHECK(e200_editor_redo(&e));
    CHECK(text_is(&e, "one 2 three"));

    /* A selection made right to left works the same; a plain move drops it. */
    e.cursor = 3;
    for (int i = 0; i < 3; i++) e200_editor_move(&e, &v, E200_MOVE_LEFT, true);
    CHECK(e200_editor_selection(&e, &from, &to));
    CHECK(from == 0 && to == 3);
    e200_editor_move(&e, &v, E200_MOVE_RIGHT, false);
    CHECK(!e200_editor_selection(&e, &from, &to));

    /* Cut, copy and paste. */
    set_text(&e, "abc def");
    CHECK(!e200_editor_copy(&e)); /* nothing selected */
    CHECK(e200_editor_paste(&e)); /* empty clipboard: nothing happens */
    CHECK(text_is(&e, "abc def"));
    e.cursor = 0;
    for (int i = 0; i < 4; i++) e200_editor_move(&e, &v, E200_MOVE_RIGHT, true);
    CHECK(e200_editor_cut(&e));
    CHECK(text_is(&e, "def"));
    e200_editor_move(&e, &v, E200_MOVE_DOC_END, false);
    CHECK(e200_editor_paste(&e));
    CHECK(e200_editor_paste(&e));
    CHECK(text_is(&e, "defabc abc "));
    CHECK(e200_editor_undo(&e)); /* each paste is its own step */
    CHECK(text_is(&e, "defabc "));
    e200_editor_select_all(&e);
    CHECK(e200_editor_copy(&e));
    CHECK(e200_editor_backspace(&e));
    CHECK(text_is(&e, ""));
    CHECK(e200_editor_paste(&e));
    CHECK(text_is(&e, "defabc "));

    e200_editor_free(&e);
}

/* Random editing sessions. Afterwards, undoing everything must give back the
 * starting text and redoing everything the final text. Along the way the
 * cursor must stay valid and visible. */
static void test_random_sessions(void)
{
    int bad_cursor = 0, bad_boundary = 0, bad_visible = 0, bad_undo = 0, bad_redo = 0;
    for (int round = 0; round < 60; round++) {
        size_t init_len;
        char *init = random_text(&init_len);
        e200_editor e;
        e200_editor_init(&e);
        e200_buf_insert(&e.buf, 0, init, init_len);
        e200_edit_view v = {e200_font_by_px(16), 6 + (int)rnd(40), 2 + (int)rnd(8)};

        for (int step = 0; step < 300; step++) {
            bool extend = rnd(4) == 0;
            switch (rnd(16)) {
            case 0: case 1: case 2: {
                size_t n;
                char *t = random_text(&n);
                if (n > 20) n = 0; /* keep most inserts short */
                e200_editor_insert(&e, t, n);
                free(t);
                break;
            }
            case 3: e200_editor_insert(&e, "x", 1); break;
            case 4: e200_editor_insert(&e, KANJI_GO, 3); break;
            case 5: e200_editor_backspace(&e); break;
            case 6: e200_editor_delete(&e); break;
            case 7: e200_editor_move(&e, &v, E200_MOVE_LEFT, extend); break;
            case 8: e200_editor_move(&e, &v, E200_MOVE_RIGHT, extend); break;
            case 9: e200_editor_move(&e, &v, E200_MOVE_UP, extend); break;
            case 10: e200_editor_move(&e, &v, E200_MOVE_DOWN, extend); break;
            case 11: e200_editor_move(&e, &v, (e200_move)rnd(10), extend); break;
            case 12: e200_editor_cut(&e); break;
            case 13: e200_editor_paste(&e); break;
            case 14: e200_editor_undo(&e); break;
            case 15: e200_editor_redo(&e); break;
            }
            size_t len = e200_buf_len(&e.buf);
            if (e.cursor > len) bad_cursor++;
            /* The cursor sits on a character boundary. */
            if (e.cursor < len && e200_buf_prev(&e.buf, e200_buf_next(&e.buf, e.cursor)) != e.cursor)
                bad_boundary++;
            /* After scrolling, the cursor's row is inside the window. */
            e200_editor_scroll_to_cursor(&e, &v);
            e200_row r, cr;
            e200_editor_row_of(&e, &v, e.cursor, &cr);
            e200_editor_row_from(&e, &v, e.top, &r);
            bool seen = false;
            for (int i = 0; i < v.rows; i++) {
                if (r.start == cr.start) seen = true;
                if (seen || r.next == E200_NO_ROW) break;
                e200_editor_row_from(&e, &v, r.next, &r);
            }
            if (!seen) bad_visible++;
        }

        size_t final_len;
        char *final = buf_dup(&e.buf, &final_len);
        /* Redo exactly as many steps as were undone: the session may have
         * ended with undone steps still waiting on the redo stack. */
        int undone = 0;
        while (undone < 100000 && e200_editor_undo(&e)) undone++;
        if (!buf_equals(&e.buf, init, init_len)) bad_undo++;
        for (int i = 0; i < undone; i++)
            if (!e200_editor_redo(&e)) bad_redo++;
        if (!buf_equals(&e.buf, final, final_len)) bad_redo++;

        free(final);
        free(init);
        e200_editor_free(&e);
    }
    CHECK_EQ(bad_cursor, 0);
    CHECK_EQ(bad_boundary, 0);
    CHECK_EQ(bad_visible, 0);
    CHECK_EQ(bad_undo, 0);
    CHECK_EQ(bad_redo, 0);
}

/* ---- Application -------------------------------------------------------- */

static bool press(e200_app *app, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    return e200_app_handle_key(app, &ev);
}

static void type(e200_app *app, const char *ascii)
{
    for (; *ascii; ascii++) press(app, E200_KEY_CHAR, (uint32_t)(unsigned char)*ascii, 0);
}

static void test_app(void)
{
    static e200_app app;
    static uint8_t storage[E200_FB_BYTES(640, 200)];
    const char *path = "test_app_tmp.md";
    const e200_display_profile *profile = e200_profile_find("640x200");
    char back[128];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 640, 200), 0);

    remove(path);
    CHECK(e200_app_open(&app, profile, ".", path));
    CHECK(strcmp(app.msg, "New file") == 0);
    CHECK(strcmp(app.name, "test_app_tmp.md") == 0);
    CHECK(!app.ed.modified);
    e200_app_render(&app, &fb);

    type(&app, "Hi");
    CHECK(press(&app, E200_KEY_CHAR, 0x65E5, 0));
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(press(&app, E200_KEY_TAB, 0, 0));
    type(&app, "x");
    CHECK(app.ed.modified);
    CHECK_EQ(app.msg[0], '\0');
    CHECK_EQ(read_file(path, back, sizeof back), (size_t)-1); /* not saved yet */

    /* Quitting with unsaved changes asks first. Esc cancels. */
    CHECK(press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(press(&app, E200_KEY_CHAR, 'z', 0)); /* not an answer: keeps asking */
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(text_is(&app.ed, "Hi" KANJI_NI "\n\tx")); /* and is not typed */
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);

    /* Save with Ctrl+S. */
    CHECK(press(&app, E200_KEY_CHAR, 's', E200_MOD_CTRL));
    CHECK(strcmp(app.msg, "Saved") == 0);
    CHECK(!app.ed.modified);
    CHECK_EQ(read_file(path, back, sizeof back), 8);
    CHECK(memcmp(back, "Hi" KANJI_NI "\n\tx", 8) == 0);

    /* Unmodified: quit leaves at once. */
    CHECK(!press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));

    /* Modified, then answer N: leaves without saving. */
    type(&app, "y");
    CHECK(press(&app, E200_KEY_QUIT, 0, 0));
    CHECK(!press(&app, E200_KEY_CHAR, 'n', 0));
    CHECK_EQ(read_file(path, back, sizeof back), 8);
    e200_app_close(&app);

    /* Reopen, edit, quit with Y: saved. */
    CHECK(e200_app_open(&app, profile, ".", path));
    CHECK_EQ(app.msg[0], '\0');
    CHECK(text_is(&app.ed, "Hi" KANJI_NI "\n\tx"));
    CHECK(press(&app, E200_KEY_END, 0, E200_MOD_CTRL));
    type(&app, "!");
    CHECK(press(&app, E200_KEY_MENU, 0, 0)); /* Quit on the menu bar */
    CHECK(press(&app, E200_KEY_CHAR, 'q', 0));
    CHECK(!press(&app, E200_KEY_CHAR, 'Y', 0));
    CHECK_EQ(read_file(path, back, sizeof back), 9);
    e200_app_close(&app);

    /* Shortcuts reach the editor. */
    CHECK(e200_app_open(&app, profile, ".", path));
    CHECK(press(&app, E200_KEY_CHAR, 'a', E200_MOD_CTRL));
    CHECK(press(&app, E200_KEY_CHAR, 'x', E200_MOD_CTRL));
    CHECK(text_is(&app.ed, ""));
    CHECK(press(&app, E200_KEY_CHAR, 'v', E200_MOD_CTRL));
    CHECK(press(&app, E200_KEY_CHAR, 'v', E200_MOD_CTRL));
    CHECK_EQ(e200_buf_len(&app.ed.buf), 18);
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK_EQ(e200_buf_len(&app.ed.buf), 9);
    CHECK(press(&app, E200_KEY_CHAR, 'y', E200_MOD_CTRL));
    CHECK_EQ(e200_buf_len(&app.ed.buf), 18);
    CHECK(press(&app, E200_KEY_CHAR, 'y', E200_MOD_CTRL));
    CHECK(strcmp(app.msg, "No more redo") == 0);
    CHECK(press(&app, E200_KEY_CHAR, 'j', E200_MOD_ALT)); /* ignored */
    CHECK_EQ(e200_buf_len(&app.ed.buf), 18);
    CHECK(press(&app, E200_KEY_MENU, 0, 0)); /* View, Character Size, 14 dot */
    CHECK(press(&app, E200_KEY_CHAR, 'v', 0));
    CHECK(press(&app, E200_KEY_CHAR, 'z', 0));
    CHECK(press(&app, E200_KEY_CHAR, '2', 0));
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.font_px, 14);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    e200_app_render(&app, &fb);

    /* Every message fits the info field. */
    CHECK(sizeof app.msg <= 15);
    e200_app_close(&app);
    remove(path);

    /* A path that exists but cannot be read as a file is refused, so that a
     * later save cannot overwrite something that was never loaded. */
    CHECK(!e200_app_open(&app, profile, ".", "."));
    CHECK(app.msg[0] != '\0');
}


/* Memo's keys and menus: Bold and Underline as Markdown, Promote and
 * Demote, and the menus reaching the commands that left the F-keys. */
static void test_app_commands(void)
{
    static e200_app app;
    const char *path = "test_app_cmd_tmp.md";
    const e200_display_profile *profile = e200_profile_find("640x200");
    remove(path);
    CHECK(e200_app_open(&app, profile, ".", path));

    /* Bold at the cursor puts in a pair to type between; Bold again steps
     * out of it. One undo takes the pair away. */
    CHECK(press(&app, E200_KEY_F2, 0, 0));
    CHECK(text_is(&app.ed, "****"));
    CHECK_EQ(app.ed.cursor, 2);
    type(&app, "hi");
    CHECK(press(&app, E200_KEY_F2, 0, 0));
    CHECK_EQ(app.ed.cursor, 6);
    type(&app, " x");
    CHECK(text_is(&app.ed, "**hi** x"));

    /* Around a selection the markers are added, and taken off again. */
    CHECK(press(&app, E200_KEY_LEFT, 0, E200_MOD_SHIFT)); /* "x" */
    CHECK(press(&app, E200_KEY_F3, 0, 0));
    CHECK(text_is(&app.ed, "**hi** _x_"));
    size_t from, to;
    CHECK(e200_editor_selection(&app.ed, &from, &to));
    CHECK(from == 8 && to == 9);
    CHECK(press(&app, E200_KEY_F3, 0, 0));
    CHECK(text_is(&app.ed, "**hi** x"));
    CHECK(press(&app, E200_KEY_F3, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL)); /* one step */
    CHECK(text_is(&app.ed, "**hi** x"));

    /* Promote and Demote: headings, list items, other lines. */
    CHECK(press(&app, E200_KEY_CHAR, 'a', E200_MOD_CTRL));
    type(&app, "## Head");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    type(&app, "- item");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    type(&app, "plain");
    CHECK(press(&app, E200_KEY_F8, 0, 0));
    CHECK(strcmp(app.msg, "Not an outline") == 0);
    CHECK(press(&app, E200_KEY_UP, 0, 0));
    CHECK(press(&app, E200_KEY_F8, 0, 0));
    CHECK(text_is(&app.ed, "## Head\n\t- item\nplain"));
    CHECK(press(&app, E200_KEY_F7, 0, 0));
    CHECK(press(&app, E200_KEY_F7, 0, 0));
    CHECK(strcmp(app.msg, "Top level") == 0);
    CHECK(text_is(&app.ed, "## Head\n- item\nplain"));
    CHECK(press(&app, E200_KEY_UP, 0, 0));
    CHECK(press(&app, E200_KEY_F7, 0, 0));
    CHECK(press(&app, E200_KEY_F7, 0, 0));
    CHECK(text_is(&app.ed, "# Head\n- item\nplain"));
    CHECK(strcmp(app.msg, "Top level") == 0);
    /* A selection over both lines demotes both as one step. */
    CHECK(press(&app, E200_KEY_DOWN, 0, E200_MOD_SHIFT));
    CHECK(press(&app, E200_KEY_F8, 0, 0));
    CHECK(text_is(&app.ed, "## Head\n\t- item\nplain"));
    CHECK(e200_editor_selection(&app.ed, NULL, NULL));
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK(text_is(&app.ed, "# Head\n- item\nplain"));

    /* The menus: Alt and a letter, Esc, and commands off the F-keys. */
    CHECK(press(&app, E200_KEY_CHAR, 'e', E200_MOD_ALT));
    CHECK_EQ(app.mode, E200_APP_MENU);
    CHECK(app.menu.down);
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'f', 0));
    CHECK(press(&app, E200_KEY_CHAR, 'f', 0)); /* Files */
    CHECK_EQ(app.mode, E200_APP_BROWSER);
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'h', 0));
    CHECK(press(&app, E200_KEY_ENTER, 0, 0)); /* Help, Keys */
    CHECK_EQ(app.mode, E200_APP_HELP);
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    /* Typing while the menu is open types nothing. */
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'z', 0));
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(text_is(&app.ed, "# Head\n- item\nplain"));
    /* Quit from the bar asks about the unsaved note. */
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'q', 0));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(!press(&app, E200_KEY_CHAR, 'n', 0));
    e200_app_close(&app);
    remove(path);
}


/* Memo's Find, Repeat Last Find, Find and Replace and Goto. */
static void test_app_search(void)
{
    static e200_app app;
    const char *path = "test_app_find_tmp.md";
    const e200_display_profile *profile = e200_profile_find("640x200");
    remove(path);
    CHECK(e200_app_open(&app, profile, ".", path));
    static const char text[] = "The cat sat.\nA cat, a Cat, a CAT.\n" "\xE6\x97\xA5\xE6\x9C\xAC" "cat\nend";
    CHECK(e200_editor_insert(&app.ed, text, sizeof text - 1));
    CHECK(press(&app, E200_KEY_HOME, 0, E200_MOD_CTRL));
    size_t from, to;

    /* F4, the text, Enter: the first match after the cursor, selected. */
    CHECK(press(&app, E200_KEY_F4, 0, 0));
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    type(&app, "cat");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(e200_editor_selection(&app.ed, &from, &to));
    CHECK(from == 4 && to == 7);
    /* Shift+F4 goes on, letters in either case. */
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 15);
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 22);
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 29);
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 40); /* after 日本 */
    /* None left: Memo's Error box, which any of Enter, Esc, F10 closes. */
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT));
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    /* Prev (F3 in the dialog) goes back; the text is remembered, selected. */
    CHECK(press(&app, E200_KEY_F4, 0, 0));
    CHECK(strcmp(e200_dialog_text(&app.dlg, 0), "cat") == 0 && app.dlg.whole[0]);
    CHECK(press(&app, E200_KEY_F3, 0, 0));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 29);
    CHECK(press(&app, E200_KEY_F4, 0, E200_MOD_SHIFT)); /* Prev again */
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 22);
    /* Case sensitive (Alt+C in the dialog), and Japanese. */
    CHECK(press(&app, E200_KEY_HOME, 0, E200_MOD_CTRL));
    CHECK(press(&app, E200_KEY_F4, 0, 0));
    type(&app, "Cat");
    CHECK(press(&app, E200_KEY_CHAR, 'c', E200_MOD_ALT));
    CHECK(press(&app, E200_KEY_F10, 0, 0));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 22);
    CHECK(press(&app, E200_KEY_F4, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 0x672C, 0)); /* 本 */
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 37 && to == 40);
    /* Esc closes the dialog and leaves things as they were. */
    CHECK(press(&app, E200_KEY_F4, 0, 0));
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 37);

    /* Find and Replace: Replace waits for a match; Replace takes it and
     * finds the next; Replace All does the rest as one undo step. */
    CHECK(press(&app, E200_KEY_HOME, 0, E200_MOD_CTRL));
    CHECK(press(&app, E200_KEY_F5, 0, 0));
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    type(&app, "cat");
    CHECK(press(&app, E200_KEY_TAB, 0, 0));
    type(&app, "dog");
    CHECK(press(&app, E200_KEY_CHAR, 'c', E200_MOD_ALT)); /* case sensitive off again */
    CHECK(press(&app, E200_KEY_F5, 0, 0)); /* dimmed: nothing found yet */
    CHECK(!e200_editor_selection(&app.ed, NULL, NULL));
    CHECK(press(&app, E200_KEY_F4, 0, 0)); /* Find Next */
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 4);
    CHECK(text_is(&app.ed, text));
    CHECK(press(&app, E200_KEY_F5, 0, 0));
    CHECK(e200_buf_len(&app.ed.buf) == sizeof text - 1);
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 15);
    CHECK(press(&app, E200_KEY_F4, 0, 0)); /* Find Next skips one */
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 22);
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    CHECK(press(&app, E200_KEY_F6, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(strcmp(app.msg, "Replaced 3") == 0);
    CHECK(text_is(&app.ed, "The dog sat.\nA cat, a dog, a dog.\n" "\xE6\x97\xA5\xE6\x9C\xAC" "dog\nend"));
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK(text_is(&app.ed, "The dog sat.\nA cat, a Cat, a CAT.\n" "\xE6\x97\xA5\xE6\x9C\xAC" "cat\nend"));

    /* Goto, from the Search menu: a line; past the end, the last. */
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 's', 0));
    CHECK(press(&app, E200_KEY_CHAR, 'g', 0));
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    type(&app, "2");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.ed.cursor, 13);
    CHECK(press(&app, E200_KEY_MENU, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 's', 0));
    CHECK(press(&app, E200_KEY_CHAR, 'g', 0));
    CHECK(strcmp(e200_dialog_text(&app.dlg, 0), "2") == 0);
    type(&app, "99");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.ed.cursor, e200_buf_len(&app.ed.buf) - 3);

    /* Every dialog draws, on a narrow screen too. */
    static uint8_t storage[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 640, 200), 0);
    CHECK(press(&app, E200_KEY_F5, 0, 0));
    e200_app_render(&app, &fb);
    CHECK(press(&app, E200_KEY_ESC, 0, 0));
    app.ed.modified = false;
    e200_app_close(&app);
    remove(path);
}


/* Memo's typeover (Ins), word movement and exit box. */
static void test_app_typeover(void)
{
    static e200_app app;
    const char *path = "test_app_over_tmp.md";
    const e200_display_profile *profile = e200_profile_find("640x200");
    remove(path);
    CHECK(e200_app_open(&app, profile, ".", path));
    static const char text[] = "The cat sat.\nfoo-bar, baz.qux  end\n" "\xE6\x97\xA5\xE6\x9C\xAC" "\xE3\x81\xAE" "end";
    CHECK(e200_editor_insert(&app.ed, text, sizeof text - 1));
    CHECK(press(&app, E200_KEY_HOME, 0, E200_MOD_CTRL));

    /* Ctrl+Right: the start of the next word, punctuation passed over,
     * a line end a stop; kanji and hiragana are words of their own. */
    static const size_t right[] = {4, 8, 13, 17, 22, 26, 31, 35, 41, 44, 47};
    for (size_t i = 0; i < sizeof right / sizeof right[0]; i++) {
        CHECK(press(&app, E200_KEY_RIGHT, 0, E200_MOD_CTRL));
        CHECK_EQ(app.ed.cursor, right[i]);
    }
    static const size_t left[] = {44, 41, 35, 31, 26, 22, 17, 13, 8, 4, 0};
    for (size_t i = 0; i < sizeof left / sizeof left[0]; i++) {
        CHECK(press(&app, E200_KEY_LEFT, 0, E200_MOD_CTRL));
        CHECK_EQ(app.ed.cursor, left[i]);
    }
    /* With Shift it selects. */
    CHECK(press(&app, E200_KEY_RIGHT, 0, E200_MOD_CTRL | E200_MOD_SHIFT));
    size_t from, to;
    CHECK(e200_editor_selection(&app.ed, &from, &to) && from == 0 && to == 4);
    CHECK(press(&app, E200_KEY_HOME, 0, E200_MOD_CTRL));

    /* Typeover: characters replace, past the line's end they are added;
     * Enter goes to the next line; Backspace only steps back; Ctrl+Enter
     * breaks the line. A run undoes as one step. */
    CHECK(press(&app, E200_KEY_INSERT, 0, 0));
    CHECK(app.overtype);
    type(&app, "A");
    CHECK(press(&app, E200_KEY_END, 0, 0));
    CHECK(press(&app, E200_KEY_LEFT, 0, 0));
    type(&app, "!!!");
    CHECK(text_is(&app.ed, "Ahe cat sat!!!\nfoo-bar, baz.qux  end\n" "\xE6\x97\xA5\xE6\x9C\xAC" "\xE3\x81\xAE" "end"));
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK(text_is(&app.ed, "Ahe cat sat.\nfoo-bar, baz.qux  end\n" "\xE6\x97\xA5\xE6\x9C\xAC" "\xE3\x81\xAE" "end"));
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.ed.cursor, 13);
    CHECK(press(&app, E200_KEY_RIGHT, 0, 0));
    CHECK(press(&app, E200_KEY_BACKSPACE, 0, 0));
    CHECK_EQ(app.ed.cursor, 13);
    CHECK_EQ(e200_buf_len(&app.ed.buf), sizeof text - 1);
    /* A full-width character is replaced whole. */
    CHECK(press(&app, E200_KEY_DOWN, 0, 0));
    CHECK(press(&app, E200_KEY_HOME, 0, 0));
    type(&app, "x");
    CHECK(press(&app, E200_KEY_HOME, 0, 0));
    CHECK(press(&app, E200_KEY_ENTER, 0, E200_MOD_CTRL));
    CHECK(text_is(&app.ed, "Ahe cat sat.\nfoo-bar, baz.qux  end\n\nx" "\xE6\x9C\xAC" "\xE3\x81\xAE" "end"));
    /* Insert again: Backspace deletes. */
    CHECK(press(&app, E200_KEY_INSERT, 0, 0));
    CHECK(!app.overtype);
    CHECK(press(&app, E200_KEY_BACKSPACE, 0, 0));
    CHECK(text_is(&app.ed, "Ahe cat sat.\nfoo-bar, baz.qux  end\nx" "\xE6\x9C\xAC" "\xE3\x81\xAE" "end"));

    /* Memo's exit box: other keys keep it, Cancel stays, No leaves. */
    CHECK(press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(press(&app, E200_KEY_DOWN, 0, 0));
    CHECK(press(&app, E200_KEY_CHAR, 'x', 0));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(press(&app, E200_KEY_F9, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK(!press(&app, E200_KEY_F6, 0, 0)); /* No */
    CHECK_EQ(read_file(path, NULL, 0), (size_t)-1);
    e200_app_close(&app);

    /* Yes (F3) saves, and so does Enter on Yes, which has the focus. */
    CHECK(e200_app_open(&app, profile, ".", path));
    type(&app, "kept");
    CHECK(press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK(!press(&app, E200_KEY_ENTER, 0, 0));
    e200_app_close(&app);
    char back[16];
    CHECK_EQ(read_file(path, back, sizeof back), 4);
    CHECK(e200_app_open(&app, profile, ".", path));
    type(&app, "!");
    CHECK(press(&app, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK(!press(&app, E200_KEY_F3, 0, 0));
    e200_app_close(&app);
    CHECK_EQ(read_file(path, back, sizeof back), 5);
    remove(path);
}


/* View, Margins, Save As, Insert and the notes used last (step 18d). */
static void menu_keys_press(e200_app *app, const char *keys)
{
    CHECK(press(app, E200_KEY_MENU, 0, 0));
    for (; *keys; keys++) press(app, E200_KEY_CHAR, (uint32_t)*keys, 0);
}

static void test_app_view(void)
{
    static e200_app app;
    static uint8_t storage[E200_FB_BYTES(640, 200)];
    const e200_display_profile *profile = e200_profile_find("640x200");
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, storage, sizeof storage, 640, 200), 0);
    remove("tv_a.md");
    remove("tv_b.md");
    remove("tv_c.md");
    FILE *f = fopen("tv_b.md", "wb");
    if (f) {
        fputs("from b\r\nline 2", f);
        fclose(f);
    }
    CHECK(e200_app_open(&app, profile, ".", "tv_a.md"));
    type(&app, "aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk");
    e200_edit_view v;

    /* The View toggles, each checked in its menu while on. */
    menu_keys_press(&app, "vc");
    CHECK(app.show_ends);
    menu_keys_press(&app, "vr");
    CHECK(app.ruler);
    menu_keys_press(&app, "vs");
    CHECK(app.hide_status);
    e200_app_render(&app, &fb);
    menu_keys_press(&app, "vs");
    CHECK(!app.hide_status);
    /* A right margin narrows the text; 0 is the window again; too small
     * a margin becomes 20. */
    menu_keys_press(&app, "om");
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    type(&app, "30");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.wrap_cols, 30);
    e200_app_render(&app, &fb);
    CHECK(e200_editor_selection(&app.ed, NULL, NULL) == false);
    {
        e200_row r;
        app.ed.top = 0;
        v.font = &e200_font_shinonome16;
        v.cols = 30;
        v.rows = 5;
        e200_editor_row_from(&app.ed, &v, 0, &r);
        CHECK(r.next != E200_NO_ROW && r.next <= 30);
    }
    menu_keys_press(&app, "om");
    type(&app, "5");
    CHECK(press(&app, E200_KEY_F10, 0, 0));
    CHECK_EQ(app.wrap_cols, 20);
    menu_keys_press(&app, "om");
    type(&app, "0");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.wrap_cols, 0);
    app.show_ends = app.ruler = false;

    /* Insert (Shift+F9): another note's text at the cursor, CR LF made LF,
     * one undo step. */
    CHECK(press(&app, E200_KEY_END, 0, E200_MOD_CTRL));
    CHECK(press(&app, E200_KEY_F9, 0, E200_MOD_SHIFT));
    CHECK_EQ(app.mode, E200_APP_SWITCHER);
    CHECK(app.insert_file);
    type(&app, "tv_b");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(!app.insert_file);
    CHECK(strcmp(app.name, "tv_a.md") == 0);
    CHECK_EQ(e200_buf_len(&app.ed.buf), 54 + 13);
    CHECK(press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL));
    CHECK_EQ(e200_buf_len(&app.ed.buf), 54);

    /* Save As (Shift+F10): a new name, and the note goes on there; onto
     * another note's name only after Yes. */
    CHECK(press(&app, E200_KEY_F10, 0, E200_MOD_SHIFT));
    CHECK(strcmp(e200_dialog_text(&app.dlg, 0), "tv_a.md") == 0);
    type(&app, "tv_c");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(strcmp(app.name, "tv_c.md") == 0);
    CHECK(!app.ed.modified);
    CHECK_EQ(read_file("tv_c.md", NULL, 0) == (size_t)-1, false);
    CHECK_EQ(read_file("tv_a.md", NULL, 0), (size_t)-1); /* never saved under the old name */
    type(&app, "!");
    CHECK(press(&app, E200_KEY_F10, 0, E200_MOD_SHIFT));
    type(&app, "tv_b");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK_EQ(app.dlg_kind > 0 && app.mode == E200_APP_DIALOG, true); /* Replace it? */
    CHECK(press(&app, E200_KEY_ENTER, 0, 0)); /* No has the default */
    CHECK(strcmp(app.name, "tv_c.md") == 0);
    CHECK(press(&app, E200_KEY_F10, 0, E200_MOD_SHIFT));
    type(&app, "tv_b");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(press(&app, E200_KEY_F3, 0, 0)); /* Yes */
    CHECK(strcmp(app.name, "tv_b.md") == 0);
    char back[80];
    CHECK_EQ(read_file("tv_b.md", back, sizeof back), 55);
    /* Names that are not notes in the vault are refused. */
    CHECK(press(&app, E200_KEY_F10, 0, E200_MOD_SHIFT));
    type(&app, "../out");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(strcmp(app.msg, "Bad name") == 0);
    CHECK(press(&app, E200_KEY_F10, 0, E200_MOD_SHIFT));
    type(&app, "nowhere/x");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(strcmp(app.msg, "No such folder") == 0);

    /* The notes used last at the foot of the File menu. */
    CHECK(press(&app, E200_KEY_F9, 0, 0));
    type(&app, "tv_c");
    CHECK(press(&app, E200_KEY_ENTER, 0, 0));
    CHECK(strcmp(app.name, "tv_c.md") == 0);
    menu_keys_press(&app, "f1");
    CHECK(strcmp(app.name, "tv_b.md") == 0);
    menu_keys_press(&app, "f1");
    CHECK(strcmp(app.name, "tv_c.md") == 0);

    e200_app_close(&app);
    remove("tv_a.md");
    remove("tv_b.md");
    remove("tv_c.md");
}

/* Rows copied from the row cache give the same frame as drawing them
 * afresh: random edits, moves, selections, tabs, wide characters, Markdown,
 * text being composed, a suggestion and pilcrows, at two fonts, with the
 * region placed off a byte boundary too. */
static void test_row_cache(void)
{
    static const char *const pieces[] = {
        "word ", "# Head ", "**bold** ", "- item ", "\t", "\n", "\n\n", KANJI_NI KANJI_HON,
        "> quote ", "`code` ", "```\n", "x", "a long run of words to wrap the row ",
        "、", "。」", "「", "ー",
    };
    enum { W = 330, H = 120 };
    static uint8_t a_bits[E200_FB_BYTES(W, H)], b_bits[E200_FB_BYTES(W, H)];
    const int sizes[] = {16, 12};
    unsigned long hits = 0;
    int mismatches = 0;
    for (int f = 0; f < 2; f++) {
        e200_fb a, b;
        CHECK_EQ(e200_fb_init(&a, a_bits, sizeof a_bits, W, H), 0);
        CHECK_EQ(e200_fb_init(&b, b_bits, sizeof b_bits, W, H), 0);
        e200_grid ga, gb;
        CHECK_EQ(e200_grid_init(&ga, &a, e200_font_by_px(sizes[f])), 0);
        CHECK_EQ(e200_grid_init(&gb, &b, e200_font_by_px(sizes[f])), 0);
        e200_region region = {3, 1, (uint16_t)(ga.cols - 5), (uint16_t)(ga.rows - 2)};
        e200_edit_view v = {ga.font, region.cols, region.rows};
        e200_editor ed;
        e200_editor_init(&ed);
        ed.markdown = true;
        e200_rowcache cache = {0};
        for (int step = 0; step < 1500; step++) {
            unsigned op = rnd(10);
            if (op < 5) {
                const char *t = pieces[rnd(sizeof pieces / sizeof pieces[0])];
                e200_editor_insert(&ed, t, strlen(t));
            } else if (op == 5) {
                e200_editor_backspace(&ed);
            } else if (op == 6) {
                e200_editor_move(&ed, &v, (e200_move)rnd(E200_MOVE_WORD_RIGHT + 1), rnd(3) == 0);
            } else if (op == 7) {
                ed.show_ends = !ed.show_ends;
            } else {
                e200_editor_move(&ed, &v, rnd(2) ? E200_MOVE_UP : E200_MOVE_DOWN, false);
            }
            e200_editor_scroll_to_cursor(&ed, &v);
            /* Now and then a suggestion or text being composed around the
             * cursor, as the app puts them in for a draw. */
            size_t len = e200_buf_len(&ed.buf);
            ed.ghost_len = 0;
            ed.pre_from = ed.pre_to = ed.pre_focus_from = ed.pre_focus_to = 0;
            if (rnd(6) == 0 && ed.cursor < len) ed.ghost_len = len - ed.cursor < 9 ? len - ed.cursor : 9;
            if (rnd(6) == 0 && ed.cursor >= 6) {
                ed.pre_from = ed.cursor - 6;
                ed.pre_to = ed.cursor;
                ed.pre_focus_from = ed.cursor - 3;
                ed.pre_focus_to = ed.cursor;
            }
            e200_fb_clear(&a);
            e200_fb_clear(&b);
            ed.rows = &cache;
            e200_editor_draw(&ed, &ga, region);
            ed.rows = NULL;
            e200_editor_draw(&ed, &gb, region);
            if (memcmp(a_bits, b_bits, sizeof a_bits) != 0) mismatches++;
            ed.ghost_len = 0;
            ed.pre_from = ed.pre_to = ed.pre_focus_from = ed.pre_focus_to = 0;
        }
        hits += cache.hits;
        e200_rowcache_free(&cache);
        e200_editor_free(&ed);
    }
    CHECK_EQ(mismatches, 0);
    CHECK(hits > 1000); /* the cache was used, not just filled */
}

int main(void)
{
    test_buf_basic();
    test_buf_model();
    test_buf_stepping();
    test_buf_lines();
    test_buf_files();
    test_safe_save();
    test_wrap_cases();
    test_wrap_kinsoku();
    test_kinsoku_cursor();
    test_wrap_properties();
    test_movement();
    test_editing_and_undo();
    test_random_sessions();
    test_app();
    test_app_commands();
    test_app_search();
    test_app_typeover();
    test_app_view();
    test_row_cache();
    return check_report("test_editor");
}
