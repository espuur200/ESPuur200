#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "e200/fb.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/term.h"
#include "e200/utf8.h"

/* A row of the view as UTF-8, with trailing blanks taken off. Two-cell
 * characters appear once. */
static const char *row_text(const e200_term *t, int y)
{
    static char buf[1024];
    size_t n = 0, keep = 0;
    for (int x = 0; x < e200_term_cols(t); x++) {
        const e200_term_cell *c = e200_term_cell_at(t, x, y);
        if (c->flags & E200_TERM_WIDE_TAIL) continue;
        n += (size_t)e200_utf8_encode(c->cp, buf + n);
        if (c->cp != ' ') keep = n;
    }
    buf[keep] = '\0';
    return buf;
}

static void feed(e200_term *t, const char *s)
{
    e200_term_feed(t, s, strlen(s));
}

#define CHECK_ROW(t, y, s) CHECK(strcmp(row_text(t, y), s) == 0)

static void cursor_is(e200_term *t, int x, int y, int line)
{
    int cx = -1, cy = -1;
    e200_term_cursor(t, &cx, &cy, NULL);
    if (cx != x || cy != y) {
        fprintf(stderr, "FAIL %s:%d: cursor at %d,%d, wanted %d,%d\n", __FILE__, line, cx, cy, x,
                y);
        check_failures++;
    }
    check_count++;
}
#define CURSOR(t, x, y) cursor_is(t, x, y, __LINE__)

static void test_print_and_wrap(void)
{
    e200_term *t = e200_term_new(10, 4, 10);
    CHECK(t != NULL);
    feed(t, "hello");
    CHECK_ROW(t, 0, "hello");
    CURSOR(t, 5, 0);

    /* Writing the last column leaves the cursor there until the next character. */
    feed(t, "\r0123456789");
    CHECK_ROW(t, 0, "0123456789");
    CURSOR(t, 9, 0);
    feed(t, "a");
    CHECK_ROW(t, 1, "a");
    CURSOR(t, 1, 1);

    /* CR LF and BS. */
    feed(t, "\r\nxy\bz");
    CHECK_ROW(t, 2, "xz");

    /* Scrolling off the top keeps the line in the scrollback. */
    feed(t, "\r\nlast\r\nmore");
    CHECK_ROW(t, 0, "a");
    CHECK_ROW(t, 3, "more");
    CHECK_EQ(e200_term_scroll_view(t, 5), 1);
    CHECK_ROW(t, 0, "0123456789");
    CHECK_ROW(t, 1, "a");
    CHECK_EQ(e200_term_scroll_view(t, -5), 0);
    CHECK_ROW(t, 0, "a");

    /* Without autowrap the last column is overwritten. */
    feed(t, "\033[?7l\r0123456789AB");
    CHECK_ROW(t, 3, "012345678B");
    feed(t, "\033[?7h");
    e200_term_free(t);
}

static void test_utf8_and_wide(void)
{
    e200_term *t = e200_term_new(6, 3, 0);
    /* Split across feeds. */
    e200_term_feed(t, "\xE6\x97", 2);
    e200_term_feed(t, "\xA5\xE6\x9C\xAC", 4);
    CHECK_ROW(t, 0, "日本");
    CURSOR(t, 4, 0);
    const e200_term_cell *c = e200_term_cell_at(t, 0, 0);
    CHECK(c->flags & E200_TERM_WIDE);
    CHECK(e200_term_cell_at(t, 1, 0)->flags & E200_TERM_WIDE_TAIL);

    /* A wide character that does not fit in the last column goes to the next line. */
    feed(t, "a語");
    CHECK_ROW(t, 0, "日本a");
    CHECK_ROW(t, 1, "語");

    /* Overwriting half of a wide character blanks the other half. */
    feed(t, "\033[1;2Hx");
    CHECK_ROW(t, 0, " x本a");
    feed(t, "\033[1;3Hy");
    CHECK_ROW(t, 0, " xy a");

    /* Malformed bytes become U+FFFD; a combining mark is dropped. */
    feed(t, "\033[3;1H\xC0z\x80" "e\xCC\x81");
    CHECK_ROW(t, 2, "\xEF\xBF\xBDz\xEF\xBF\xBD" "e");

    CHECK_EQ(e200_term_width('a'), 1);
    CHECK_EQ(e200_term_width(0x3042), 2);
    CHECK_EQ(e200_term_width(0xFF21), 2);
    CHECK_EQ(e200_term_width(0xFF71), 1); /* half-width katakana */
    CHECK_EQ(e200_term_width(0x0301), 0);
    CHECK_EQ(e200_term_width(0x2500), 1); /* box drawing: ambiguous, narrow */
    CHECK_EQ(e200_term_width(0x1F600), 2);
    e200_term_free(t);
}

