#define _POSIX_C_SOURCE 200809L
/* Reading aloud (speech.h): the text as it is heard, its pieces, and whole
 * readings against a speech server and a speaker of the test's own; then
 * the editor's keys for it. */
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/complete.h"
#include "e200/speech.h"

#define FAKE_KEY "sk-test-not-a-key"

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* ---- The text ------------------------------------------------------------ */

static bool plain_is(const char *md, const char *expect)
{
    size_t n = strlen(md);
    char *out = malloc(n + 1);
    size_t k = e200_speech_plain(md, n, out);
    bool ok = k == strlen(expect) && strcmp(out, expect) == 0;
    if (!ok) fprintf(stderr, "  \"%s\" gave \"%s\", expected \"%s\"\n", md, out, expect);
    free(out);
    return ok;
}

static void test_plain(void)
{
    CHECK(plain_is("Just text.", "Just text."));
    CHECK(plain_is("", ""));
    CHECK(plain_is("## A heading\n\nText", "A heading\n\nText"));
    CHECK(plain_is("#tag stays", "#tag stays"));
    CHECK(plain_is("- milk\n* eggs\n+ tea\n1. first", "milk\neggs\ntea\n1. first"));
    CHECK(plain_is("  - [ ] call\n- [x] done", "call\ndone"));
    CHECK(plain_is("> quoted\n> > twice", "quoted\ntwice"));
    CHECK(plain_is("a **bold** and *slanted* and __under__ ~~gone~~",
                   "a bold and slanted and under gone"));
    CHECK(plain_is("_all_ of file_name_x, 3 * 4", "all of file_name_x, 3 * 4"));
    CHECK(plain_is("run `make -j`", "run make -j"));
    CHECK(plain_is("```c\nint x;\n```\nafter", "\nint x;\n\nafter"));
    CHECK(plain_is("one\n---\ntwo", "one\n\ntwo"));
    CHECK(plain_is("see [[ideas/plan]] and [[x|the plan]]", "see ideas/plan and the plan"));
    CHECK(plain_is("[text](https://a.example/b) ![pic](c.png)", "text pic"));
    CHECK(plain_is("at https://www.example.org/a/b?c=d, then", "at www.example.org then"));
    CHECK(plain_is("[not a link] [[open", "[not a link] [[open"));
    CHECK(plain_is("a \\* b", "a * b"));
    CHECK(plain_is("| a | b |", ", a , b ,"));
    CHECK(plain_is("x\x01y\r\nz", "xy\nz"));
    /* 「**太字**」です。 */
    CHECK(plain_is("\xE3\x80\x8C**\xE5\xA4\xAA\xE5\xAD\x97**\xE3\x80\x8D\xE3\x81\xA7\xE3\x81\x99",
                   "\xE3\x80\x8C\xE5\xA4\xAA\xE5\xAD\x97\xE3\x80\x8D\xE3\x81\xA7\xE3\x81\x99"));
}

static void test_piece(void)
{
    CHECK_EQ(e200_speech_piece("Short.", 6), 6);
    CHECK_EQ(e200_speech_piece("", 0), 0);
    /* 40 sentences of 20 letters: cut after a whole one, in time. */
    char text[2000];
    size_t n = 0;
    for (int i = 0; i < 40; i++) n += (size_t)sprintf(text + n, "Nineteen letters as. ");
    size_t k = e200_speech_piece(text, n);
    CHECK(k > 200 && k < 400);
    CHECK_EQ(text[k - 1], '.');
    /* A paragraph's end is better than a later sentence's. */
    text[209] = '\n';
    CHECK_EQ(e200_speech_piece(text, n), 210);
    /* but not one that comes at once. */
    text[209] = ' ';
    text[20] = '\n';
    CHECK(e200_speech_piece(text, n) > 200);
    /* No sentence: at a space; no space: anywhere but within a character. */
    memset(text, 'a', 1000);
    text[300] = ' ';
    CHECK_EQ(e200_speech_piece(text, 1000), 301);
    n = 0;
    for (int i = 0; i < 400; i++) n += (size_t)sprintf(text + n, "\xE3\x81\x82"); /* あ */
    k = e200_speech_piece(text, n);
    CHECK(k > 300 && k < 600 && k % 3 == 0);
    memcpy(text + 3 * 99, "\xE3\x80\x82", 3); /* 。 */
    CHECK_EQ(e200_speech_piece(text, n), 300);
    /* A point within a number ends nothing. */
    n = 0;
    for (int i = 0; i < 200; i++) n += (size_t)sprintf(text + n, "3.14159,");
    k = e200_speech_piece(text, n);
    CHECK(text[k] != '1' || text[k - 1] != '.' || k > 380);
}

