/* Text completion: ask a chat model for the words that follow the text
 * before the cursor.
 *
 * The request goes to an OpenAI-style chat completions endpoint (OpenRouter
 * by default) and the answer is streamed back. All network work happens on
 * a worker thread, so nothing here blocks the caller: the editor starts a
 * request, polls for the text that has arrived so far, and cancels it when
 * a key is pressed. One connection is kept open between requests, because
 * a TLS handshake is slow on the device.
 *
 * This module allocates memory and uses POSIX threads. */
#ifndef E200_COMPLETE_H
#define E200_COMPLETE_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most text of the note that is sent, counted back from the cursor. */
#define E200_COMPLETE_CONTEXT_MAX 3000
/* Most text kept from one answer. */
#define E200_COMPLETE_TEXT_MAX 1024

typedef enum {
    E200_COMPLETE_IDLE = 0, /* nothing asked, or the request was cancelled */
    E200_COMPLETE_BUSY,     /* waiting for the answer, or part of it has arrived */
    E200_COMPLETE_DONE,     /* the whole answer has arrived */
    E200_COMPLETE_FAILED
} e200_complete_state;

typedef enum {
    E200_COMPLETE_OK = 0,
    E200_COMPLETE_ERR_CONNECT,  /* no connection to the server */
    E200_COMPLETE_ERR_HTTP,     /* the server refused; see the status code */
    E200_COMPLETE_ERR_TIMEOUT,  /* the answer took too long */
    E200_COMPLETE_ERR_PROTOCOL  /* the answer could not be understood */
} e200_complete_error;

typedef struct e200_complete e200_complete;

/* Start the worker. Returns NULL if the settings hold no API key, the URL
 * is not usable, or memory or threads ran out. The settings are copied. */
e200_complete *e200_complete_new(const e200_settings *s);

/* Stop. A request in flight is abandoned. */
void e200_complete_free(e200_complete *c);

/* Ask for the continuation of text[0..len), replacing any earlier request.
 * Returns false if memory ran out. */
bool e200_complete_start(e200_complete *c, const char *text, size_t len);

/* Most text of linked notes that goes with a request. */
#define E200_COMPLETE_LINKED_MAX 2400

/* The same, with the text of notes the note links to beside it, as
 * background for the model (`linked`, cut to E200_COMPLETE_LINKED_MAX
 * bytes; NULL or empty for none). */
bool e200_complete_start_linked(e200_complete *c, const char *linked, size_t linked_len,
                                const char *text, size_t len);

/* Send a request body made by e200_complete_chat_body in place of a
 * completion, replacing any earlier request. The client takes the body
 * and frees it. Its answer is polled like a completion's. */
void e200_complete_send(e200_complete *c, char *body);

/* The settings the client was made with, for building other requests. */
const e200_settings *e200_complete_settings(const e200_complete *c);

/* Forget the current request. Its answer, if it still arrives, is dropped. */
void e200_complete_cancel(e200_complete *c);

/* State of the current request. While BUSY or DONE, the answer so far is
 * copied to out (cut to fit, always NUL-terminated) and its length stored
 * in *len. It is the model's raw text; see e200_complete_clean. When
 * FAILED, *err and *http_status say why. The pointers may be NULL. */
e200_complete_state e200_complete_poll(e200_complete *c, char *out, size_t cap, size_t *len,
                                       e200_complete_error *err, int *http_status);

/* Turn the model's raw text into what is offered to the user: one line of
 * whole, printable characters that fits in cap bytes with its NUL.
 *
 * `tail` is the end of the note as it was sent (the last
 * E200_COMPLETE_TAIL_MAX bytes are enough). The model is asked to begin by
 * repeating the note's last word, which shows whether a space belongs
 * between the two; the repeat is taken off here, and a space is put in
 * where the model left one out. After a blank, leading spaces are dropped.
 *
 * While the answer is still arriving (final false), a trailing incomplete
 * character is left out. Returns the length written. */
#define E200_COMPLETE_TAIL_MAX 256
size_t e200_complete_clean(const char *raw, size_t len, const char *tail, size_t tail_len,
                           bool final, char *out, size_t cap);

/* An earlier turn of the conversation, shown to the model as an example. */
typedef struct {
    const char *user, *assistant;
} e200_chat_example;

/* The JSON body of a streamed chat request: the system prompt, the
 * examples as earlier turns, then text[0..len) as the user's message. Text
 * that is not valid UTF-8 is made valid. Returns a string to free(), or
 * NULL if memory ran out. */
char *e200_complete_chat_body(const e200_settings *s, int max_tokens, const char *system,
                              const e200_chat_example *examples, size_t n_examples,
                              const char *text, size_t len);

/* ---- Parts of the implementation, exposed for the tests ----------------- */

/* The JSON body of a request. Returns a string to free(), or NULL. */
char *e200_complete_request(const e200_settings *s, const char *text, size_t len);
/* The same with linked notes' text added to the system prompt. */
char *e200_complete_request_linked(const e200_settings *s, const char *linked,
                                   size_t linked_len, const char *text, size_t len);

typedef enum {
    E200_STREAM_MORE = 0, /* feed more bytes */
    E200_STREAM_DONE,     /* the response is complete */
    E200_STREAM_FAILED    /* not an HTTP response this code understands */
} e200_stream_status;

/* Decoder for the HTTP response: fed the bytes as they arrive, it collects
 * the text of the streamed answer. */
typedef struct {
    char *out; /* the answer so far; owned by the caller */
    size_t out_cap, out_len;
    int http_status;  /* 0 until the status line has arrived */
    bool keep_alive;  /* the connection can carry another request afterwards */
    bool api_error;   /* the stream carried an error object */
    bool text_done;   /* the server said the answer is complete */
    bool until_close; /* the body ends when the connection does */

    /* Named events (an "event:" line before the data, as the Hub sends;
     * chat.h). Set after init: each data line of a named event goes here,
     * NUL-terminated, and not to the text. Without it they are skipped.
     * Data without a name is read as before. */
    void (*on_event)(void *ctx, const char *name, const char *data, size_t len);
    void *event_ctx;
    /* The body as it is, for an answer that is not text (speech.h): set
     * after init, it gets the bytes of a 200 answer's body in place of
     * all of the above, if its content type is audio/pcm: anything else
     * played as samples is loud noise. */
    void (*on_raw)(void *ctx, const char *data, size_t len);
    bool audio_pcm;
    int audio_rate; /* samples a second, from "Content-Type: audio/pcm;rate=N" */

    /* Private. */
    char event[40];
    int phase, chunk_phase;
    bool chunked, skip_line;
    size_t remaining;
    char head[512];
    size_t head_len;
    char *line;
    size_t line_len, line_cap;
} e200_stream;

void e200_stream_init(e200_stream *st, char *out, size_t cap);
void e200_stream_free(e200_stream *st);
e200_stream_status e200_stream_feed(e200_stream *st, const char *data, size_t n);

#ifdef __cplusplus
}
#endif

#endif