static void test_cursor_and_erase(void)
{
    e200_term *t = e200_term_new(8, 4, 0);
    feed(t, "AAAAAAAA\r\nBBBBBBBB\r\nCCCCCCCC\r\nDDDDDDDD");
    feed(t, "\033[2;3H");
    CURSOR(t, 2, 1);
    feed(t, "\033[K");
    CHECK_ROW(t, 1, "BB");
    feed(t, "\033[1K");
    CHECK_ROW(t, 1, "");
    feed(t, "\033[3;5H\033[J");
    CHECK_ROW(t, 2, "CCCC");
    CHECK_ROW(t, 3, "");
    feed(t, "\033[1;4H\033[1J");
    CHECK_ROW(t, 0, "    AAAA");
    feed(t, "\033[2J");
    for (int y = 0; y < 4; y++) CHECK_ROW(t, y, "");

    /* Relative moves stop at the edges. */
    feed(t, "\033[H\033[5A\033[3C\033[9B");
    CURSOR(t, 3, 3);
    feed(t, "\033[20G");
    CURSOR(t, 7, 3);
    feed(t, "\033[2d");
    CURSOR(t, 7, 1);

    /* Insert, delete and erase characters. */
    feed(t, "\033[1;1Habcdef\033[1;2H\033[2@");
    CHECK_ROW(t, 0, "a  bcdef");
    feed(t, "\033[3P");
    CHECK_ROW(t, 0, "acdef");
    feed(t, "\033[2X");
    CHECK_ROW(t, 0, "a  ef");

    /* Save and restore the cursor. */
    feed(t, "\033[3;3H\0337\033[H\0338");
    CURSOR(t, 2, 2);
    feed(t, "\033[4;4H\033[s\033[H\033[u");
    CURSOR(t, 3, 3);

    /* Tabs. */
    e200_term_free(t);
    t = e200_term_new(20, 3, 0);
    feed(t, "a\tb\tc");
    CHECK_ROW(t, 0, "a       b       c");
    feed(t, "\033[3g\r\033[5C\033H\rx\ty");
    CHECK_ROW(t, 0, "x    y  b       c");
    feed(t, "\r\033[3Iz");
    CHECK_ROW(t, 0, "x    y  b       c  z");
    e200_term_free(t);
}

static void test_scroll_region(void)
{
    e200_term *t = e200_term_new(5, 5, 10);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5");
    feed(t, "\033[2;4r");
    CURSOR(t, 0, 0);
    feed(t, "\033[4;1H\nX");
    CHECK_ROW(t, 0, "1");
    CHECK_ROW(t, 1, "3");
    CHECK_ROW(t, 2, "4");
    CHECK_ROW(t, 3, "X");
    CHECK_ROW(t, 4, "5");
    /* A scroll inside a region keeps nothing. */
    CHECK_EQ(e200_term_scroll_view(t, 1), 0);

    /* Reverse index at the top of the region. */
    feed(t, "\033[2;1H\033MY");
    CHECK_ROW(t, 1, "Y");
    CHECK_ROW(t, 2, "3");
    CHECK_ROW(t, 3, "4");
    CHECK_ROW(t, 4, "5");

    /* Insert and delete lines. */
    feed(t, "\033[3;1H\033[L");
    CHECK_ROW(t, 2, "");
    CHECK_ROW(t, 3, "3");
    CHECK_ROW(t, 4, "5");
    feed(t, "\033[2M");
    CHECK_ROW(t, 2, "");
    CHECK_ROW(t, 3, "");
    CHECK_ROW(t, 1, "Y");

    /* Origin mode puts row 1 at the top of the region. */
    feed(t, "\033[?6h\033[1;1HO\033[?6l");
    CHECK_ROW(t, 1, "O");

    feed(t, "\033[r\033[5;1H\033[S");
    CHECK_ROW(t, 0, "O");
    e200_term_free(t);
}

