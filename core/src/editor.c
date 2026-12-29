#include "e200/editor.h"

#include <stdlib.h>
#include <string.h>

#include "e200/markdown.h"
#include "e200/utf8.h"

#define UNDO_MAX_BYTES (256u * 1024u)
#define UNDO_MAX_RECS 2000u
#define TYPING_RUN_MAX 64u

/* ---- Undo stacks -------------------------------------------------------- */

static void stack_clear(e200_undo_stack *s)
{
    for (size_t i = 0; i < s->count; i++) free(s->recs[i].text);
    s->count = 0;
    s->bytes = 0;
}

static void stack_free(e200_undo_stack *s)
{
    stack_clear(s);
    free(s->recs);
    s->recs = NULL;
    s->cap = 0;
}

static bool stack_reserve(e200_undo_stack *s)
{
    if (s->count < s->cap) return true;
    size_t cap = s->cap ? s->cap * 2 : 32;
    e200_undo_rec *p = realloc(s->recs, cap * sizeof *p);
    if (!p) return false;
    s->recs = p;
    s->cap = cap;
    return true;
}

/* Drop the oldest whole groups until the stack is within its limits. The
 * newest group is always kept. */
static void stack_trim(e200_undo_stack *s)
{
    while (s->count > 0 && (s->bytes > UNDO_MAX_BYTES || s->count > UNDO_MAX_RECS)) {
        unsigned group = s->recs[0].group;
        if (s->recs[s->count - 1].group == group) break;
        size_t n = 0;
        while (n < s->count && s->recs[n].group == group) {
            s->bytes -= s->recs[n].len;
            free(s->recs[n].text);
            n++;
        }
        memmove(s->recs, s->recs + n, (s->count - n) * sizeof *s->recs);
        s->count -= n;
    }
}

/* ---- Lifetime ----------------------------------------------------------- */

void e200_editor_init(e200_editor *e)
{
    memset(e, 0, sizeof *e);
    e200_buf_init(&e->buf);
    e->goal_col = -1;
}

void e200_editor_free(e200_editor *e)
{
    e200_buf_free(&e->buf);
    stack_free(&e->undo);
    stack_free(&e->redo);
    free(e->clip);
    e200_editor_init(e);
}

static void reset_state(e200_editor *e)
{
    stack_clear(&e->undo);
    stack_clear(&e->redo);
    e->cursor = 0;
    e->anchor = 0;
    e->selecting = false;
    e->top = 0;
    e->goal_col = -1;
    e->modified = false;
    e->typing_run = false;
}

e200_buf_status e200_editor_load(e200_editor *e, const char *path)
{
    bool crlf = false;
    e200_buf_status st = e200_buf_load(&e->buf, path, &crlf);
    reset_state(e);
    e->crlf = (st == E200_BUF_OK) && crlf;
    return st;
}

e200_buf_status e200_editor_save(e200_editor *e, const char *path)
{
    e200_buf_status st = e200_buf_save(&e->buf, path, e->crlf);
    if (st == E200_BUF_OK) {
        e->modified = false;
        e->typing_run = false;
    }
    return st;
}

/* ---- Wrapping ----------------------------------------------------------- */

static int char_cells(const e200_font *font, uint32_t cp, int col)
{
    if (cp == '\t') return E200_TAB_WIDTH - (col % E200_TAB_WIDTH);
    int c = e200_font_cells(font, cp);
    return c > 0 ? c : 1; /* control characters are shown as a one-cell box */
}

/* The hanging indent of a note's line that starts at ls: the cells of its
 * quote and list markers (and task box), so that its wrapped rows go on
 * under its text. None when that would take more than half the row. */
static int hang_cells(const e200_editor *e, const e200_edit_view *v, size_t ls)
{
    char head[64];
    size_t end = e200_buf_line_end(&e->buf, ls);
    size_t n = e200_buf_copy(&e->buf, ls, end - ls < sizeof head ? end - ls : sizeof head, head);
    e200_md_block blk;
    if (!e200_md_block_start(head, n, &blk) || blk.text >= n) return 0;
    int col = 0;
    for (size_t i = 0; i < blk.text; i++) col += char_cells(v->font, (unsigned char)head[i], col);
    int cols = v->cols > 0 ? v->cols : 1;
    return col * 2 > cols ? 0 : col;
}

/* The Japanese line-breaking rules (kinsoku; docs/dev/software/Dev-Editor.md,
 * "Japanese line breaking"). Characters a row should not start with: closing
 * punctuation and brackets, iteration marks, the long-vowel mark and small
 * kana. */
