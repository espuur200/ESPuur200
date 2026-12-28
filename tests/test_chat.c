/* Conversations through the Hub (chat.h): the request body, the decoder's
 * named events, and the client against a fake Hub on this machine that
 * plays a script per connection.
 *
 * Nothing here contacts a real service, and the key is a made-up one. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/chat.h"
#include "e200/chatlog.h"
#include "e200/chatpane.h"
#include "e200/host.h"
#include "e200/complete.h"

#define FAKE_KEY "hub-test-key"
#define CONV "0190f3a2-7b1c-7d4e-8f00-123456789abc"

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* ---- The request body ------------------------------------------------------ */

static void test_body(void)
{
    e200_chat_request req = {0};
    CHECK(e200_chat_body(&req) == NULL); /* no conversation */

    e200_chat_quote quotes[2] = {
        {"ideas.md", 12, "line one\n\"two\"\\", 15},
        {NULL, 0, "x\x01y\xFFz", 5},
    };
    req.conversation = CONV;
    req.question = "What is \"Opus\"?\tSay.";
    req.question_len = strlen(req.question);
    req.quotes = quotes;
    req.n_quotes = 2;
    req.app = "Notes";
    req.where = "ideas.md:12";
    char *b = e200_chat_body(&req);
    CHECK(b != NULL);
    if (b) {
        CHECK(strcmp(b, "{\"conversation\":\"" CONV "\",\"session\":null,"
                        "\"question\":\"What is \\\"Opus\\\"?\\tSay.\","
                        "\"quotes\":[{\"text\":\"line one\\n\\\"two\\\"\\\\\",\"path\":\"ideas.md\","
                        "\"line\":12},{\"text\":\"xy\xEF\xBF\xBDz\",\"path\":\"\",\"line\":0}],"
                        "\"app\":\"Notes\",\"where\":\"ideas.md:12\"}") == 0);
        free(b);
    }

    /* A continued session; no quotes; no app. */
    req.session = "20261201_101500_abcd";
    req.n_quotes = 0;
    req.app = req.where = NULL;
    b = e200_chat_body(&req);
    CHECK(b && strstr(b, "\"session\":\"20261201_101500_abcd\""));
    CHECK(b && strstr(b, "\"quotes\":[],\"app\":\"\",\"where\":\"\"}"));
    free(b);

    /* Cut to the Hub's limits, on character boundaries: a question of
     * Japanese, quotes over their budget, more quotes than allowed. */
    size_t big = 30000;
    char *ja = malloc(big + 1);
    for (size_t i = 0; i + 3 <= big; i += 3) memcpy(ja + i, "\xE3\x81\x82", 3); /* あ */
    ja[big] = '\0';
    char *nl = malloc(big + 1);
    memset(nl, '\n', big);
    nl[big] = '\0';
    e200_chat_quote many[10];
    for (int i = 0; i < 10; i++) many[i] = (e200_chat_quote){"a.md", i + 1, nl, big};
    req.session = NULL;
    req.question = ja;
    req.question_len = big;
    req.quotes = many;
    req.n_quotes = 10;
    b = e200_chat_body(&req);
    CHECK(b != NULL);
    if (b) {
        const char *q = strstr(b, "\"question\":\"") + 12;
        const char *qe = strchr(q, '"');
        CHECK((size_t)(qe - q) <= E200_CHAT_QUESTION_MAX);
        CHECK((size_t)(qe - q) > E200_CHAT_QUESTION_MAX - 3);
        CHECK((qe - q) % 3 == 0);
        size_t quoted = 0, n = 0;
        for (const char *p = b; (p = strstr(p, "{\"text\":\"")) != NULL; n++) {
            p += 9;
            const char *e = strchr(p, '"');
            quoted += (size_t)(e - p);
            p = e;
        }
        CHECK_EQ(n, E200_CHAT_QUOTES_MAX);
        CHECK(quoted <= E200_CHAT_QUOTED_MAX && quoted > E200_CHAT_QUOTED_MAX - 2);
        CHECK(strlen(b) < 64 * 1024); /* the Hub's body limit */
        free(b);
    }
    free(ja);
    free(nl);
}

/* ---- Named events in the decoder ------------------------------------------- */

static char ev_seen[512];

static void ev_add(void *ctx, const char *name, const char *data, size_t len)
{
    (void)ctx;
    size_t n = strlen(ev_seen);
    snprintf(ev_seen + n, sizeof ev_seen - n, "[%s %.*s]", name, (int)len, data);
}

static void test_events(void)
{
    static const char resp[] =
        "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
        "event: esp200.session\r\ndata: {\"session\":\"s1\",\"new\":true}\r\n\r\n"
        ": keepalive\n\n"
        "event: esp200.tool\ndata: {\"tool\":\"notes_search\",\"label\":\"opus\"}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"Hi\"}}]}\n\n"
        "event: esp200.end\ndata: {\"finish\":\"stop\"}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\" there\"}}]}\n\n"
        "data: [DONE]\n\n";
    /* Byte by byte, and whole. */
    for (size_t step = 1; step <= sizeof resp; step += sizeof resp - 1) {
        char out[64];
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        st.on_event = ev_add;
        ev_seen[0] = '\0';
        for (size_t i = 0; i < sizeof resp - 1; i += step) {
            size_t n = sizeof resp - 1 - i < step ? sizeof resp - 1 - i : step;
            CHECK(e200_stream_feed(&st, resp + i, n) == E200_STREAM_MORE);
        }
        CHECK(strcmp(out, "Hi there") == 0);
        CHECK(st.text_done);
        CHECK(strcmp(ev_seen, "[esp200.session {\"session\":\"s1\",\"new\":true}]"
                              "[esp200.tool {\"tool\":\"notes_search\",\"label\":\"opus\"}]"
                              "[esp200.end {\"finish\":\"stop\"}]") == 0);
        e200_stream_free(&st);
    }

    /* Without a handler, named events are skipped and not taken for text. */
    char out[64];
    e200_stream st;
    e200_stream_init(&st, out, sizeof out);
    e200_stream_feed(&st, resp, sizeof resp - 1);
    CHECK(strcmp(out, "Hi there") == 0);
    e200_stream_free(&st);
}

/* ---- A fake Hub -------------------------------------------------------------- */

typedef enum {
    S_END = 0,
    S_HEAD,   /* the 200 head of the stream */
    S_SEND,   /* raw text */
    S_TEXT,   /* a text chunk with this (JSON-escaped) content */
    S_SLEEP,  /* wait ms, watching for the client hanging up */
    S_KEEP,   /* ms of keepalives, one every 50 ms */
    S_STATUS, /* a refusal with this status line */
} step_kind;

typedef struct {
    step_kind kind;
    const char *text;
    int ms;
} step;

static int srv_listen = -1, srv_port;
static pthread_t srv_thread;
static pthread_mutex_t srv_lock = PTHREAD_MUTEX_INITIALIZER;
static bool srv_stop;
static const step *srv_script;
static int srv_requests, srv_auth_ok, srv_gone, srv_done;
static char srv_request[8192];

static bool srv_stopping(void)
{
    pthread_mutex_lock(&srv_lock);
    bool stop = srv_stop;
    pthread_mutex_unlock(&srv_lock);
    return stop;
}

static int srv_get(const int *v)
{
    pthread_mutex_lock(&srv_lock);
    int n = *v;
    pthread_mutex_unlock(&srv_lock);
    return n;
}

