/* The conversation pane of Notes (step 14, the AI Editor): a conversation
 * with Hermes beside the note, through the Hub (chat.h), kept as a note
 * (chatlog.h).
 *
 * The pane is a title row (Hermes, the session, the state), the transcript
 * and, at its foot, the question being typed. The transcript is text with
 * a cursor that can be moved through and marked as in the editor, but not
 * changed; the question is edited as a note is, Japanese input included.
 * Up on the question's first row goes into the transcript, Down on the
 * transcript's last row back to the question; typing in the transcript
 * types into the question.
 *
 *   F10, Ctrl+Enter  send the question (Enter is a new line in it)
 *   Esc, F9          stop an answer that is arriving
 *
 * Text sent from the note (Ctrl+F2 there) waits with the question as a
 * quote, shown on a row above it (`Quote: ideas.md:12`), and goes with it
 * marked as the owner's draft; Backspace in an empty question drops the
 * last one. Ctrl+F2 in the pane gives the note the marked text, or else
 * the answer under the cursor (from the question, the last answer).
 *
 * Each question is sent with the note's name and line (`where`). Answers
 * stream into the transcript; after each the conversation is saved as
 * chat/YYYY-MM-DD HHMM title.md under the vault. The pane only shows and
 * asks: where it goes on the screen and which keys reach it is Notes'
 * (app_editor.c), and nothing here changes the note.
 *
 * Nothing here blocks: the network is chat.c's worker. */
#ifndef E200_CHATPANE_H
#define E200_CHATPANE_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/chat.h"
#include "e200/chatlog.h"
#include "e200/editor.h"
#include "e200/grid.h"
#include "e200/hal.h"
#include "e200/ime.h"
#include "e200/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Panes side by side from this many columns (each at least 38). */
#define E200_CHATPANE_SPLIT_COLS 77

typedef enum {
    E200_CHATPANE_READY = 0, /* nothing in flight */
    E200_CHATPANE_THINKING,  /* asked; nothing back yet */
    E200_CHATPANE_SEARCHING, /* Hermes is using a tool */
    E200_CHATPANE_ANSWERING, /* the answer is arriving */
    E200_CHATPANE_FAILED     /* the last question failed; `why` says how */
} e200_chatpane_state;

/* What a key did, for Notes. */
typedef enum {
    E200_CHATPANE_KEY_IGNORED = 0, /* not the pane's: Notes takes it */
    E200_CHATPANE_KEY_USED,
    E200_CHATPANE_KEY_LEAVE /* back to the note (Esc with nothing to stop) */
} e200_chatpane_key_result;

/* Text from the note waiting to go with the question. */
typedef struct {
    char path[256]; /* in the vault */
    int line;       /* its first line, from 1 */
    char *text;
    size_t len;
} e200_chatpane_quoted;

typedef struct {
    char root[512]; /* the vault: chat/ goes under it */
    char hub_url[256];
    char hub_key[256];
    int64_t (*unix_time)(void);
    void (*random)(void *buf, size_t n);

    e200_chat *chat;     /* made at the first question */
    e200_chatlog *log;   /* the conversation; made at the first question */
    e200_editor trans;   /* the transcript, a copy of the log's text */
    size_t trans_from;   /* the log's bytes cut before the copy starts */
    e200_editor question;
    e200_ime ime;
    bool in_trans;       /* the cursor is in the transcript */
    bool offline;        /* the network was down at the last tick */
    uint64_t offline_since; /* while an answer arrives: when the network went */

    e200_chatpane_state state;
    char why[48];        /* why the last question failed */
    char tool[48];       /* the tool Hermes is using */
    size_t have;         /* bytes of the answer taken so far */
    bool answer_begun;
    unsigned tools_seen;
    unsigned saves;      /* counts the saves, for Notes to see one */
    e200_chatpane_quoted quotes[E200_CHAT_QUOTES_MAX];
    int n_quotes;
    char msg[32];
    int rows, cols;      /* the last size drawn, for moving by pages */
    bool quote_row;      /* the last draw gave the quotes a row */
    int q_rows;
    const e200_font *font;
} e200_chatpane;