static bool no_row_start(uint32_t cp)
{
    if (cp >= 0x3400 && cp <= 0x9FFF) return false; /* kanji, the common case */
    switch (cp) {
    case '!': case ')': case ',': case '.': case ':': case ';': case '?': case ']': case '}':
    case 0x2010: case 0x2013: case 0x2019: case 0x201D:              /* hyphen, en dash, quotes */
    case 0x203C: case 0x2047: case 0x2048: case 0x2049:              /* !! ?? ?! !? */
    case 0x3001: case 0x3002: case 0x3005: case 0x303B:              /* comma, stop, iteration */
    case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: /* closing brackets */
    case 0x3015: case 0x3017: case 0x3019: case 0x301B:
    case 0x301C: case 0x301E: case 0x301F:                           /* wave dash, closing quotes */
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: /* small hiragana */
    case 0x3063: case 0x3083: case 0x3085: case 0x3087: case 0x308E:
    case 0x3095: case 0x3096:
    case 0x3099: case 0x309A: case 0x309B: case 0x309C:              /* voicing marks */
    case 0x309D: case 0x309E:                                        /* iteration */
    case 0x30A0:                                                     /* double hyphen */
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: /* small katakana */
    case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE:
    case 0x30F5: case 0x30F6:
    case 0x30FB: case 0x30FC: case 0x30FD: case 0x30FE:              /* dot, long vowel, iteration */
    case 0xFF01: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF1A: /* full-width ! ) , . : */
    case 0xFF1B: case 0xFF1F: case 0xFF3D: case 0xFF5D: case 0xFF5E: /* ; ? ] } ~ */
    case 0xFF60: case 0xFF61: case 0xFF63: case 0xFF64: case 0xFF65: /* )), half-width kana's own */
    case 0xFF9E: case 0xFF9F:
        return true;
    default:
        /* Small katakana for Ainu; half-width small kana and long vowel. */
        return (cp >= 0x31F0 && cp <= 0x31FF) || (cp >= 0xFF67 && cp <= 0xFF70);
    }
}

/* Characters a row should not end with: opening brackets and quotes. */
static bool no_row_end(uint32_t cp)
{
    switch (cp) {
    case '(': case '[': case '{':
    case 0x2018: case 0x201C:
    case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010:
    case 0x3014: case 0x3016: case 0x3018: case 0x301A: case 0x301D:
    case 0xFF08: case 0xFF3B: case 0xFF5B: case 0xFF5F: case 0xFF62:
        return true;
    default:
        return false;
    }
}

/* Whether the rules let a row end after `prev` and the next start with
 * `cp`; the flags say which are full-width. The signs English shares count
 * only against full-width text, so that English wraps as it always has
 * (".profile" or ":)" after a space may start a row). */
static bool may_part(uint32_t prev, bool prev_wide, uint32_t cp, bool wide)
{
    bool blank = prev == ' ' || prev == '\t';
    if ((cp >= 0x3000 || prev_wide || (wide && !blank)) && no_row_start(cp)) return false;
    return !((prev >= 0x3000 || prev_wide || wide) && no_row_end(prev));
}

/* The row starting at `start` in the logical line starting at `ls`. */
static void row_at(const e200_editor *e, const e200_edit_view *v, size_t start, size_t ls,
                   e200_row *r)
{
    const e200_buf *b = &e->buf;
    size_t len = e200_buf_len(b);
    /* Where the row can be cut: at the last break the rules allow, else,
     * in a word or a run too long for the row, at the last place where they
     * hold, else (a narrow window) where it runs out. A cut is always past
     * `start`, so `start` stands for none. */
    size_t pos = start, brk = start, cut = start;
    uint32_t prev = 0;
    bool prev_wide = false;
    int cols = v->cols > 0 ? v->cols : 1;
    int col = (e->markdown && start != ls) ? hang_cells(e, v, ls) : 0;

    r->start = start;
    r->line_start = ls;
    r->indent = col;
    for (;;) {
        if (pos >= len || e200_buf_at(b, pos) == '\n') {
            if (col >= cols && pos > start) {
                /* The row is full. The line end goes on a row of its own, so
                 * that a cursor sitting there has a cell to be drawn in. */
                r->end = pos;
                r->next = pos;
                r->ends_line = false;
            } else {
                r->end = pos;
                r->next = pos < len ? pos + 1 : E200_NO_ROW;
                r->ends_line = true;
            }
            return;
        }
        size_t nx;
        uint32_t cp = e200_buf_decode(b, pos, &nx);
        int w = char_cells(v->font, cp, col);
        bool wide = (w == 2 && cp != '\t');
        if (pos > start && may_part(prev, prev_wide, cp, wide)) {
            cut = pos;
            /* A break: before or after a full-width character, or after a
             * space. */
            if (wide || prev_wide || prev == ' ' || prev == '\t') brk = pos;
        }
        if (col + w > cols && pos > start) {
            r->end = brk > start ? brk : cut > start ? cut : pos;
            r->next = r->end;
            r->ends_line = false;
            return;
        }
        col += w;
        pos = nx;
        prev = cp;
        prev_wide = wide;
    }
}

/* The row after r, which must have one. out may be r. */
static void row_next(const e200_editor *e, const e200_edit_view *v, const e200_row *r,
                     e200_row *out)
{
    size_t next = r->next, ls = r->ends_line ? r->next : r->line_start;
    row_at(e, v, next, ls, out);
}

void e200_editor_row_from(const e200_editor *e, const e200_edit_view *v, size_t start,
                          e200_row *r)
{
    /* Only a note's rows can hang, so only then is the line's start needed. */
    size_t ls = e->markdown ? e200_buf_line_start(&e->buf, start) : start;
    row_at(e, v, start, ls, r);
}

void e200_editor_row_of(const e200_editor *e, const e200_edit_view *v, size_t pos, e200_row *r)
{
    size_t len = e200_buf_len(&e->buf);
    if (pos > len) pos = len;
    size_t s = e200_buf_line_start(&e->buf, pos);
    row_at(e, v, s, s, r);
    while (!r->ends_line && pos >= r->end) row_next(e, v, r, r);
}

