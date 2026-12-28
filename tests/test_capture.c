/* Captures: the store on the card, sending to a stand-in Hub, the capture
 * key on the app host and the capture box. */
#define _DEFAULT_SOURCE /* mkdtemp, usleep */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "check.h"
#include "e200/capture.h"
#include "e200/app.h"
#include "e200/capture_app.h"
#include "e200/host.h"
#include "e200/profile.h"
#include "e200/oggopus.h"
#include "e200/recorder.h"
#include "opus.h"
#include <math.h>
#include "e200/upload.h"

#define CHECK_STR(a, b)                                                          \
    do {                                                                         \
        const char *check_s = (a), *check_t = (b);                               \
        check_count++;                                                           \
        if (strcmp(check_s, check_t) != 0) {                                     \
            check_failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s is \"%s\", not \"%s\"\n", __FILE__,  \
                    __LINE__, #a, check_s, check_t);                             \
        }                                                                        \
    } while (0)

static char root[256];

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[70000];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    if (len) *len = n;
    return buf;
}

static bool exists(const char *dir, const char *id)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/%s.json", dir, id);
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* A fresh store in its own folder under the test's root. */
static void fresh_store(e200_capture_store *st, const char *name, char *dir, size_t cap)
{
    snprintf(dir, cap, "%s/%s", root, name);
    CHECK(e200_capture_store_init(st, dir));
    CHECK(e200_capture_store_ready(st));
}

static void make(e200_capture *c, int64_t ms, uint8_t seed, const char *text)
{
    uint8_t rnd[10];
    memset(rnd, seed, sizeof rnd);
    memset(c, 0, sizeof *c);
    e200_capture_make_id(c->id, ms, rnd);
    c->kind = "text";
    c->unix_ms = ms;
    c->uptime_ms = 1234;
    c->tz = "JST-9";
    c->device = "esp200";
    c->app = "Notes";
    c->where = "ideas.md:3";
    c->text = text;
    c->text_len = strlen(text);
}

/* ---- IDs and the file ---------------------------------------------------------- */

static void test_ids(void)
{
    static const uint8_t rnd[10] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    char id[E200_CAPTURE_ID_SIZE];
    /* 2026-11-30 01:37:00.123 UTC. */
    e200_capture_make_id(id, 1796002620123LL, rnd);
    CHECK_STR(id, "01a22a19-22db-7fff-bfff-ffffffffffff");
    CHECK(e200_capture_id_valid(id));
    static const uint8_t zero[10] = {0};
    e200_capture_make_id(id, 0, zero);
    CHECK_STR(id, "00000000-0000-7000-8000-000000000000");
    CHECK(e200_capture_id_valid(id));
    CHECK(!e200_capture_id_valid("01a22a19-22db-4fff-bfff-ffffffffffff")); /* version 4 */
    CHECK(!e200_capture_id_valid("01A22A19-22DB-7FFF-BFFF-FFFFFFFFFFFF")); /* upper case */
    CHECK(!e200_capture_id_valid("01a22a19-22db-7fff-bfff-fffffffffff"));
    CHECK(!e200_capture_id_valid("../../etc/passwd-00000000000000000000"));
    CHECK(!e200_capture_id_valid(NULL));
    /* Later times sort later. */
    char a[E200_CAPTURE_ID_SIZE], b[E200_CAPTURE_ID_SIZE];
    e200_capture_make_id(a, 1796002620123LL, rnd);
    e200_capture_make_id(b, 1796002620124LL, zero);
    CHECK(strcmp(a, b) < 0);
}

static void test_json(void)
{
    e200_capture c;
    make(&c, 1796002620123LL, 1, "line \"one\"\n\ttab \\ \x01 \xE6\x97\xA5\xFF");
    size_t len;
    char *j = e200_capture_json(&c, &len);
    CHECK(j != NULL);
    char want[512];
    snprintf(want, sizeof want,
             "{\"schema\":1,\"id\":\"%s\",\"kind\":\"text\",\"captured_at\":"
             "\"2026-11-30T01:37:00.123Z\",\"tz\":\"JST-9\",\"uptime_ms\":1234,"
             "\"device\":\"esp200\",\"app\":\"Notes\",\"where\":\"ideas.md:3\","
             "\"text\":\"line \\\"one\\\"\\n\\ttab \\\\ \\u0001 \xE6\x97\xA5\xEF\xBF\xBD\"}\n",
             c.id);
    CHECK_STR(j, want);
    CHECK_EQ(len, strlen(want));
    free(j);
    /* No clock: null. */
    c.unix_ms = 0;
    j = e200_capture_json(&c, NULL);
    CHECK(j && strstr(j, "\"captured_at\":null,"));
    free(j);
}

static void test_store(void)
{
    e200_capture_store st;
    char dir[512];
    fresh_store(&st, "store", dir, sizeof dir);
    e200_capture c1, c2, c3;
    make(&c3, 3000, 3, "third");
    make(&c1, 1000, 1, "first");
    make(&c2, 2000, 2, "second");
    CHECK(e200_capture_save(&st, &c3));
    CHECK(e200_capture_save(&st, &c1));
    CHECK(e200_capture_save(&st, &c2));
    char ids[4][E200_CAPTURE_ID_SIZE];
    CHECK_EQ(e200_capture_pending(&st, ids, 4), 3);
    CHECK_STR(ids[0], c1.id);
    CHECK_STR(ids[1], c2.id);
    CHECK_STR(ids[2], c3.id);
    CHECK_EQ(e200_capture_pending(&st, ids, 1), 3); /* the count, beyond max */
    char path[1024];
    CHECK(e200_capture_pending_path(&st, c1.id, path, sizeof path));
    CHECK(strstr(slurp(path, NULL), "\"text\":\"first\"") != NULL);

    CHECK(e200_capture_done(&st, c1.id, false));
    CHECK(exists(st.sent, c1.id));
    CHECK(!exists(st.pending, c1.id));
    CHECK(e200_capture_done(&st, c2.id, true));
    CHECK(exists(st.rejected, c2.id));
    CHECK_EQ(e200_capture_pending(&st, ids, 4), 1);
    /* Done twice: the second finds it gone. */
    CHECK(!e200_capture_done(&st, c1.id, false));
    /* Not an ID: never a path. */
    CHECK(!e200_capture_done(&st, "../x", false));

    /* A write cut short after the new file was complete is recovered by
     * the listing; one with nothing whole is not. */
    e200_capture c4;
    make(&c4, 4000, 4, "fourth");
    char *j = e200_capture_json(&c4, NULL);
    snprintf(path, sizeof path, "%s/%s.json.e200new", st.pending, c4.id);
    FILE *f = fopen(path, "wb");
    fputs(j, f);
    fclose(f);
    free(j);
    CHECK_EQ(e200_capture_pending(&st, ids, 4), 2);
    CHECK_STR(ids[1], c4.id);

    /* Tidy keeps the newest. */
    CHECK(e200_capture_done(&st, c3.id, false));
    CHECK(e200_capture_done(&st, c4.id, false));
    CHECK_EQ(e200_capture_tidy(&st, 1), 2);
    CHECK(!exists(st.sent, c1.id));
    CHECK(!exists(st.sent, c3.id));
    CHECK(exists(st.sent, c4.id));
    CHECK_EQ(e200_capture_tidy(&st, 1), 0);

    /* No card: the store cannot be made, and saving says so. */
    e200_capture_store none;
    CHECK(e200_capture_store_init(&none, "/proc/e200-no-such-card"));
    CHECK(!e200_capture_save(&none, &c4));
}

/* ---- Sending: a stand-in Hub ------------------------------------------------------ */

static int srv_fd, srv_port;
/* The status the Hub gives each request in turn; 0 closes without one. */
static int answers[16], n_answers, n_requests;
/* The body of a 200 answer, when set (a transcript). */
static char answer_body[256];
/* GETs (transcripts) take their statuses from a queue of their own while
 * it has any, as the real Hub answers by path. */
