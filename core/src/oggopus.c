#define _POSIX_C_SOURCE 200809L /* ftruncate, fileno */
/* Ogg Opus writing (oggopus.h). */
#include "e200/oggopus.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "opus.h"

/* Opus packets of 20 ms at 16 kbit/s are about 40 bytes; a page of a second
 * holds 50 of them. A page's segment table has at most 255 entries. */
#define MAX_PACKET 1275
#define PAGE_DATA_MAX (64 * 1024)
#define GRANULE_PER_FRAME 960 /* Opus counts at 48 kHz */

struct e200_oggopus {
    FILE *f;
    OpusEncoder *enc;
    uint32_t serial, seq;
    uint64_t granule;  /* at 48 kHz, for the packets in pages written */
    uint64_t samples;  /* at 16 kHz, encoded */
    uint64_t bytes;    /* written */
    int pre_skip;      /* at 48 kHz */
    int16_t frame[E200_OGGOPUS_FRAME];
    size_t in_frame;
    /* The page being filled. */
    uint8_t lacing[255];
    int nlacing;
    uint8_t *data;
    size_t data_len;
    uint64_t page_granule;
    int page_packets;
    bool failed;
};

static uint32_t crc_table[256];

static void crc_init(void)
{
    if (crc_table[1]) return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t r = i << 24;
        for (int k = 0; k < 8; k++) r = (r & 0x80000000u) ? (r << 1) ^ 0x04C11DB7u : r << 1;
        crc_table[i] = r;
    }
}

