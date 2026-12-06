/* Captures: what the owner records to be dealt with later, kept on the card
 * until the Hub has them (docs/dev/software/Dev-Capture-and-Audio.md, "Capture").
 *
 * Each capture is one file, written once and never edited, in a hidden
 * folder beside the notes:
 *
 *   ROOT/.esp200/captures/pending/ID.json   waiting to be sent
 *   ROOT/.esp200/captures/sent/ID.json      the Hub has it; removed by age
 *   ROOT/.esp200/captures/rejected/ID.json  the Hub refused it; kept
 *
 * Writing goes through safefile.h, so a power cut leaves a whole file or
 * none; the move from pending to sent is a rename, done only once the Hub
 * has said it stored the capture. A capture in pending is never removed by
 * the device. Folders starting with '.' are not notes (vault.h), so the
 * editor's switcher and search never show them.
 *
 * The ID is a UUID version 7 (RFC 9562): the time in milliseconds first, so
 * that IDs sort in the order they were made, then random bits. It is made
 * on the device and is the capture's name everywhere, also the key that
 * makes sending it twice harmless.
 *
 * The file is JSON (UTF-8, one object; the format is the Hub's, see
 * server/hub/README.md):
 *
 *   {"schema":1,"id":"...","kind":"text","captured_at":"2026-11-30T01:37:00.123Z",
 *    "tz":"JST-9","uptime_ms":12345,"device":"esp200","app":"Notes",
 *    "where":"notes/idea.md:12","text":"..."}
 *
 * captured_at is null when the clock was not known (no RTC time and no
 * network since the start); uptime_ms is then the only time, and the Hub
 * puts its own receiving time beside it.
 *
 * A voice memo (kind "voice") has its audio beside it, ID.wav, written
 * first (recorder.h), and adds
 *
 *   "audio":"ID.wav","audio_bytes":123456,"duration_ms":3850,"sample_rate":16000
 *
 * with "text":"" until the Hub has transcribed it, and "interrupted":true
 * when the recording was cut short (a power cut) and finished at the next
 * start, and "use":"dictation" when it was dictated into a note.
 *
 * A long recording (kind "recording") is Ogg Opus in segments of ten
 * minutes, ID.000.opus, ID.001.opus..., with its bookmarks appended to
 * ID.bookmarks.jsonl as they are set; its JSON, written last, adds
 *
 *   "audio_format":"ogg-opus","bitrate":16000,"segment_ms":600000,
 *   "duration_ms":3600000,"segments":[{"file":"ID.000.opus","bytes":N},...],
 *   "bookmarks":[{"at_ms":12345,"at":"2026-11-30T01:37:12.000Z"},...]
 *
 * ("at" null when the clock was not known). Its segments are sent before
 * it, in order. The JSON file is written last, so a capture is in pending only
 * once its audio is complete; it is sent after its audio.
 *
 * Needs no hardware layer: the caller gives the time and the random bytes. */
#ifndef E200_CAPTURE_H
#define E200_CAPTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_CAPTURE_DIR "/.esp200/captures"
/* "01936f4e-8a2b-7c3d-9e4f-0123456789ab" and its NUL. */
#define E200_CAPTURE_ID_SIZE 37
/* Most text in one capture, in bytes. */
#define E200_CAPTURE_TEXT_MAX (64 * 1024)
#define E200_CAPTURE_SCHEMA 1

typedef struct {
    char pending[E200_PATH_MAX];
    char sent[E200_PATH_MAX];
    char rejected[E200_PATH_MAX];
} e200_capture_store;

/* A moment marked in a long recording: from its start, and when (UTC ms,
 * 0 when the clock was not known). */
typedef struct {
    uint32_t at_ms;
    int64_t unix_ms;
} e200_capture_bookmark;

typedef struct {
    char id[E200_CAPTURE_ID_SIZE];
    const char *kind;     /* "text", "voice", "recording" */
    int64_t unix_ms;      /* when it was made, UTC; 0 when not known */
    uint64_t uptime_ms;   /* milliseconds since the device started */
    const char *tz;       /* the time zone as POSIX's TZ, or "" */
    const char *device;   /* the device's name */
    const char *app;      /* the app in front when it was made, or "" */
    const char *where;    /* what that app showed (a note and line), or "" */
    const char *text;     /* UTF-8, text_len bytes */
    size_t text_len;
    /* A voice memo: its audio file's size (0: none), length and rate. */
    uint64_t audio_bytes;
    uint32_t duration_ms;
    int sample_rate;
    bool interrupted;
    /* What a voice memo is for: NULL (a memo) or "dictation" (its text was
     * asked for to go into a note at the cursor). */
    const char *use;
    /* A long recording: its segments' sizes (Ogg Opus), their length, the
     * bitrate, and its bookmarks. segments 0 for anything else. */
    int segments;
    const uint64_t *segment_bytes;
    uint32_t segment_ms;
    int bitrate;
    const e200_capture_bookmark *bookmarks;
    int nbookmarks;
} e200_capture;

/* Set the store's folders under `root` (the storage root). Returns false if
 * they do not fit; nothing is made on the card. */
bool e200_capture_store_init(e200_capture_store *st, const char *root);

/* Make the folders. False if the card cannot have them (no card). */
bool e200_capture_store_ready(const e200_capture_store *st);

/* A UUIDv7 for the time unix_ms and the 10 random bytes in rnd. */
void e200_capture_make_id(char out[E200_CAPTURE_ID_SIZE], int64_t unix_ms,
                          const uint8_t rnd[10]);

/* True for a string that is a capture ID as made above (lower-case hex,
 * dashes in place, version 7). */
bool e200_capture_id_valid(const char *s);

/* The capture as its JSON file. Text that is not valid UTF-8 is made
 * valid. Returns a string to free(), its length in *len, or NULL if memory
 * ran out. */
char *e200_capture_json(const e200_capture *c, size_t *len);

/* Write the capture into pending. False, with nothing left behind, if it
 * could not be written whole (no card, card full). */
bool e200_capture_save(const e200_capture_store *st, const e200_capture *c);

/* The IDs waiting in pending, oldest first: up to max into ids. Returns how
 * many there are in all (which may be more than max), or -1 if the folder
 * cannot be read. Files left by an interrupted write are recovered first. */
int e200_capture_pending(const e200_capture_store *st, char (*ids)[E200_CAPTURE_ID_SIZE],
                         int max);

/* The full path of a capture's file in pending. */
bool e200_capture_pending_path(const e200_capture_store *st, const char *id, char *out,
                               size_t cap);

/* The full path of a capture's audio in pending (ID.wav). */
bool e200_capture_audio_path(const e200_capture_store *st, const char *id, char *out,
                             size_t cap);

/* A recording's files in pending: segment i (ID.NNN.opus), and its
 * bookmarks (ID.bookmarks.jsonl). */
bool e200_capture_segment_path(const e200_capture_store *st, const char *id, int i, char *out,
                               size_t cap);
bool e200_capture_bookmarks_path(const e200_capture_store *st, const char *id, char *out,
                                 size_t cap);

/* The Hub has the capture (rejected false) or refused it for good (true):
 * move it out of pending, its audio after it. False if it could not be moved; it then stays in
 * pending and is sent again, which the Hub takes as the same capture. */
bool e200_capture_done(const e200_capture_store *st, const char *id, bool rejected);

/* Keep the newest `keep` captures in sent and remove the others, with
 * their audio. Returns how many were removed. */
int e200_capture_tidy(const e200_capture_store *st, int keep);

#ifdef __cplusplus
}
#endif

#endif
