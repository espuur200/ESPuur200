/* Text editor engine: one document, a cursor, a selection, undo history and
 * a soft-wrapped view of it. It knows nothing about files' names, keys or
 * menus; app_editor.c supplies those. */
#ifndef E200_EDITOR_H
#define E200_EDITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/buf.h"
#include "e200/font.h"
#include "e200/grid.h"
#include "e200/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_TAB_WIDTH 4
#define E200_NO_ROW ((size_t)-1)

/* The window the text is wrapped to. */
typedef struct {
    const e200_font *font;
    int cols, rows;
} e200_edit_view;

/* One visual row of wrapped text. */
typedef struct {
    size_t start;   /* first character of the row */
    size_t end;     /* one past the last character shown on the row */
    size_t next;    /* start of the following row, or E200_NO_ROW at the end */
    bool ends_line; /* the row is the last of its logical line */
    size_t line_start; /* start of its logical line (in a note; else the row's start) */
    int indent;     /* blank cells before the text: a wrapped list item or quote
                       goes on under its text, past the marker */
} e200_row;

typedef struct {
    unsigned char kind; /* 0 = insert, 1 = delete */
    size_t pos;
    char *text;
    size_t len;
    size_t cursor_before;
    unsigned group; /* records with the same group undo together */
} e200_undo_rec;

typedef struct {
    e200_undo_rec *recs;
    size_t count, cap, bytes;
} e200_undo_stack;

/* The pixels of rows of text as drawn, so that a row drawn again unchanged
 * is copied back in one piece rather than glyph by glyph: on a large panel
 * a screen of text otherwise takes most of a key's time. Each row is found
 * by a hash of everything that decides its pixels. Owned by whoever sets
 * it on an editor (e200_editor.rows); all zero is an empty cache. */
typedef struct {
    uint8_t *pixels;   /* slots * slot_bytes */
    uint64_t *keys;    /* 0 for an empty slot */
    uint32_t *stamps;  /* the draw each slot was last used in */
    uint32_t draws;
    int slots;
    int x0, x1, cell_h; /* the pixel span and row height the slots hold */
    size_t slot_bytes; /* bytes a row of cells takes (e200_fb_area_bytes) */
    unsigned long hits, misses; /* rows copied and rows drawn, for tests */
} e200_rowcache;

void e200_rowcache_free(e200_rowcache *c);

typedef struct {
    e200_buf buf;
    size_t cursor;
    size_t anchor;   /* other end of the selection */
    bool selecting;
    size_t top;      /* start of the first visible row */
    int goal_col;    /* column kept while moving up and down; -1 when unset */
    bool modified;   /* changed since the last load or save */
    bool crlf;       /* the file used CR LF line ends */
    bool markdown;   /* draw with Markdown styling; set by the owner */
    bool show_ends;  /* draw a pilcrow at each line end (Memo's Ctrl Characters) */
    bool no_cursor;  /* draw no cursor: another window has the keys; set by the owner */
    e200_rowcache *rows; /* rows drawn before, to copy; NULL for none. Set by the owner */
    e200_undo_stack undo, redo;
    unsigned group_counter;
    bool typing_run; /* the last edit was typing that may still be merged */
    unsigned long edits; /* inserts and deletes made so far; undo and redo are not counted */
    size_t ghost_len;    /* bytes after the cursor that are a suggestion and not yet part
                            of the text; drawn dimmed. Set by the owner while drawing. */
    /* Text of the input method that is not part of the document yet: the
     * bytes in [pre_from, pre_to) are drawn underlined, and those in
     * [pre_focus_from, pre_focus_to) inverse. Set by the owner while drawing. */
    size_t pre_from, pre_to, pre_focus_from, pre_focus_to;
    char *clip;
    size_t clip_len;
    /* The last typeover: its undo group and the cursor after it, so that a
     * run of it merges. */
    unsigned over_group;
    size_t over_at;
} e200_editor;