static void test_volume(void)
{
    CHECK_EQ(e200_volume_gain(0), 0);
    CHECK_EQ(e200_volume_gain(E200_VOLUME_MAX), 32768);
    for (int i = 1; i <= E200_VOLUME_MAX; i++) CHECK(e200_volume_gain(i) > e200_volume_gain(i - 1));
    static int16_t tone[2400];
    e200_volume_tone(tone, 2400, 24000, E200_VOLUME_MAX);
    int peak = 0, crossings = 0;
    for (int i = 1; i < 2400; i++) {
        if (tone[i] > peak) peak = tone[i];
        if ((tone[i] < 0) != (tone[i - 1] < 0)) crossings++;
    }
    CHECK(peak > 16000 && peak <= 16400);
    CHECK(crossings >= 130 && crossings <= 134); /* 660 Hz for 0.1 s */
    CHECK_EQ(tone[0], 0);
    CHECK_EQ(tone[2399], 0);
}

static void on_raw(void *ctx, const char *data, size_t n)
{
    char *to = ctx;
    strncat(to, data, n);
}

static void test_stream_raw(void)
{
    static const char reply[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/pcm;rate=44100;channels=1\r\n"
                                "Transfer-Encoding: chunked\r\n\r\n"
                                "5\r\nab\ncd\r\n3\r\nefg\r\n0\r\n\r\n";
    for (size_t step = 1; step < 9; step++) {
        e200_stream st;
        char got[32] = "";
        e200_stream_init(&st, NULL, 0);
        st.on_raw = on_raw;
        st.event_ctx = got;
        e200_stream_status s = E200_STREAM_MORE;
        for (size_t i = 0; i < sizeof reply - 1; i += step) {
            size_t n = sizeof reply - 1 - i < step ? sizeof reply - 1 - i : step;
            s = e200_stream_feed(&st, reply + i, n);
        }
        CHECK_EQ(s, E200_STREAM_DONE);
        CHECK(strcmp(got, "ab\ncdefg") == 0);
        CHECK_EQ(st.audio_rate, 44100);
        CHECK(st.keep_alive);
        e200_stream_free(&st);
    }
}

/* ---- The server ---------------------------------------------------------- */

/* How the next answers go, one mode each, the last for all that follow. */
enum {
    A_SOUND,  /* the sound: a ramp that goes on from piece to piece */
    A_ODD,    /* the same with half a sample after it */
    A_BROKEN, /* half of it, and the connection closed */
    A_CLOSE,  /* the connection closed at once */
    A_EMPTY,  /* 200 and nothing */
    A_MP3,    /* 200 and sound that is not PCM */
    A_SLOW,   /* the sound with a pause in the middle */
    A_401,
    A_402,
    A_500
};
#define PIECE_SAMPLES 24000 /* of each answer */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int srv_fd, srv_port;
static pthread_t srv_thread;
static bool srv_stop;
static int modes[8], nmodes;
static int requests, connections, authorized;
static char bodies[8][4096];
static int next_sample;

static int get(const int *p)
{
    pthread_mutex_lock(&lock);
    int v = *p;
    pthread_mutex_unlock(&lock);
    return v;
}

static void send_all(int fd, const void *p, size_t n)
{
    const char *s = p;
    while (n > 0) {
        ssize_t k = send(fd, s, n, MSG_NOSIGNAL);
        if (k <= 0) return;
        s += k;
        n -= (size_t)k;
    }
}

static void send_str(int fd, const char *s)
{
    send_all(fd, s, strlen(s));
}

static void send_ramp(int fd, int samples, bool odd)
{
    static uint8_t pcm[2 * PIECE_SAMPLES + 1];
    pthread_mutex_lock(&lock);
    for (int i = 0; i < samples; i++) {
        uint16_t v = (uint16_t)(next_sample++ % 30000);
        pcm[2 * i] = (uint8_t)v;
        pcm[2 * i + 1] = (uint8_t)(v >> 8);
    }
    pthread_mutex_unlock(&lock);
    pcm[2 * samples] = 7;
    size_t n = (size_t)samples * 2 + (odd ? 1 : 0);
    /* Chunks of an odd size, so that samples are cut in two. */
    for (size_t at = 0; at < n;) {
        size_t k = n - at < 4095 ? n - at : 4095;
        char head[16];
        snprintf(head, sizeof head, "%zx\r\n", k);
        send_str(fd, head);
        send_all(fd, pcm + at, k);
        send_str(fd, "\r\n");
        at += k;
    }
}

/* False when the connection is to be closed. */
static bool respond(int fd, int mode)
{
    static const char ok[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/pcm;rate=24000;channels=1\r\n"
                             "Transfer-Encoding: chunked\r\n\r\n";
    switch (mode) {
    case A_401:
        send_str(fd, "HTTP/1.1 401 Unauthorized\r\nContent-Length: 2\r\n\r\n{}");
        return true;
    case A_402:
        send_str(fd, "HTTP/1.1 402 Payment Required\r\nContent-Length: 2\r\n\r\n{}");
        return true;
    case A_500:
        send_str(fd, "HTTP/1.1 500 Oh\r\nContent-Length: 2\r\n\r\n{}");
        return true;
    case A_CLOSE: return false;
    case A_MP3:
        send_str(fd, "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: 8\r\n\r\nID3abcde");
        return true;
    case A_EMPTY: send_str(fd, ok); send_str(fd, "0\r\n\r\n"); return true;
    default: break;
    }
    send_str(fd, ok);
    if (mode == A_BROKEN) {
        send_ramp(fd, PIECE_SAMPLES / 2, false);
        return false;
    }
    if (mode == A_SLOW) {
        send_ramp(fd, PIECE_SAMPLES / 2, false);
        sleep_ms(400);
        send_ramp(fd, PIECE_SAMPLES / 2, false);
    } else {
        send_ramp(fd, PIECE_SAMPLES, mode == A_ODD);
    }
    send_str(fd, "0\r\n\r\n");
    return true;
}

static bool serve_one(int fd)
{
    static char buf[16384];
    size_t len = 0;
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        pthread_mutex_lock(&lock);
        bool stop = srv_stop;
        pthread_mutex_unlock(&lock);
        if (stop) return false;
        if (poll(&p, 1, 20) <= 0) continue;
        ssize_t n = recv(fd, buf + len, sizeof buf - 1 - len, 0);
        if (n <= 0) return false;
        len += (size_t)n;
        buf[len] = '\0';
        char *end = strstr(buf, "\r\n\r\n");
        const char *cl = strstr(buf, "Content-Length: ");
        if (!end || !cl || len < (size_t)(end + 4 - buf) + strtoul(cl + 16, NULL, 10)) continue;
        pthread_mutex_lock(&lock);
        int i = requests++;
        if (strstr(buf, "Authorization: Bearer " FAKE_KEY "\r\n") &&
            strncmp(buf, "POST /v1/audio/speech HTTP/1.1\r\n", 32) == 0)
            authorized++;
        if (i < 8) snprintf(bodies[i], sizeof bodies[i], "%s", end + 4);
        int mode = modes[i < nmodes ? i : nmodes - 1];
        pthread_mutex_unlock(&lock);
        return respond(fd, mode);
    }
}

static void *srv_main(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&lock);
        bool stop = srv_stop;
        pthread_mutex_unlock(&lock);
        if (stop) return NULL;
        struct pollfd p = {srv_fd, POLLIN, 0};
        if (poll(&p, 1, 20) <= 0) continue;
        int fd = accept(srv_fd, NULL, NULL);
        if (fd < 0) continue;
        pthread_mutex_lock(&lock);
        connections++;
        pthread_mutex_unlock(&lock);
        while (serve_one(fd)) {}
        close(fd);
    }
}

