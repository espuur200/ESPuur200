#define _POSIX_C_SOURCE 200809L /* fileno, fsync */
/* Recording to WAV on a worker thread (recorder.h). */
#include "e200/recorder.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "e200/vault.h"

/* Samples per read: 20 ms at 16 kHz. */
#define CHUNK 320
/* Samples per write, and the ring's length in seconds: how long the card
 * may stall before samples are lost. */
#define WRITE_CHUNK 4096
#define RING_SECONDS 4
#define READ_TIMEOUT_MS 200
/* Reads that bring nothing, one after another, before the input counts as
 * failed (2 s). */
#define EMPTY_READS_MAX 10
/* The worker's stack in bytes, or 0 for the platform's default. */
#ifndef E200_RECORDER_STACK
#define E200_RECORDER_STACK 0
#endif

struct e200_recorder {
    pthread_mutex_t lock;
    pthread_cond_t more; /* samples came, or the reader ended */
    pthread_t thread;
    /* The ring between the reader and the writer. */
    int16_t *ring;
    size_t cap, head, count;
    bool reading;       /* the reader runs */
    bool write_failed;  /* the writer gave up: the reader stops too */
    const e200_audio_ops *mic;
    FILE *f;
    char path[E200_PATH_MAX];
    char part[E200_PATH_MAX + 8];
    int rate;
    uint32_t max_ms;
    bool stop;
    e200_recorder_status st;
};

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void e200_wav_header(uint8_t h[E200_WAV_HEADER], int rate, uint32_t bytes)
{
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    h[20] = 1; /* PCM */
    h[21] = 0;
    h[22] = 1; /* mono */
    h[23] = 0;
    put32(h + 24, (uint32_t)rate);
    put32(h + 28, (uint32_t)rate * 2);
    h[32] = 2; /* bytes a frame */
    h[33] = 0;
    h[34] = 16; /* bits a sample */
    h[35] = 0;
    memcpy(h + 36, "data", 4);
    put32(h + 40, bytes);
}

static bool sync_file(FILE *f)
{
    return fflush(f) == 0 && fsync(fileno(f)) == 0;
}

/* Write the sizes into the header and close. */
static bool finish_file(FILE *f, int rate, uint32_t bytes)
{
    uint8_t h[E200_WAV_HEADER];
    e200_wav_header(h, rate, bytes);
    bool ok = sync_file(f) && fseek(f, 0, SEEK_SET) == 0 && fwrite(h, 1, sizeof h, f) == sizeof h &&
              sync_file(f);
    return fclose(f) == 0 && ok;
}

/* A sample's size on a log scale, 0 to 100 in steps of 5 (3 dB each): 100
 * is full scale, 0 is -60 dBFS or quieter. */
static int level_of(int peak)
{
    /* 32767 * 10^(-3k/20), k = 0..20 */
    static const int16_t steps[21] = {32767, 23197, 16422, 11626, 8231, 5827, 4125, 2920, 2067, 1464, 1036, 734, 519, 368, 260, 184, 130, 92, 65, 46, 33};
    for (int k = 0; k <= 20; k++)
        if (peak >= steps[k]) return 100 - 5 * k;
    return 0;
}

/* The reader: samples from the microphone into the ring, and nothing else,
 * so that a slow write to the card never makes the input overflow. */