/* The row before the one starting at `start`. Returns false at the top. */
static bool row_before(const e200_editor *e, const e200_edit_view *v, size_t start, e200_row *r)
{
    if (start == 0) return false;
    size_t ls = e200_buf_line_start(&e->buf, start);
    if (ls == start) {
        /* First row of its line: take the last row of the previous line. */
        size_t s = e200_buf_line_start(&e->buf, start - 1);
        row_at(e, v, s, s, r);
        while (!r->ends_line) row_next(e, v, r, r);
        return true;
    }
    row_at(e, v, ls, ls, r);
    while (r->next != start && !r->ends_line) row_next(e, v, r, r);
    return true;
}

static int col_in_row(const e200_editor *e, const e200_edit_view *v, const e200_row *r,
                      size_t pos)
{
    int col = r->indent;
    size_t p = r->start;
    while (p < pos && p < r->end) {
        size_t nx;
        uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
        col += char_cells(v->font, cp, col);
        p = nx;
    }
    return col;
}

/* The position in row r whose cell range contains column `goal`, or the
 * last position of the row if the row is shorter. */
static size_t pos_at_col(const e200_editor *e, const e200_edit_view *v, const e200_row *r,
                         int goal)
{
    int col = r->indent;
    size_t p = r->start, last = r->start;
    while (p < r->end) {
        size_t nx;
        uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
        int w = char_cells(v->font, cp, col);
        if (col + w > goal) return p;
        col += w;
        last = p;
        p = nx;
    }
    /* Past the last character. On a wrapped row that position belongs to the
     * next row, so stay on the last character instead. */
    return r->ends_line ? r->end : last;
}

/* ---- Cursor and selection ----------------------------------------------- */

bool e200_editor_selection(const e200_editor *e, size_t *from, size_t *to)
{
    if (!e->selecting || e->anchor == e->cursor) return false;
    size_t a = e->anchor < e->cursor ? e->anchor : e->cursor;
    size_t b = e->anchor < e->cursor ? e->cursor : e->anchor;
    if (from) *from = a;
    if (to) *to = b;
    return true;
}

void e200_editor_select_all(e200_editor *e)
{
    e->anchor = 0;
    e->cursor = e200_buf_len(&e->buf);
    e->selecting = true;
    e->goal_col = -1;
    e->typing_run = false;
}

static void move_rows(e200_editor *e, const e200_edit_view *v, int count)
{
    e200_row r;
    e200_editor_row_of(e, v, e->cursor, &r);
    if (e->goal_col < 0) e->goal_col = col_in_row(e, v, &r, e->cursor);
    for (; count < 0; count++) {
        e200_row up;
        if (!row_before(e, v, r.start, &up)) break;
        r = up;
    }
    for (; count > 0; count--) {
        if (r.next == E200_NO_ROW) break;
        row_next(e, v, &r, &r);
    }
    e->cursor = pos_at_col(e, v, &r, e->goal_col);
}

/* What a character is to word movement: 0 a space or punctuation, which
 * words are not made of; else its kind of word. */
static int word_class(uint32_t cp)
{
    if (cp == 0x3005 || (cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF))
        return 2; /* kanji */
    if (cp >= 0x3041 && cp <= 0x309F) return 3; /* hiragana */
    if ((cp >= 0x30A1 && cp <= 0x30FF) || (cp >= 0xFF66 && cp <= 0xFF9F)) return 4; /* katakana */
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
        cp == '_' || (cp >= 0xC0 && cp < 0x3000) || (cp >= 0xFF10 && cp <= 0xFF5A))
        return 1; /* letters and digits, Latin and full-width */
    return 0;
}

static int class_at(const e200_buf *b, size_t pos)
{
    size_t nx;
    return word_class(e200_buf_decode(b, pos, &nx));
}

/* The start of the next word, or of the next line. */
static size_t word_right(const e200_buf *b, size_t pos)
{
    size_t len = e200_buf_len(b);
    if (pos >= len) return len;
    if (e200_buf_at(b, pos) == '\n') return pos + 1;
    int k = class_at(b, pos);
    if (k) /* past the rest of this word */
        while (pos < len && e200_buf_at(b, pos) != '\n' && class_at(b, pos) == k)
            pos = e200_buf_next(b, pos);
    while (pos < len && e200_buf_at(b, pos) != '\n' && class_at(b, pos) == 0)
        pos = e200_buf_next(b, pos);
    /* A line that ends in spaces: on to the start of the next one. */
    if (pos < len && e200_buf_at(b, pos) == '\n') pos++;
    return pos;
}

/* The start of this word, or of the one before, or of this line. */
static size_t word_left(const e200_buf *b, size_t pos)
{
    if (pos == 0) return 0;
    size_t p = e200_buf_prev(b, pos);
    if (e200_buf_at(b, p) == '\n') {
        /* At the start of a line: to the last word of the one before. */
        pos = p;
        if (pos == 0) return 0;
        p = e200_buf_prev(b, pos);
    }
    while (p > 0 && e200_buf_at(b, p) != '\n' && class_at(b, p) == 0) {
        pos = p;
        p = e200_buf_prev(b, p);
    }
    if (e200_buf_at(b, p) == '\n') return pos;
    int k = class_at(b, p);
    if (k == 0) return p; /* only spaces and signs back to the start */
    pos = p;
    while (pos > 0) {
        p = e200_buf_prev(b, pos);
        if (e200_buf_at(b, p) == '\n' || class_at(b, p) != k) break;
        pos = p;
    }
    return pos;
}

