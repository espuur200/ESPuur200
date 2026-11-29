/* Markdown as the editor needs it: light styling of the source text, and
 * finding the link under the cursor. This is not a Markdown renderer.
 *
 * Everything here works on one logical line at a time. */
#ifndef E200_MARKDOWN_H
#define E200_MARKDOWN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* True if the line opens or closes a fenced code block (``` or ~~~). */
bool e200_md_is_fence(const char *line, size_t len);

/* Fill attrs[0..len) with E200_ATTR_* flags for each byte of the line.
 * in_code says the line lies inside a fenced code block, or is a fence line
 * itself; such lines get no inline styling.
 *
 *   headings         markers dimmed, text bold
 *   **bold** __b__   markers dimmed, text bold
 *   *emph* _emph_    markers dimmed, text underlined
 *   `code`           backticks dimmed, text plain
 *   [[note]]         brackets dimmed, text underlined
 *   [text](target)   brackets dimmed, text underlined, target plain
 *   list, quote and rule markers are dimmed
 */
void e200_md_style_line(const char *line, size_t len, bool in_code, uint8_t *attrs);

typedef enum {
    E200_MD_LINK_WIKI,    /* [[note]], [[note|shown]], [[note#heading]] */
    E200_MD_LINK_INLINE   /* [text](target) */
} e200_md_link_kind;

typedef struct {
    e200_md_link_kind kind;
    size_t start, end;   /* the whole link, brackets included: [start, end) */
    size_t target, target_len; /* the note name or the link destination */
    /* The part after '#' (a heading, or ^ and a block's id), without the
     * '#'; frag_len is 0 when there is none. In a wiki link it stops at
     * '|'. In an inline link it lies inside the target, which keeps it. */
    size_t frag, frag_len;
} e200_md_link;

/* Find the link that covers byte offset pos of the line. For a wiki link the
 * target excludes any #heading and |shown part. For an inline link it
 * excludes any title and surrounding angle brackets. */
bool e200_md_link_at(const char *line, size_t len, size_t pos, e200_md_link *out);

/* The first link that starts at or after byte offset `from`, outside code
 * spans. Returns false when there is none. */
bool e200_md_next_link(const char *line, size_t len, size_t from, e200_md_link *out);

/* If the line is an ATX heading (up to three spaces, one to six '#', then
 * a space or the end), its level, and its text without the markers and the
 * closing '#'s, trimmed; otherwise 0. */
int e200_md_heading(const char *line, size_t len, size_t *text, size_t *text_len);

/* True if a link's #fragment names the heading with this text: the same
 * text ignoring ASCII letter case and the spaces around it, or the
 * heading's GitHub-style anchor (lower case, spaces as '-', punctuation
 * but '-' and '_' left out). The fragment is taken as it is: decode any
 * %XX escapes first. */
bool e200_md_heading_matches(const char *heading, size_t len, const char *frag, size_t frag_len);

/* The start of a quote or list line, as far as the editor's hanging indent
 * and checkboxes go. */
typedef struct {
    bool quote;    /* one or more '>' markers */
    bool item;     /* a list item: "-", "*", "+", "1." or "1)" and a space */
    size_t marker; /* where the item's marker starts (after the indent and quotes) */
    size_t text;   /* where the text starts: after the markers and any box */
    int box;       /* a task box after the marker: 0 none, 1 "[ ]", 2 "[x]" or "[X]" */
    size_t box_at; /* the box's '[' */
} e200_md_block;

/* Read the start of the line. Returns false, with *out zeroed but for
 * `text` (where the leading spaces end), when it is neither a quote nor a
 * list item. */
bool e200_md_block_start(const char *line, size_t len, e200_md_block *out);

#ifdef __cplusplus
}
#endif

#endif