static void *reader(void *arg)
{
    e200_recorder *r = arg;
    int16_t buf[CHUNK];
    uint64_t taken = 0;
    int empty = 0;
    uint64_t max_samples = r->max_ms ? (uint64_t)r->max_ms * (uint64_t)r->rate / 1000u : 0;
    for (;;) {
        pthread_mutex_lock(&r->lock);
        bool stop = r->stop || r->write_failed;
        pthread_mutex_unlock(&r->lock);
        if (stop) break;
        if (max_samples && taken >= max_samples) {
            pthread_mutex_lock(&r->lock);
            r->st.hit_max = true;
            pthread_mutex_unlock(&r->lock);
            break;
        }
        size_t want = CHUNK;
        if (max_samples && max_samples - taken < want) want = (size_t)(max_samples - taken);
        int n = r->mic->read(buf, want, READ_TIMEOUT_MS);
        if (n < 0 || (n == 0 && ++empty >= EMPTY_READS_MAX)) {
            pthread_mutex_lock(&r->lock);
            r->st.input_failed = true;
            pthread_mutex_unlock(&r->lock);
            break;
        }
        if (n == 0) continue;
        empty = 0;
        int peak = 0;
        for (int i = 0; i < n; i++) {
            int v = buf[i] < 0 ? -(int)buf[i] : buf[i];
            if (v > peak) peak = v;
        }
        taken += (uint64_t)n;
        pthread_mutex_lock(&r->lock);
        for (int i = 0; i < n; i++) {
            if (r->count == r->cap) {
                r->st.dropped++; /* the card fell behind by the whole ring */
                continue;
            }
            r->ring[(r->head + r->count) % r->cap] = buf[i];
            r->count++;
        }
        r->st.ms = (uint32_t)(taken * 1000u / (uint64_t)r->rate);
        r->st.level = level_of(peak);
        pthread_cond_signal(&r->more);
        pthread_mutex_unlock(&r->lock);
    }
    r->mic->stop();
    pthread_mutex_lock(&r->lock);
    r->reading = false;
    pthread_cond_signal(&r->more);
    pthread_mutex_unlock(&r->lock);
    return NULL;
}

/* The writer: the ring to the card, until the reader has ended and the ring
 * is empty; then the header and the rename. */
static void *worker(void *arg)
{
    e200_recorder *r = arg;
    int16_t *buf = malloc(WRITE_CHUNK * sizeof *buf);
    uint64_t samples = 0, since_sync = 0;
    bool failed_io = buf == NULL;
    pthread_t rd;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_RECORDER_STACK > 0) pthread_attr_setstacksize(&attr, E200_RECORDER_STACK);
    /* Running before it starts, so that its end is never overwritten. */
    pthread_mutex_lock(&r->lock);
    r->reading = !failed_io;
    pthread_mutex_unlock(&r->lock);
    bool have_reader = !failed_io && pthread_create(&rd, &attr, reader, r) == 0;
    pthread_attr_destroy(&attr);
    if (!have_reader) {
        pthread_mutex_lock(&r->lock);
        r->reading = false;
        pthread_mutex_unlock(&r->lock);
        r->mic->stop();
        failed_io = true;
    }
    for (;;) {
        pthread_mutex_lock(&r->lock);
        if (failed_io) r->write_failed = true;
        while (r->count == 0 && r->reading) pthread_cond_wait(&r->more, &r->lock);
        size_t n = r->count < WRITE_CHUNK ? r->count : WRITE_CHUNK;
        if (r->head + n > r->cap) n = r->cap - r->head; /* up to the ring's end */
        if (n && buf) memcpy(buf, r->ring + r->head, n * sizeof *buf);
        r->head = (r->head + n) % r->cap;
        r->count -= n;
        bool more = r->reading || r->count > 0;
        pthread_mutex_unlock(&r->lock);
        if (n && !failed_io) {
            /* Little-endian on both targets; written as it is. */
            if (fwrite(buf, sizeof *buf, n, r->f) != n) failed_io = true;
            samples += n;
            since_sync += n;
            if (!failed_io &&
                since_sync * 1000u >= (uint64_t)E200_RECORDER_SYNC_MS * (uint64_t)r->rate) {
                if (!sync_file(r->f)) failed_io = true;
                since_sync = 0;
            }
        }
        if (!more) break;
    }
    if (have_reader) pthread_join(rd, NULL);
    free(buf);
    uint32_t bytes = (uint32_t)(samples * 2u);
    bool ok = finish_file(r->f, r->rate, bytes) && !failed_io && samples > 0 &&
              rename(r->part, r->path) == 0;
    r->f = NULL;
    pthread_mutex_lock(&r->lock);
    r->st.ms = (uint32_t)(samples * 1000u / (uint64_t)r->rate);
    r->st.level = 0;
    if (ok) {
        r->st.state = E200_RECORDER_DONE;
    } else {
        remove(r->part);
        r->st.state = E200_RECORDER_FAILED;
        snprintf(r->st.why, sizeof r->st.why, "%s",
                 failed_io ? "card write failed" : samples == 0 ? "no sound came" : "not saved");
    }
    pthread_mutex_unlock(&r->lock);
    return NULL;
}