static int get_answers[16], n_get, i_get;
static char last_request[80000];
static pthread_mutex_t srv_lock = PTHREAD_MUTEX_INITIALIZER;

static void *serve(void *arg)
{
    (void)arg;
    for (;;) {
        int fd = accept(srv_fd, NULL, NULL);
        if (fd < 0) return NULL;
        char buf[80000];
        size_t got = 0;
        /* Headers, then the body by its length. */
        long want = -1;
        while (got < sizeof buf - 1) {
            ssize_t r = recv(fd, buf + got, sizeof buf - 1 - got, 0);
            if (r <= 0) break;
            got += (size_t)r;
            buf[got] = '\0';
            char *end = strstr(buf, "\r\n\r\n");
            if (end && want < 0) {
                char *cl = strstr(buf, "Content-Length: ");
                want = (long)(end + 4 - buf) + (cl ? atol(cl + 16) : 0);
            }
            if (want >= 0 && (long)got >= want) break;
        }
        pthread_mutex_lock(&srv_lock);
        memcpy(last_request, buf, got + 1);
        int status;
        if (strncmp(buf, "GET ", 4) == 0 && n_get > 0) {
            status = i_get < n_get ? get_answers[i_get] : get_answers[n_get - 1];
            i_get++;
        } else {
            status = n_requests < n_answers ? answers[n_requests] : 500;
            n_requests++;
        }
        pthread_mutex_unlock(&srv_lock);
        if (status) {
            char out[512];
            pthread_mutex_lock(&srv_lock);
            const char *body = status == 200 && answer_body[0] ? answer_body : "{}";
            int len = snprintf(out, sizeof out,
                               "HTTP/1.1 %d X\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                               status, strlen(body), body);
            pthread_mutex_unlock(&srv_lock);
            send(fd, out, (size_t)len, 0);
        }
        close(fd);
    }
}

static void start_server(void)
{
    srv_fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t al = sizeof addr;
    if (srv_fd < 0 || bind(srv_fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(srv_fd, 8) != 0 || getsockname(srv_fd, (struct sockaddr *)&addr, &al) != 0) {
        perror("stub server");
        exit(1);
    }
    srv_port = ntohs(addr.sin_port);
    pthread_t th;
    pthread_create(&th, NULL, serve, NULL);
    pthread_detach(th);
}

static void expect(const int *codes, int n)
{
    pthread_mutex_lock(&srv_lock);
    memcpy(answers, codes, sizeof answers[0] * (size_t)n);
    n_answers = n;
    n_requests = 0;
    pthread_mutex_unlock(&srv_lock);
}

static int requests(void)
{
    pthread_mutex_lock(&srv_lock);
    int n = n_requests;
    pthread_mutex_unlock(&srv_lock);
    return n;
}

static e200_upload_result run(const e200_capture_store *st, const char *base,
                              char (*ids)[E200_CAPTURE_ID_SIZE], int n)
{
    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%d%s", srv_port, base);
    e200_upload_result r;
    memset(&r, 0, sizeof r);
    e200_upload *u = e200_upload_start(st, url, "devkey", (const char(*)[E200_CAPTURE_ID_SIZE])ids, n);
    CHECK(u != NULL);
    if (!u) return r;
    while (!e200_upload_poll(u, &r)) usleep(2000);
    e200_upload_free(u);
    return r;
}

static void test_upload(void)
{
    CHECK_EQ(e200_upload_verdict(201), 1);
    CHECK_EQ(e200_upload_verdict(200), 1);
    CHECK_EQ(e200_upload_verdict(409), 2);
    CHECK_EQ(e200_upload_verdict(401), 0);
    CHECK_EQ(e200_upload_verdict(503), 0);

    e200_capture_store st;
    char dir[512];
    fresh_store(&st, "upload", dir, sizeof dir);
    e200_capture c[5];
    char ids[5][E200_CAPTURE_ID_SIZE];
    for (int i = 0; i < 5; i++) {
        make(&c[i], 1000 * (i + 1), (uint8_t)(i + 1), i == 4 ? "\xE6\x97\xA5\xE6\x9C\xAC" : "x");
        CHECK(e200_capture_save(&st, &c[i]));
        memcpy(ids[i], c[i].id, sizeof ids[i]);
    }

    /* Stored, already there, refused for good, then the key refused: the
     * fourth and fifth stay. */
    static const int a1[] = {201, 200, 409, 401};
    expect(a1, 4);
    e200_upload_result r = run(&st, "/hub/", ids, 5);
    CHECK_EQ(r.sent, 2);
    CHECK_EQ(r.rejected, 1);
    CHECK(r.stopped);
    CHECK(r.key_refused);
    CHECK_EQ(r.http_status, 401);
    CHECK_EQ(requests(), 4);
    CHECK(exists(st.sent, ids[0]) && exists(st.sent, ids[1]));
    CHECK(exists(st.rejected, ids[2]));
    CHECK(exists(st.pending, ids[3]) && exists(st.pending, ids[4]));
    /* The request as the Hub sees it. */
    char line[128];
    snprintf(line, sizeof line, "PUT /hub/v1/captures/%s HTTP/1.1\r\n", ids[3]);
    CHECK(strncmp(last_request, line, strlen(line)) == 0);
    CHECK(strstr(last_request, "\r\nAuthorization: Bearer devkey\r\n") != NULL);
    CHECK(strstr(last_request, "\r\nContent-Type: application/json\r\n") != NULL);

    /* A server error stops the run; nothing moves. */
    static const int a2[] = {503};
    expect(a2, 1);
    r = run(&st, "", ids + 3, 2);
    CHECK(r.stopped && !r.key_refused);
    CHECK_STR(r.why, "HTTP 503");
    CHECK_EQ(requests(), 1);
    CHECK(exists(st.pending, ids[3]));

    /* No answer at all (the connection closed): stopped, kept. */
    static const int a3[] = {0};
    expect(a3, 1);
    r = run(&st, "", ids + 3, 2);
    CHECK(r.stopped);
    CHECK_STR(r.why, "no answer");
    CHECK(exists(st.pending, ids[3]));

    /* Both go; the body is the file, Japanese and all. */
    static const int a4[] = {201, 201};
    expect(a4, 2);
    r = run(&st, "/", ids + 3, 2);
    CHECK_EQ(r.sent, 2);
    CHECK(!r.stopped);
    CHECK(strstr(last_request, "\"text\":\"\xE6\x97\xA5\xE6\x9C\xAC\"") != NULL);
    char tmp[1][E200_CAPTURE_ID_SIZE];
    CHECK_EQ(e200_capture_pending(&st, tmp, 1), 0);

    /* Nobody there. */
    e200_capture extra;
    make(&extra, 9000, 9, "y");
    CHECK(e200_capture_save(&st, &extra));
    memcpy(tmp[0], extra.id, sizeof tmp[0]);
    e200_upload *u = e200_upload_start(&st, "http://127.0.0.1:1", "k",
                                       (const char(*)[E200_CAPTURE_ID_SIZE])tmp, 1);
    CHECK(u != NULL);
    while (u && !e200_upload_poll(u, &r)) usleep(2000);
    e200_upload_free(u);
    CHECK(r.stopped);
    CHECK_STR(r.why, "no connection");
    CHECK(exists(st.pending, extra.id));

    /* What cannot be sent at all. */
    CHECK(e200_upload_start(&st, "ftp://x", "k", (const char(*)[E200_CAPTURE_ID_SIZE])tmp, 1) == NULL);
    CHECK(e200_upload_start(&st, "http://x", "a\r\nb", (const char(*)[E200_CAPTURE_ID_SIZE])tmp, 1) ==
          NULL);
}

/* ---- The capture key on the host ---------------------------------------------------- */

typedef struct {
    int keys;
    char app[32], where[64];
} stub;

static e200_host_result stub_key(void *self, const e200_key_event *ev)
{
    stub *s = self;
    s->keys++;
    return ev->key == E200_KEY_ESC ? E200_HOST_LEAVE : E200_HOST_STAY;
}
static void stub_render(void *self, e200_fb *fb)
{
    (void)self;
    (void)fb;
}
static bool stub_tick(void *self, uint64_t now, bool online)
{
    (void)self;
    (void)now;
    (void)online;
    return false;
}
static bool stub_wants(const void *self)
{
    (void)self;
    return false;
}
static bool stub_where(const void *self, char *out, size_t cap)
{
    (void)self;
    snprintf(out, cap, "a.md:7");
    return true;
}
static void stub_capture(void *self, const char *app, const char *where)
{
    stub *s = self;
    snprintf(s->app, sizeof s->app, "%s", app);
    snprintf(s->where, sizeof s->where, "%s", where);
}

static void test_host(void)
{
    static const e200_host_app notes = {.name = "Notes", .key = stub_key, .render = stub_render,
                                        .tick = stub_tick, .wants_tick = stub_wants,
                                        .where = stub_where};
    static const e200_host_app calc = {.name = "Calc", .key = stub_key, .render = stub_render,
                                       .tick = stub_tick, .wants_tick = stub_wants};
    static const e200_host_app box = {.name = "Capture", .key = stub_key, .render = stub_render,
                                      .tick = stub_tick, .wants_tick = stub_wants,
                                      .capture = stub_capture};
    stub sn = {0}, sc = {0}, sb = {0};
    e200_host h;
    e200_host_init(&h);
    e200_host_add(&h, &notes, &sn);
    int cbox = e200_host_add(&h, &box, &sb);
    int ccalc = e200_host_add(&h, &calc, &sc);
    int listed[E200_HOST_MAX_APPS];
    CHECK_EQ(e200_host_listed(&h, listed), 2); /* the box is not listed */
    CHECK_EQ(listed[1], ccalc);

    const e200_key_event cap = {E200_KEY_CAPTURE, 0, 0}, esc = {E200_KEY_ESC, 0, 0},
                         cf10 = {E200_KEY_F10, 0, E200_MOD_CTRL},
                         app2 = {E200_KEY_APP2, 0, 0};
    CHECK(e200_host_handle_key(&h, &cap));
    CHECK_EQ(h.front, cbox);
    CHECK_STR(sb.app, "Notes");
    CHECK_STR(sb.where, "a.md:7");
    /* In the box, the key is the box's. */
    CHECK(e200_host_handle_key(&h, &cap));
    CHECK_EQ(sb.keys, 1);
    CHECK(e200_host_handle_key(&h, &esc));
    CHECK_EQ(h.front, 0);

    /* From an app with nothing to say. */
    CHECK(e200_host_handle_key(&h, &app2));
    CHECK_EQ(h.front, ccalc);
    CHECK(e200_host_handle_key(&h, &cap));
    CHECK_STR(sb.app, "Calc");
    CHECK_STR(sb.where, "");
    CHECK(e200_host_handle_key(&h, &esc));
    CHECK_EQ(h.front, ccalc);
    /* The app used last is Notes, never the box. */
    CHECK(e200_host_handle_key(&h, &cf10));
    CHECK_EQ(h.front, 0);
}

/* ---- The capture box ----------------------------------------------------------------- */

static int64_t fake_time = 1796002620; /* 2026-11-30 01:37:00 UTC */
static uint64_t fake_ms = 100000;
static unsigned rnd_seed = 7;

static int64_t clock_fn(void)
{
    return fake_time;
}
static uint64_t millis_fn(void)
{
    return fake_ms;
}
static void random_fn(void *buf, size_t n)
{
    unsigned char *p = buf;
    for (size_t i = 0; i < n; i++) p[i] = (unsigned char)(rnd_seed++ * 37u);
}

static e200_host_result press(e200_capture_app *a, e200_key key, uint32_t ch, uint8_t mods)
{
    const e200_key_event ev = {key, ch, mods};
    return e200_capture_host_app.key(a, &ev);
}

static void type(e200_capture_app *a, const char *s)
{
    for (; *s; s++) press(a, E200_KEY_CHAR, (unsigned char)*s, 0);
}

static void test_box(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    char dir[512];
    snprintf(dir, sizeof dir, "%s/box", root);
    static e200_capture_app a;
    e200_capture_app_init(&a, profile, dir);
    e200_capture_app_set_env(&a, clock_fn, millis_fn, random_fn, "JST-9", "esp200");

    /* Typed and saved with the capture key. */
    e200_capture_host_app.capture(&a, "Notes", "ideas.md:3");
    type(&a, "hello");
    press(&a, E200_KEY_ENTER, 0, 0);
    type(&a, "world");
    CHECK_EQ(press(&a, E200_KEY_CAPTURE, 0, 0), E200_HOST_LEAVE);
    char ids[4][E200_CAPTURE_ID_SIZE];
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    char path[1024];
    e200_capture_pending_path(&a.store, ids[0], path, sizeof path);
    const char *j = slurp(path, NULL);
    CHECK(strstr(j, "\"captured_at\":\"2026-11-30T01:37:00.000Z\"") != NULL);
    CHECK(strstr(j, "\"app\":\"Notes\",\"where\":\"ideas.md:3\",\"text\":\"hello\\nworld\"") != NULL);
    CHECK(strncmp(ids[0], "01a22a19-22", 11) == 0); /* the time it was opened */

    /* Empty: nothing kept. */
    e200_capture_host_app.capture(&a, "Calc", "");
    CHECK_EQ(press(&a, E200_KEY_F10, 0, 0), E200_HOST_LEAVE);
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    e200_capture_host_app.capture(&a, "Calc", "");
    CHECK_EQ(press(&a, E200_KEY_ESC, 0, 0), E200_HOST_LEAVE);

    /* Esc with text asks; No (the focus at first) keeps it, Yes throws it
     * away. */
    e200_capture_host_app.capture(&a, "Calc", "");
    type(&a, "maybe");
    CHECK_EQ(press(&a, E200_KEY_ESC, 0, 0), E200_HOST_STAY);
    CHECK(e200_capture_host_app.asking(&a));
    CHECK_EQ(press(&a, E200_KEY_ENTER, 0, 0), E200_HOST_STAY);
    CHECK(!e200_capture_host_app.asking(&a));
    CHECK_EQ(e200_buf_len(&a.ed.buf), 5);
    press(&a, E200_KEY_ESC, 0, 0);
    CHECK_EQ(press(&a, E200_KEY_CHAR, 'y', 0), E200_HOST_LEAVE);
    CHECK_EQ(e200_buf_len(&a.ed.buf), 0);
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);

    /* Left open: the draft is written after a pause, and a new start (a
     * restart) finds it; the capture keeps its first time and place. */
    e200_capture_host_app.capture(&a, "Filer", "/sd");
    type(&a, "draft");
    fake_ms += 500;
    e200_capture_host_app.tick(&a, fake_ms, false);
    char draft[1024];
    snprintf(draft, sizeof draft, "%s%s/draft.txt", dir, E200_CAPTURE_DIR);
    CHECK(slurp(draft, NULL) == NULL);
    fake_ms += E200_CAPTURE_DRAFT_PAUSE_MS;
    e200_capture_host_app.tick(&a, fake_ms, false);
    CHECK(slurp(draft, NULL) != NULL);
    e200_capture_app_close(&a);

    static e200_capture_app b;
    e200_capture_app_init(&b, profile, dir);
    e200_capture_app_set_env(&b, clock_fn, millis_fn, random_fn, "JST-9", "esp200");
    fake_time += 3600;
    e200_capture_app_resume(&b);
    CHECK_EQ(e200_buf_len(&b.ed.buf), 5);
    e200_capture_host_app.capture(&b, "Notes", "other.md:1");
    type(&b, "!");
    CHECK_EQ(press(&b, E200_KEY_ENTER, 0, E200_MOD_CTRL), E200_HOST_LEAVE);
    CHECK_EQ(e200_capture_pending(&b.store, ids, 4), 2);
    e200_capture_pending_path(&b.store, ids[1], path, sizeof path);
    j = slurp(path, NULL);
    CHECK(strstr(j, "\"captured_at\":\"2026-11-30T01:37:00.000Z\"") != NULL);
    CHECK(strstr(j, "\"app\":\"Filer\",\"where\":\"/sd\",\"text\":\"draft!\"") != NULL);
    CHECK(slurp(draft, NULL) == NULL); /* saved: the draft is gone */

    /* Sent from the tick once online, one run at a time. */
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", srv_port);
    e200_capture_app_set_hub(&b, url, "devkey");
    static const int ok[] = {201, 201};
    expect(ok, 2);
    e200_capture_host_app.tick(&b, fake_ms, false);
    CHECK_EQ(requests(), 0); /* offline */
    e200_capture_host_app.tick(&b, fake_ms, true);
    CHECK(b.up != NULL);
    for (int i = 0; i < 500 && b.up; i++) {
        usleep(2000);
        e200_capture_host_app.tick(&b, fake_ms, true);
    }
    CHECK(b.up == NULL);
    CHECK_EQ(requests(), 2);
    CHECK_EQ(e200_capture_app_waiting(&b), 0);
    CHECK_EQ(e200_capture_pending(&b.store, ids, 4), 0);

    /* A failure backs off. */
    static const int bad[] = {503};
    expect(bad, 1);
    e200_capture_host_app.capture(&b, "Notes", "");
    type(&b, "z");
    press(&b, E200_KEY_CAPTURE, 0, 0);
    e200_capture_host_app.tick(&b, fake_ms, true);
    for (int i = 0; i < 500 && b.up; i++) {
        usleep(2000);
        e200_capture_host_app.tick(&b, fake_ms, true);
    }
    CHECK_STR(b.hub_state, "Hub: HTTP 503");
    CHECK(b.next_send_ms >= fake_ms + 5000);
    e200_capture_host_app.tick(&b, fake_ms + 1000, true);
    CHECK(b.up == NULL); /* not yet */
    CHECK_EQ(e200_capture_app_waiting(&b), 1);
    e200_capture_app_close(&b);
}

/* ---- Voice memos ------------------------------------------------------------------- */

/* A microphone that gives a ramp, as fast as it is read, or fails. */
static int mic_started, mic_stopped, mic_rate;
static int mic_fail_after = -1; /* reads before it fails, -1 never */
static int16_t mic_next;

static bool fake_start(int rate)
{
    mic_started++;
    mic_rate = rate;
    return true;
}
static int fake_read(int16_t *buf, size_t n, int timeout_ms)
{
    (void)timeout_ms;
    if (mic_fail_after == 0) return -1;
    if (mic_fail_after > 0) mic_fail_after--;
    for (size_t i = 0; i < n; i++) buf[i] = mic_next++;
    usleep(200);
    return (int)n;
}
static void fake_stop(void)
{
    mic_stopped++;
}
static const e200_audio_ops fake_mic = {fake_start, fake_read, fake_stop};

static bool no_start(int rate)
{
    (void)rate;
    return false;
}
static const e200_audio_ops dead_mic = {no_start, fake_read, fake_stop};

static long file_size(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

static void test_recorder(void)
{
    char path[512], part[520], why[40];
    snprintf(path, sizeof path, "%s/rec.wav", root);
    snprintf(part, sizeof part, "%s.part", path);

    /* At its longest: exactly that many samples, then the header. */
    mic_next = 0;
    e200_recorder *r = e200_recorder_start(&fake_mic, path, 16000, 250, why, sizeof why);
    CHECK(r != NULL);
    e200_recorder_status st;
    do {
        usleep(1000);
        e200_recorder_poll(r, &st);
    } while (st.state == E200_RECORDER_RUNNING);
    e200_recorder_free(r, &st);
    CHECK_EQ(st.state, E200_RECORDER_DONE);
    CHECK(st.hit_max);
    CHECK_EQ(st.ms, 250);
    CHECK_EQ(mic_rate, 16000);
    CHECK_EQ(file_size(path), E200_WAV_HEADER + 4000 * 2);
    CHECK_EQ(file_size(part), -1);
    size_t len;
    const unsigned char *w = (const unsigned char *)slurp(path, &len);
    uint8_t h[E200_WAV_HEADER];
    e200_wav_header(h, 16000, 8000);
    CHECK(memcmp(w, h, sizeof h) == 0);
    CHECK(w[44] == 0 && w[45] == 0 && w[46] == 1 && w[47] == 0); /* the ramp, little-endian */
    remove(path);

    /* Stopped when asked. */
    r = e200_recorder_start(&fake_mic, path, 16000, 0, why, sizeof why);
    usleep(20000);
    e200_recorder_stop(r);
    e200_recorder_free(r, &st);
    CHECK_EQ(st.state, E200_RECORDER_DONE);
    CHECK(!st.hit_max && !st.input_failed);
    CHECK(file_size(path) > E200_WAV_HEADER);
    remove(path);

    /* The input fails at once: nothing kept. */
    mic_fail_after = 0;
    r = e200_recorder_start(&fake_mic, path, 16000, 0, why, sizeof why);
    e200_recorder_free(r, &st);
    CHECK_EQ(st.state, E200_RECORDER_FAILED);
    CHECK_STR(st.why, "no sound came");
    CHECK_EQ(file_size(path), -1);
    CHECK_EQ(file_size(part), -1);
    mic_fail_after = -1;

    /* No microphone. */
    CHECK(e200_recorder_start(&dead_mic, path, 16000, 0, why, sizeof why) == NULL);
    CHECK_STR(why, "no microphone");
    CHECK(e200_recorder_start(NULL, path, 16000, 0, why, sizeof why) == NULL);

    /* A recording cut short: the header says nothing; repair finishes it. */
    FILE *f = fopen(part, "wb");
    e200_wav_header(h, 16000, 0);
    fwrite(h, 1, sizeof h, f);
    for (int i = 0; i < 3201; i++) fputc(i & 0xFF, f); /* an odd last byte */
    fclose(f);
    uint32_t ms = 0;
    int rate = 0;
    CHECK(e200_wav_repair(path, &ms, &rate));
    CHECK_EQ(ms, 100);
    CHECK_EQ(rate, 16000);
    w = (const unsigned char *)slurp(path, &len);
    e200_wav_header(h, 16000, 3200);
    CHECK(memcmp(w, h, sizeof h) == 0);
    remove(path);
    /* An empty one goes. */
    f = fopen(part, "wb");
    fwrite(h, 1, sizeof h, f);
    fclose(f);
    CHECK(!e200_wav_repair(path, &ms, &rate));
    CHECK_EQ(file_size(part), -1);
}

static void wait_memo(e200_capture_app *a)
{
    for (int i = 0; i < 2000 && a->rec; i++) {
        usleep(1000);
        e200_capture_host_app.tick(a, fake_ms, false);
    }
}

static void test_memo(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    char dir[512];
    snprintf(dir, sizeof dir, "%s/memo", root);
    static e200_capture_app a;
    e200_capture_app_init(&a, profile, dir);
    e200_capture_app_set_env(&a, clock_fn, millis_fn, random_fn, "JST-9", "esp200");

    /* No microphone: the badge says so, and nothing is kept. */
    e200_capture_host_app.memo(&a, "Notes", "a.md:1");
    CHECK(!e200_capture_app_recording(&a));
    CHECK_STR(a.badge, "Memo: no microphone");
    e200_tryout = true; /* away from a device */
    e200_capture_host_app.memo(&a, "Notes", "a.md:1");
    CHECK(!e200_capture_app_recording(&a));
    CHECK_STR(a.badge, "Recording needs the device");
    e200_tryout = false;

    /* Through the host: the memo key starts, the app in front stays, the
     * next press stops and the capture follows its audio. */
    e200_capture_app_set_audio(&a, &fake_mic);
    static const e200_host_app notes = {.name = "Notes", .key = stub_key, .render = stub_render,
                                        .tick = stub_tick, .wants_tick = stub_wants,
                                        .where = stub_where};
    stub sn = {0};
    e200_host h;
    e200_host_init(&h);
    e200_host_add(&h, &notes, &sn);
    e200_host_add(&h, &e200_capture_host_app, &a);
    const e200_key_event memo = {E200_KEY_MEMO, 0, 0};
    CHECK(e200_host_handle_key(&h, &memo));
    CHECK(e200_capture_app_recording(&a));
    CHECK_EQ(h.front, 0);
    usleep(30000);
    CHECK(e200_host_handle_key(&h, &memo));
    CHECK(!e200_capture_app_recording(&a));
    /* "Memo 0:02 saved": the fake microphone is faster than real time. */
    CHECK(strncmp(a.badge, "Memo 0:", 7) == 0 && strstr(a.badge, " saved") != NULL);
    char ids[8][E200_CAPTURE_ID_SIZE];
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    char path[1024];
    e200_capture_pending_path(&a.store, ids[0], path, sizeof path);
    const char *j = slurp(path, NULL);
    CHECK(strstr(j, "\"kind\":\"voice\"") != NULL);
    CHECK(strstr(j, "\"app\":\"Notes\",\"where\":\"a.md:7\"") != NULL);
    CHECK(strstr(j, "\"sample_rate\":16000,\"text\":\"\"}") != NULL);
    char wav[1024];
    e200_capture_audio_path(&a.store, ids[0], wav, sizeof wav);
    char want[64];
    snprintf(want, sizeof want, "\"audio_bytes\":%ld,", file_size(wav));
    CHECK(strstr(j, want) != NULL);
    /* The badge goes after a while. */
    fake_ms += E200_MEMO_BADGE_MS;
    CHECK(e200_capture_host_app.tick(&a, fake_ms, false));
    CHECK_STR(a.badge, "");

    /* At its longest it ends by itself; here the microphone fails first. */
    mic_fail_after = 3;
    e200_capture_host_app.memo(&a, "Calc", "");
    wait_memo(&a);
    CHECK(strstr(a.badge, "(mic stopped)") != NULL);
    mic_fail_after = -1;
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 2);

    /* Deep standby while recording: the memo ends and is kept. */
    e200_capture_host_app.memo(&a, "Calc", "");
    usleep(10000);
    CHECK(e200_capture_host_app.checkpoint(&a));
    CHECK(!e200_capture_app_recording(&a));
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 3);

    /* A power cut: a .part, and a .wav whose capture was never written,
     * are finished at the next start; audio whose capture was sent goes
     * after it. */
    static const uint8_t r1[10] = {1}, r2[10] = {2}, r3[10] = {3};
    char id1[E200_CAPTURE_ID_SIZE], id2[E200_CAPTURE_ID_SIZE], id3[E200_CAPTURE_ID_SIZE];
    e200_capture_make_id(id1, 1796002620000LL, r1);
    e200_capture_make_id(id2, 1796002621000LL, r2);
    e200_capture_make_id(id3, 1796002622000LL, r3);
    uint8_t hd[E200_WAV_HEADER];
    e200_wav_header(hd, 16000, 0);
    char p1[1100], p2[1100], p3[1100];
    e200_capture_audio_path(&a.store, id1, p1, sizeof p1);
    strcat(p1, E200_RECORDER_PART);
    e200_capture_audio_path(&a.store, id2, p2, sizeof p2);
    e200_capture_audio_path(&a.store, id3, p3, sizeof p3);
    const char *paths[] = {p1, p2, p3};
    for (int i = 0; i < 3; i++) {
        FILE *f = fopen(paths[i], "wb");
        fwrite(hd, 1, sizeof hd, f);
        for (int k = 0; k < 1600; k++) fputc(0, f);
        fclose(f);
    }
    char sent3[1100];
    snprintf(sent3, sizeof sent3, "%s/%s.json", a.store.sent, id3);
    FILE *f = fopen(sent3, "wb");
    fputs("{}", f);
    fclose(f);
    e200_capture_app_close(&a);
    static e200_capture_app b;
    e200_capture_app_init(&b, profile, dir);
    e200_capture_app_set_env(&b, clock_fn, millis_fn, random_fn, "JST-9", "esp200");
    e200_capture_app_resume(&b);
    CHECK_EQ(e200_capture_pending(&b.store, ids, 8), 5);
    e200_capture_pending_path(&b.store, id1, path, sizeof path);
    j = slurp(path, NULL);
    CHECK(j && strstr(j, "\"captured_at\":\"2026-11-30T01:37:00.000Z\"") != NULL);
    CHECK(j && strstr(j, "\"duration_ms\":50,\"sample_rate\":16000,\"interrupted\":true") != NULL);
    e200_capture_pending_path(&b.store, id2, path, sizeof path);
    CHECK(slurp(path, NULL) != NULL);
    CHECK_EQ(file_size(p3), -1);
    snprintf(sent3, sizeof sent3, "%s/%s.wav", b.store.sent, id3);
    CHECK(file_size(sent3) > 0);

    /* Sent: the audio first, then the capture; both move to sent. */
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", srv_port);
    e200_capture_app_set_hub(&b, url, "devkey");
    static const int ok[] = {201, 201};
    expect(ok, 2);
    char one[1][E200_CAPTURE_ID_SIZE];
    memcpy(one[0], ids[0], sizeof one[0]);
    e200_upload_result r;
    memset(&r, 0, sizeof r);
    e200_upload *u = e200_upload_start(&b.store, url, "devkey",
                                       (const char(*)[E200_CAPTURE_ID_SIZE])one, 1);
    while (u && !e200_upload_poll(u, &r)) usleep(2000);
    e200_upload_free(u);
    CHECK_EQ(r.sent, 1);
    CHECK_EQ(requests(), 2);
    char line[128];
    snprintf(line, sizeof line, "PUT /v1/captures/%s HTTP/1.1\r\n", one[0]);
    CHECK(strncmp(last_request, line, strlen(line)) == 0); /* the capture came last */
    char moved[1100];
    snprintf(moved, sizeof moved, "%s/%s.wav", b.store.sent, one[0]);
    CHECK(file_size(moved) > 0);
    /* The audio refused for good: the capture goes to rejected with it. */
    static const int bad[] = {409};
    expect(bad, 1);
    memcpy(one[0], ids[1], sizeof one[0]);
    u = e200_upload_start(&b.store, url, "devkey", (const char(*)[E200_CAPTURE_ID_SIZE])one, 1);
    while (u && !e200_upload_poll(u, &r)) usleep(2000);
    e200_upload_free(u);
    CHECK_EQ(r.rejected, 1);
    CHECK_EQ(requests(), 1);
    snprintf(moved, sizeof moved, "%s/%s.wav", b.store.rejected, one[0]);
    CHECK(file_size(moved) > 0);
    e200_capture_app_close(&b);
}