void e200_editor_move(e200_editor *e, const e200_edit_view *v, e200_move m, bool extend)
{
    if (extend) {
        if (!e->selecting) {
            e->anchor = e->cursor;
            e->selecting = true;
        }
    } else {
        e->selecting = false;
    }
    e->typing_run = false;

    int page = v->rows > 1 ? v->rows - 1 : 1;
    switch (m) {
    case E200_MOVE_LEFT: e->cursor = e200_buf_prev(&e->buf, e->cursor); break;
    case E200_MOVE_RIGHT: e->cursor = e200_buf_next(&e->buf, e->cursor); break;
    case E200_MOVE_LINE_START: e->cursor = e200_buf_line_start(&e->buf, e->cursor); break;
    case E200_MOVE_LINE_END: e->cursor = e200_buf_line_end(&e->buf, e->cursor); break;
    case E200_MOVE_DOC_START: e->cursor = 0; break;
    case E200_MOVE_DOC_END: e->cursor = e200_buf_len(&e->buf); break;
    case E200_MOVE_UP: move_rows(e, v, -1); return;
    case E200_MOVE_DOWN: move_rows(e, v, 1); return;
    case E200_MOVE_PAGE_UP: move_rows(e, v, -page); return;
    case E200_MOVE_PAGE_DOWN: move_rows(e, v, page); return;
    case E200_MOVE_WORD_LEFT: e->cursor = word_left(&e->buf, e->cursor); break;
    case E200_MOVE_WORD_RIGHT: e->cursor = word_right(&e->buf, e->cursor); break;
    }
    e->goal_col = -1; /* horizontal moves forget the remembered column */
}

void e200_editor_position(const e200_editor *e, const e200_font *font, size_t *line, int *col)
{
    size_t ls = e200_buf_line_start(&e->buf, e->cursor);
    if (line) *line = e200_buf_count(&e->buf, 0, e->cursor, '\n') + 1;
    if (col) {
        int c = 0;
        size_t p = ls;
        while (p < e->cursor) {
            size_t nx;
            uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
            c += char_cells(font, cp, c);
            p = nx;
        }
        *col = c + 1;
    }
}

/* ---- Editing ------------------------------------------------------------ */

/* Record an edit on the undo stack. Takes ownership of text on success. */
static bool record(e200_editor *e, unsigned char kind, size_t pos, char *text, size_t len,
                   size_t cursor_before, unsigned group)
{
    if (!stack_reserve(&e->undo)) return false;
    e->undo.recs[e->undo.count++] = (e200_undo_rec){kind, pos, text, len, cursor_before, group};
    e->undo.bytes += len;
    stack_clear(&e->redo);
    return true;
}

/* Delete [pos, pos + n) as part of `group`. */
static bool do_delete(e200_editor *e, size_t pos, size_t n, unsigned group)
{
    if (n == 0) return true;
    char *text = malloc(n);
    if (!text) return false;
    e200_buf_copy(&e->buf, pos, n, text);
    if (!record(e, 1, pos, text, n, e->cursor, group)) {
        free(text);
        return false;
    }
    e200_buf_delete(&e->buf, pos, n);
    e->cursor = pos;
    e->modified = true;
    e->edits++;
    return true;
}

static bool do_insert(e200_editor *e, size_t pos, const char *bytes, size_t n, unsigned group)
{
    if (n == 0) return true;
    char *text = malloc(n);
    if (!text) return false;
    memcpy(text, bytes, n);
    if (!stack_reserve(&e->undo)) {
        free(text);
        return false;
    }
    if (!e200_buf_insert(&e->buf, pos, bytes, n)) {
        free(text);
        return false;
    }
    record(e, 0, pos, text, n, e->cursor, group); /* cannot fail: space reserved */
    e->cursor = pos + n;
    e->modified = true;
    e->edits++;
    return true;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n';
}

/* Try to add typed text to the previous undo record, so that a run of
 * typing undoes as one step. Runs end at word boundaries. */
static bool merge_typing(e200_editor *e, const char *bytes, size_t n)
{
    if (!e->typing_run || e->undo.count == 0) return false;
    e200_undo_rec *r = &e->undo.recs[e->undo.count - 1];
    if (r->kind != 0 || r->pos + r->len != e->cursor) return false;
    if (r->len + n > TYPING_RUN_MAX) return false;
    if (bytes[0] == '\n' || r->text[r->len - 1] == '\n') return false;
    if (is_space(bytes[0]) && !is_space(r->text[r->len - 1])) return false;

    char *text = realloc(r->text, r->len + n);
    if (!text) return false;
    r->text = text;
    if (!e200_buf_insert(&e->buf, e->cursor, bytes, n)) return false;
    memcpy(r->text + r->len, bytes, n);
    r->len += n;
    e->undo.bytes += n;
    stack_clear(&e->redo);
    e->cursor += n;
    e->modified = true;
    e->edits++;
    return true;
}