static void srv_play(const step *script)
{
    pthread_mutex_lock(&srv_lock);
    srv_script = script;
    pthread_mutex_unlock(&srv_lock);
}

/* True if the client has hung up. */
static bool client_gone(int fd)
{
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, 0) <= 0) return false;
    char b;
    return recv(fd, &b, 1, MSG_DONTWAIT) == 0;
}

static bool srv_send(int fd, const char *s)
{
    return send(fd, s, strlen(s), MSG_NOSIGNAL) == (ssize_t)strlen(s) && !client_gone(fd);
}

static bool srv_read_request(int fd)
{
    static char buf[70000];
    size_t len = 0;
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 20) <= 0) {
            if (srv_stopping()) return false;
            continue;
        }
        ssize_t n = recv(fd, buf + len, sizeof buf - 1 - len, 0);
        if (n <= 0) return false;
        len += (size_t)n;
        buf[len] = '\0';
        char *end = strstr(buf, "\r\n\r\n");
        if (!end) continue;
        const char *cl = strstr(buf, "Content-Length: ");
        size_t body_len = cl && cl < end ? (size_t)strtoul(cl + 16, NULL, 10) : 0;
        if (len < (size_t)(end + 4 - buf) + body_len) continue;
        pthread_mutex_lock(&srv_lock);
        srv_requests++;
        const char *auth = strstr(buf, "Authorization: Bearer " FAKE_KEY "\r\n");
        if (auth && auth < end && strncmp(buf, "POST /base/v1/chat HTTP/1.1\r\n", 29) == 0)
            srv_auth_ok++;
        size_t keep = len < sizeof srv_request - 1 ? len : sizeof srv_request - 1;
        memcpy(srv_request, buf, keep);
        srv_request[keep] = '\0';
        pthread_mutex_unlock(&srv_lock);
        return true;
    }
}

static void srv_respond(int fd)
{
    pthread_mutex_lock(&srv_lock);
    const step *s = srv_script;
    pthread_mutex_unlock(&srv_lock);
    bool ok = true;
    for (; ok && s && s->kind != S_END; s++) {
        char buf[4096];
        switch (s->kind) {
        case S_HEAD:
            ok = srv_send(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                              "Cache-Control: no-cache\r\nConnection: close\r\n\r\n");
            break;
        case S_SEND: ok = srv_send(fd, s->text); break;
        case S_TEXT:
            snprintf(buf, sizeof buf, "data: {\"choices\":[{\"delta\":{\"content\":\"%s\"}}]}\n\n",
                     s->text);
            ok = srv_send(fd, buf);
            break;
        case S_STATUS:
            snprintf(buf, sizeof buf,
                     "HTTP/1.1 %s\r\nContent-Type: application/json\r\nContent-Length: 19\r\n"
                     "Connection: close\r\n\r\n{\"error\":\"refused\"}",
                     s->text);
            ok = srv_send(fd, buf);
            break;
        case S_SLEEP:
        case S_KEEP:
            for (int t = 0; ok && t < s->ms; t += 10) {
                sleep_ms(10);
                if (client_gone(fd) || srv_stopping()) ok = false;
                if (ok && s->kind == S_KEEP && t % 50 == 40) ok = srv_send(fd, ": keepalive\n\n");
            }
            break;
        default: break;
        }
    }
    pthread_mutex_lock(&srv_lock);
    if (ok)
        srv_done++;
    else
        srv_gone++;
    pthread_mutex_unlock(&srv_lock);
}

static void *srv_main(void *arg)
{
    (void)arg;
    while (!srv_stopping()) {
        struct pollfd p = {srv_listen, POLLIN, 0};
        if (poll(&p, 1, 20) <= 0) continue;
        int fd = accept(srv_listen, NULL, NULL);
        if (fd < 0) continue;
        if (srv_read_request(fd)) srv_respond(fd);
        close(fd);
    }
    return NULL;
}

static int listen_local(int *port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, 8) != 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
        if (fd >= 0) close(fd);
        return -1;
    }
    *port = ntohs(addr.sin_port);
    return fd;
}

/* ---- The client --------------------------------------------------------------- */

static e200_chat_status got;
static char text[E200_CHAT_TEXT_MAX + 1];
static size_t text_len;

/* Poll as an app does, appending what is new, until the question is no
 * longer in flight (at most ten seconds). */
static e200_chat_state wait_answer(e200_chat *c)
{
    e200_chat_state state = E200_CHAT_BUSY;
    text_len = 0;
    text[0] = '\0';
    for (int i = 0; i < 10000 && state == E200_CHAT_BUSY; i++) {
        size_t n;
        /* A small buffer, to see that the text is gathered in parts. */
        char part[7];
        state = e200_chat_poll(c, &got, text_len, part, sizeof part, &n);
        memcpy(text + text_len, part, n + 1);
        text_len += n;
        if (n == 0 && state == E200_CHAT_BUSY) sleep_ms(1);
    }
    /* What is left after the end. */
    size_t n;
    do {
        char part[64];
        e200_chat_poll(c, &got, text_len, part, sizeof part, &n);
        memcpy(text + text_len, part, n + 1);
        text_len += n;
    } while (n > 0);
    return state;
}

static e200_chat_request question(const char *q, const char *session)
{
    e200_chat_request r = {0};
    r.conversation = CONV;
    r.session = session;
    r.question = q;
    r.question_len = strlen(q);
    r.app = "Notes";
    r.where = "a.md:1";
    return r;
}

static const step answer[] = {
    {S_HEAD, NULL, 0},
    {S_SEND, "event: esp200.session\ndata: {\"session\": \"20261201_101500_abcd\", \"new\": true}\n\n", 0},
    {S_SEND, "event: esp200.tool\ndata: {\"tool\": \"notes_search\", \"label\": \"wiki: opus\"}\n\n", 0},
    {S_KEEP, NULL, 60},
    {S_SEND, "event: esp200.tool\ndata: {\"tool\": \"notes_read\", \"label\": \"wiki/opus.md\"}\n\n", 0},
    {S_TEXT, "\\n\\n", 0},
    {S_TEXT, "  ", 0},
    {S_TEXT, "\\n  Opus \\u306f", 0}, /* は */
    {S_TEXT, " a codec.\\n\\n- one", 0},
    {S_SEND, "event: esp200.end\ndata: {\"finish\": \"stop\"}\n\ndata: [DONE]\n\n", 0},
    {S_END, NULL, 0},
};