/* ---- Dictation -------------------------------------------------------------------- */

static void test_json_string(void)
{
    const char *j = "{\"id\":\"x\",\"n\":[1,{\"text\":\"no\"}],\"text\":\"a\\\"b\\n\\u65e5\\ud83d\\ude00\"}";
    char *t = e200_json_string(j, strlen(j), "text");
    CHECK(t != NULL);
    if (t) CHECK_STR(t, "a\"b\n\xE6\x97\xA5\xF0\x9F\x98\x80");
    free(t);
    CHECK(e200_json_string(j, strlen(j), "missing") == NULL);
    CHECK(e200_json_string("{\"text\":5}", 10, "text") == NULL);
    CHECK(e200_json_string("[\"text\"]", 8, "text") == NULL);
    const char *u = "{\"text\":\"\xE6\x98\x8E\xE6\x97\xA5\"}";
    t = e200_json_string(u, strlen(u), "text");
    CHECK(t && strcmp(t, "\xE6\x98\x8E\xE6\x97\xA5") == 0);
    free(t);
}

static int fetch_transcript(const char *id, uint32_t timeout, char **text, char *why)
{
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", srv_port);
    e200_transcript *t = e200_transcript_start(url, "devkey", id, timeout);
    if (!t) return -2;
    int s;
    while ((s = e200_transcript_poll(t, text, why, 48)) == 0) usleep(5000);
    e200_transcript_free(t);
    return s;
}