static void test_alt_screen_and_attrs(void)
{
    e200_term *t = e200_term_new(10, 3, 10);
    feed(t, "shell$ ");
    feed(t, "\033[?1049h");
    CHECK(e200_term_alt_screen(t));
    CHECK_ROW(t, 0, "");
    feed(t, "\033[1;1H\033[1;4mbold\033[0m \033[7mrev\033[27m");
    const e200_term_cell *c = e200_term_cell_at(t, 0, 0);
    CHECK_EQ(c->attrs, E200_ATTR_BOLD | E200_ATTR_UNDERLINE);
    CHECK_EQ(e200_term_cell_at(t, 5, 0)->attrs, E200_ATTR_INVERSE);
    CHECK_EQ(e200_term_cell_at(t, 8, 0)->attrs, 0);

    /* A light background shows as inverse, a dark one does not, and erasing
     * takes the background. */
    feed(t, "\033[2;1H\033[42mg\033[44mb\033[48;5;250mx\033[48;2;10;10;10my\033[47m\033[K\033[m");
    CHECK_EQ(e200_term_cell_at(t, 0, 1)->attrs, E200_ATTR_INVERSE);
    CHECK_EQ(e200_term_cell_at(t, 1, 1)->attrs, 0);
    CHECK_EQ(e200_term_cell_at(t, 2, 1)->attrs, E200_ATTR_INVERSE);
    CHECK_EQ(e200_term_cell_at(t, 3, 1)->attrs, 0);
    CHECK_EQ(e200_term_cell_at(t, 9, 1)->attrs, E200_ATTR_INVERSE);
    /* Reverse on a light background cancels out. */
    feed(t, "\033[3;1H\033[47;7mz\033[m");
    CHECK_EQ(e200_term_cell_at(t, 0, 2)->attrs, 0);

    feed(t, "\033[?1049l");
    CHECK(!e200_term_alt_screen(t));
    CHECK_ROW(t, 0, "shell$");
    CURSOR(t, 7, 0);

    /* Line drawing. */
    feed(t, "\r\n\033(0lqk\033(Bq");
    CHECK_ROW(t, 1, "┌─┐q");
    e200_term_free(t);
}

static void test_replies_and_title(void)
{
    e200_term *t = e200_term_new(10, 5, 0);
    char out[64];
    feed(t, "\033[3;4H\033[6n\033[5n");
    size_t n = e200_term_take_reply(t, out, sizeof out);
    out[n] = '\0';
    CHECK(strcmp(out, "\033[3;4R\033[0n") == 0);
    CHECK_EQ(e200_term_take_reply(t, out, sizeof out), 0);
    feed(t, "\033[c");
    n = e200_term_take_reply(t, out, sizeof out);
    CHECK(n > 3 && out[2] == '?');

    /* Title by OSC 0 or 2, ended by BEL or ST; split across feeds. */
    feed(t, "\033]0;host: ~/no");
    feed(t, "tes\007");
    CHECK(strcmp(e200_term_title(t), "host: ~/notes") == 0);
    feed(t, "\033]2;日本\033\\after");
    CHECK(strcmp(e200_term_title(t), "日本") == 0);
    CHECK_ROW(t, 2, "   after");

    /* Strings that are not used are skipped whole. */
    feed(t, "\r\033P1;2|junk\033\\ok\033[?25l");
    CHECK_ROW(t, 2, "ok after");
    bool vis = true;
    e200_term_cursor(t, NULL, NULL, &vis);
    CHECK(!vis);

    feed(t, "\007");
    CHECK(e200_term_take_bell(t));
    CHECK(!e200_term_take_bell(t));

    /* A full reset clears the screen. */
    feed(t, "\033c");
    CHECK_ROW(t, 2, "");
    CURSOR(t, 0, 0);
    e200_term_free(t);
}

