/* The capture box: text captured from any app by the capture key, kept on
 * the card (capture.h) and sent to the Hub when the network is up
 * (upload.h).
 *
 * The capture key opens the box over whatever is in front (host.h); the
 * capture takes the time the box opened, the app that was in front and
 * what it showed (a note and its line). Typing is as in a note, Japanese
 * input included. The capture key again, F10 or Ctrl+Enter saves it and
 * goes back; Esc or F9 goes back too, asking first whether to throw away
 * text typed. A box left open keeps its text in a draft file on the card,
 * written after a pause in typing and before deep standby, so the next
 * capture key after a restart finds it again.
 *
 * The memo key records a voice memo over whatever is in front, which stays
 * in front: the first press starts, the next stops (a memo button sends it
 * at both edges, so a memo lasts while the button is held). A badge in the
 * top right corner shows the time and the level meanwhile, over any app.
 * The audio goes to pending/ID.wav (recorder.h) and the capture's JSON
 * after it, kind "voice", with no text until the Hub transcribes it. A
 * recording cut short by a power cut is finished at the next start.
 *
 * The recording keys (RecOn and RecOff, the slide switch) start and stop a
 * long recording over whatever is in front: Ogg Opus at 16 kbit/s in
 * files of ten minutes (recorder.h), up to 12 hours. While it runs the
 * memo key sets a bookmark instead of recording a memo (the time from the
 * start, appended to ID.bookmarks.jsonl at once), the badge shows `● REC`,
 * the time, the bookmarks and the level, and dictation waits. When it
 * stops, its capture (kind "recording") lists the files and bookmarks; one
 * cut short by a power cut is finished at the next start.
 *
 * Dictation (the editor's Ctrl+D) is a voice memo too, marked
 * "use":"dictation": once it is saved it is sent at once and its text is
 * asked of the Hub (upload.h, e200_transcript) until it comes, for the
 * editor to put at the cursor; the editor polls e200_capture_app_dictation.
 *
 * Behind the other apps, its tick sends what waits in pending: when the
 * network is up and a Hub is set, a run of upload.h at most every few
 * seconds while captures wait, backing off after a failure. Nothing is
 * sent while the box is open. */
#ifndef E200_CAPTURE_APP_H
#define E200_CAPTURE_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/capture.h"
#include "e200/dialog.h"
#include "e200/editor.h"
#include "e200/host.h"
#include "e200/ime.h"
#include "e200/profile.h"
#include "e200/recorder.h"
#include "e200/upload.h"