static void test_transcript(void)
{
    static const uint8_t rnd[10] = {5};
    char id[E200_CAPTURE_ID_SIZE];
    e200_capture_make_id(id, 1796002620000LL, rnd);
    /* Not stored yet, then being transcribed, then there. */
    pthread_mutex_lock(&srv_lock);
    snprintf(answer_body, sizeof answer_body, "{\"id\":\"%s\",\"text\":\"Buy milk.\"}", id);
    pthread_mutex_unlock(&srv_lock);
    static const int a1[] = {404, 202, 200};
    expect(a1, 3);
    char *text = NULL, why[48] = "";
    CHECK_EQ(fetch_transcript(id, 10000, &text, why), 1);
    CHECK(text && strcmp(text, "Buy milk.") == 0);
    free(text);
    CHECK_EQ(requests(), 3);
    char line[128];
    snprintf(line, sizeof line, "GET /v1/captures/%s/transcript HTTP/1.1\r\n", id);
    CHECK(strncmp(last_request, line, strlen(line)) == 0);
    /* A refusal ends it. */
    static const int a2[] = {401};
    expect(a2, 1);
    CHECK_EQ(fetch_transcript(id, 10000, &text, why), -1);
    CHECK_STR(why, "key refused");
    /* Waiting too long ends it, saying what it waited for. */
    static const int a3[] = {202, 202, 202, 202};
    expect(a3, 4);
    CHECK_EQ(fetch_transcript(id, 1500, &text, why), -1);
    CHECK_STR(why, "still transcribing");
    CHECK(e200_transcript_start("ftp://x", "k", id, 1000) == NULL);
    CHECK(e200_transcript_start("http://x", "k", "not-an-id", 1000) == NULL);
    pthread_mutex_lock(&srv_lock);
    answer_body[0] = '\0';
    pthread_mutex_unlock(&srv_lock);
}