uint32_t e200_ogg_crc(const uint8_t *data, size_t n)
{
    crc_init();
    uint32_t crc = 0;
    for (size_t i = 0; i < n; i++) crc = (crc << 8) ^ crc_table[((crc >> 24) & 0xFF) ^ data[i]];
    return crc;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void put64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

/* Write one page: `flags` 2 begins the stream, 4 ends it. */
static bool write_page(e200_oggopus *o, uint8_t flags, uint64_t granule, const uint8_t *lacing,
                       int nlacing, const uint8_t *data, size_t len)
{
    uint8_t head[27 + 255];
    memcpy(head, "OggS", 4);
    head[4] = 0;
    head[5] = flags;
    put64(head + 6, granule);
    put32(head + 14, o->serial);
    put32(head + 18, o->seq++);
    put32(head + 22, 0);
    head[26] = (uint8_t)nlacing;
    memcpy(head + 27, lacing, (size_t)nlacing);
    size_t hlen = 27 + (size_t)nlacing;
    /* The CRC over the header (with its CRC field 0) and the data. */
    crc_init();
    uint32_t crc = 0;
    for (size_t i = 0; i < hlen; i++) crc = (crc << 8) ^ crc_table[((crc >> 24) & 0xFF) ^ head[i]];
    for (size_t i = 0; i < len; i++) crc = (crc << 8) ^ crc_table[((crc >> 24) & 0xFF) ^ data[i]];
    put32(head + 22, crc);
    if (fwrite(head, 1, hlen, o->f) != hlen || (len && fwrite(data, 1, len, o->f) != len)) {
        o->failed = true;
        return false;
    }
    o->bytes += hlen + len;
    return true;
}

/* One packet as a page of its own (the headers). */
static bool write_packet_page(e200_oggopus *o, uint8_t flags, const uint8_t *p, size_t n)
{
    uint8_t lacing[255];
    int nl = 0;
    size_t left = n;
    for (;;) {
        uint8_t v = left >= 255 ? 255 : (uint8_t)left;
        lacing[nl++] = v;
        if (v < 255) break;
        left -= 255;
    }
    return write_page(o, flags, 0, lacing, nl, p, n);
}

bool e200_oggopus_flush(e200_oggopus *o)
{
    if (o->failed) return false;
    if (o->page_packets == 0) return true;
    bool ok = write_page(o, 0, o->page_granule, o->lacing, o->nlacing, o->data, o->data_len);
    o->nlacing = 0;
    o->data_len = 0;
    o->page_packets = 0;
    return ok;
}

/* Add an encoded packet to the page, starting a new page when it is full. */
static bool add_packet(e200_oggopus *o, const uint8_t *p, size_t n)
{
    int need = (int)(n / 255) + 1;
    if (o->nlacing + need > 255 || o->data_len + n > PAGE_DATA_MAX ||
        o->page_packets * 20 >= E200_OGGOPUS_PAGE_MS)
        if (!e200_oggopus_flush(o)) return false;
    size_t left = n;
    for (;;) {
        uint8_t v = left >= 255 ? 255 : (uint8_t)left;
        o->lacing[o->nlacing++] = v;
        if (v < 255) break;
        left -= 255;
    }
    memcpy(o->data + o->data_len, p, n);
    o->data_len += n;
    o->granule += GRANULE_PER_FRAME;
    o->page_granule = o->granule;
    o->page_packets++;
    return true;
}

static bool encode_frame(e200_oggopus *o)
{
    uint8_t packet[MAX_PACKET];
    opus_int32 n = opus_encode(o->enc, o->frame, E200_OGGOPUS_FRAME, packet, sizeof packet);
    o->in_frame = 0;
    if (n < 0) {
        o->failed = true;
        return false;
    }
    o->samples += E200_OGGOPUS_FRAME;
    return add_packet(o, packet, (size_t)n);
}

e200_oggopus *e200_oggopus_open(FILE *f, int bitrate, int complexity, uint32_t serial)
{
    e200_oggopus *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    o->f = f;
    o->serial = serial;
    o->data = malloc(PAGE_DATA_MAX);
    int err = 0;
    o->enc = o->data ? opus_encoder_create(E200_OGGOPUS_RATE, 1, OPUS_APPLICATION_VOIP, &err) : NULL;
    if (!o->enc) {
        free(o->data);
        free(o);
        return NULL;
    }
    opus_encoder_ctl(o->enc, OPUS_SET_BITRATE(bitrate));
    opus_encoder_ctl(o->enc, OPUS_SET_COMPLEXITY(complexity));
    opus_encoder_ctl(o->enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(o->enc, OPUS_SET_VBR(1));
    opus_int32 lookahead = 0;
    opus_encoder_ctl(o->enc, OPUS_GET_LOOKAHEAD(&lookahead));
    o->pre_skip = (int)lookahead * 3; /* 16 kHz to 48 kHz */

    uint8_t head[19];
    memcpy(head, "OpusHead", 8);
    head[8] = 1;
    head[9] = 1; /* mono */
    head[10] = (uint8_t)o->pre_skip;
    head[11] = (uint8_t)(o->pre_skip >> 8);
    put32(head + 12, E200_OGGOPUS_RATE);
    head[16] = head[17] = 0; /* no gain */
    head[18] = 0;            /* mapping family 0 */
    static const char vendor[] = "esp200 libopus 1.5.2";
    uint8_t tags[8 + 4 + sizeof vendor - 1 + 4];
    memcpy(tags, "OpusTags", 8);
    put32(tags + 8, (uint32_t)(sizeof vendor - 1));
    memcpy(tags + 12, vendor, sizeof vendor - 1);
    put32(tags + 12 + sizeof vendor - 1, 0);
    if (!write_packet_page(o, 2, head, sizeof head) || !write_packet_page(o, 0, tags, sizeof tags)) {
        opus_encoder_destroy(o->enc);
        free(o->data);
        free(o);
        return NULL;
    }
    return o;
}

bool e200_oggopus_write(e200_oggopus *o, const int16_t *pcm, size_t n)
{
    while (n > 0 && !o->failed) {
        size_t take = E200_OGGOPUS_FRAME - o->in_frame;
        if (take > n) take = n;
        memcpy(o->frame + o->in_frame, pcm, take * sizeof *pcm);
        o->in_frame += take;
        pcm += take;
        n -= take;
        if (o->in_frame == E200_OGGOPUS_FRAME && !encode_frame(o)) return false;
    }
    return !o->failed;
}

uint64_t e200_oggopus_samples(const e200_oggopus *o)
{
    return o->samples + o->in_frame;
}

bool e200_oggopus_close(e200_oggopus *o, uint64_t *bytes)
{
    bool ok = !o->failed;
    uint64_t real = o->samples + o->in_frame; /* at 16 kHz */
    /* The last frame padded with silence, then silent frames until the
     * packets cover the encoder's delay, so that every real sample can be
     * decoded. */
    uint64_t end = (uint64_t)o->pre_skip + real * 3u; /* at 48 kHz */
    while (ok && (o->in_frame > 0 || o->granule < end)) {
        memset(o->frame + o->in_frame, 0, (E200_OGGOPUS_FRAME - o->in_frame) * sizeof o->frame[0]);
        o->in_frame = E200_OGGOPUS_FRAME;
        ok = encode_frame(o);
    }
    o->samples = real;
    /* The last page ends the stream; its granule says where the audio
     * really ends (RFC 7845, 4: the decoder drops what lies past it). */
    if (ok) ok = write_page(o, 4, end, o->lacing, o->nlacing, o->data, o->data_len);
    if (bytes) *bytes = o->bytes;
    opus_encoder_destroy(o->enc);
    free(o->data);
    free(o);
    return ok;
}

int64_t e200_oggopus_repair(const char *path)
{
    FILE *f = fopen(path, "r+b");
    if (!f) return -1;
    uint8_t *page = malloc(27 + 255 + 255 * 255);
    long good = 0, pos = 0;
    int pages = 0;
    uint64_t granule = 0;
    int pre_skip = 0;
    while (page) {
        if (fseek(f, pos, SEEK_SET) != 0 || fread(page, 1, 27, f) != 27 ||
            memcmp(page, "OggS", 4) != 0)
            break;
        size_t nl = page[26];
        if (fread(page + 27, 1, nl, f) != nl) break;
        size_t len = 0;
        for (size_t i = 0; i < nl; i++) len += page[27 + i];
        if (fread(page + 27 + nl, 1, len, f) != len) break;
        uint32_t want = (uint32_t)page[22] | (uint32_t)page[23] << 8 | (uint32_t)page[24] << 16 |
                        (uint32_t)page[25] << 24;
        page[22] = page[23] = page[24] = page[25] = 0;
        if (e200_ogg_crc(page, 27 + nl + len) != want) break;
        if (pages == 0) {
            if (len < 19 || memcmp(page + 27 + nl, "OpusHead", 8) != 0) break;
            pre_skip = page[27 + nl + 10] | page[27 + nl + 11] << 8;
        }
        uint64_t g = 0;
        for (int i = 7; i >= 0; i--) g = g << 8 | page[6 + i];
        if (pages >= 2) granule = g;
        pos += (long)(27 + nl + len);
        good = pos;
        pages++;
    }
    free(page);
    bool ok = pages >= 2 && fflush(f) == 0 && ftruncate(fileno(f), good) == 0;
    fclose(f);
    if (!ok) return -1;
    uint64_t g = granule > (uint64_t)pre_skip ? granule - (uint64_t)pre_skip : 0;
    return (int64_t)(g / 3u);
}