static void after_edit(e200_editor *e)
{
    e->selecting = false;
    e->goal_col = -1;
    stack_trim(&e->undo);
}

bool e200_editor_insert(e200_editor *e, const char *utf8, size_t n)
{
    if (n == 0) return true;
    size_t from, to;
    bool had_selection = e200_editor_selection(e, &from, &to);
    if (!had_selection && merge_typing(e, utf8, n)) {
        after_edit(e);
        return true;
    }
    unsigned group = ++e->group_counter;
    if (had_selection && !do_delete(e, from, to - from, group)) return false;
    if (!do_insert(e, e->cursor, utf8, n, group)) {
        /* Put back what the selection delete removed. */
        if (had_selection) e200_editor_undo(e);
        return false;
    }
    e->typing_run = !had_selection;
    after_edit(e);
    return true;
}

unsigned e200_editor_begin_step(e200_editor *e)
{
    e->typing_run = false;
    return ++e->group_counter;
}

bool e200_editor_insert_at(e200_editor *e, unsigned step, size_t pos, const char *utf8,
                           size_t n)
{
    if (pos > e200_buf_len(&e->buf) || !do_insert(e, pos, utf8, n, step)) return false;
    after_edit(e);
    return true;
}

bool e200_editor_delete_at(e200_editor *e, unsigned step, size_t pos, size_t n)
{
    if (pos + n > e200_buf_len(&e->buf) || !do_delete(e, pos, n, step)) return false;
    after_edit(e);
    return true;
}

bool e200_editor_overwrite(e200_editor *e, const char *utf8, size_t n)
{
    size_t c = e->cursor;
    if (n == 0) return true;
    if (e200_editor_selection(e, NULL, NULL)) return e200_editor_insert(e, utf8, n);
    /* Past the line's end it adds, in the same run. */
    size_t next = c == e200_buf_line_end(&e->buf, c) ? c : e200_buf_next(&e->buf, c);
    /* The run goes on while nothing else was done since and the cursor is
     * where the last one left it; a space after a word starts a new step. */
    bool merge = e->undo.count > 0 && e->undo.recs[e->undo.count - 1].group == e->over_group &&
                 e->over_at == c && !(utf8[0] == ' ' && c > 0 && e200_buf_at(&e->buf, c - 1) != ' ');
    e->typing_run = false;
    unsigned group = merge ? e->over_group : ++e->group_counter;
    size_t undo_before = e->undo.count;
    if (!do_delete(e, c, next - c, group)) return false;
    if (!do_insert(e, c, utf8, n, group)) {
        /* Put back the character: the delete is the newest record. */
        if (e->undo.count > undo_before) {
            e200_undo_rec r = e->undo.recs[--e->undo.count];
            e200_buf_insert(&e->buf, r.pos, r.text, r.len);
            e->undo.bytes -= r.len;
            free(r.text);
            e->cursor = c;
        }
        return false;
    }
    e->over_group = group;
    e->over_at = e->cursor;
    after_edit(e);
    return true;
}

static bool delete_range_or_char(e200_editor *e, bool forward)
{
    size_t from, to;
    if (!e200_editor_selection(e, &from, &to)) {
        if (forward) {
            from = e->cursor;
            to = e200_buf_next(&e->buf, e->cursor);
        } else {
            from = e200_buf_prev(&e->buf, e->cursor);
            to = e->cursor;
        }
    }
    e->typing_run = false;
    if (from == to) {
        e->selecting = false;
        return true;
    }
    if (!do_delete(e, from, to - from, ++e->group_counter)) return false;
    after_edit(e);
    return true;
}

bool e200_editor_backspace(e200_editor *e)
{
    return delete_range_or_char(e, false);
}

bool e200_editor_delete(e200_editor *e)
{
    return delete_range_or_char(e, true);
}

/* Move the newest group from one stack to the other, applying each record
 * with `invert` deciding the direction. */
static bool replay(e200_editor *e, e200_undo_stack *from, e200_undo_stack *to, bool invert)
{
    if (from->count == 0) return false;
    unsigned group = from->recs[from->count - 1].group;
    while (from->count > 0 && from->recs[from->count - 1].group == group) {
        e200_undo_rec r = from->recs[from->count - 1];
        if (!stack_reserve(to)) return false;
        bool remove = invert ? (r.kind == 0) : (r.kind == 1);
        if (remove) {
            e200_buf_delete(&e->buf, r.pos, r.len);
            e->cursor = invert ? r.cursor_before : r.pos;
        } else {
            if (!e200_buf_insert(&e->buf, r.pos, r.text, r.len)) return false;
            e->cursor = invert ? r.cursor_before : r.pos + r.len;
        }
        from->count--;
        from->bytes -= r.len;
        to->recs[to->count++] = r;
        to->bytes += r.len;
    }
    e->selecting = false;
    e->goal_col = -1;
    e->typing_run = false;
    e->modified = true;
    return true;
}

bool e200_editor_undo(e200_editor *e)
{
    return replay(e, &e->undo, &e->redo, true);
}

bool e200_editor_redo(e200_editor *e)
{
    return replay(e, &e->redo, &e->undo, false);
}