static void test_dictation(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    char dir[512];
    snprintf(dir, sizeof dir, "%s/dictate", root);
    static e200_capture_app a;
    e200_capture_app_init(&a, profile, dir);
    e200_capture_app_set_env(&a, clock_fn, millis_fn, random_fn, "JST-9", "esp200");
    e200_capture_app_set_audio(&a, &fake_mic);
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", srv_port);
    e200_capture_app_set_hub(&a, url, "devkey");

    CHECK(e200_capture_app_dictate(&a, "notes/a.md:3"));
    CHECK_EQ(e200_capture_app_dictation(&a, NULL, NULL, 0), E200_DICTATION_RECORDING);
    CHECK(!e200_capture_app_dictate(&a, "x")); /* busy */
    usleep(20000);
    /* Stopped: saved with its use, then sent while its text is asked for. */
    pthread_mutex_lock(&srv_lock);
    snprintf(answer_body, sizeof answer_body, "{\"text\":\"Dictated words.\"}");
    pthread_mutex_unlock(&srv_lock);
    static const int ans[] = {201, 201};
    expect(ans, 2);
    pthread_mutex_lock(&srv_lock);
    get_answers[0] = 404; /* until the upload has gone */
    get_answers[1] = 404;
    get_answers[2] = 200;
    n_get = 3;
    i_get = 0;
    pthread_mutex_unlock(&srv_lock);
    e200_capture_app_dictate_stop(&a);
    CHECK_EQ(e200_capture_app_dictation(&a, NULL, NULL, 0), E200_DICTATION_WAITING);
    CHECK(strncmp(a.badge, "Dictation 0:", 12) == 0 && strstr(a.badge, " sent") != NULL);
    char ids[4][E200_CAPTURE_ID_SIZE], path[1024];
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    e200_capture_pending_path(&a.store, ids[0], path, sizeof path);
    const char *j = slurp(path, NULL);
    CHECK(j && strstr(j, "\"use\":\"dictation\",\"text\":\"\"}") != NULL);
    CHECK(j && strstr(j, "\"app\":\"Notes\",\"where\":\"notes/a.md:3\"") != NULL);
    char *text = NULL, why[48];
    e200_dictation_state st = E200_DICTATION_WAITING;
    for (int i = 0; i < 1000 && st == E200_DICTATION_WAITING; i++) {
        e200_capture_host_app.tick(&a, fake_ms, true);
        st = e200_capture_app_dictation(&a, &text, why, sizeof why);
        usleep(5000);
    }
    CHECK_EQ(st, E200_DICTATION_DONE);
    CHECK(text && strcmp(text, "Dictated words.") == 0);
    free(text);
    CHECK_EQ(e200_capture_app_dictation(&a, NULL, NULL, 0), E200_DICTATION_IDLE);
    CHECK_EQ(requests(), 2); /* the audio and the capture */
    pthread_mutex_lock(&srv_lock);
    n_get = 0;
    pthread_mutex_unlock(&srv_lock);

    /* No Hub: it fails at once, and the memo stays a capture. */
    e200_capture_app_set_hub(&a, "", "");
    CHECK(e200_capture_app_dictate(&a, "notes/a.md:3"));
    usleep(10000);
    e200_capture_app_dictate_stop(&a);
    CHECK_EQ(e200_capture_app_dictation(&a, NULL, why, sizeof why), E200_DICTATION_FAILED);
    CHECK_STR(why, "no Hub");
    CHECK_EQ(e200_capture_app_dictation(&a, NULL, NULL, 0), E200_DICTATION_IDLE);
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    pthread_mutex_lock(&srv_lock);
    answer_body[0] = '\0';
    pthread_mutex_unlock(&srv_lock);
    e200_capture_app_close(&a);
}

