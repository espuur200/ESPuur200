/* Writing 16 kHz mono speech as an Ogg Opus file (RFC 7845), with the
 * libopus in third_party/opus (fixed point, the same on the desktop and the
 * device).
 *
 * Samples go in as they come; each 20 ms becomes one Opus packet, and the
 * packets go out in Ogg pages of about a second (E200_OGGOPUS_PAGE_MS), so
 * that a file cut short by a power cut loses at most the page being
 * filled; e200_oggopus_repair trims such a file to its last whole page. The
 * Hub and ffmpeg read the result, and the meeting service takes Ogg Opus at
 * 16 kbit/s as it is (another recorder sends the same).
 *
 * This module allocates memory (the encoder's state, about 20 KB with
 * fixed point, and the page being filled) and uses the stack for libopus's
 * scratch arrays (USE_ALLOCA): its caller's thread needs room for them. */
#ifndef E200_OGGOPUS_H
#define E200_OGGOPUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_OGGOPUS_RATE 16000
#define E200_OGGOPUS_FRAME 320 /* samples in 20 ms */
#define E200_OGGOPUS_PAGE_MS 1000

typedef struct e200_oggopus e200_oggopus;

/* Start an Ogg Opus stream on `f` (open for writing, at its start; the
 * caller closes it): the two header pages are written at once. bitrate in
 * bits a second (16000 suits speech), complexity 0-10. `serial` names the
 * stream (any number). NULL if memory ran out or the writes failed. */
e200_oggopus *e200_oggopus_open(FILE *f, int bitrate, int complexity, uint32_t serial);

/* Encode n samples (any number; a frame is kept until it is whole). False
 * if a write failed or the encoder refused. */
bool e200_oggopus_write(e200_oggopus *o, const int16_t *pcm, size_t n);

/* Write what is full of the page being filled, so that it reaches the file
 * (the caller then syncs). False if a write failed. */
bool e200_oggopus_flush(e200_oggopus *o);

/* Pad the last frame with silence, write the last page (end of stream) and
 * let go. Returns false if a write failed; the encoder is freed either way.
 * *bytes (may be NULL) gets the bytes written in all. */
bool e200_oggopus_close(e200_oggopus *o, uint64_t *bytes);

/* Samples encoded so far, at 16 kHz. */
uint64_t e200_oggopus_samples(const e200_oggopus *o);

/* Make a file cut short a whole stream: its length is cut to the end of
 * its last page that checks (header, length and CRC). Returns the samples
 * that page reaches (16 kHz), or -1 if the file has no whole Opus header. */
int64_t e200_oggopus_repair(const char *path);

/* The CRC of an Ogg page (exposed for the tests). */
uint32_t e200_ogg_crc(const uint8_t *data, size_t n);

#ifdef __cplusplus
}
#endif

#endif
