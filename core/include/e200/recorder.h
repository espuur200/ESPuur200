/* Recording the microphone to a WAV file on the card, on worker threads,
 * so that recording goes on whatever the apps do. One thread only reads the
 * microphone into a ring of 4 seconds (in PSRAM on the device), another
 * writes the ring to the card, so that a slow write or sync of the card
 * loses nothing unless it lasts longer than the ring.
 *
 * The samples go to PATH.part as they come (mono, 16-bit, little-endian,
 * after a 44-byte WAV header), flushed and synced every
 * E200_RECORDER_SYNC_MS so that a power cut loses at most that much. When
 * the recording stops (asked, at its longest, or the input failing) the
 * header gets the sizes and PATH.part is renamed to PATH. A .part file
 * found later is a recording cut short: e200_wav_repair finishes it from
 * its size.
 *
 * This module allocates memory and uses POSIX threads. */
#ifndef E200_RECORDER_H
#define E200_RECORDER_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_RECORDER_PART ".part"
#define E200_RECORDER_SYNC_MS 2000
#define E200_WAV_HEADER 44

typedef enum {
    E200_RECORDER_RUNNING = 0,
    E200_RECORDER_DONE,  /* PATH is complete */
    E200_RECORDER_FAILED /* nothing usable; PATH.part removed */
} e200_recorder_state;

typedef struct {
    e200_recorder_state state;
    uint32_t ms;       /* recorded so far, by the samples written */
    int level;         /* the loudest sample of the last read on a log scale:
                          100 full scale, 5 for each 3 dB below, 0 at -60 dBFS */
    bool input_failed; /* it stopped because the microphone failed */
    bool hit_max;      /* it stopped at max_ms */
    uint32_t dropped;  /* samples lost because the card fell behind the ring */
    char why[40];      /* when FAILED */
} e200_recorder_status;

typedef struct e200_recorder e200_recorder;

/* Start recording `rate` samples a second into `path` (via path.part), for
 * at most max_ms (0 for no limit). NULL if the microphone or the file
 * cannot start, with the reason in why. */
e200_recorder *e200_recorder_start(const e200_audio_ops *mic, const char *path, int rate,
                                   uint32_t max_ms, char *why, size_t why_cap);

/* What it is doing. */
void e200_recorder_poll(e200_recorder *r, e200_recorder_status *out);

/* Ask it to stop; it is DONE (or FAILED) shortly after. */
void e200_recorder_stop(e200_recorder *r);

/* Stop if it has not, wait for the file to be finished, and let go. The
 * final status goes to *out (may be NULL). */
void e200_recorder_free(e200_recorder *r, e200_recorder_status *out);

/* A WAV header for `bytes` of samples at `rate`. */
void e200_wav_header(uint8_t out[E200_WAV_HEADER], int rate, uint32_t bytes);

/* Finish a recording cut short: PATH.part gets the sizes its length gives
 * (an odd last byte dropped) and becomes PATH. True when PATH is complete;
 * *ms its length. A .part with no samples is removed (false). */
bool e200_wav_repair(const char *path, uint32_t *ms, int *rate);

#ifdef __cplusplus
}
#endif

#endif
