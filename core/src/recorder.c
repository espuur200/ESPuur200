#define _POSIX_C_SOURCE 200809L /* fileno, fsync */
/* Recording to WAV or Ogg Opus on worker threads (recorder.h). */
#include "e200/recorder.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "e200/oggopus.h"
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
/* The writer's stack when it encodes Opus. */
#ifndef E200_RECORDER_OPUS_STACK
#define E200_RECORDER_OPUS_STACK (40 * 1024)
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
    e200_rec_options opt;
    char base[E200_PATH_MAX];
    /* The file being written. */
    FILE *f;
    e200_oggopus *ogg;
    int seg;            /* its number */
    uint64_t seg_samples;
    char path[E200_PATH_MAX + 16];
    char part[E200_PATH_MAX + 24];
    int rate;
    uint32_t max_ms;
    bool stop;
    e200_recorder_status st;
};

void (*e200_recorder_stack_hint)(bool slow);

const char *e200_rec_ext(e200_rec_format f)
{
    return f == E200_REC_OPUS ? "opus" : "wav";
}

bool e200_recorder_segment_path(char *out, size_t cap, const char *base, int index,
                                e200_rec_format f)
{
    int n = snprintf(out, cap, "%s.%03d.%s", base, index, e200_rec_ext(f));
    return n > 0 && (size_t)n < cap;
}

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

/* ---- The files ---------------------------------------------------------------- */

/* Open file number r->seg (its .part); false when the card refuses. */
static bool seg_open(e200_recorder *r)
{
    if (r->opt.segment_ms == 0)
        snprintf(r->path, sizeof r->path, "%s", r->base);
    else if (!e200_recorder_segment_path(r->path, sizeof r->path, r->base, r->seg, r->opt.format))
        return false;
    snprintf(r->part, sizeof r->part, "%s" E200_RECORDER_PART, r->path);
    r->seg_samples = 0;
    r->f = fopen(r->part, "wb");
    if (!r->f) return false;
    if (r->opt.format == E200_REC_OPUS) {
        r->ogg = e200_oggopus_open(r->f, r->opt.bitrate, r->opt.complexity, (uint32_t)r->seg + 1u);
        if (r->ogg) return true;
    } else {
        uint8_t h[E200_WAV_HEADER];
        e200_wav_header(h, r->rate, 0);
        if (fwrite(h, 1, sizeof h, r->f) == sizeof h) return true;
    }
    fclose(r->f);
    r->f = NULL;
    remove(r->part);
    return false;
}

static bool seg_write(e200_recorder *r, const int16_t *buf, size_t n)
{
    r->seg_samples += n;
    if (r->ogg) return e200_oggopus_write(r->ogg, buf, n);
    /* Little-endian on both targets; written as it is. */
    return fwrite(buf, sizeof *buf, n, r->f) == n;
}

static bool seg_sync(e200_recorder *r)
{
    return (!r->ogg || e200_oggopus_flush(r->ogg)) && sync_file(r->f);
}

/* Finish the file: its header or last page, then the rename. A file with
 * no samples is removed. */
static bool seg_close(e200_recorder *r, bool ok)
{
    bool closed;
    if (r->ogg) {
        closed = e200_oggopus_close(r->ogg, NULL) && sync_file(r->f);
        closed = fclose(r->f) == 0 && closed;
        r->ogg = NULL;
    } else {
        closed = finish_file(r->f, r->rate, (uint32_t)(r->seg_samples * 2u));
    }
    r->f = NULL;
    if (ok && closed && r->seg_samples > 0 && rename(r->part, r->path) == 0) {
        pthread_mutex_lock(&r->lock);
        r->st.segments++;
        pthread_mutex_unlock(&r->lock);
        return true;
    }
    remove(r->part);
    return r->seg_samples == 0 && ok && closed;
}

/* The writer: the ring to the card, until the reader has ended and the ring
 * is empty, a new file each segment_ms; then the last file is finished. */