bool e200_editor_copy(e200_editor *e)
{
    size_t from, to;
    if (!e200_editor_selection(e, &from, &to)) return false;
    char *clip = malloc(to - from);
    if (!clip) return false;
    e200_buf_copy(&e->buf, from, to - from, clip);
    free(e->clip);
    e->clip = clip;
    e->clip_len = to - from;
    return true;
}

bool e200_editor_cut(e200_editor *e)
{
    if (!e200_editor_copy(e)) return false;
    return delete_range_or_char(e, false);
}

bool e200_editor_paste(e200_editor *e)
{
    if (!e->clip || e->clip_len == 0) return true;
    e->typing_run = false;
    bool ok = e200_editor_insert(e, e->clip, e->clip_len);
    e->typing_run = false;
    return ok;
}

/* ---- View --------------------------------------------------------------- */

void e200_editor_scroll_to_cursor(e200_editor *e, const e200_edit_view *v)
{
    size_t len = e200_buf_len(&e->buf);
    if (e->cursor > len) e->cursor = len;
    if (e->top > len) e->top = len;

    /* After an edit or a resize, top may no longer be a row start. */
    e200_row r, cr;
    e200_editor_row_of(e, v, e->top, &r);
    e->top = r.start;

    e200_editor_row_of(e, v, e->cursor, &cr);
    if (cr.start < e->top) {
        e->top = cr.start;
        return;
    }
    int rows = v->rows > 0 ? v->rows : 1;
    for (int i = 0; i < rows; i++) {
        if (r.start == cr.start) return; /* already visible */
        if (r.next == E200_NO_ROW) return;
        row_next(e, v, &r, &r);
    }
    /* Below the window: make the cursor's row the last visible one. */
    e->top = cr.start;
    for (int i = 0; i < rows - 1; i++) {
        e200_row up;
        if (!row_before(e, v, e->top, &up)) break;
        e->top = up.start;
    }
}

/* Lines longer than this are drawn without Markdown styling. */
#define STYLE_MAX_LINE 16384

/* Whether position line_start lies inside a fenced code block, found by
 * counting the fence lines above it. */
static bool fenced_before(const e200_editor *e, size_t line_start)
{
    bool fenced = false;
    size_t p = 0;
    while (p < line_start) {
        char head[8];
        size_t end = e200_buf_line_end(&e->buf, p);
        size_t n = e200_buf_copy(&e->buf, p, end - p < sizeof head ? end - p : sizeof head, head);
        if (e200_md_is_fence(head, n)) fenced = !fenced;
        p = end + 1;
    }
    return fenced;
}

/* Styling state carried down the screen while drawing. */
typedef struct {
    char *scratch;      /* line text followed by its attributes */
    size_t scratch_cap;
    const uint8_t *attrs; /* attributes of the current line, or NULL */
    size_t line_start;
    bool fenced;        /* inside a fenced block before the current line */
    bool line_is_fence;
} style_state;

static void style_line(const e200_editor *e, style_state *st, size_t line_start)
{
    size_t end = e200_buf_line_end(&e->buf, line_start);
    size_t len = end - line_start;
    st->line_start = line_start;
    st->attrs = NULL;

    char head[8];
    size_t n = e200_buf_copy(&e->buf, line_start, len < sizeof head ? len : sizeof head, head);
    st->line_is_fence = e200_md_is_fence(head, n);
    if (len == 0 || len > STYLE_MAX_LINE) return;

    if (st->scratch_cap < len * 2) {
        char *p = realloc(st->scratch, len * 2);
        if (!p) return; /* draw this line plain */
        st->scratch = p;
        st->scratch_cap = len * 2;
    }
    e200_buf_copy(&e->buf, line_start, len, st->scratch);
    uint8_t *attrs = (uint8_t *)st->scratch + len;
    e200_md_style_line(st->scratch, len, st->fenced || st->line_is_fence, attrs);
    st->attrs = attrs;
}

/* A pilcrow drawn into one cell: the fonts' own is two cells wide. It
 * flips the pixels, so it shows on a selected (inverse) cell as well. */
static void draw_pilcrow(const e200_grid *g, int col, int row)
{
    e200_rect c = e200_grid_rect(g, col, row, 1, 1);
    int16_t top = (int16_t)(c.y + c.h / 6), bottom = (int16_t)(c.y + c.h - c.h / 6);
    int16_t stem = (int16_t)(c.x + c.w / 2), bowl_h = (int16_t)((bottom - top) / 3 + 1);
    int16_t left = (int16_t)(c.x + 1);
    if (stem - left < 1) stem = (int16_t)(left + 1);
    e200_rect bowl = {left, top, (int16_t)(stem - left), bowl_h};
    e200_rect s1 = {stem, top, 1, (int16_t)(bottom - top)};
    /* Black, on white or on the selection's light grey. */
    e200_fb_fill_rect(g->fb, bowl, E200_BLACK);
    e200_fb_fill_rect(g->fb, s1, E200_BLACK);
    if (c.w >= 6) {
        e200_rect s2 = {(int16_t)(stem + 2), top, 1, (int16_t)(bottom - top)};
        e200_rect cap = {(int16_t)(stem + 1), top, 1, 1};
        e200_fb_fill_rect(g->fb, s2, E200_BLACK);
        e200_fb_fill_rect(g->fb, cap, E200_BLACK);
    }
}

/* One character of a row as it is to be drawn. */
typedef struct {
    uint32_t cp; /* '\t' for a tab, which is drawn as blank cells */
    uint8_t w, attrs;
} row_item;