static void test_client(void)
{
    char url[96];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/base/", srv_port);

    CHECK(e200_chat_new("ftp://x/", FAKE_KEY) == NULL);
    CHECK(e200_chat_new(url, "") == NULL);
    CHECK(e200_chat_new(url, "key\r\nX: y") == NULL);

    e200_chat *c = e200_chat_new(url, FAKE_KEY);
    CHECK(c != NULL);
    if (!c) return;
    CHECK(e200_chat_poll(c, NULL, 0, NULL, 0, NULL) == E200_CHAT_IDLE);
    CHECK(!e200_chat_busy(c));

    /* A whole answer: session, tools, keepalives, leading blank lines left out. */
    srv_play(answer);
    e200_chat_request r = question("What is Opus?", NULL);
    CHECK(e200_chat_ask(c, &r));
    CHECK(e200_chat_busy(c));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK_EQ(got.error, E200_CHAT_OK);
    CHECK_EQ(got.http_status, 200);
    CHECK(strcmp(text, "  Opus \xE3\x81\xAF a codec.\n\n- one") == 0);
    CHECK_EQ(got.text_len, strlen(text));
    CHECK(!got.cut);
    CHECK(strcmp(got.session, "20261201_101500_abcd") == 0);
    CHECK(got.new_session);
    CHECK_EQ(got.tools, 2);
    CHECK(strcmp(got.tool, "notes_read") == 0);
    CHECK(strcmp(got.label, "wiki/opus.md") == 0);
    CHECK(!e200_chat_busy(c));
    CHECK_EQ(srv_get(&srv_auth_ok), 1);
    pthread_mutex_lock(&srv_lock);
    CHECK(strstr(srv_request, "\"session\":null,\"question\":\"What is Opus?\"") != NULL);
    CHECK(strstr(srv_request, "Connection: close\r\n") != NULL);
    pthread_mutex_unlock(&srv_lock);

    /* The next question continues the session. */
    static const step continued[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"20261201_101500_abcd\", \"new\": false}\n\n", 0},
        {S_TEXT, "No.", 0},
        {S_SEND, "event: esp200.end\ndata: {\"finish\": \"stop\"}\n\ndata: [DONE]\n\n", 0},
        {S_END, NULL, 0},
    };
    srv_play(continued);
    r = question("And?", got.session);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK(strcmp(text, "No.") == 0);
    CHECK(!got.new_session);
    CHECK_EQ(got.tools, 0);
    pthread_mutex_lock(&srv_lock);
    CHECK(strstr(srv_request, "\"session\":\"20261201_101500_abcd\"") != NULL);
    pthread_mutex_unlock(&srv_lock);

    /* The Hub moved the question to a new session (the old one was taken
     * up on Discord): the later session event is the one kept. */
    static const step moved[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"api-old\", \"new\": false}\n\n", 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"api-new\", \"new\": true}\n\n", 0},
        {S_TEXT, "Yes.", 0},
        {S_SEND, "event: esp200.end\ndata: {\"finish\": \"stop\"}\n\ndata: [DONE]\n\n", 0},
        {S_END, NULL, 0},
    };
    srv_play(moved);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK(strcmp(got.session, "api-new") == 0);
    CHECK(got.new_session);

    /* An error from Hermes after some text: the text is kept. */
    static const step failing[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s2\", \"new\": true}\n\n", 0},
        {S_TEXT, "Half an", 0},
        {S_SEND, "event: esp200.error\ndata: {\"error\": \"Hermes's answer was cut off\"}\n\n"
                 "data: [DONE]\n\n", 0},
        {S_END, NULL, 0},
    };
    srv_play(failing);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.error, E200_CHAT_ERR_HERMES);
    CHECK(strcmp(got.why, "Hermes's answer was cut off") == 0);
    CHECK(strcmp(text, "Half an") == 0);

    /* The connection cut before the end. */
    static const step cut[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s3\", \"new\": true}\n\n", 0},
        {S_TEXT, "Part", 0},
        {S_END, NULL, 0},
    };
    srv_play(cut);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.error, E200_CHAT_ERR_PROTOCOL);
    CHECK(strcmp(text, "Part") == 0);
    CHECK(strcmp(got.session, "s3") == 0);

    /* Refused. */
    static const step refused[] = {{S_STATUS, "401 Unauthorized", 0}, {S_END, NULL, 0}};
    srv_play(refused);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.error, E200_CHAT_ERR_HTTP);
    CHECK_EQ(got.http_status, 401);
    CHECK_EQ(text_len, 0);
    static const step bad_gateway[] = {{S_STATUS, "502 Bad Gateway", 0}, {S_END, NULL, 0}};
    srv_play(bad_gateway);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.http_status, 502);

    /* Timeouts: nothing at all, then silence after the session. Keepalives
     * keep a quiet answer alive. */
    e200_chat_set_timeouts(c, 300, 200);
    static const step silent[] = {{S_SLEEP, NULL, 2000}, {S_END, NULL, 0}};
    srv_play(silent);
    int gone = srv_get(&srv_gone);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.error, E200_CHAT_ERR_TIMEOUT);
    static const step stalls[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s4\", \"new\": true}\n\n", 0},
        {S_TEXT, "Wait", 0},
        {S_SLEEP, NULL, 2000},
        {S_END, NULL, 0},
    };
    srv_play(stalls);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_FAILED);
    CHECK_EQ(got.error, E200_CHAT_ERR_TIMEOUT);
    CHECK(strcmp(text, "Wait") == 0);
    static const step quiet[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s5\", \"new\": true}\n\n", 0},
        {S_KEEP, NULL, 600},
        {S_TEXT, "Here.", 0},
        {S_SEND, "event: esp200.end\ndata: {\"finish\": \"stop\"}\n\n", 0},
        {S_END, NULL, 0},
    };
    srv_play(quiet);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK(strcmp(text, "Here.") == 0);
    /* The Hub saw the two timed-out questions hang up. */
    for (int i = 0; i < 200 && srv_get(&srv_gone) < gone + 2; i++) sleep_ms(10);
    CHECK_EQ(srv_get(&srv_gone), gone + 2);
    e200_chat_set_timeouts(c, 120000, 60000);

    /* Cancel hangs up at once, and the Hub sees it. */
    static const step slow[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s6\", \"new\": true}\n\n", 0},
        {S_TEXT, "Slow", 0},
        {S_KEEP, NULL, 5000},
        {S_END, NULL, 0},
    };
    srv_play(slow);
    gone = srv_get(&srv_gone);
    CHECK(e200_chat_ask(c, &r));
    for (int i = 0; i < 2000; i++) {
        e200_chat_poll(c, &got, 0, NULL, 0, NULL);
        if (got.text_len > 0) break;
        sleep_ms(1);
    }
    CHECK_EQ(got.text_len, 4);
    e200_chat_cancel(c);
    CHECK(e200_chat_poll(c, &got, 0, text, sizeof text, &text_len) == E200_CHAT_IDLE);
    CHECK_EQ(text_len, 0);
    CHECK(got.session[0] == '\0');
    for (int i = 0; i < 100 && srv_get(&srv_gone) == gone; i++) sleep_ms(10);
    CHECK_EQ(srv_get(&srv_gone), gone + 1);
    sleep_ms(50);
    CHECK(e200_chat_poll(c, NULL, 0, NULL, 0, NULL) == E200_CHAT_IDLE); /* nothing late */

    /* A newer question replaces one in flight. */
    srv_play(slow);
    gone = srv_get(&srv_gone);
    CHECK(e200_chat_ask(c, &r));
    sleep_ms(100);
    srv_play(continued);
    r = question("Instead?", "s6");
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK(strcmp(text, "No.") == 0);
    CHECK_EQ(srv_get(&srv_gone), gone + 1);

    /* An answer longer than the client keeps. */
    static char long_text[2100];
    memset(long_text, 'a', 2000);
    long_text[2000] = '\0';
    static step longer[24];
    longer[0] = (step){S_HEAD, NULL, 0};
    for (int i = 1; i <= 20; i++) longer[i] = (step){S_TEXT, long_text, 0};
    longer[21] = (step){S_SEND, "event: esp200.end\ndata: {\"finish\": \"stop\"}\n\n", 0};
    longer[22] = (step){S_END, NULL, 0};
    srv_play(longer);
    CHECK(e200_chat_ask(c, &r));
    CHECK(wait_answer(c) == E200_CHAT_DONE);
    CHECK(got.cut);
    CHECK_EQ(text_len, E200_CHAT_TEXT_MAX);

    e200_chat_free(c);

    /* No Hub there. */
    int fd = listen_local(&(int){0});
    int dead_port = 0;
    {
        struct sockaddr_in a;
        socklen_t len = sizeof a;
        getsockname(fd, (struct sockaddr *)&a, &len);
        dead_port = ntohs(a.sin_port);
        close(fd);
    }
    snprintf(url, sizeof url, "http://127.0.0.1:%d/", dead_port);
    c = e200_chat_new(url, FAKE_KEY);
    CHECK(c != NULL);
    if (c) {
        CHECK(e200_chat_ask(c, &r));
        CHECK(wait_answer(c) == E200_CHAT_FAILED);
        CHECK_EQ(got.error, E200_CHAT_ERR_CONNECT);
        e200_chat_free(c);
    }
    c = e200_chat_new(url, FAKE_KEY);
    if (c) {
        CHECK(e200_chat_ask(c, &r));
        e200_chat_free(c);
    }
    sleep_ms(200); /* let the workers go */
}

