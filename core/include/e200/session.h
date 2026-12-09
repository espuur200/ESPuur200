/* The editor's session, kept in a file so that it comes back after a
 * restart, a reset, a power cut or deep standby: the note that was open,
 * the cursor, whether Japanese input was on and, while the note has
 * unsaved changes, its whole text. The
 * note itself is changed only by saving; the session's copy of the text is
 * a recovery copy beside it.
 *
 * The file is replaced through safefile.c, so a write that is cut short
 * leaves the previous session. Its format (all numbers decimal, the hash
 * in lower-case hex):
 *
 *     esp200-session 1
 *     note <path of the note relative to the vault root>
 *     cursor <byte offset>
 *     input ja|en
 *     size <Character Size, in dots>
 *     text none
 *
 * or, with unsaved changes, in place of the last line
 *
 *     text <length> <FNV-1a 32-bit hash of the text>
 *     <length bytes of text, as the buffer holds it (LF line ends)>
 *
 * The input line was added 2026-11-25; a file without it reads as English
 * input. The size line was added 2026-12-09; a file without it leaves the
 * size as it is. */
#ifndef E200_SESSION_H
#define E200_SESSION_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/buf.h"
#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char note[E200_PATH_MAX]; /* relative to the vault root */
    size_t cursor;
    bool japanese; /* Japanese input was on */
    int font_px;   /* Character Size, or 0 when the file does not say */
    char *text; /* the unsaved text (malloc'd), or NULL when there was none */
    size_t len;
} e200_session;

typedef enum {
    E200_SESSION_NONE, /* no session file */
    E200_SESSION_OK,
    E200_SESSION_BAD /* the file is there but cannot be read or is damaged */
} e200_session_status;

/* Replace `file` with a session for `note` (relative to the vault root)
 * with the cursor at `cursor`, Japanese input on or off as `japanese`
 * says, Character Size `font_px` (0 to leave it out), and with the
 * contents of `text` when it is not NULL. Returns false if the file could
 * not be written; the previous session is then still there. */
bool e200_session_write(const char *file, const char *note, size_t cursor, bool japanese,
                        int font_px, const e200_buf *text);

/* Read `file` into `out`. On E200_SESSION_OK the caller frees it with
 * e200_session_free; on anything else `out` holds nothing to free. */
e200_session_status e200_session_read(const char *file, e200_session *out);

void e200_session_free(e200_session *s);

#ifdef __cplusplus
}
#endif

#endif
