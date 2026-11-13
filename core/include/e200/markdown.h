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
} e200_md_link;

/* Find the link that covers byte offset pos of the line. For a wiki link the
 * target excludes any #heading and |shown part. For an inline link it
 * excludes any title and surrounding angle brackets. */
bool e200_md_link_at(const char *line, size_t len, size_t pos, e200_md_link *out);

#ifdef __cplusplus
}
#endif

#endif