/* The editor's side, with a stand-in dictation. */
static int fake_state;
static char *fake_text;
static char fake_where[128];
static bool fd_start(void *ctx, const char *where)
{
    (void)ctx;
    snprintf(fake_where, sizeof fake_where, "%s", where);
    fake_state = E200_APP_DICT_RECORDING;
    return true;
}
static void fd_stop(void *ctx)
{
    (void)ctx;
    fake_state = E200_APP_DICT_WAITING;
}
static int fd_poll(void *ctx, char **text, char *why, size_t cap)
{
    (void)ctx;
    int s = fake_state;
    if (s == E200_APP_DICT_DONE && text) {
        *text = fake_text;
        fake_text = NULL;
        fake_state = E200_APP_DICT_IDLE;
    }
    if (s == E200_APP_DICT_FAILED && why) {
        snprintf(why, cap, "x");
        fake_state = E200_APP_DICT_IDLE;
    }
    return s;
}

static void test_editor_dictation(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    char dir[512], note[600];
    snprintf(dir, sizeof dir, "%s/vault", root);
    e200_path_make_dirs(dir);
    snprintf(note, sizeof note, "%s/a.md", dir);
    FILE *f = fopen(note, "wb");
    fputs("one\ntwo", f);
    fclose(f);
    static e200_app app;
    CHECK(e200_app_open(&app, profile, dir, note));
    const e200_key_event ctrl_d = {E200_KEY_CHAR, 'd', E200_MOD_CTRL}, end = {E200_KEY_END, 0, E200_MOD_CTRL};
    /* None set: says so. */
    e200_app_handle_key(&app, &ctrl_d);
    CHECK_STR(app.msg, "No dictation");
    static const e200_app_dictation d = {NULL, fd_start, fd_stop, fd_poll};
    e200_app_set_dictation(&app, &d);
    e200_app_handle_key(&app, &end);
    e200_app_handle_key(&app, &ctrl_d);
    CHECK_STR(fake_where, "a.md:2");
    CHECK_STR(app.msg, "Dictating");
    e200_app_handle_key(&app, &ctrl_d);
    CHECK_EQ(fake_state, E200_APP_DICT_WAITING);
    CHECK_STR(app.msg, "Transcribing");
    /* The text comes: at the cursor, one undo step. */
    fake_text = strdup(" three");
    fake_state = E200_APP_DICT_DONE;
    CHECK(e200_app_tick(&app, 1000, true));
    char buf[64];
    size_t n = e200_buf_copy(&app.ed.buf, 0, e200_buf_len(&app.ed.buf), buf);
    buf[n] = '\0';
    CHECK_STR(buf, "one\ntwo three");
    CHECK_EQ(app.ed.cursor, 13);
    CHECK_STR(app.msg, "Dictated");
    CHECK(e200_editor_undo(&app.ed));
    n = e200_buf_copy(&app.ed.buf, 0, e200_buf_len(&app.ed.buf), buf);
    buf[n] = '\0';
    CHECK_STR(buf, "one\ntwo");
    /* Silence: nothing goes in. */
    fake_text = strdup("");
    fake_state = E200_APP_DICT_DONE;
    CHECK(e200_app_tick(&app, 1500, true));
    CHECK_STR(app.msg, "Nothing heard");
    CHECK_EQ(e200_buf_len(&app.ed.buf), 7);
    /* A failure says so. */
    fake_state = E200_APP_DICT_FAILED;
    CHECK(e200_app_tick(&app, 2000, true));
    CHECK_STR(app.msg, "Not dictated");
    e200_app_close(&app);
}