typedef enum {
    E200_MOVE_LEFT,
    E200_MOVE_RIGHT,
    E200_MOVE_UP,
    E200_MOVE_DOWN,
    E200_MOVE_LINE_START, /* start of the logical line (paragraph) */
    E200_MOVE_LINE_END,
    E200_MOVE_DOC_START,
    E200_MOVE_DOC_END,
    E200_MOVE_PAGE_UP,
    E200_MOVE_PAGE_DOWN,
    /* To the start of the next or this word, as Memo's Ctrl+Right and
     * Ctrl+Left: a word is letters and digits, or a run of kanji, of
     * hiragana or of katakana; spaces and punctuation are passed over; a
     * line end is a stop of its own. */
    E200_MOVE_WORD_LEFT,
    E200_MOVE_WORD_RIGHT
} e200_move;

void e200_editor_init(e200_editor *e);
void e200_editor_free(e200_editor *e);

/* Replace the document. Clears the selection and the undo history. */
e200_buf_status e200_editor_load(e200_editor *e, const char *path);
e200_buf_status e200_editor_save(e200_editor *e, const char *path);

/* ---- Editing. Each returns false, changing nothing, if memory ran out. -- */

/* Insert text at the cursor, replacing the selection if there is one. */
bool e200_editor_insert(e200_editor *e, const char *utf8, size_t n);
/* Typeover (Memo's REPLACE): put text in place of the character at the
 * cursor, or add it at the end of a line; a selection is replaced as by
 * insert. A run of it undoes a word at a time, as typing does. */
bool e200_editor_overwrite(e200_editor *e, const char *utf8, size_t n);
/* Delete the selection, or else the character before or after the cursor. */
bool e200_editor_backspace(e200_editor *e);
bool e200_editor_delete(e200_editor *e);

/* Edits anywhere in the text that undo as one step: take a step number,
 * then insert or delete at byte positions (on character boundaries) with
 * it. Each drops the selection and leaves the cursor at the edit; the
 * caller puts the cursor and selection where it wants them afterwards. */
unsigned e200_editor_begin_step(e200_editor *e);
bool e200_editor_insert_at(e200_editor *e, unsigned step, size_t pos, const char *utf8,
                           size_t n);
bool e200_editor_delete_at(e200_editor *e, unsigned step, size_t pos, size_t n);

bool e200_editor_undo(e200_editor *e); /* false if there is nothing to undo */
bool e200_editor_redo(e200_editor *e);

/* The clipboard is private to the editor. Copy and cut return false if
 * nothing is selected or memory ran out. */
bool e200_editor_copy(e200_editor *e);
bool e200_editor_cut(e200_editor *e);
bool e200_editor_paste(e200_editor *e);

/* ---- Search ------------------------------------------------------------- */

/* Look for the n bytes of `pat`: forward, the first match that starts at
 * or after `from`; backward, the last that starts before `from`. ASCII
 * letters match either case unless `case_sensitive`; everything else,
 * Japanese included, matches as it is. Sets *at and returns true when
 * found. */
bool e200_editor_find(const e200_editor *e, const char *pat, size_t n, size_t from,
                      bool backward, bool case_sensitive, size_t *at);

/* ---- Cursor and selection ---------------------------------------------- */

/* Move the cursor. With extend, the selection grows from where the cursor
 * was; without it, any selection is dropped. */
void e200_editor_move(e200_editor *e, const e200_edit_view *v, e200_move m, bool extend);
void e200_editor_select_all(e200_editor *e);

/* The selected range [*from, *to). Returns false if nothing is selected. */
bool e200_editor_selection(const e200_editor *e, size_t *from, size_t *to);

/* Logical line number and cell column of the cursor, both starting at 1. */
void e200_editor_position(const e200_editor *e, const e200_font *font, size_t *line, int *col);

/* ---- View --------------------------------------------------------------- */

/* The row that starts at `start`, which must be a row start. */
void e200_editor_row_from(const e200_editor *e, const e200_edit_view *v, size_t start,
                          e200_row *out);
/* The row that shows position pos. */
void e200_editor_row_of(const e200_editor *e, const e200_edit_view *v, size_t pos,
                        e200_row *out);

/* Scroll the least amount that brings the cursor into the window. */
void e200_editor_scroll_to_cursor(e200_editor *e, const e200_edit_view *v);

/* Draw the window into a region of the grid. Call
 * e200_editor_scroll_to_cursor first. */
void e200_editor_draw(const e200_editor *e, const e200_grid *g, e200_region region);

#ifdef __cplusplus
}
#endif

#endif