/* ---- The conversation as a note ------------------------------------------------ */

static char root[256];

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[1 << 20];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    char *copy = malloc(n + 1);
    memcpy(copy, buf, n + 1);
    return copy;
}

static size_t count(const char *s, const char *what)
{
    size_t n = 0;
    for (const char *p = s; (p = strstr(p, what)) != NULL; p += strlen(what)) n++;
    return n;
}

/* 2026-12-01 10:41:00 plus minutes, in UTC (TZ is UTC0 here). */
static int64_t at(int minutes)
{
    struct tm tm = {0};
    tm.tm_year = 126;
    tm.tm_mon = 11;
    tm.tm_mday = 1;
    tm.tm_hour = 10;
    tm.tm_min = 41 + minutes;
    return (int64_t)mktime(&tm);
}

static void test_title(void)
{
    char t[64];
    e200_chatlog_make_title("\n  # What is \"Opus\": a codec?\nmore", 36, t, sizeof t);
    CHECK(strcmp(t, "What is Opus a codec") == 0);
    const char *longer = "Tell me everything you know about the meeting with the printing company";
    e200_chatlog_make_title(longer, strlen(longer), t, sizeof t);
    CHECK(strcmp(t, "Tell me everything you know about the meeting") == 0);
    /* 20 characters of Japanese: 60 bytes, cut to 16 whole ones. */
    char ja[64] = "";
    for (int i = 0; i < 20; i++) strcat(ja, "\xE3\x81\x82");
    e200_chatlog_make_title(ja, strlen(ja), t, sizeof t);
    CHECK_EQ(strlen(t), 48);
    e200_chatlog_make_title(ja, strlen(ja), t, 9); /* a small buffer: 2 whole ones */
    CHECK_EQ(strlen(t), 6);
    e200_chatlog_make_title("  \n> \n", 6, t, sizeof t);
    CHECK(strcmp(t, "") == 0);
    e200_chatlog_make_title("Done...", 7, t, sizeof t);
    CHECK(strcmp(t, "Done") == 0);
}

static e200_chat_request ask_req(const char *q, const e200_chat_quote *quotes, size_t n)
{
    e200_chat_request r = {0};
    r.conversation = CONV;
    r.question = q;
    r.question_len = strlen(q);
    r.quotes = quotes;
    r.n_quotes = n;
    return r;
}

static void test_log(void)
{
    e200_chatlog *log = e200_chatlog_new(CONV, at(0));
    CHECK(log != NULL);
    if (!log) return;
    CHECK(strcmp(e200_chatlog_title(log), "") == 0);

    e200_chat_quote q = {"ideas.md", 12, "Opus is good\n\nfor speech\n", 25};
    e200_chat_request r = ask_req("What is Opus?\n", &q, 1);
    CHECK(e200_chatlog_ask(log, at(0), &r));
    CHECK(e200_chatlog_answer_begin(log, at(0)));
    e200_chatlog_set_session(log, "20261201_104100_abcd");
    CHECK(e200_chatlog_answer_add(log, "Opus is", 7));
    CHECK(e200_chatlog_answer_add(log, " a codec.", 9));
    CHECK(e200_chatlog_answer_end(log, false, NULL));
    r = ask_req("And Vorbis?", NULL, 0);
    CHECK(e200_chatlog_ask(log, at(2), &r));
    CHECK(e200_chatlog_answer_begin(log, at(3)));
    CHECK(e200_chatlog_answer_add(log, "Older", 5));
    CHECK(e200_chatlog_answer_end(log, true, "Hermes's big was cut off"));
    r = ask_req("Hm", NULL, 0);
    CHECK(e200_chatlog_ask(log, 0, &r)); /* no clock */
    CHECK(e200_chatlog_answer_begin(log, 0));
    CHECK(e200_chatlog_answer_end(log, true, NULL));

    static const char turns[] =
        "**You** 10:41\n\n"
        "> ideas.md:12\n>\n> Opus is good\n>\n> for speech\n\n"
        "What is Opus?\n\n"
        "**Hermes** 10:41\n\n"
        "Opus is a codec.\n\n"
        "**You** 10:43\n\n"
        "And Vorbis?\n\n"
        "**Hermes** 10:44\n\n"
        "Older\n\n*(Stopped: Hermes's big was cut off)*\n\n"
        "**You**\n\nHm\n\n"
        "**Hermes**\n\n*(Stopped)*\n\n";
    size_t len, dropped;
    const char *shown = e200_chatlog_text(log, &len, &dropped);
    CHECK(strcmp(shown, turns) == 0);
    CHECK_EQ(dropped, 0);
    CHECK(strcmp(e200_chatlog_title(log), "What is Opus") == 0);
    CHECK(strcmp(e200_chatlog_session(log), "20261201_104100_abcd") == 0);
    CHECK(e200_chatlog_dirty(log));
    CHECK(strcmp(e200_chatlog_path(log), "") == 0);

    /* Saved as a note. */
    CHECK(e200_chatlog_save(log, root));
    CHECK(!e200_chatlog_dirty(log));
    char want[512];
    snprintf(want, sizeof want, "%s/chat/2026-12-01 1041 What is Opus.md", root);
    CHECK(strcmp(e200_chatlog_path(log), want) == 0);
    char *file = slurp(want);
    CHECK(file != NULL);
    static const char head[] = "---\ntype: esp200-chat\nconversation: " CONV "\n"
                               "hermes_session: 20261201_104100_abcd\n"
                               "started: 2026-12-01T10:41:00+00:00\n---\n\n"
                               "# What is Opus\n\n"
                               "Continue on Discord: `/resume --all 20261201_104100_abcd`\n\n";
    CHECK(file && strncmp(file, head, sizeof head - 1) == 0);
    CHECK(file && strcmp(file + sizeof head - 1, turns) == 0);
    char conv[64], sess[E200_CHAT_SESSION_SIZE];
    CHECK(file && e200_chatlog_detect(file, strlen(file), conv, sizeof conv, sess, sizeof sess));
    CHECK(strcmp(conv, CONV) == 0 && strcmp(sess, "20261201_104100_abcd") == 0);
    CHECK(!e200_chatlog_detect("# Just a note\n", 14, conv, sizeof conv, NULL, 0));
    CHECK(!e200_chatlog_detect("---\ntype: other\n---\n", 20, NULL, 0, NULL, 0));
    free(file);

    /* An edit made to the saved note is kept by the next save. */
    file = slurp(want);
    char *edited = malloc(strlen(file) + 32);
    char *cut = strstr(file, "Opus is a codec.");
    snprintf(edited, strlen(file) + 32, "%.*sOpus is an audio codec.%s", (int)(cut - file), file,
             cut + 16);
    FILE *f = fopen(want, "wb");
    fputs(edited, f);
    fclose(f);
    free(file);
    free(edited);
    r = ask_req("Thanks", NULL, 0);
    e200_chatlog_ask(log, at(5), &r);
    e200_chatlog_answer_begin(log, at(5));
    e200_chatlog_answer_add(log, "You're welcome.", 15);
    e200_chatlog_answer_end(log, false, NULL);
    CHECK(e200_chatlog_save(log, root));
    file = slurp(want);
    CHECK(file && strstr(file, "Opus is an audio codec.") != NULL);
    CHECK(file && strstr(file, "Opus is a codec.") == NULL);
    CHECK(file && count(file, "**You**") == 4 && count(file, "**Hermes**") == 4);
    size_t n = file ? strlen(file) : 0;
    CHECK(n > 30 && strcmp(file + n - 30, "**Hermes** 10:46\n\nYou're welcome.\n\n" + 5) == 0);
    free(file);

    /* Continued from the note. */
    char why[64];
    e200_chatlog *back = e200_chatlog_load(want, why, sizeof why);
    CHECK(back != NULL);
    if (back) {
        CHECK(strcmp(e200_chatlog_conversation(back), CONV) == 0);
        CHECK(strcmp(e200_chatlog_session(back), "20261201_104100_abcd") == 0);
        CHECK(strcmp(e200_chatlog_title(back), "What is Opus") == 0);
        CHECK(strcmp(e200_chatlog_path(back), want) == 0);
        CHECK(!e200_chatlog_dirty(back));
        shown = e200_chatlog_text(back, &len, &dropped);
        CHECK(strncmp(shown, "**You** 10:41\n\n> ideas.md:12", 28) == 0);
        CHECK(strstr(shown, "Opus is an audio codec.") != NULL);
        CHECK_EQ(dropped, 0);
        r = ask_req("One more", NULL, 0);
        e200_chatlog_ask(back, at(9), &r);
        CHECK(e200_chatlog_dirty(back));
        CHECK(e200_chatlog_save(back, root));
        file = slurp(want);
        CHECK(file && strncmp(file, head, sizeof head - 1) == 0);
        CHECK(file && count(file, "**You**") == 5);
        CHECK(file && count(file, "\n---\n") == 1);
        CHECK(file && strstr(file, "Opus is an audio codec.") != NULL);
        free(file);
        e200_chatlog_free(back);
    }
    CHECK(e200_chatlog_load("/nonexistent/x.md", why, sizeof why) == NULL);
    CHECK(strcmp(why, "cannot read it") == 0);
    char plain[512];
    snprintf(plain, sizeof plain, "%s/plain.md", root);
    f = fopen(plain, "wb");
    fputs("# A note\n\n**You** wrote this.\n", f);
    fclose(f);
    CHECK(e200_chatlog_load(plain, why, sizeof why) == NULL);
    CHECK(strcmp(why, "not a conversation") == 0);
    remove(plain);
    e200_chatlog_free(log);

    /* The same minute and title again: a second file. No session yet: no
     * Discord line until there is one. */
    log = e200_chatlog_new("0190f3a2-7b1c-7d4e-8f00-000000000002", at(0));
    r = ask_req("What is Opus?", NULL, 0);
    e200_chatlog_ask(log, at(0), &r);
    e200_chatlog_answer_begin(log, at(0));
    e200_chatlog_answer_end(log, true, "no connection to the Hub");
    CHECK(e200_chatlog_save(log, root));
    snprintf(want, sizeof want, "%s/chat/2026-12-01 1041 What is Opus 2.md", root);
    CHECK(strcmp(e200_chatlog_path(log), want) == 0);
    file = slurp(want);
    CHECK(file && strstr(file, "hermes_session:\n") != NULL);
    CHECK(file && strstr(file, "Discord") == NULL);
    free(file);
    e200_chatlog_set_session(log, "s9");
    CHECK(e200_chatlog_dirty(log));
    CHECK(e200_chatlog_save(log, root));
    file = slurp(want);
    CHECK(file && strstr(file, "hermes_session: s9\n") != NULL);
    CHECK(file && strstr(file, "`/resume --all s9`") != NULL);
    CHECK(file && count(file, "**You**") == 1);
    free(file);
    e200_chatlog_free(log);
}