static void *worker(void *arg)
{
    e200_recorder *r = arg;
    int16_t *buf = malloc(WRITE_CHUNK * sizeof *buf);
    uint64_t samples = 0, since_sync = 0;
    uint64_t seg_max = (uint64_t)r->opt.segment_ms * (uint64_t)r->rate / 1000u;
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
        size_t done = 0;
        while (done < n && !failed_io) {
            size_t take = n - done;
            if (seg_max && r->seg_samples + take > seg_max) take = (size_t)(seg_max - r->seg_samples);
            if (!seg_write(r, buf + done, take)) failed_io = true;
            done += take;
            samples += take;
            since_sync += take;
            if (!failed_io && since_sync * 1000u >= (uint64_t)E200_RECORDER_SYNC_MS * (uint64_t)r->rate) {
                if (!seg_sync(r)) failed_io = true;
                since_sync = 0;
            }
            /* The segment is full: on to the next file. */
            if (!failed_io && seg_max && r->seg_samples >= seg_max) {
                if (!seg_close(r, true)) failed_io = true;
                r->seg++;
                if (!failed_io && !seg_open(r)) failed_io = true;
                since_sync = 0;
            }
        }
        if (!more) break;
    }
    if (have_reader) pthread_join(rd, NULL);
    free(buf);
    bool ok = r->f ? seg_close(r, !failed_io) : !failed_io;
    ok = ok && !failed_io && samples > 0;
    pthread_mutex_lock(&r->lock);
    r->st.ms = (uint32_t)(samples * 1000u / (uint64_t)r->rate);
    r->st.level = 0;
    /* Segments already finished stand even if the last one failed. */
    if (ok || (r->opt.segment_ms && r->st.segments > 0)) {
        r->st.state = E200_RECORDER_DONE;
        if (!ok) snprintf(r->st.why, sizeof r->st.why, "%s", "card write failed");
    } else {
        r->st.state = E200_RECORDER_FAILED;
        snprintf(r->st.why, sizeof r->st.why, "%s",
                 failed_io ? "card write failed" : samples == 0 ? "no sound came" : "not saved");
    }
    pthread_mutex_unlock(&r->lock);
    return NULL;
}

e200_recorder *e200_recorder_open(const e200_audio_ops *mic, const char *path,
                                  const e200_rec_options *opt, char *why, size_t why_cap)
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
    r->opt = *opt;
    r->rate = opt->rate;
    r->max_ms = opt->max_ms;
    snprintf(r->base, sizeof r->base, "%s", path);
    if (!seg_open(r)) {
        free(r);
        snprintf(why, why_cap, "no card");
        return NULL;
    }
    r->cap = (size_t)r->rate * RING_SECONDS;
    r->ring = malloc(r->cap * sizeof *r->ring); /* in PSRAM on the device */
    if (!r->ring || !mic->start(r->rate)) {
        bool mem = r->ring == NULL;
        if (r->ogg) e200_oggopus_close(r->ogg, NULL);
        fclose(r->f);
        remove(r->part);
        free(r->ring);
        free(r);
        snprintf(why, why_cap, "%s", mem ? "no memory" : "no microphone");
        return NULL;
    }
    pthread_mutex_init(&r->lock, NULL);
    pthread_cond_init(&r->more, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    /* Opus needs room on the writer's stack for libopus's scratch arrays
     * (27 KB measured on the CoreS3-SE), which may be in slower memory. */
    bool opus = opt->format == E200_REC_OPUS;
    size_t stack = opus ? E200_RECORDER_OPUS_STACK : E200_RECORDER_STACK;
    if (stack > 0) pthread_attr_setstacksize(&attr, stack);
    if (opus && e200_recorder_stack_hint) e200_recorder_stack_hint(true);
    int rc = pthread_create(&r->thread, &attr, worker, r);
    if (opus && e200_recorder_stack_hint) e200_recorder_stack_hint(false);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        mic->stop();
        if (r->ogg) e200_oggopus_close(r->ogg, NULL);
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

e200_recorder *e200_recorder_start(const e200_audio_ops *mic, const char *path, int rate,
                                   uint32_t max_ms, char *why, size_t why_cap)
{
    const e200_rec_options opt = {.rate = rate, .max_ms = max_ms, .format = E200_REC_WAV};
    return e200_recorder_open(mic, path, &opt, why, why_cap);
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