/* ---- Ogg Opus ---------------------------------------------------------------------- */

/* The pages of an Ogg file: each one's flags, granule and packets. */
typedef struct {
    int pages, packets, bad_crc;
    uint8_t first_flags, last_flags;
    uint64_t last_granule;
    int pre_skip;
} ogg_info;

/* Walk the file's pages, checking each CRC, and decode its audio packets
 * into out (up to cap samples at 16 kHz). Returns the samples decoded. */
static size_t ogg_read(const char *path, ogg_info *info, int16_t *out, size_t cap)
{
    memset(info, 0, sizeof *info);
    size_t len;
    const uint8_t *d = (const uint8_t *)slurp(path, &len);
    int err;
    OpusDecoder *dec = opus_decoder_create(16000, 1, &err);
    size_t got = 0, pos = 0;
    while (d && pos + 27 <= len && memcmp(d + pos, "OggS", 4) == 0) {
        size_t nl = d[pos + 26], hl = 27 + nl, dl = 0;
        for (size_t i = 0; i < nl; i++) dl += d[pos + 27 + i];
        uint8_t page[27 + 255 + 65536];
        memcpy(page, d + pos, hl + dl);
        uint32_t want = page[22] | page[23] << 8 | page[24] << 16 | (uint32_t)page[25] << 24;
        page[22] = page[23] = page[24] = page[25] = 0;
        if (e200_ogg_crc(page, hl + dl) != want) info->bad_crc++;
        if (info->pages == 0) {
            info->first_flags = d[pos + 5];
            info->pre_skip = d[pos + hl + 10] | d[pos + hl + 11] << 8;
        }
        info->last_flags = d[pos + 5];
        info->last_granule = 0;
        for (int i = 7; i >= 0; i--) info->last_granule = info->last_granule << 8 | d[pos + 6 + i];
        /* Packets: lacing values that end below 255 close one. */
        size_t off = pos + hl, start = off, plen = 0;
        for (size_t i = 0; i < nl; i++) {
            plen += d[pos + 27 + i];
            if (d[pos + 27 + i] < 255) {
                if (info->pages >= 2) {
                    int n = opus_decode(dec, d + start, (opus_int32)plen, out + got,
                                        (int)(cap - got), 0);
                    if (n > 0) got += (size_t)n;
                    info->packets++;
                }
                start += plen;
                plen = 0;
            }
        }
        (void)off;
        info->pages++;
        pos += hl + dl;
    }
    opus_decoder_destroy(dec);
    return got;
}

static void test_oggopus(void)
{
    char path[512];
    snprintf(path, sizeof path, "%s/tone.opus", root);
    FILE *f = fopen(path, "wb");
    e200_oggopus *o = e200_oggopus_open(f, 16000, 5, 1234);
    CHECK(o != NULL);
    /* 2.5 s of a 440 Hz tone, in pieces of odd sizes. */
    enum { N = 40000 };
    static int16_t in[N];
    for (int i = 0; i < N; i++) in[i] = (int16_t)(8000.0 * sin(2 * 3.14159265 * 440.0 * i / 16000.0));
    for (size_t i = 0; i < N; i += 333) CHECK(e200_oggopus_write(o, in + i, i + 333 <= N ? 333 : N - i));
    CHECK_EQ(e200_oggopus_samples(o), N);
    uint64_t bytes = 0;
    CHECK(e200_oggopus_close(o, &bytes));
    fclose(f);
    CHECK_EQ(file_size(path), (long)bytes);
    CHECK(bytes < 7000); /* about 16 kbit/s: 5 KB for 2.5 s */

    static int16_t out[N + 16000];
    ogg_info info;
    size_t got = ogg_read(path, &info, out, sizeof out / sizeof out[0]);
    CHECK_EQ(info.bad_crc, 0);
    CHECK_EQ(info.first_flags, 2); /* begins the stream */
    CHECK_EQ(info.last_flags, 4);  /* ends it */
    CHECK(info.pages >= 5);        /* two headers, then about a page a second */
    CHECK(info.pre_skip > 0);
    /* The last granule: the delay and exactly the samples written. */
    CHECK_EQ(info.last_granule, (uint64_t)info.pre_skip + (uint64_t)N * 3u);
    CHECK(got * 3 >= (size_t)info.pre_skip + (size_t)N * 3u);
    /* The tone comes back: the same loudness, give or take, after the delay. */
    double e_in = 0, e_out = 0;
    int skip = info.pre_skip / 3;
    for (int i = 8000; i < 32000; i++) {
        e_in += (double)in[i] * in[i];
        e_out += (double)out[i + skip] * out[i + skip];
    }
    double ratio = e_out / e_in;
    CHECK(ratio > 0.7 && ratio < 1.4);

    /* Cut short in the middle of a page: repair keeps the whole pages. */
    long whole = file_size(path);
    FILE *t = fopen(path, "r+b");
    CHECK(t && ftruncate(fileno(t), whole - 100) == 0);
    fclose(t);
    int64_t kept = e200_oggopus_repair(path);
    CHECK(kept > 0 && kept < N);
    got = ogg_read(path, &info, out, sizeof out / sizeof out[0]);
    CHECK_EQ(info.bad_crc, 0);
    CHECK(info.pages >= 3);
    /* Only the headers: no audio, still a stream. */
    snprintf(path, sizeof path, "%s/empty.opus", root);
    f = fopen(path, "wb");
    o = e200_oggopus_open(f, 16000, 0, 1);
    CHECK(e200_oggopus_close(o, NULL));
    fclose(f);
    got = ogg_read(path, &info, out, 100);
    CHECK_EQ(info.bad_crc, 0);
    CHECK_EQ(info.last_flags, 4);
    CHECK(e200_oggopus_repair("/proc/no-such-file") < 0);
}

/* ---- Long recordings ---------------------------------------------------------------- */