static void test_log_cap(void)
{
    e200_chatlog *log = e200_chatlog_new("0190f3a2-7b1c-7d4e-8f00-000000000003", at(30));
    static char big[10001];
    memset(big, 'x', 10000);
    e200_chat_request r = ask_req("Long", NULL, 0);
    /* Twelve turns of 10 KB, not saved: all are kept. */
    for (int i = 0; i < 6; i++) {
        e200_chatlog_ask(log, at(30), &r);
        e200_chatlog_answer_begin(log, at(30));
        e200_chatlog_answer_add(log, big, 10000);
        e200_chatlog_answer_end(log, false, NULL);
    }
    size_t len, dropped;
    e200_chatlog_text(log, &len, &dropped);
    CHECK(len > 60000 && dropped == 0);
    e200_chatlog_ask(log, at(30), &r);
    e200_chatlog_answer_begin(log, at(30));
    e200_chatlog_answer_add(log, big, 10000);
    e200_chatlog_text(log, &len, &dropped);
    CHECK(len > E200_CHATLOG_SHOW_MAX && dropped == 0);
    /* Once saved, the oldest go from memory, a turn at a time. */
    CHECK(e200_chatlog_save(log, root));
    const char *shown = e200_chatlog_text(log, &len, &dropped);
    CHECK(len <= E200_CHATLOG_SHOW_MAX && dropped > 0);
    CHECK(strncmp(shown, "**", 2) == 0);
    /* The big goes on after the save, and the copy gets all of it. */
    e200_chatlog_answer_add(log, "END", 3);
    e200_chatlog_answer_end(log, false, NULL);
    for (int i = 0; i < 4; i++) {
        e200_chatlog_ask(log, at(31), &r);
        e200_chatlog_answer_begin(log, at(31));
        e200_chatlog_answer_add(log, big, 10000);
        e200_chatlog_answer_end(log, false, NULL);
        CHECK(e200_chatlog_save(log, root));
    }
    size_t len2, dropped2;
    e200_chatlog_text(log, &len2, &dropped2);
    CHECK(len2 <= E200_CHATLOG_SHOW_MAX && dropped2 > dropped);
    char *file = slurp(e200_chatlog_path(log));
    CHECK(file && count(file, "**You** 11:") == 11 && count(file, "**Hermes** 11:") == 11);
    CHECK(file && strstr(file, "xEND\n\n**You** 11:12") != NULL);
    CHECK(file && count(file, "xxxxxxxxxx\n") == 10);

    /* Read back: the last turns that fit, starting at a turn. */
    char why[32];
    e200_chatlog *back = e200_chatlog_load(e200_chatlog_path(log), why, sizeof why);
    CHECK(back != NULL);
    if (back) {
        size_t blen, bdropped;
        shown = e200_chatlog_text(back, &blen, &bdropped);
        CHECK(blen <= E200_CHATLOG_SHOW_MAX && blen > E200_CHATLOG_SHOW_MAX - 12000);
        CHECK(strncmp(shown, "**You** 11:", 11) == 0);
        CHECK(file && strcmp(file + strlen(file) - blen, shown) == 0);
        e200_chatlog_free(back);
    }
    free(file);
    e200_chatlog_free(log);
}