static void draw_items(const e200_grid *g, int col, int row, const row_item *it, int n)
{
    for (int i = 0; i < n; i++) {
        if (it[i].cp == '\t')
            e200_grid_fill(g, col, row, it[i].w, 1, it[i].attrs);
        else
            e200_grid_put_char(g, col, row, it[i].cp, it[i].w, it[i].attrs);
        col += it[i].w;
    }
}

static uint64_t mix(uint64_t h, uint64_t v)
{
    return (h ^ v) * 1099511628211ull;
}

void e200_rowcache_free(e200_rowcache *c)
{
    if (!c) return;
    free(c->pixels);
    free(c->keys);
    free(c->stamps);
    memset(c, 0, sizeof *c);
}

/* Make the cache fit rows of this span and height in fb's format, with
 * room for `slots` rows; it is emptied when they change. False if memory
 * ran out. */
static bool cache_fit(e200_rowcache *c, const e200_fb *fb, e200_rect row, int slots)
{
    size_t slot_bytes = e200_fb_area_bytes(fb, row.x, row.w, row.h);
    if (c->pixels && c->x0 == row.x && c->x1 == row.x + row.w && c->cell_h == row.h &&
        c->slot_bytes == slot_bytes && c->slots >= slots)
        return true;
    unsigned long hits = c->hits, misses = c->misses;
    e200_rowcache_free(c);
    c->hits = hits;
    c->misses = misses;
    if (row.w <= 0 || row.h <= 0 || slots <= 0) return false;
    c->x0 = row.x;
    c->x1 = row.x + row.w;
    c->cell_h = row.h;
    c->slot_bytes = slot_bytes;
    c->pixels = malloc(c->slot_bytes * (size_t)slots);
    c->keys = calloc((size_t)slots, sizeof *c->keys);
    c->stamps = calloc((size_t)slots, sizeof *c->stamps);
    if (!c->pixels || !c->keys || !c->stamps) {
        e200_rowcache_free(c);
        c->hits = hits;
        c->misses = misses;
        return false;
    }
    c->slots = slots;
    return true;
}

/* Copy one row's pixels between the frame (at row.y) and a slot. */
static void cache_copy(const e200_rowcache *c, e200_fb *fb, int y, uint8_t *slot, bool to_frame)
{
    e200_rect r = {(int16_t)c->x0, (int16_t)y, (int16_t)(c->x1 - c->x0), (int16_t)c->cell_h};
    if (to_frame)
        e200_fb_restore(fb, r, slot);
    else
        e200_fb_save(fb, r, slot);
}

/* The slot holding `key`, or NULL. */
static uint8_t *cache_find(e200_rowcache *c, uint64_t key)
{
    for (int i = 0; i < c->slots; i++)
        if (c->keys[i] == key) {
            c->stamps[i] = c->draws;
            return c->pixels + (size_t)i * c->slot_bytes;
        }
    return NULL;
}

/* A slot for a new row: an empty one, else the one used longest ago. */
static uint8_t *cache_take(e200_rowcache *c, uint64_t key)
{
    int pick = 0;
    for (int i = 0; i < c->slots; i++) {
        if (c->keys[i] == 0) {
            pick = i;
            break;
        }
        if (c->stamps[i] < c->stamps[pick]) pick = i;
    }
    c->keys[pick] = key;
    c->stamps[pick] = c->draws;
    return c->pixels + (size_t)pick * c->slot_bytes;
}