e200_recorder *e200_recorder_start(const e200_audio_ops *mic, const char *path, int rate,
                                   uint32_t max_ms, char *why, size_t why_cap)
{
    if (!mic) {
        snprintf(why, why_cap, "no microphone");
        return NULL;
    }
    e200_recorder *r = calloc(1, sizeof *r);
    if (!r) {
        snprintf(why, why_cap, "no memory");
        return NULL;
    }
    r->mic = mic;
    r->rate = rate;
    r->max_ms = max_ms;
    snprintf(r->path, sizeof r->path, "%s", path);
    snprintf(r->part, sizeof r->part, "%s" E200_RECORDER_PART, path);
    r->f = fopen(r->part, "wb");
    uint8_t h[E200_WAV_HEADER];
    e200_wav_header(h, rate, 0);
    if (!r->f || fwrite(h, 1, sizeof h, r->f) != sizeof h) {
        if (r->f) fclose(r->f);
        remove(r->part);
        free(r);
        snprintf(why, why_cap, "no card");
        return NULL;
    }
    if (!mic->start(rate)) {
        fclose(r->f);
        remove(r->part);
        free(r);
        snprintf(why, why_cap, "no microphone");
        return NULL;
    }
    r->cap = (size_t)rate * RING_SECONDS;
    r->ring = malloc(r->cap * sizeof *r->ring); /* in PSRAM on the device */
    if (!r->ring) {
        mic->stop();
        fclose(r->f);
        remove(r->part);
        free(r);
        snprintf(why, why_cap, "no memory");
        return NULL;
    }
    pthread_mutex_init(&r->lock, NULL);
    pthread_cond_init(&r->more, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_RECORDER_STACK > 0) pthread_attr_setstacksize(&attr, E200_RECORDER_STACK);
    int rc = pthread_create(&r->thread, &attr, worker, r);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        mic->stop();
        fclose(r->f);
        remove(r->part);
        pthread_mutex_destroy(&r->lock);
        pthread_cond_destroy(&r->more);
        free(r->ring);
        free(r);
        snprintf(why, why_cap, "no thread");
        return NULL;
    }
    return r;
}

void e200_recorder_poll(e200_recorder *r, e200_recorder_status *out)
{
    pthread_mutex_lock(&r->lock);
    *out = r->st;
    pthread_mutex_unlock(&r->lock);
}

void e200_recorder_stop(e200_recorder *r)
{
    pthread_mutex_lock(&r->lock);
    r->stop = true;
    pthread_mutex_unlock(&r->lock);
}

void e200_recorder_free(e200_recorder *r, e200_recorder_status *out)
{
    if (!r) return;
    e200_recorder_stop(r);
    pthread_join(r->thread, NULL);
    if (out) *out = r->st;
    pthread_mutex_destroy(&r->lock);
    pthread_cond_destroy(&r->more);
    free(r->ring);
    free(r);
}

bool e200_wav_repair(const char *path, uint32_t *ms, int *rate)
{
    char part[E200_PATH_MAX + 8];
    snprintf(part, sizeof part, "%s" E200_RECORDER_PART, path);
    FILE *f = fopen(part, "r+b");
    if (!f) return false;
    uint8_t h[E200_WAV_HEADER];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h && memcmp(h, "RIFF", 4) == 0 &&
              memcmp(h + 8, "WAVEfmt ", 8) == 0 && fseek(f, 0, SEEK_END) == 0;
    long size = ok ? ftell(f) : -1;
    int r = ok ? (int)get32(h + 24) : 0;
    uint32_t bytes = size > E200_WAV_HEADER ? (uint32_t)(size - E200_WAV_HEADER) & ~1u : 0;
    if (!ok || bytes == 0 || r <= 0) {
        fclose(f);
        remove(part);
        return false;
    }
    if (!finish_file(f, r, bytes) || rename(part, path) != 0) return false;
    if (ms) *ms = (uint32_t)((uint64_t)bytes / 2u * 1000u / (uint64_t)r);
    if (rate) *rate = r;
    return true;
}