/* ---- The pane in Notes ------------------------------------------------------------ */

static int64_t fixed_time(void)
{
    return at(0);
}

static void fixed_random(void *buf, size_t n)
{
    memset(buf, 0x5a, n);
}

static void key(e200_app *app, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    e200_app_handle_key(app, &ev);
}

static void type_text(e200_app *app, const char *s)
{
    for (; *s; s++) key(app, E200_KEY_CHAR, (uint32_t)(unsigned char)*s, 0);
}

static uint64_t clock_ms = 1000;

/* Tick until the pane is no longer busy (at most ten seconds). */
static void settle(e200_app *app)
{
    for (int i = 0; i < 5000; i++) {
        e200_app_tick(app, clock_ms += 2, true);
        if (!e200_chatpane_busy(app->chat)) return;
        sleep_ms(2);
    }
}

static char *buf_text(const e200_editor *e)
{
    size_t n = e200_buf_len(&e->buf);
    char *s = malloc(n + 1);
    e200_buf_copy(&e->buf, 0, n, s);
    s[n] = '\0';
    return s;
}

static void test_pane(void)
{
    static const e200_display_profile profile = {"test", 320, 240, 16, 0};
    static e200_app app;
    char note[600], url[96];
    snprintf(note, sizeof note, "%s/ideas.md", root);
    FILE *f = fopen(note, "wb");
    fputs("Opus notes\nline two\n", f);
    fclose(f);
    CHECK(e200_app_open(&app, &profile, root, note));
    snprintf(url, sizeof url, "http://127.0.0.1:%d/base", srv_port);

    /* No Hub: the question stays, the pane says so. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    CHECK(app.chat != NULL && app.chat_shown && app.chat_focus);
    type_text(&app, "Hi");
    key(&app, E200_KEY_F10, 0, 0);
    CHECK(strcmp(e200_chatpane_status(app.chat), "No Hub set") == 0);
    e200_tryout = true; /* away from a device it says that instead */
    key(&app, E200_KEY_F10, 0, 0);
    CHECK(strcmp(e200_chatpane_status(app.chat), "Needs device") == 0);
    e200_tryout = false;
    CHECK_EQ(e200_buf_len(&app.chat->question.buf), 2);

    e200_app_set_chat(&app, url, FAKE_KEY, fixed_time, fixed_random);
    key(&app, E200_KEY_BACKSPACE, 0, 0);
    key(&app, E200_KEY_BACKSPACE, 0, 0);
    /* Enter is a new line in the question; F10 sends. */
    type_text(&app, "What is");
    key(&app, E200_KEY_ENTER, 0, 0);
    type_text(&app, "Opus?");
    srv_play(answer);
    key(&app, E200_KEY_F10, 0, 0);
    CHECK(e200_chatpane_busy(app.chat));
    CHECK(e200_app_wants_tick(&app));
    CHECK_EQ(e200_buf_len(&app.chat->question.buf), 0);
    settle(&app);
    CHECK(app.chat->state == E200_CHATPANE_READY);
    pthread_mutex_lock(&srv_lock);
    CHECK(strstr(srv_request, "\"question\":\"What is\\nOpus?\"") != NULL);
    CHECK(strstr(srv_request, "\"app\":\"Notes\",\"where\":\"ideas.md:1\"") != NULL);
    pthread_mutex_unlock(&srv_lock);
    char *t = buf_text(&app.chat->trans);
    CHECK(strstr(t, "**You** 10:41\n\nWhat is\nOpus?\n\n**Hermes** 10:41\n\n  Opus") != NULL);
    CHECK(strstr(t, "- one\n\n") != NULL);
    free(t);
    char saved[600];
    snprintf(saved, sizeof saved, "%s/chat/2026-12-01 1041 What is.md", root);
    CHECK(strcmp(e200_chatpane_path(app.chat), saved) == 0);
    char *file = slurp(saved);
    CHECK(file && strstr(file, "hermes_session: 20261201_101500_abcd\n") != NULL);
    free(file);

    /* Up into the answer, mark a line, copy it, take it to the note. */
    key(&app, E200_KEY_UP, 0, 0);
    CHECK(app.chat->in_trans);
    key(&app, E200_KEY_HOME, 0, 0);
    key(&app, E200_KEY_END, 0, E200_MOD_SHIFT);
    key(&app, E200_KEY_CHAR, 'c', E200_MOD_CTRL);
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    CHECK(!app.chat_focus && app.chat_shown);
    key(&app, E200_KEY_END, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_CHAR, 'v', E200_MOD_CTRL);
    t = buf_text(&app.ed);
    CHECK(strcmp(t, "Opus notes\nline two\n- one") == 0);
    free(t);
    /* Keys in the note are the note's. */
    type_text(&app, "!");
    CHECK(app.ed.modified);
    CHECK_EQ(e200_buf_len(&app.chat->question.buf), 0);

    /* Typing in the answers goes into the question. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_UP, 0, 0);
    CHECK(app.chat->in_trans);
    type_text(&app, "And");
    CHECK(!app.chat->in_trans);
    t = buf_text(&app.chat->question);
    CHECK(strcmp(t, "And") == 0);
    free(t);

    /* Esc stops an answer arriving; the Hub sees the hang-up. */
    static const step slow_answer[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"20261201_101500_abcd\", \"new\": false}\n\n", 0},
        {S_TEXT, "Partly", 0},
        {S_KEEP, NULL, 5000},
        {S_END, NULL, 0},
    };
    srv_play(slow_answer);
    int gone = srv_get(&srv_gone);
    key(&app, E200_KEY_ENTER, 0, E200_MOD_CTRL);
    for (int i = 0; i < 2000 && app.chat->state != E200_CHATPANE_ANSWERING; i++) {
        e200_app_tick(&app, clock_ms += 2, true);
        sleep_ms(1);
    }
    CHECK(app.chat->state == E200_CHATPANE_ANSWERING);
    key(&app, E200_KEY_ESC, 0, 0);
    CHECK(!e200_chatpane_busy(app.chat));
    CHECK(app.chat_focus); /* Esc stopped; it did not leave */
    for (int i = 0; i < 100 && srv_get(&srv_gone) == gone; i++) sleep_ms(10);
    CHECK_EQ(srv_get(&srv_gone), gone + 1);
    file = slurp(saved);
    CHECK(file && strstr(file, "Partly\n\n*(Stopped)*\n\n") != NULL);
    CHECK(file && count(file, "**You**") == 2);
    free(file);
    /* The network gone while an answer arrives: given up as Offline after
     * ten seconds, what came kept. */
    srv_play(slow_answer);
    key(&app, E200_KEY_CHAR, 'x', 0);
    key(&app, E200_KEY_F10, 0, 0);
    for (int i = 0; i < 2000 && app.chat->state != E200_CHATPANE_ANSWERING; i++) {
        e200_app_tick(&app, clock_ms += 2, true);
        sleep_ms(1);
    }
    e200_app_tick(&app, clock_ms += 2, false);
    e200_app_tick(&app, clock_ms += 9000, false);
    CHECK(e200_chatpane_busy(app.chat));
    e200_app_tick(&app, clock_ms += 1000, false);
    CHECK(!e200_chatpane_busy(app.chat));
    CHECK(strcmp(e200_chatpane_status(app.chat), "Offline") == 0);
    file = slurp(saved);
    CHECK(file && strstr(file, "Partly\n\n*(Stopped: Offline)*") != NULL);
    free(file);
    e200_app_tick(&app, clock_ms += 2, true);

    /* Esc again: back to the note. */
    key(&app, E200_KEY_ESC, 0, 0);
    CHECK(!app.chat_focus);

    /* Offline: refused at once, the question kept. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    e200_app_tick(&app, clock_ms += 2, false);
    type_text(&app, "Off?");
    key(&app, E200_KEY_F10, 0, 0);
    CHECK(strcmp(e200_chatpane_status(app.chat), "Offline") == 0);
    CHECK(!e200_chatpane_busy(app.chat));
    CHECK_EQ(e200_buf_len(&app.chat->question.buf), 4);
    e200_app_tick(&app, clock_ms += 2, true);
    for (int i = 0; i < 4; i++) key(&app, E200_KEY_BACKSPACE, 0, 0);
    key(&app, E200_KEY_ESC, 0, 0);

    /* The Hub refuses. */
    static const step refused[] = {{S_STATUS, "401 Unauthorized", 0}, {S_END, NULL, 0}};
    srv_play(refused);
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    type_text(&app, "Again");
    key(&app, E200_KEY_F10, 0, 0);
    settle(&app);
    CHECK(strcmp(e200_chatpane_status(app.chat), "Hub refused") == 0);

    /* Continue a saved conversation from its note: the menus, View,
     * Continue Conversation; the note is read again after the next save. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK(e200_app_open_file(&app, saved));
    key(&app, E200_KEY_CHAR, 'v', E200_MOD_ALT);
    key(&app, E200_KEY_CHAR, 't', 0);
    CHECK(app.chat_focus);
    CHECK(strcmp(e200_chatpane_path(app.chat), saved) == 0);
    srv_play(answer);
    type_text(&app, "One more");
    key(&app, E200_KEY_F10, 0, 0);
    settle(&app);
    e200_app_tick(&app, clock_ms += 2, true);
    t = buf_text(&app.ed);
    CHECK(count(t, "**You**") == 5);
    CHECK(strstr(t, "One more") != NULL);
    free(t);
    CHECK(!app.ed.modified);

    /* View, New Conversation: an empty pane; the next question makes
     * another file. */
    key(&app, E200_KEY_MENU, 0, 0);
    key(&app, E200_KEY_CHAR, 'v', 0);
    key(&app, E200_KEY_CHAR, 'n', 0);
    CHECK_EQ(e200_buf_len(&app.chat->trans.buf), 0);
    CHECK(strcmp(e200_chatpane_path(app.chat), "") == 0);

    /* View, Conversation hides it; Fn+5 (App5) through the host shows it. */
    key(&app, E200_KEY_MENU, 0, 0);
    key(&app, E200_KEY_CHAR, 'v', 0);
    key(&app, E200_KEY_CHAR, 'v', 0);
    CHECK(!app.chat_shown);
    e200_host host;
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_key_event fn5 = {E200_KEY_APP5, 0, 0};
    e200_host_handle_key(&host, &fn5);
    CHECK(app.chat_shown && app.chat_focus);
    e200_app_close(&app);
}