static void test_recorder_segments(void)
{
    char base[512], path[600], why[40];
    snprintf(base, sizeof base, "%s/seg", root);
    const e200_rec_options opt = {.rate = 16000, .max_ms = 1300, .format = E200_REC_OPUS,
                                  .bitrate = 16000, .complexity = 0, .segment_ms = 500};
    mic_next = 0;
    e200_recorder *r = e200_recorder_open(&fake_mic, base, &opt, why, sizeof why);
    CHECK(r != NULL);
    e200_recorder_status st;
    do {
        usleep(2000);
        e200_recorder_poll(r, &st);
    } while (st.state == E200_RECORDER_RUNNING);
    e200_recorder_free(r, &st);
    CHECK_EQ(st.state, E200_RECORDER_DONE);
    CHECK_EQ(st.ms, 1300);
    CHECK_EQ(st.segments, 3); /* 500 + 500 + 300 ms */
    static int16_t out[16000];
    for (int i = 0; i < 3; i++) {
        CHECK(e200_recorder_segment_path(path, sizeof path, base, i, E200_REC_OPUS));
        ogg_info info;
        size_t got = ogg_read(path, &info, out, sizeof out / sizeof out[0]);
        CHECK_EQ(info.bad_crc, 0);
        CHECK_EQ(info.last_flags, 4);
        uint64_t want = i < 2 ? 8000 : 4800;
        CHECK_EQ(info.last_granule, (uint64_t)info.pre_skip + want * 3u);
        CHECK(got > 0);
    }
    CHECK(e200_recorder_segment_path(path, sizeof path, base, 3, E200_REC_OPUS));
    CHECK_EQ(file_size(path), -1);
}

static void test_recording(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    char dir[512];
    snprintf(dir, sizeof dir, "%s/rec", root);
    static e200_capture_app a;
    e200_capture_app_init(&a, profile, dir);
    e200_capture_app_set_env(&a, clock_fn, millis_fn, random_fn, "JST-9", "esp200");
    e200_capture_app_set_audio(&a, &fake_mic);
    static const e200_host_app notes = {.name = "Notes", .key = stub_key, .render = stub_render,
                                        .tick = stub_tick, .wants_tick = stub_wants,
                                        .where = stub_where};
    stub sn = {0};
    e200_host h;
    e200_host_init(&h);
    e200_host_add(&h, &notes, &sn);
    e200_host_add(&h, &e200_capture_host_app, &a);
    const e200_key_event on = {E200_KEY_REC_ON, 0, 0}, off = {E200_KEY_REC_OFF, 0, 0},
                         memo = {E200_KEY_MEMO, 0, 0};
    /* Off when off: nothing. */
    CHECK(e200_host_handle_key(&h, &off));
    CHECK(!e200_capture_app_long_recording(&a));
    CHECK(e200_host_handle_key(&h, &on));
    CHECK(e200_capture_app_long_recording(&a));
    CHECK_EQ(h.front, 0);
    CHECK(e200_host_handle_key(&h, &on)); /* on again: the same recording */
    usleep(20000);
    /* The memo key marks the moment, on the card at once. */
    CHECK(e200_host_handle_key(&h, &memo));
    CHECK(e200_capture_app_long_recording(&a));
    CHECK_EQ(a.nbookmarks, 1);
    CHECK(strstr(a.badge, "Bookmark 1") != NULL);
    char bpath[1024];
    e200_capture_bookmarks_path(&a.store, a.rec_id, bpath, sizeof bpath);
    char mark[64];
    snprintf(mark, sizeof mark, "\"unix_ms\":%lld000}", (long long)fake_time);
    CHECK(slurp(bpath, NULL) && strstr(slurp(bpath, NULL), mark) != NULL);
    usleep(20000);
    CHECK(e200_host_handle_key(&h, &memo));
    CHECK_EQ(a.nbookmarks, 2);
    /* Dictation waits while it records. */
    CHECK(!e200_capture_app_dictate(&a, "x.md:1"));
    CHECK(e200_host_handle_key(&h, &off));
    CHECK(!e200_capture_app_long_recording(&a));
    CHECK(strncmp(a.badge, "Recording 0:", 12) == 0 && strstr(a.badge, " saved") != NULL);
    char ids[4][E200_CAPTURE_ID_SIZE], path[1024];
    CHECK_EQ(e200_capture_pending(&a.store, ids, 4), 1);
    e200_capture_pending_path(&a.store, ids[0], path, sizeof path);
    const char *j = slurp(path, NULL);
    CHECK(j && strstr(j, "\"kind\":\"recording\"") != NULL);
    CHECK(j && strstr(j, "\"app\":\"Notes\",\"where\":\"a.md:7\"") != NULL);
    CHECK(j && strstr(j, "\"audio_format\":\"ogg-opus\",\"bitrate\":16000,\"segment_ms\":600000") != NULL);
    char want[160];
    snprintf(want, sizeof want, "\"segments\":[{\"file\":\"%s.000.opus\",\"bytes\":", ids[0]);
    CHECK(j && strstr(j, want) != NULL);
    CHECK(j && strstr(j, "\"bookmarks\":[{\"at_ms\":") != NULL);
    CHECK(j && strstr(j, "\"at\":\"2026-11-30T02:37:00.000Z\"},{") != NULL); /* the clock moved on */

    /* Sent: the segment, then the capture; everything moves to sent. */
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", srv_port);
    static const int ok[] = {201, 201};
    expect(ok, 2);
    e200_upload_result r;
    e200_upload *u = e200_upload_start(&a.store, url, "devkey",
                                       (const char(*)[E200_CAPTURE_ID_SIZE])ids, 1);
    while (u && !e200_upload_poll(u, &r)) usleep(2000);
    e200_upload_free(u);
    CHECK_EQ(r.sent, 1);
    CHECK_EQ(requests(), 2);
    char line[160];
    snprintf(line, sizeof line, "PUT /v1/captures/%s HTTP/1.1\r\n", ids[0]);
    CHECK(strncmp(last_request, line, strlen(line)) == 0);
    char moved[1100];
    snprintf(moved, sizeof moved, "%s/%s.000.opus", a.store.sent, ids[0]);
    CHECK(file_size(moved) > 0);
    snprintf(moved, sizeof moved, "%s/%s.bookmarks.jsonl", a.store.sent, ids[0]);
    CHECK(file_size(moved) > 0);

    /* A power cut while recording: the segment cut short and no capture.
     * The next start trims the segment and writes the capture. */
    CHECK(e200_host_handle_key(&h, &on));
    usleep(30000);
    CHECK(e200_host_handle_key(&h, &memo));
    char id[E200_CAPTURE_ID_SIZE];
    memcpy(id, a.rec_id, sizeof id);
    CHECK(e200_host_handle_key(&h, &off));
    /* Undo what the stop wrote: the capture goes, the segment is cut. */
    e200_capture_pending_path(&a.store, id, path, sizeof path);
    CHECK(remove(path) == 0);
    char seg[1100], part[1200];
    e200_capture_segment_path(&a.store, id, 0, seg, sizeof seg);
    snprintf(part, sizeof part, "%s.part", seg);
    long whole = file_size(seg);
    CHECK(rename(seg, part) == 0);
    FILE *t = fopen(part, "r+b");
    CHECK(t && ftruncate(fileno(t), whole - 10) == 0);
    fclose(t);
    e200_capture_app_close(&a);
    static e200_capture_app b;
    e200_capture_app_init(&b, profile, dir);
    e200_capture_app_set_env(&b, clock_fn, millis_fn, random_fn, "JST-9", "esp200");
    e200_capture_app_resume(&b);
    CHECK_EQ(file_size(part), -1);
    CHECK(file_size(seg) > 0 && file_size(seg) < whole);
    e200_capture_pending_path(&b.store, id, path, sizeof path);
    j = slurp(path, NULL);
    CHECK(j && strstr(j, "\"kind\":\"recording\"") != NULL);
    CHECK(j && strstr(j, "\"interrupted\":true") != NULL);
    CHECK(j && strstr(j, "\"bookmarks\":[{\"at_ms\":") != NULL);
    e200_capture_app_close(&b);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/e200captureXXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 1;
    }
    start_server();
    test_ids();
    test_json();
    test_store();
    test_upload();
    test_host();
    test_box();
    test_recorder();
    test_memo();
    test_json_string();
    test_transcript();
    test_dictation();
    test_editor_dictation();
    test_oggopus();
    test_recorder_segments();
    test_recording();
    return check_report("test_capture");
}