void e200_editor_draw(const e200_editor *e, const e200_grid *g, e200_region region)
{
    e200_edit_view v = {g->font, region.cols, region.rows};
    size_t len = e200_buf_len(&e->buf);
    size_t sel_from = 0, sel_to = 0;
    bool has_sel = e200_editor_selection(e, &sel_from, &sel_to);

    e200_grid_fill(g, region.col, region.row, region.cols, region.rows, E200_ATTR_NORMAL);

    bool cursor_seen = false;
    int cursor_col = 0, cursor_row = 0, cursor_w = 1;

    /* A row holds at most one character more than its cells (one too wide
     * for a row of its own). */
    int cap = region.cols + 2;
    row_item *items = malloc((size_t)cap * sizeof *items);
    if (!items) return;
    e200_rowcache *cache = e->rows;
    if (cache) {
        e200_rect span = e200_grid_rect(g, region.col, region.row, region.cols, 1);
        if (cache_fit(cache, g->fb, span, 2 * region.rows + 2))
            cache->draws++;
        else
            cache = NULL;
    }

    e200_row r;
    e200_editor_row_from(e, &v, e->top <= len ? e->top : len, &r);

    style_state st = {0};
    bool new_line = true; /* the next row starts a logical line to style */
    if (e->markdown) {
        size_t ls = e200_buf_line_start(&e->buf, r.start);
        st.fenced = fenced_before(e, ls);
        style_line(e, &st, ls);
        new_line = false;
    }

    for (int y = 0; y < region.rows; y++) {
        if (e->markdown && new_line) {
            if (st.line_is_fence) st.fenced = !st.fenced;
            style_line(e, &st, r.start);
            new_line = false;
        }
        int col = r.indent, n = 0;
        size_t p = r.start;
        while (p < r.end && n < cap) {
            size_t nx;
            uint32_t cp = e200_buf_decode(&e->buf, p, &nx);
            int w = char_cells(g->font, cp, col);
            bool selected = has_sel && p >= sel_from && p < sel_to;
            /* The selection is light grey behind black text (ADR-0006). */
            unsigned attrs = selected ? E200_ATTR_SHADED : E200_ATTR_NORMAL;
            if (cp != '\t') {
                if (st.attrs) attrs |= st.attrs[p - st.line_start];
                /* A suggestion is dark grey and takes no other styling. In
                 * a font under 12 dots dimmed text is drawn plain (grid.c),
                 * so there it is underlined instead. */
                if (p > e->cursor && p - e->cursor < e->ghost_len)
                    attrs = g->font->cell_h >= 12 ? E200_ATTR_DIM : E200_ATTR_UNDERLINE;
                else if (p == e->cursor && e->ghost_len > 0)
                    attrs = E200_ATTR_NORMAL; /* under the cursor block: keep it legible */
                /* Text being composed is underlined, the phrase in focus
                 * inverse; neither takes Markdown styling. */
                if (p >= e->pre_from && p < e->pre_to)
                    attrs = (p >= e->pre_focus_from && p < e->pre_focus_to)
                                ? E200_ATTR_INVERSE
                                : E200_ATTR_UNDERLINE;
                if (cp < 0x20 || cp == 0x7F) cp = E200_REPLACEMENT_CHAR;
            }
            items[n++] = (row_item){cp, (uint8_t)w, (uint8_t)attrs};
            if (p == e->cursor) {
                cursor_seen = true;
                cursor_col = col;
                cursor_row = y;
                cursor_w = w;
            }
            col += w;
            p = nx;
        }
        /* A selected line end is one light-grey cell; Ctrl Characters puts
         * a pilcrow there. */
        bool end_selected = false, pilcrow = false;
        if (r.ends_line) {
            end_selected = has_sel && r.end >= sel_from && r.end < sel_to && col < region.cols;
            pilcrow = e->show_ends && r.end < len && col < region.cols;
            if (e->cursor == r.end) {
                cursor_seen = true;
                cursor_col = col;
                cursor_row = y;
                cursor_w = 1;
            }
            new_line = true;
        }

        int py = e200_grid_rect(g, region.col, region.row + y, 1, 1).y;
        uint64_t key = 0;
        uint8_t *slot = NULL;
        if (cache) {
            key = mix(mix(mix(14695981039346656037ull, (uintptr_t)g->font), (uint64_t)r.indent),
                      (uint64_t)n | (uint64_t)end_selected << 32 | (uint64_t)pilcrow << 33);
            for (int i = 0; i < n; i++)
                key = mix(key, (uint64_t)items[i].cp | (uint64_t)items[i].w << 32 |
                                   (uint64_t)items[i].attrs << 40);
            if (key == 0) key = 1;
            slot = cache_find(cache, key);
        }
        if (slot) {
            cache_copy(cache, g->fb, py, slot, true);
            cache->hits++;
        } else {
            draw_items(g, region.col + r.indent, region.row + y, items, n);
            if (end_selected)
                e200_grid_fill(g, region.col + col, region.row + y, 1, 1, E200_ATTR_SHADED);
            if (pilcrow) draw_pilcrow(g, region.col + col, region.row + y);
            if (cache) {
                cache_copy(cache, g->fb, py, cache_take(cache, key), false);
                cache->misses++;
            }
        }
        if (r.next == E200_NO_ROW) break;
        row_next(e, &v, &r, &r);
    }
    free(st.scratch);
    free(items);

    if (cursor_seen && cursor_col < region.cols && !e->no_cursor) {
        if (cursor_col + cursor_w > region.cols) cursor_w = region.cols - cursor_col;
        e200_rect cell = e200_grid_rect(g, region.col + cursor_col, region.row + cursor_row,
                                        cursor_w, 1);
        /* A block cursor would be indistinguishable from the end of a
         * selection, so while selecting the cursor is a thin bar. */
        if (has_sel) cell.w = 2;
        e200_fb_invert_rect(g->fb, cell);
    }
}

/* ---- Search ------------------------------------------------------------- */

static char fold(char c, bool case_sensitive)
{
    return !case_sensitive && c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

static bool match_at(const e200_buf *b, size_t pos, const char *pat, size_t n, bool cs)
{
    for (size_t i = 0; i < n; i++)
        if (fold(e200_buf_at(b, pos + i), cs) != fold(pat[i], cs)) return false;
    return true;
}

bool e200_editor_find(const e200_editor *e, const char *pat, size_t n, size_t from,
                      bool backward, bool case_sensitive, size_t *at)
{
    const e200_buf *b = &e->buf;
    size_t len = e200_buf_len(b);
    if (n == 0 || n > len) return false;
    size_t last = len - n; /* the last place a match can start */
    if (!backward) {
        for (size_t p = from; p <= last; p++) {
            if (match_at(b, p, pat, n, case_sensitive)) {
                *at = p;
                return true;
            }
        }
        return false;
    }
    size_t p = from > last + 1 ? last + 1 : from;
    while (p > 0) {
        p--;
        if (match_at(b, p, pat, n, case_sensitive)) {
            *at = p;
            return true;
        }
    }
    return false;
}