/* ---- Ctrl+F2 between the note and the conversation ------------------------------- */

static void test_transfer(void)
{
    static const e200_display_profile profile = {"test", 320, 240, 16, 0};
    static e200_app app;
    char note[600], url[96];
    snprintf(note, sizeof note, "%s/会議.md", root);
    FILE *f = fopen(note, "wb");
    /* 見出し / 今日は会議。 / 議題は Opus。 / 次の段落 */
    fputs("# \xE8\xA6\x8B\xE5\x87\xBA\xE3\x81\x97\n\n"
          "\xE4\xBB\x8A\xE6\x97\xA5\xE3\x81\xAF\xE4\xBC\x9A\xE8\xAD\xB0\xE3\x80\x82\n"
          "\xE8\xAD\xB0\xE9\xA1\x8C\xE3\x81\xAF Opus\xE3\x80\x82\n\n"
          "\xE6\xAC\xA1\xE3\x81\xAE\xE6\xAE\xB5\xE8\x90\xBD\n", f);
    fclose(f);
    CHECK(e200_app_open(&app, &profile, root, note));
    snprintf(url, sizeof url, "http://127.0.0.1:%d/base", srv_port);
    e200_app_set_chat(&app, url, FAKE_KEY, fixed_time, fixed_random);

    /* Nothing under the cursor: a blank line. */
    key(&app, E200_KEY_DOWN, 0, 0);
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    CHECK(strcmp(app.msg, "Nothing marked") == 0);
    CHECK(!app.chat_shown);

    /* The paragraph under the cursor, from its second line. */
    key(&app, E200_KEY_DOWN, 0, 0);
    key(&app, E200_KEY_DOWN, 0, 0);
    key(&app, E200_KEY_RIGHT, 0, 0);
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    CHECK(app.chat_shown && app.chat_focus);
    CHECK_EQ(app.chat->n_quotes, 1);
    CHECK(strcmp(app.chat->quotes[0].path, "会議.md") == 0);
    CHECK_EQ(app.chat->quotes[0].line, 3);
    CHECK(strcmp(app.chat->quotes[0].text,
                 "\xE4\xBB\x8A\xE6\x97\xA5\xE3\x81\xAF\xE4\xBC\x9A\xE8\xAD\xB0\xE3\x80\x82\n"
                 "\xE8\xAD\xB0\xE9\xA1\x8C\xE3\x81\xAF Opus\xE3\x80\x82") == 0);
    CHECK(strcmp(e200_chatpane_status(app.chat), "Quoted") == 0);
    CHECK(!app.ed.modified);

    /* Marked text: "Opus" alone. Back in the pane, Backspace in the empty
     * question drops it again. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_HOME, 0, 0);
    for (int i = 0; i < 4; i++) key(&app, E200_KEY_RIGHT, 0, 0);
    for (int i = 0; i < 4; i++) key(&app, E200_KEY_RIGHT, 0, E200_MOD_SHIFT);
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    CHECK_EQ(app.chat->n_quotes, 2);
    CHECK(strcmp(app.chat->quotes[1].text, "Opus") == 0);
    CHECK_EQ(app.chat->quotes[1].line, 4);
    CHECK(!app.ed.selecting);
    key(&app, E200_KEY_BACKSPACE, 0, 0);
    CHECK_EQ(app.chat->n_quotes, 1);

    /* Asked with the quote; it goes as data beside the question. */
    srv_play(answer);
    /* 要約して */
    type_text(&app, "\xE8\xA6\x81\xE7\xB4\x84\xE3\x81\x97\xE3\x81\xA6");
    key(&app, E200_KEY_F10, 0, 0);
    CHECK_EQ(app.chat->n_quotes, 0);
    settle(&app);
    pthread_mutex_lock(&srv_lock);
    CHECK(strstr(srv_request, "\"quotes\":[{\"text\":\"\xE4\xBB\x8A\xE6\x97\xA5\xE3\x81\xAF"
                              "\xE4\xBC\x9A\xE8\xAD\xB0\xE3\x80\x82\\n\xE8\xAD\xB0\xE9\xA1\x8C"
                              "\xE3\x81\xAF Opus\xE3\x80\x82\",\"path\":\"会議.md\",\"line\":3}]") != NULL);
    pthread_mutex_unlock(&srv_lock);
    char *t = buf_text(&app.chat->trans);
    CHECK(strstr(t, "> 会議.md:3\n>\n> \xE4\xBB\x8A\xE6\x97\xA5") != NULL);
    free(t);

    /* From the question: the last answer goes into the note at its cursor,
     * as one step. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_END, 0, E200_MOD_CTRL);
    char *before = buf_text(&app.ed);
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    CHECK(!app.chat_focus);
    CHECK(strcmp(app.msg, "Inserted") == 0);
    t = buf_text(&app.ed);
    size_t bl = strlen(before);
    CHECK(strncmp(t, before, bl) == 0 &&
          strcmp(t + bl, "  Opus \xE3\x81\xAF a codec.\n\n- one") == 0);
    CHECK_EQ(app.ed.cursor, strlen(t));
    free(t);
    key(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    t = buf_text(&app.ed);
    CHECK(strcmp(t, before) == 0);
    free(t);

    /* Marked text in the conversation, over the note's marked text. */
    key(&app, E200_KEY_HOME, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_END, 0, E200_MOD_SHIFT); /* the heading */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    key(&app, E200_KEY_UP, 0, 0);     /* the end of "- one" */
    key(&app, E200_KEY_HOME, 0, E200_MOD_SHIFT);
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    t = buf_text(&app.ed);
    CHECK(strncmp(t, "- one\n\n", 7) == 0);
    free(t);
    key(&app, E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    t = buf_text(&app.ed);
    CHECK(strcmp(t, before) == 0);
    free(t);

    /* An answer that stopped: without its Stopped line. From a You turn:
     * the answer after it. */
    static const step half[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"20261201_101500_abcd\", \"new\": false}\n\n", 0},
        {S_TEXT, "Half an", 0},
        {S_SEND, "event: esp200.error\ndata: {\"error\": \"Hermes's answer was cut off\"}\n\n", 0},
        {S_END, NULL, 0},
    };
    srv_play(half);
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    type_text(&app, "More?");
    key(&app, E200_KEY_F10, 0, 0);
    settle(&app);
    size_t n;
    app.chat->in_trans = false;
    char *got_text = e200_chatpane_take(app.chat, &n);
    CHECK(got_text && strcmp(got_text, "Half an") == 0);
    free(got_text);
    app.chat->in_trans = true;
    app.chat->trans.selecting = false;
    char *tt = buf_text(&app.chat->trans);
    app.chat->trans.cursor = (size_t)(strstr(tt, "More?") - tt);
    free(tt);
    got_text = e200_chatpane_take(app.chat, &n);
    CHECK(got_text && strcmp(got_text, "Half an") == 0);
    free(got_text);
    app.chat->trans.cursor = 3; /* in the first You turn */
    got_text = e200_chatpane_take(app.chat, &n);
    CHECK(got_text && strncmp(got_text, "  Opus", 6) == 0);
    free(got_text);
    app.chat->in_trans = false;

    /* Eight quotes at most; nothing to take from a new conversation. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    for (int i = 0; i < 9; i++) {
        key(&app, E200_KEY_HOME, 0, E200_MOD_CTRL);
        key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
        if (i < 8) key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    }
    CHECK_EQ(app.chat->n_quotes, 8);
    CHECK(strcmp(app.msg, "8 quotes max") == 0);
    e200_chatpane_new(app.chat);
    CHECK_EQ(app.chat->n_quotes, 0);
    e200_app_show_chat(&app);
    before = (free(before), buf_text(&app.ed));
    key(&app, E200_KEY_F2, 0, E200_MOD_CTRL);
    CHECK(strcmp(e200_chatpane_status(app.chat), "No answer here") == 0);
    CHECK(app.chat_focus);
    t = buf_text(&app.ed);
    CHECK(strcmp(t, before) == 0);
    free(t);
    free(before);
    e200_app_close(&app);
}

/* ---- The question kept across deep standby ---------------------------------------- */

static void test_draft(void)
{
    static const e200_display_profile profile = {"test", 320, 240, 16, 0};
    static e200_app app;
    char note[600], url[96], draft[600];
    snprintf(note, sizeof note, "%s/draft-note.md", root);
    snprintf(draft, sizeof draft, "%s/.esp200/chat-draft.txt", root);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/base", srv_port);
    CHECK(e200_app_open(&app, &profile, root, note));
    e200_app_set_chat(&app, url, FAKE_KEY, fixed_time, fixed_random);

    /* An answer arriving when the power goes: stopped and saved; the next
     * question, half typed, comes back with the pane. */
    static const step slow_answer[] = {
        {S_HEAD, NULL, 0},
        {S_SEND, "event: esp200.session\ndata: {\"session\": \"s-draft\", \"new\": true}\n\n", 0},
        {S_TEXT, "Begun", 0},
        {S_KEEP, NULL, 5000},
        {S_END, NULL, 0},
    };
    srv_play(slow_answer);
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    type_text(&app, "Draft test");
    key(&app, E200_KEY_F10, 0, 0);
    for (int i = 0; i < 2000 && app.chat->state != E200_CHATPANE_ANSWERING; i++) {
        e200_app_tick(&app, clock_ms += 2, true);
        sleep_ms(1);
    }
    type_text(&app, "half typed");
    key(&app, E200_KEY_ENTER, 0, 0);
    type_text(&app, "question");
    CHECK(e200_app_checkpoint(&app));
    CHECK(!e200_chatpane_busy(app.chat));
    char conv[600];
    snprintf(conv, sizeof conv, "%s", e200_chatpane_path(app.chat));
    char *file = slurp(conv);
    CHECK(file && strstr(file, "Begun\n\n*(Stopped)*") != NULL);
    free(file);
    file = slurp(draft);
    CHECK(file && strncmp(file, "esp200-chat-draft 1\nshown 1\nfocus 1\nconversation ", 49) == 0);
    free(file);
    e200_app_close(&app);

    /* After the restart. */
    CHECK(e200_app_open(&app, &profile, root, note));
    e200_app_resume(&app, true);
    CHECK(app.chat != NULL && app.chat_shown && app.chat_focus);
    if (app.chat) {
        char *q = buf_text(&app.chat->question);
        CHECK(strcmp(q, "half typed\nquestion") == 0);
        free(q);
        CHECK(strcmp(e200_chatpane_path(app.chat), conv) == 0);
        CHECK(strcmp(e200_chatlog_session(app.chat->log), "s-draft") == 0);
        char *t = buf_text(&app.chat->trans);
        CHECK(strstr(t, "Begun") != NULL);
        free(t);
    }
    /* Back in the note when closed: the next start shows the note. */
    key(&app, E200_KEY_F7, 0, E200_MOD_CTRL);
    e200_app_close(&app);
    CHECK(e200_app_open(&app, &profile, root, note));
    e200_app_resume(&app, true);
    CHECK(app.chat && app.chat_shown && !app.chat_focus);
    e200_app_close(&app);
    remove(draft);
}

static void remove_tree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char p[600];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode))
            remove_tree(p);
        else
            remove(p);
    }
    closedir(d);
    rmdir(dir);
}

int main(void)
{
    setenv("TZ", "UTC0", 1);
    tzset();
    const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/e200chatXXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 1;
    }
    test_title();
    test_log();
    test_log_cap();
    test_body();
    test_events();
    srv_listen = listen_local(&srv_port);
    CHECK(srv_listen >= 0);
    if (srv_listen >= 0 && pthread_create(&srv_thread, NULL, srv_main, NULL) == 0) {
        test_client();
        test_pane();
        test_transfer();
        test_draft();
        pthread_mutex_lock(&srv_lock);
        srv_stop = true;
        pthread_mutex_unlock(&srv_lock);
        pthread_join(srv_thread, NULL);
        close(srv_listen);
    }
    remove_tree(root);
    return check_report("chat");
}