#ifdef __cplusplus
extern "C" {
#endif

/* How many sent captures stay on the card (newest first). */
#define E200_CAPTURE_KEEP_SENT 200
/* The draft is written after this pause in typing. */
#define E200_CAPTURE_DRAFT_PAUSE_MS 2000
/* Voice memos: the rate and the longest one. */
#define E200_MEMO_RATE 16000
#define E200_MEMO_MAX_MS (5u * 60u * 1000u)
/* How long the badge says how a memo ended. */
#define E200_MEMO_BADGE_MS 2500
/* Long recordings. */
#define E200_REC_SEGMENT_MS (10u * 60u * 1000u)
#define E200_REC_MAX_MS (12u * 60u * 60u * 1000u)
#define E200_REC_BITRATE 16000
#define E200_REC_COMPLEXITY 3
#define E200_REC_BOOKMARKS_MAX 256

typedef enum {
    E200_CAPTURE_APP_EDIT,
    E200_CAPTURE_APP_DISCARD /* asking whether to throw the text away */
} e200_capture_app_mode;

typedef struct {
    const e200_display_profile *profile;
    int font_px;
    e200_capture_app_mode mode;
    e200_editor ed;
    e200_ime ime;
    e200_dialog dlg;
    e200_capture_store store;
    bool have_store;
    char draft_file[E200_PATH_MAX];

    /* The capture being made. */
    bool open;              /* the box holds a capture (shown or not) */
    int64_t started_ms;     /* when it was opened, UTC; 0 when not known */
    uint64_t started_up_ms; /* the same since the start */
    char from_app[32];
    char where[E200_PATH_MAX + 16];
    unsigned long draft_edits; /* the edit count the draft file holds */
    uint64_t typed_ms;         /* the last edit, for the pause */

    char msg[32];

    /* What it needs from the outside, set by the main loop; the clock
     * returns 0 while the time is not known. */
    int64_t (*unix_time)(void);
    uint64_t (*millis)(void);
    void (*random)(void *buf, size_t n);
    char tz[64];
    char device[64];

    /* Sending. */
    char hub_url[256];
    char hub_key[256];
    e200_upload *up;
    uint64_t next_send_ms;
    unsigned backoff_s;
    int waiting;           /* captures in pending, -1 not known */
    char hub_state[64];    /* the last run's outcome, for the status row */

    /* Voice memos. */
    const e200_audio_ops *mic;
    e200_recorder *rec;
    char memo_id[E200_CAPTURE_ID_SIZE];
    int64_t memo_ms;         /* when it started, UTC; 0 when not known */
    uint64_t memo_up_ms;
    char memo_app[32];
    char memo_where[E200_PATH_MAX + 16];
    uint32_t memo_shown_s;   /* the time the badge shows, to draw it again */
    int memo_shown_level;
    char badge[64];          /* how the last memo ended, while it shows */
    uint64_t badge_until;

    /* A long recording (rec is then its recorder). */
    bool recording;
    char rec_id[E200_CAPTURE_ID_SIZE];
    int64_t rec_ms;          /* when it started, UTC; 0 when not known */
    uint64_t rec_up_ms;
    char rec_app[32];
    char rec_where[E200_PATH_MAX + 16];
    e200_capture_bookmark bookmarks[E200_REC_BOOKMARKS_MAX];
    int nbookmarks;

    /* Dictation. */
    bool dictating;          /* the recording is a dictation */
    int dict_state;          /* e200_dictation_state */
    e200_transcript *dict_tr;
    char *dict_text;
    char dict_why[48];
} e200_capture_app;

/* Start with no capture and nothing to send. `root` is the storage root,
 * where the captures and the draft are kept. */
void e200_capture_app_init(e200_capture_app *a, const e200_display_profile *profile,
                           const char *root);

/* What the box needs from the hardware layer (passed in so that the core
 * needs none), the time zone as POSIX's TZ and the device's name. */
void e200_capture_app_set_env(e200_capture_app *a, int64_t (*unix_time)(void),
                              uint64_t (*millis)(void), void (*random)(void *, size_t),
                              const char *tz, const char *device);

/* The Hub: its base URL and the device's key (copied). An empty URL sends
 * nothing. */
void e200_capture_app_set_hub(e200_capture_app *a, const char *url, const char *key);

typedef enum {
    E200_DICTATION_IDLE = 0,
    E200_DICTATION_RECORDING,
    E200_DICTATION_WAITING, /* saved; its text is being asked for */
    E200_DICTATION_DONE,    /* the text is there, for the editor to take */
    E200_DICTATION_FAILED   /* no text; the memo stays a capture */
} e200_dictation_state;

/* Start dictating over `where` (the note and line). False when the
 * microphone is busy or missing (the badge says why). */
bool e200_capture_app_dictate(e200_capture_app *a, const char *where);

/* Stop dictating: the memo is saved and sent, and its text asked for. */
void e200_capture_app_dictate_stop(e200_capture_app *a);

/* Where dictation is. At DONE, *text gets the text (malloc'd, the
 * caller's) and the state goes back to IDLE; at FAILED, why gets the
 * reason and the state goes back to IDLE. Either pointer may be NULL to
 * only look. */
e200_dictation_state e200_capture_app_dictation(e200_capture_app *a, char **text, char *why,
                                                size_t why_cap);

/* The microphone for voice memos (NULL: the memo key says there is none). */
void e200_capture_app_set_audio(e200_capture_app *a, const e200_audio_ops *mic);

/* True while a memo or a long recording is being recorded. */
bool e200_capture_app_recording(const e200_capture_app *a);

/* Say `text` in the corner of whatever app is in front, for a moment. */
void e200_capture_app_badge(e200_capture_app *a, const char *text);

/* True while a long recording runs. */
bool e200_capture_app_long_recording(const e200_capture_app *a);

/* Japanese input, with the converter the other apps share (not owned). */
void e200_capture_app_set_japanese(e200_capture_app *a, e200_kkc *kkc);

/* Bring back a draft left by the last run: the next capture key shows it.
 * Memos cut short are finished and queued. */
void e200_capture_app_resume(e200_capture_app *a);

/* Captures waiting to be sent, -1 when not known. */
int e200_capture_app_waiting(const e200_capture_app *a);

/* Write the draft now and let go of everything. */
void e200_capture_app_close(e200_capture_app *a);

extern const e200_host_app e200_capture_host_app;

#ifdef __cplusplus
}
#endif

#endif
