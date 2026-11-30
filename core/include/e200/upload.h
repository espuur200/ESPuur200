/* Sending captures to the Hub (capture.h; the Hub is server/hub/).
 *
 * One run sends the captures it is given, oldest first, each by its own
 * request, and moves each the Hub has taken from pending to sent. It runs
 * on a worker thread and ends by itself; the caller polls it and starts
 * another run later for what is left or has come since. Only the caller
 * lists the pending folder (listing recovers files left half-written, which
 * must never happen while the main loop writes one), so a run is given the
 * IDs.
 *
 * A capture is sent as
 *
 *   PUT BASE/v1/captures/ID HTTP/1.1
 *   Authorization: Bearer KEY
 *   Content-Type: application/json
 *
 * with the capture's file as the body. A voice memo's audio goes first,
 * the same way to BASE/v1/captures/ID/audio with Content-Type audio/wav,
 * read from the card in pieces; its answer is judged as the capture's,
 * and the capture follows only when the audio was stored. A long
 * recording's segments go the same way, in order, to .../ID/audio/000,
 * .../ID/audio/001 and so on (Content-Type audio/ogg). The Hub answers
 * 201 when it has stored it, and 200 when it had it already (a send
 * repeated after an answer that was lost), so sending twice is harmless. Its answer decides
 * the rest:
 *
 *   200, 201              stored: moved to sent
 *   400, 409, 413, 422    this capture is refused for good: moved to
 *                         rejected, kept, and the run goes on
 *   401, 403              the key is refused: the run stops
 *   anything else, or no answer: the run stops, to be tried later
 *
 * This module allocates memory and uses POSIX threads. */
#ifndef E200_UPLOAD_H
#define E200_UPLOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/capture.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most captures one run is given. */
#define E200_UPLOAD_MAX 16

typedef struct {
    int sent;        /* moved to sent */
    int rejected;    /* moved to rejected */
    bool stopped;    /* the run stopped before the last capture */
    bool key_refused; /* it stopped on 401 or 403 */
    int http_status; /* the last answer's status, 0 when none came */
    char why[48];    /* why it stopped, for a message */
} e200_upload_result;

typedef struct e200_upload e200_upload;

/* Start a run over ids[0..n) (n is cut to E200_UPLOAD_MAX). Returns NULL
 * if the URL is not http(s), the key cannot go in a header, or memory or
 * threads ran out. The store, URL and key are copied. */
e200_upload *e200_upload_start(const e200_capture_store *st, const char *hub_url,
                               const char *key, const char (*ids)[E200_CAPTURE_ID_SIZE], int n);

/* 0 while the run goes on, 1 when it has ended (*out then filled). */
int e200_upload_poll(e200_upload *u, e200_upload_result *out);

/* Let go of a run. One still going finishes the capture it is sending (so
 * that a stored capture is not left in pending) and then stops. */
void e200_upload_free(e200_upload *u);

/* ---- A voice memo's text, for dictation ----------------------------------- */

/* Asks the Hub for a capture's transcript (GET BASE/v1/captures/ID/transcript)
 * every second on a worker thread: 200 brings the text; 202 (being
 * transcribed) and 404 (not stored yet: its upload may still be on the
 * way) are asked again; anything else, or timeout_ms passing, ends it. */
typedef struct e200_transcript e200_transcript;

e200_transcript *e200_transcript_start(const char *hub_url, const char *key, const char *id,
                                       uint32_t timeout_ms);

/* 0 while asking, 1 with the text (malloc'd, the caller frees it), -1 with
 * why. */
int e200_transcript_poll(e200_transcript *t, char **text, char *why, size_t why_cap);

/* Let go; one still asking stops at its next turn. */
void e200_transcript_free(e200_transcript *t);

/* ---- Exposed for the tests ------------------------------------------------ */

/* The string value of `key` in a JSON object, unescaped, as malloc'd UTF-8,
 * or NULL. Only the object's own keys are looked at. */
char *e200_json_string(const char *json, size_t len, const char *key);

/* What an answer's status means for the capture: 1 stored, 2 refused for
 * good, 0 stop the run. */
int e200_upload_verdict(int http_status);

#ifdef __cplusplus
}
#endif

#endif
