/* A conversation with Hermes as Markdown (step 14, the AI Editor): what the
 * conversation pane shows, and the copy saved as a note.
 *
 * The transcript is turns:
 *
 *   **You** 10:41
 *
 *   > ideas.md:12
 *   >
 *   > the quoted text
 *
 *   the question
 *
 *   **Hermes** 10:41
 *
 *   the answer
 *
 * It grows only at its end while a conversation goes on. In memory it is
 * cut from the front, a whole turn at a time, once it passes
 * E200_CHATLOG_SHOW_MAX, but only turns already saved go: the saved copy
 * keeps them all.
 *
 * The copy is ROOT/chat/YYYY-MM-DD HHMM title.md (the time the
 * conversation started, the title from its first question), written
 * through safefile.c whenever the caller saves (after each answer):
 *
 *   ---
 *   type: esp200-chat
 *   conversation: 0190f3a2-...
 *   hermes_session: 20261201_104100_abcd
 *   started: 2026-12-01T10:41:00+09:00
 *   ---
 *
 *   # title
 *
 *   Continue on Discord: `/resume --all 20261201_104100_abcd`
 *
 *   **You** 10:41
 *   ...
 *
 * A save writes the head afresh, then the turns already in the file (from
 * its first turn line on, edits made to them in the editor included), then
 * the turns not yet saved. Opening such a note again (e200_chatlog_load)
 * picks the conversation up: its IDs, title, file and the last turns.
 *
 * The caller passes the times (seconds since 1970, UTC; 0 when the clock
 * is not set) and they are shown in local time (TZ). Nothing here uses the
 * network or threads. */
#ifndef E200_CHATLOG_H
#define E200_CHATLOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/chat.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_CHATLOG_DIR "chat"
#define E200_CHATLOG_TYPE "esp200-chat"
/* Most of the transcript kept in memory, beyond the turns not yet saved. */
#define E200_CHATLOG_SHOW_MAX (64 * 1024)
/* Most bytes of a title (from the first question). */
#define E200_CHATLOG_TITLE_MAX 48
#define E200_CHATLOG_PATH_MAX 512

typedef struct e200_chatlog e200_chatlog;

/* A new conversation with this ID (made on the device), started at
 * `started`. NULL if memory ran out. */
e200_chatlog *e200_chatlog_new(const char *conversation, int64_t started);

/* A saved conversation, to continue it. NULL, with why ("not a
 * conversation", "cannot read it", "out of memory") if it is not one. */
e200_chatlog *e200_chatlog_load(const char *path, char *why, size_t why_cap);

void e200_chatlog_free(e200_chatlog *log);

/* A question: a You turn with its quotes and text. Its first one gives the
 * conversation its title. False if memory ran out. */
bool e200_chatlog_ask(e200_chatlog *log, int64_t when, const e200_chat_request *req);

/* Hermes's answer: its turn line, then text as it streams, then its end.
 * When failed, a line says why it stopped (why may be NULL or empty). */
bool e200_chatlog_answer_begin(e200_chatlog *log, int64_t when);
bool e200_chatlog_answer_add(e200_chatlog *log, const char *text, size_t len);
bool e200_chatlog_answer_end(e200_chatlog *log, bool failed, const char *why);

/* The Hermes session the conversation is in (from esp200.session). */
void e200_chatlog_set_session(e200_chatlog *log, const char *session);

/* The transcript held in memory, and how many bytes have been cut from its
 * front so far (it only grows at the end, so a viewer that keeps an
 * absolute offset can add what is new). */
const char *e200_chatlog_text(const e200_chatlog *log, size_t *len, size_t *dropped);

const char *e200_chatlog_conversation(const e200_chatlog *log);
const char *e200_chatlog_session(const e200_chatlog *log); /* "" until known */
const char *e200_chatlog_title(const e200_chatlog *log);   /* "" before a question */
const char *e200_chatlog_path(const e200_chatlog *log);    /* "" before the first save */
/* True if there is something the saved copy does not have yet. */
bool e200_chatlog_dirty(const e200_chatlog *log);

/* Write the copy under root (made at the first save, then the same file).
 * False if it could not be written; the previous copy is then kept. */
bool e200_chatlog_save(e200_chatlog *log, const char *root);

/* ---- Exposed for the tests ------------------------------------------------ */

/* True if text[0..len) starts as a saved conversation does; its IDs into
 * conversation and session (either may be NULL; "" when missing). */
bool e200_chatlog_detect(const char *text, size_t len, char *conversation, size_t conv_cap,
                         char *session, size_t session_cap);

/* The title for a question: its first line, cut at a word to at most
 * E200_CHATLOG_TITLE_MAX bytes, without characters a FAT name refuses. */
void e200_chatlog_make_title(const char *text, size_t len, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
