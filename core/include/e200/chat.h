/* Conversations with Hermes through the Hub (step 14, the AI Editor).
 *
 * The device asks a question and Hermes's answer is streamed back through
 * the Hub, which holds Hermes's key; the contract is in server/hub/README.md
 * ("Conversations with Hermes"). In short:
 *
 *   POST BASE/v1/chat HTTP/1.1
 *   Authorization: Bearer KEY
 *   Content-Type: application/json
 *
 *   {"conversation": "ID", "session": null, "question": "...",
 *    "quotes": [{"path": "ideas.md", "line": 12, "text": "..."}],
 *    "app": "Notes", "where": "ideas.md:12"}
 *
 * answered by 200 and a stream of events until the connection closes:
 * esp200.session first (the session to continue with), esp200.tool while
 * Hermes uses a tool, the text as OpenAI-style chunks, ": keepalive"
 * comments in quiet times, and esp200.end or esp200.error last.
 *
 * All network work happens on a worker thread: the app asks, polls for the
 * text that has arrived, and cancels (Esc), which hangs up on the Hub and so
 * stops Hermes. One question at a time; a newer one replaces the older.
 * Nothing of the question, the answer or the key is logged; with
 * E200_CHAT_TRACE defined (the device build) one "[e200-chat]" line of
 * times and sizes goes to stderr per question.
 *
 * This module allocates memory and uses POSIX threads. */
#ifndef E200_CHAT_H
#define E200_CHAT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Most text kept of one answer; more is dropped and `cut` set. */
#define E200_CHAT_TEXT_MAX 32768
/* Limits of a question, as the Hub's (it refuses more). */
#define E200_CHAT_QUESTION_MAX 16000
#define E200_CHAT_QUOTES_MAX 8
#define E200_CHAT_QUOTED_MAX 32000
/* A session ID, as the Hub accepts it, with its NUL. */
#define E200_CHAT_SESSION_SIZE 129

typedef enum {
    E200_CHAT_IDLE = 0, /* nothing asked, or cancelled */
    E200_CHAT_BUSY,     /* waiting, or part of the answer has arrived */
    E200_CHAT_DONE,     /* the whole answer has arrived */
    E200_CHAT_FAILED
} e200_chat_state;

typedef enum {
    E200_CHAT_OK = 0,
    E200_CHAT_ERR_CONNECT,  /* no connection to the Hub */
    E200_CHAT_ERR_HTTP,     /* the Hub refused; see http_status */
    E200_CHAT_ERR_TIMEOUT,  /* nothing came for too long */
    E200_CHAT_ERR_PROTOCOL, /* not an answer this code understands, or cut off */
    E200_CHAT_ERR_HERMES    /* the stream ended with esp200.error; see why */
} e200_chat_error;

/* Text sent from a note with the question. */
typedef struct {
    const char *path; /* the note's path, or NULL */
    int line;         /* its first line, from 1; 0 for none */
    const char *text;
    size_t len;
} e200_chat_quote;

typedef struct {
    const char *conversation; /* the conversation's ID, made on the device */
    const char *session;      /* NULL or "" for the first question */
    const char *question;     /* may be empty when there are quotes */
    size_t question_len;
    const e200_chat_quote *quotes;
    size_t n_quotes;          /* cut to E200_CHAT_QUOTES_MAX */
    const char *app, *where;  /* what is open; NULL for none */
} e200_chat_request;

/* What is known of the current question. */
typedef struct {
    e200_chat_state state;
    e200_chat_error error;
    int http_status;      /* the Hub's status, 0 until it has come */
    size_t text_len;      /* the whole answer so far, leading blank lines left out */
    bool cut;             /* the answer was longer than E200_CHAT_TEXT_MAX */
    char session[E200_CHAT_SESSION_SIZE]; /* "" until esp200.session came */
    bool new_session;
    unsigned tools;       /* tools Hermes has started for this question */
    char tool[48];        /* the last one's name, and its label */
    char label[96];
    char why[128];        /* for ERR_HERMES, the Hub's words; else empty */
} e200_chat_status;

typedef struct e200_chat e200_chat;

/* Start the worker. Returns NULL if the URL is not http(s), the key is
 * empty or cannot go in a header, or memory or threads ran out. The URL
 * and key are copied. */
e200_chat *e200_chat_new(const char *hub_url, const char *key);

/* Stop. A question in flight is hung up on. */
void e200_chat_free(e200_chat *c);

/* Ask, replacing any question in flight. Returns false if memory ran out
 * or there is no conversation ID. */
bool e200_chat_ask(e200_chat *c, const e200_chat_request *req);

/* Forget the current question and hang up on it (Hermes stops). */
void e200_chat_cancel(e200_chat *c);

/* The state of the current question into *st (may be NULL), and the
 * answer's text from byte `from` on into out (cut to fit, always
 * NUL-terminated; out may be NULL), its length in *len. The text grows
 * only at its end, so a caller keeps what it has and asks from there. */
e200_chat_state e200_chat_poll(e200_chat *c, e200_chat_status *st, size_t from, char *out,
                               size_t cap, size_t *len);

/* True while a question is in flight. */
bool e200_chat_busy(e200_chat *c);

/* With E200_CHAT_TRACE: words the port adds to the end of each trace line,
 * written on the worker (its stack margin, the heap), or NULL for none. */
extern void (*e200_chat_trace_extra)(char *out, size_t cap);

/* ---- Exposed for the tests ------------------------------------------------ */

/* The JSON body for a request, as a string to free(), or NULL. Text that
 * is not valid UTF-8 is made valid; the question and quotes are cut to
 * the Hub's limits on character boundaries. */
char *e200_chat_body(const e200_chat_request *req);

/* How long to wait for the first byte of the answer, and then between
 * bytes (keepalives count), in milliseconds. 120 s and 60 s unless set. */
void e200_chat_set_timeouts(e200_chat *c, unsigned first_ms, unsigned gap_ms);

#ifdef __cplusplus
}
#endif

#endif