static bool srv_start(void)
{
    srv_fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t n = sizeof addr;
    if (srv_fd < 0 || bind(srv_fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(srv_fd, 8) != 0 || getsockname(srv_fd, (struct sockaddr *)&addr, &n) != 0)
        return false;
    srv_port = ntohs(addr.sin_port);
    return pthread_create(&srv_thread, NULL, srv_main, NULL) == 0;
}

static void srv_end(void)
{
    pthread_mutex_lock(&lock);
    srv_stop = true;
    pthread_mutex_unlock(&lock);
    pthread_join(srv_thread, NULL);
    close(srv_fd);
}

static void answers(int n, const int *m)
{
    pthread_mutex_lock(&lock);
    nmodes = n;
    memcpy(modes, m, (size_t)n * sizeof *m);
    requests = connections = authorized = next_sample = 0;
    memset(bodies, 0, sizeof bodies);
    pthread_mutex_unlock(&lock);
}

/* ---- The speaker ---------------------------------------------------------- */

static int spk_users, spk_starts, spk_rate, spk_heard, spk_wrong, spk_drained;
static int spk_pace_us = 100; /* for each block: much faster than the voice */
static int spk_take_at = -1;  /* taken away after so many samples */

static bool spk_start(int rate)
{
    pthread_mutex_lock(&lock);
    bool ok = spk_users == 0;
    if (ok) {
        spk_users = 1;
        spk_starts++;
        spk_rate = rate;
        spk_heard = 0;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static int spk_write(const int16_t *buf, size_t n, int timeout_ms)
{
    (void)timeout_ms;
    if (n > 200) n = 200; /* not all at once, as on a board */
    struct timespec ts = {0, get(&spk_pace_us) * 1000L};
    nanosleep(&ts, NULL);
    pthread_mutex_lock(&lock);
    bool taken = spk_take_at >= 0 && spk_heard >= spk_take_at;
    for (size_t i = 0; i < n && !taken; i++)
        if (buf[i] != (spk_heard + (int)i) % 30000) spk_wrong++;
    if (!taken) spk_heard += (int)n;
    pthread_mutex_unlock(&lock);
    return taken ? -1 : (int)n;
}

static void spk_stop(bool drain)
{
    pthread_mutex_lock(&lock);
    spk_users = 0;
    if (drain) spk_drained++;
    pthread_mutex_unlock(&lock);
}

static const e200_speaker_ops speaker = {spk_start, spk_write, spk_stop};

/* ---- Readings -------------------------------------------------------------- */

static void settings_for(e200_settings *s)
{
    char url[96];
    e200_settings_defaults(s);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/audio/speech", srv_port);
    CHECK(e200_settings_set(s, "E200_TTS_URL", url));
    CHECK(e200_settings_set(s, "OPENROUTER_API_KEY", FAKE_KEY));
    CHECK(e200_settings_set(s, "E200_TTS_MODEL", "some/model"));
    CHECK(e200_settings_set(s, "E200_TTS_VOICE", "Puck"));
}

static char why[32];

static e200_reader_state wait_end(e200_reader *r)
{
    e200_reader_state s = E200_READER_LOADING;
    for (int i = 0; i < 10000; i++) {
        s = e200_reader_poll(r, why, sizeof why);
        if (s != E200_READER_LOADING && s != E200_READER_PLAYING) break;
        sleep_ms(1);
    }
    return s;
}

static bool all_gone(void)
{
    for (int i = 0; i < 5000 && e200_speech_live() > 0; i++) sleep_ms(1);
    return e200_speech_live() == 0 && get(&spk_users) == 0;
}

static bool start(e200_reader *r, const char *text)
{
    why[0] = '\0';
    return e200_reader_start(r, text, strlen(text), why, sizeof why);
}

static void test_reading(void)
{
    static e200_settings s;
    settings_for(&s);
    CHECK(e200_reader_new(&s, NULL) == NULL); /* no speaker */
    e200_reader *r = e200_reader_new(&s, &speaker);
    CHECK(r != NULL);
    if (!r) return;
    CHECK_EQ(e200_reader_poll(r, why, sizeof why), E200_READER_IDLE);

    answers(1, (const int[]){A_SOUND});
    CHECK(start(r, "# Say \"this\"\n\nNow\\\\."));
    CHECK(e200_reader_busy(r));
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    CHECK(!e200_reader_busy(r));
    CHECK_EQ(e200_reader_poll(r, why, sizeof why), E200_READER_IDLE);
    CHECK_EQ(get(&requests), 1);
    CHECK_EQ(get(&authorized), 1);
    CHECK_EQ(get(&spk_heard), PIECE_SAMPLES);
    CHECK_EQ(get(&spk_wrong), 0);
    CHECK_EQ(get(&spk_rate), 24000);
    CHECK_EQ(get(&spk_drained), 1);
    CHECK(strcmp(bodies[0], "{\"model\":\"some/model\",\"voice\":\"Puck\",\"response_format\":"
                            "\"pcm\",\"input\":\"Say \\\"this\\\"\\u000a\\u000aNow\\\\.\"}") == 0);
    CHECK(all_gone());

    /* A longer text: pieces one after another on one connection, their
     * sound joined without a seam, also where one ends on half a sample. */
    static char text[1400];
    size_t n = 0;
    for (int i = 0; i < 50; i++) n += (size_t)sprintf(text + n, "Sentence number %d ends. ", i);
    answers(1, (const int[]){A_SOUND});
    CHECK(start(r, text));
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    int pieces = get(&requests);
    CHECK(pieces >= 3 && pieces <= 8);
    CHECK_EQ(get(&connections), 1);
    CHECK_EQ(get(&spk_heard), pieces * PIECE_SAMPLES);
    CHECK_EQ(get(&spk_wrong), 0);
    answers(1, (const int[]){A_ODD});
    CHECK(start(r, text));
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    CHECK_EQ(get(&spk_heard), pieces * (PIECE_SAMPLES + 1));
    pthread_mutex_lock(&lock);
    spk_wrong = 0; /* the added samples are no part of the ramp */
    pthread_mutex_unlock(&lock);

    /* The sound runs dry and comes back. */
    answers(1, (const int[]){A_SLOW});
    CHECK(start(r, "Slowly."));
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    CHECK_EQ(get(&spk_heard), PIECE_SAMPLES);
    CHECK_EQ(get(&spk_wrong), 0);

    /* Once more after a dropped connection, a server error, no sound. */
    for (int m = A_CLOSE; m <= A_500; m++) {
        if (m != A_CLOSE && m != A_500 && m != A_EMPTY) continue;
        answers(2, (const int[]){m, A_SOUND});
        CHECK(start(r, "Again."));
        CHECK_EQ(wait_end(r), E200_READER_DONE);
        CHECK_EQ(get(&requests), 2);
        CHECK_EQ(get(&spk_heard), PIECE_SAMPLES);
    }

    /* Failures, each said; what came before one is heard. */
    static const struct { int mode, requests; const char *why; } bad[] = {
        {A_401, 1, "Key refused"}, {A_402, 1, "No credit left"}, {A_500, 2, "Not read (500)"},
        {A_EMPTY, 2, "No sound came"}, {A_CLOSE, 2, "No connection"},
        {A_MP3, 1, "Not PCM sound"}, {A_BROKEN, 1, "Broke off"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        answers(1, &bad[i].mode);
        pthread_mutex_lock(&lock);
        spk_heard = 0;
        pthread_mutex_unlock(&lock);
        CHECK(start(r, "No."));
        CHECK_EQ(wait_end(r), E200_READER_FAILED);
        if (strcmp(why, bad[i].why) != 0) fprintf(stderr, "  \"%s\" for \"%s\"\n", why, bad[i].why);
        CHECK(strcmp(why, bad[i].why) == 0);
        CHECK(strlen(why) < E200_APP_MSG_MAX);
        CHECK_EQ(get(&requests), bad[i].requests);
        CHECK_EQ(get(&spk_heard), bad[i].mode == A_BROKEN ? PIECE_SAMPLES / 2 : 0);
    }
    CHECK(!start(r, " \n- **\n"));
    CHECK(strcmp(why, "Nothing to read") == 0);
    CHECK(all_gone());

    /* Stopped in the middle; another at once in its place. */
    pthread_mutex_lock(&lock);
    spk_pace_us = 2000;
    spk_starts = 0;
    pthread_mutex_unlock(&lock);
    answers(1, (const int[]){A_SOUND});
    CHECK(start(r, text));
    for (int i = 0; i < 5000 && e200_reader_poll(r, why, sizeof why) != E200_READER_PLAYING; i++)
        sleep_ms(1);
    CHECK_EQ(e200_reader_poll(r, why, sizeof why), E200_READER_PLAYING);
    answers(1, (const int[]){A_SOUND});
    CHECK(start(r, "The second."));
    pthread_mutex_lock(&lock);
    spk_pace_us = 100;
    pthread_mutex_unlock(&lock);
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    CHECK_EQ(get(&spk_starts), 2);
    CHECK(start(r, text));
    e200_reader_stop(r);
    CHECK(!e200_reader_busy(r));
    CHECK(all_gone());

    /* The microphone takes the speaker: the reading just ends. */
    pthread_mutex_lock(&lock);
    spk_take_at = 4000;
    pthread_mutex_unlock(&lock);
    answers(1, (const int[]){A_SOUND});
    CHECK(start(r, text));
    CHECK_EQ(wait_end(r), E200_READER_DONE);
    pthread_mutex_lock(&lock);
    spk_take_at = -1;
    pthread_mutex_unlock(&lock);
    CHECK(start(r, text));
    e200_reader_free(r); /* in the middle of it */
    CHECK(all_gone());

    /* No key; an address that is none. */
    s.api_key[0] = '\0';
    r = e200_reader_new(&s, &speaker);
    CHECK(!start(r, "Hello."));
    CHECK(strcmp(why, "No API key") == 0);
    e200_reader_free(r);
}

/* ---- The editor ------------------------------------------------------------ */

static const e200_display_profile profile = {.width = 640, .height = 200, .default_font_px = 16};
static uint8_t fb_bits[E200_FB_BYTES(640, 200)];

static void press(e200_app *app, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {.key = key, .ch = ch, .mods = mods};
    CHECK(e200_app_handle_key(app, &ev));
}

static bool body_says(int i, const char *text)
{
    pthread_mutex_lock(&lock);
    bool has = strstr(bodies[i], text) != NULL;
    pthread_mutex_unlock(&lock);
    return has;
}

static bool settle(e200_app *app)
{
    for (int i = 0; i < 10000 && e200_reader_busy(app->reader); i++) sleep_ms(1);
    return e200_app_tick(app, 1000, true);
}

static void test_editor_keys(void)
{
    FILE *f = fopen("read.md", "wb");
    CHECK(f != NULL);
    if (!f) return;
    fputs("First line\nof a paragraph.\n\nThe second.\n\n\n[[other]] link\n", f);
    fclose(f);
    static e200_app app;
    CHECK(e200_app_open(&app, &profile, ".", "read.md"));
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    CHECK(strcmp(app.msg, "No speaker") == 0);

    static e200_settings s;
    settings_for(&s);
    e200_reader *r = e200_reader_new(&s, &speaker);
    e200_app_set_reader(&app, r);
    answers(1, (const int[]){A_SOUND});
    /* The paragraph at the cursor. */
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    CHECK(strcmp(app.msg, "Reading...") == 0);
    CHECK(settle(&app));
    CHECK(body_says(0, "\"First line\\u000aof a paragraph.\""));
    CHECK_EQ(app.msg[0], '\0'); /* no longer "Reading..." */
    CHECK(!e200_app_tick(&app, 1001, true));

    /* Marked: F6 reads it, and does not follow a link; again, it stops. */
    answers(1, (const int[]){A_SOUND});
    press(&app, E200_KEY_RIGHT, 0, E200_MOD_SHIFT | E200_MOD_CTRL);
    press(&app, E200_KEY_F6, 0, 0);
    CHECK(settle(&app));
    CHECK(body_says(0, "\"First\""));
    CHECK_EQ(app.msg[0], '\0');
    /* Stopped from outside, as the lock does; another message stays. */
    press(&app, E200_KEY_F6, 0, 0);
    e200_reader_stop(r);
    CHECK(e200_app_tick(&app, 1002, true));
    CHECK_EQ(app.msg[0], '\0');
    press(&app, E200_KEY_F6, 0, 0);
    strcpy(app.msg, "Saved");
    CHECK(settle(&app));
    CHECK(strcmp(app.msg, "Saved") == 0);
    pthread_mutex_lock(&lock);
    spk_pace_us = 5000;
    pthread_mutex_unlock(&lock);
    press(&app, E200_KEY_F6, 0, 0);
    CHECK(e200_reader_busy(r));
    e200_fb fb;
    CHECK_EQ(e200_fb_init(&fb, fb_bits, sizeof fb_bits, 640, 200), 0);
    e200_app_render(&app, &fb);
    press(&app, E200_KEY_LEFT, 0, 0); /* nothing marked, still Stop */
    CHECK(e200_reader_busy(r));
    press(&app, E200_KEY_F6, 0, 0);
    CHECK(!e200_reader_busy(r));
    CHECK(strcmp(app.msg, "Stopped") == 0);
    /* Esc stops too, and typing does not. */
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    press(&app, E200_KEY_CHAR, 'x', 0);
    CHECK(e200_reader_busy(r));
    press(&app, E200_KEY_ESC, 0, 0);
    CHECK(!e200_reader_busy(r));
    press(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL);

    CHECK(all_gone());

    /* An empty line; a refusal, said once the answer is there. */
    press(&app, E200_KEY_DOWN, 0, 0);
    press(&app, E200_KEY_DOWN, 0, 0);
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    CHECK(strcmp(app.msg, "Nothing marked") == 0);
    press(&app, E200_KEY_DOWN, 0, 0);
    answers(1, (const int[]){A_402});
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    CHECK(settle(&app));
    CHECK(strcmp(app.msg, "No credit left") == 0);

    /* Closing the note stops it. */
    answers(1, (const int[]){A_SOUND});
    press(&app, E200_KEY_CHAR, 'r', E200_MOD_CTRL);
    e200_app_close(&app);
    CHECK(!e200_reader_busy(r));
    e200_reader_free(r);
    CHECK(all_gone());
    remove("read.md");
}

int main(void)
{
    test_plain();
    test_piece();
    test_volume();
    test_stream_raw();
    CHECK(srv_start());
    test_reading();
    test_editor_keys();
    srv_end();
    return check_report("speech");
}