static void test_keys(void)
{
    e200_term *t = e200_term_new(10, 3, 0);
    char out[E200_TERM_KEY_MAX + 1];
    size_t n;
#define KEY(k, c, m, want)                                                   \
    do {                                                                     \
        e200_key_event ev = {k, c, m};                                       \
        n = e200_term_key(t, &ev, out);                                      \
        out[n] = '\0';                                                       \
        CHECK(strcmp(out, want) == 0);                                       \
    } while (0)

    KEY(E200_KEY_CHAR, 'a', 0, "a");
    KEY(E200_KEY_CHAR, 0x3042, 0, "\xE3\x81\x82");
    KEY(E200_KEY_CHAR, 'c', E200_MOD_CTRL, "\003");
    KEY(E200_KEY_CHAR, 'C', E200_MOD_CTRL | E200_MOD_SHIFT, "\003");
    KEY(E200_KEY_CHAR, '[', E200_MOD_CTRL, "\033");
    KEY(E200_KEY_CHAR, ' ', E200_MOD_CTRL, "");
    CHECK_EQ(n, 1); /* NUL */
    KEY(E200_KEY_CHAR, 'x', E200_MOD_ALT, "\033x");
    KEY(E200_KEY_ENTER, 0, 0, "\r");
    KEY(E200_KEY_BACKSPACE, 0, 0, "\x7f");
    KEY(E200_KEY_TAB, 0, E200_MOD_SHIFT, "\033[Z");
    KEY(E200_KEY_UP, 0, 0, "\033[A");
    KEY(E200_KEY_LEFT, 0, E200_MOD_CTRL, "\033[1;5D");
    KEY(E200_KEY_DELETE, 0, 0, "\033[3~");
    KEY(E200_KEY_PAGE_DOWN, 0, E200_MOD_SHIFT, "\033[6;2~");
    KEY(E200_KEY_F1, 0, 0, "\033OP");
    KEY(E200_KEY_F10, 0, 0, "\033[21~");
    feed(t, "\033[?1h");
    KEY(E200_KEY_UP, 0, 0, "\033OA");
    KEY(E200_KEY_HOME, 0, 0, "\033OH");
#undef KEY

    char buf[64];
    n = e200_term_paste(t, "a\nb\033c", 5, buf, sizeof buf);
    CHECK_EQ(n, 4);
    CHECK(memcmp(buf, "a\rbc", 4) == 0);
    feed(t, "\033[?2004h");
    n = e200_term_paste(t, "日本", 6, buf, sizeof buf);
    buf[n] = '\0';
    CHECK(strcmp(buf, "\033[200~日本\033[201~") == 0);
    /* Cut on a character boundary, keeping the closing bracket. */
    n = e200_term_paste(t, "日本", 6, buf, 16);
    buf[n] = '\0';
    CHECK(strcmp(buf, "\033[200~日\033[201~") == 0);
    e200_term_free(t);
}

static void test_resize(void)
{
    e200_term *t = e200_term_new(10, 5, 10);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5日本語");
    CHECK(e200_term_resize(t, 6, 3));
    CHECK_EQ(e200_term_cols(t), 6);
    /* The cursor's line stays on screen; a cut wide character is blanked. */
    CHECK_ROW(t, 0, "3");
    CHECK_ROW(t, 2, "5日本");
    CURSOR(t, 5, 2);
    CHECK(e200_term_resize(t, 12, 6));
    CHECK_ROW(t, 2, "5日本");
    CHECK_ROW(t, 5, "");
    feed(t, "\r\n\r\n\r\n\r\nend");
    CHECK_ROW(t, 5, "end");
    CHECK(!e200_term_resize(t, 1, 1));
    CHECK(e200_term_new(1, 5, 0) == NULL);
    e200_term_free(t);
}

/* Random bytes must never break the invariants: cursor inside the screen,
 * wide characters in whole pairs. */