void e200_chatpane_init(e200_chatpane *p, const char *root);
void e200_chatpane_free(e200_chatpane *p);

/* The Hub (copied; an empty URL or key leaves the pane unable to ask), and
 * the clock and random numbers for a conversation's ID. */
void e200_chatpane_set_hub(e200_chatpane *p, const char *url, const char *key);
void e200_chatpane_set_env(e200_chatpane *p, int64_t (*unix_time)(void),
                           void (*random)(void *, size_t));
void e200_chatpane_set_japanese(e200_chatpane *p, e200_kkc *kkc);

/* A key for the pane, with the note's place for a question it sends. */
e200_chatpane_key_result e200_chatpane_key(e200_chatpane *p, const e200_key_event *ev,
                                           const char *where);

/* Let time pass: take what has arrived. online says whether the network
 * is up; an answer arriving is given up as Offline once it has been down
 * for E200_CHATPANE_OFFLINE_MS (a short drop can leave the connection
 * whole). now_ms never goes backwards. True if the pane needs to be drawn
 * again. */
#define E200_CHATPANE_OFFLINE_MS 10000
bool e200_chatpane_tick(e200_chatpane *p, uint64_t now_ms, bool online);

/* True while a question is in flight. */
bool e200_chatpane_busy(const e200_chatpane *p);

/* Draw into a region of the grid. Without focus no cursor is drawn. */
void e200_chatpane_draw(e200_chatpane *p, const e200_grid *g, e200_region r, bool focused);

/* The state in a few words, for the status row ("" when there is none). */
const char *e200_chatpane_status(const e200_chatpane *p);

/* Start a new conversation (the old one is saved first). */
void e200_chatpane_new(e200_chatpane *p);

/* Take up the conversation saved at `path`. False, with why, if it is not
 * one; the current one is kept then. */
bool e200_chatpane_continue(e200_chatpane *p, const char *path, char *why, size_t why_cap);

/* The file the conversation is saved in ("" before the first save). */
const char *e200_chatpane_path(const e200_chatpane *p);

/* Add text from the note as a quote for the next question. False, with a
 * message, when there are already E200_CHAT_QUOTES_MAX or memory ran out. */
bool e200_chatpane_quote(e200_chatpane *p, const char *path, int line, const char *text,
                         size_t len);

/* What Ctrl+F2 gives the note: the text marked in the conversation, or
 * the answer under its cursor, or (from the question) the last answer,
 * without the turn's line and a "Stopped" line. malloc'd, its length in
 * *len; NULL, with a message, when there is none. */
char *e200_chatpane_take(e200_chatpane *p, size_t *len);

/* The question being typed, the conversation it belongs to and whether
 * the pane was shown and had the keys, kept in `file` through safefile.c
 * so that they come back after deep standby or a restart:
 *
 *   esp200-chat-draft 1
 *   shown 0|1
 *   focus 0|1
 *   conversation <the conversation's file, or nothing>
 *   question <length>
 *   <length bytes of the question>
 *
 * An answer arriving is stopped first (and saved as stopped). Quotes
 * waiting are not kept. False if it could not be written. */
bool e200_chatpane_save_draft(e200_chatpane *p, const char *file, bool shown, bool focus);

/* Take the draft back: the conversation continued, the question put in.
 * False if there is none or it cannot be read; *shown and *focus are set
 * from it otherwise. */
bool e200_chatpane_load_draft(e200_chatpane *p, const char *file, bool *shown, bool *focus);

/* Text being composed in the question: the editor's settles it first. */
bool e200_chatpane_composing(const e200_chatpane *p);

#ifdef __cplusplus
}
#endif

#endif