static void test_fuzz(void)
{
    e200_term *t = e200_term_new(13, 7, 20);
    srand(1234);
    static const char *const pieces[] = {
        "\033[", "\033]", "\033(0", "\033(B", ";", "?", "1049h", "1049l", "\r", "\n", "\b",
        "\t", "日", "本", "a", "\xE3", "\x81", "H", "J", "K", "L", "M", "P", "@", "X", "r",
        "m", "S", "T", "b", "7", "8", "\033M", "\033D", "\0337", "\0338", "\007", "\033\\",
        "5", "12", "99999999", "\033[4h", "\033[?6h", "\033[?7l", "\033c", "\xF0\x9F\x98\x80",
    };
    char reply[256];
    for (int round = 0; round < 20000; round++) {
        const char *p = pieces[rand() % (int)(sizeof pieces / sizeof pieces[0])];
        feed(t, p);
        if (round % 500 == 0) e200_term_resize(t, 5 + rand() % 20, 3 + rand() % 10);
        if (round % 97 == 0) e200_term_scroll_view(t, rand() % 7 - 3);
        while (e200_term_take_reply(t, reply, sizeof reply) > 0) {
        }
        int cx, cy;
        e200_term_cursor(t, &cx, &cy, NULL);
        int cols = e200_term_cols(t), rows = e200_term_rows(t);
        if (cx < 0 || cx >= cols || cy < 0 || cy >= rows) {
            CHECK(!"cursor outside the screen");
            break;
        }
        for (int y = 0; y < rows; y++)
            for (int x = 0; x < cols; x++) {
                const e200_term_cell *c = e200_term_cell_at(t, x, y);
                bool head = c->flags & E200_TERM_WIDE, tail = c->flags & E200_TERM_WIDE_TAIL;
                bool ok = (!head || (x + 1 < cols && (e200_term_cell_at(t, x + 1, y)->flags &
                                                      E200_TERM_WIDE_TAIL))) &&
                          (!tail || (x > 0 && (e200_term_cell_at(t, x - 1, y)->flags &
                                               E200_TERM_WIDE)));
                if (!ok) {
                    CHECK(!"broken wide pair");
                    y = rows;
                    round = 1 << 30;
                    break;
                }
            }
    }
    e200_term_free(t);
}

/* 1 where a pixel is black. */
static int ink_at(const e200_fb *fb, int x, int y)
{
    return e200_fb_get_shade(fb, x, y) == E200_SHADE_K;
}

static void test_draw(void)
{
    static uint8_t bits[E200_FB_BYTES(160, 64)];
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, bits, sizeof bits, 160, 64), 0);
    e200_grid g;
    e200_grid_init(&g, &fb, &e200_font_shinonome16);
    e200_term *t = e200_term_new(g.cols, g.rows, 0);
    feed(t, "\033(0lq\033(B\033[7mX\033[m日");
    e200_term_draw(t, &g, 0, 0, true);
    /* The corner's arms meet in the middle of its cell. */
    e200_rect r = e200_grid_rect(&g, 0, 0, 1, 1);
    CHECK(ink_at(&fb, r.x + r.w / 2, r.y + r.h / 2));
    CHECK(ink_at(&fb, r.x + r.w - 1, r.y + r.h / 2));
    CHECK(ink_at(&fb, r.x + r.w / 2, r.y + r.h - 1));
    CHECK(!ink_at(&fb, r.x, r.y + r.h / 2));
    CHECK(!ink_at(&fb, r.x + r.w / 2, r.y));
    /* The inverse cell has ink in its corner, and so does the cursor after 日. */
    r = e200_grid_rect(&g, 2, 0, 1, 1);
    CHECK(ink_at(&fb, r.x, r.y));
    r = e200_grid_rect(&g, 5, 0, 1, 1);
    CHECK(ink_at(&fb, r.x, r.y));
    r = e200_grid_rect(&g, 6, 0, 1, 1);
    CHECK(!ink_at(&fb, r.x, r.y));
    e200_term_free(t);
}

int main(void)
{
    test_print_and_wrap();
    test_utf8_and_wide();
    test_cursor_and_erase();
    test_scroll_region();
    test_alt_screen_and_attrs();
    test_replies_and_title();
    test_keys();
    test_resize();
    test_fuzz();
    test_draw();
    return check_report("test_term");
}
