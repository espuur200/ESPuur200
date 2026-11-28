/* Tests for currency rates from the net (fx.h): reading the ECB's file
 * (tests/data/fx, as it was on 2026-11-28), the euro area's former
 * currencies, applying rates to Currency's list, fetching from a stub
 * server on this machine (plain, chunked, redirected, failing, garbled),
 * and the calculator app's Update and automatic fetch. Nothing goes to the
 * real net. */
#define _DEFAULT_SOURCE /* usleep */
#define _POSIX_C_SOURCE 200809L

#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "check.h"
#include "e200/calc_app.h"
#include "e200/conv.h"
#include "e200/fx.h"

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

static const char *all(e200_dec d)
{
    static char buf[4][E200_DEC_TEXT_MAX];
    static int k;
    k = (k + 1) % 4;
    e200_dec_format(d, E200_DEC_ALL, 0, false, buf[k], sizeof buf[k]);
    return buf[k];
}

static char ecb[4096];
static size_t ecb_len;

static void load_fixture(void)
{
    FILE *f = fopen(E200_FX_FIXTURE, "rb");
    if (!f) {
        fprintf(stderr, "no %s\n", E200_FX_FIXTURE);
        exit(1);
    }
    ecb_len = fread(ecb, 1, sizeof ecb - 1, f);
    ecb[ecb_len] = '\0';
    fclose(f);
}

static void test_parse(void)
{
    e200_fx_table t;
    CHECK(e200_fx_parse(ecb, ecb_len, &t));
    CHECK_STR(t.date, "2026-11-27");
    CHECK_EQ(t.n, 30); /* 29 and the euro */
    e200_dec r;
    CHECK(e200_fx_per_eur(&t, "USD", &r));
    CHECK_STR(all(r), "1.0957");
    CHECK(e200_fx_per_eur(&t, "JPY", &r));
    CHECK_STR(all(r), "174.81");
    CHECK(e200_fx_per_eur(&t, "EUR", &r));
    CHECK_STR(all(r), "1");
    CHECK(e200_fx_per_eur(&t, "DEM", &r)); /* fixed for good */
    CHECK_STR(all(r), "1.95583");
    CHECK(e200_fx_per_eur(&t, "ITL", &r));
    CHECK_STR(all(r), "1936.27");
    CHECK(!e200_fx_per_eur(&t, "XYZ", &r));
    /* Not rates: nothing of the table is taken. */
    static const char *const bad[] = {
        "<html><body>Not found</body></html>",
        "<Cube><Cube currency='USD' rate='1.1'/></Cube>",               /* no date */
        "<Cube time='2026-11-27'></Cube>",                              /* no rate */
        "<Cube time='2026-11-27'><Cube currency='usd' rate='1.1'/>",    /* the code */
        "<Cube time='2026-11-27'><Cube currency='USD' rate='x'/>",      /* the rate */
        "<Cube time='2026-11-27'><Cube currency='USD' rate='-1'/>",
        "<Cube time='27.11.2026'><Cube currency='USD' rate='1.1'/>",
        "",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!e200_fx_parse(bad[i], strlen(bad[i]), &t));
    /* Double quotes and a file with fewer currencies. */
    const char *other = "<Cube><Cube time=\"2026-01-02\"><Cube currency=\"GBP\" rate=\"0.8\"/></Cube>";
    CHECK(e200_fx_parse(other, strlen(other), &t));
    CHECK_EQ(t.n, 2);
}

static void test_apply(void)
{
    e200_fx_table t;
    e200_fx_parse(ecb, ecb_len, &t);
    e200_currency c[E200_CURRENCIES];
    e200_currency_defaults(c);
    CHECK_STR(c[0].code, "USD");
    CHECK_STR(c[2].code, "DEM");
    /* A rate typed is kept; the others are the ECB's against the Dollar. */
    e200_dec_parse("130", &c[1].rate);
    c[1].typed = true;
    CHECK_EQ(e200_currency_apply(c, &t), 16);
    CHECK_STR(all(c[0].rate), "1");
    CHECK_STR(all(c[1].rate), "130");
    CHECK_STR(all(c[1].fetched), "159.541845396"); /* 174.81 / 1.0957 */
    CHECK_STR(all(c[5].rate), "0.76210641599"); /* 0.83504 / 1.0957 */
    CHECK_STR(all(c[2].rate), "1.78500501962"); /* the Mark: 1.95583 / 1.0957 */
    CHECK(e200_dec_is_zero(c[16].rate));       /* an empty place stays empty */
    /* A first currency the table lacks: nothing changes. */
    e200_currency d[E200_CURRENCIES];
    e200_currency_defaults(d);
    snprintf(d[0].code, sizeof d[0].code, "XYZ");
    CHECK_EQ(e200_currency_apply(d, &t), -1);
    CHECK_STR(all(d[1].rate), "123");
}

/* ---- A stub HTTP server ---------------------------------------------------------- */

static int srv_fd = -1, srv_port;
/* What it answers next, by the path asked: see answer(). */
static void *serve(void *arg)
{
    (void)arg;
    for (;;) {
        int fd = accept(srv_fd, NULL, NULL);
        if (fd < 0) return NULL;
        char req[1024];
        ssize_t n = recv(fd, req, sizeof req - 1, 0);
        req[n > 0 ? n : 0] = '\0';
        char path[256] = "";
        sscanf(req, "GET %255s", path);
        static char out[8192];
        int len = 0;
        if (strcmp(path, "/rates") == 0) {
            len = snprintf(out, sizeof out,
                           "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nContent-Length: %zu\r\n\r\n%s",
                           ecb_len, ecb);
        } else if (strcmp(path, "/chunked") == 0) {
            size_t half = ecb_len / 2;
            len = snprintf(out, sizeof out,
                           "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n%zx\r\n%.*s\r\n%zx\r\n%s\r\n0\r\n\r\n",
                           half, (int)half, ecb, ecb_len - half, ecb + half);
        } else if (strcmp(path, "/moved") == 0) {
            len = snprintf(out, sizeof out,
                           "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d/rates\r\n\r\n", srv_port);
        } else if (strcmp(path, "/garbled") == 0) {
            len = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\n\r\n<html>Maintenance</html>");
        } else {
            len = snprintf(out, sizeof out, "HTTP/1.1 404 Not Found\r\n\r\n");
        }
        send(fd, out, (size_t)len, 0);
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
    if (srv_fd < 0 || bind(srv_fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(srv_fd, 8) != 0 ||
        getsockname(srv_fd, (struct sockaddr *)&addr, &al) != 0) {
        perror("stub server");
        exit(1);
    }
    srv_port = ntohs(addr.sin_port);
    pthread_t th;
    pthread_create(&th, NULL, serve, NULL);
    pthread_detach(th);
}

static void url_of(char *out, size_t cap, const char *path)
{
    snprintf(out, cap, "http://127.0.0.1:%d%s", srv_port, path);
}

/* Fetch `path`: 1 with the table, or -1 with why. */
static int fetch(const char *path, e200_fx_table *t, char *why)
{
    char url[128];
    url_of(url, sizeof url, path);
    e200_fx *f = e200_fx_start(url);
    if (!f) return -2;
    int s;
    while ((s = e200_fx_poll(f, t, why, 64)) == 0) usleep(2000);
    e200_fx_free(f);
    return s;
}

static void test_fetch(void)
{
    e200_fx_table t;
    char why[64];
    CHECK_EQ(fetch("/rates", &t, why), 1);
    CHECK_STR(t.date, "2026-11-27");
    CHECK_EQ(fetch("/chunked", &t, why), 1);
    CHECK_EQ(t.n, 30);
    CHECK_EQ(fetch("/moved", &t, why), 1);
    CHECK_EQ(fetch("/gone", &t, why), -1);
    CHECK_STR(why, "HTTP 404");
    CHECK_EQ(fetch("/garbled", &t, why), -1);
    CHECK_STR(why, "not rates");
    CHECK(e200_fx_start("ftp://example.org/x") == NULL);
    /* Nobody there. */
    e200_fx *f = e200_fx_start("http://127.0.0.1:1/rates");
    CHECK(f != NULL);
    int s;
    while ((s = e200_fx_poll(f, &t, why, sizeof why)) == 0) usleep(2000);
    CHECK_EQ(s, -1);
    CHECK_STR(why, "no connection");
    e200_fx_free(f);
}

/* ---- The app --------------------------------------------------------------------- */

static e200_calc_app app;
static int64_t clock_now = 1795867200; /* 2026-11-28 12:00 UTC */

static int64_t fake_clock(void)
{
    return clock_now;
}

static void press(e200_key k, uint32_t ch, unsigned mods)
{
    e200_key_event ev = {k, ch, (uint8_t)mods};
    e200_calc_host_app.key(&app, &ev);
}

/* Ticks until no fetch runs. */
static void settle(bool online)
{
    uint64_t ms = 0;
    for (int i = 0; i < 5000; i++) {
        e200_calc_host_app.tick(&app, ms += 10, online);
        if (!e200_calc_host_app.wants_tick(&app)) break;
        usleep(1000);
    }
}

static void test_app(void)
{
    static char url[128];
    url_of(url, sizeof url, "/rates");
    e200_display_profile p;
    e200_profile_parse("320x240", &p);
    e200_calc_app_init(&app, &p);
    app.clock = fake_clock;
    e200_calc_app_set_fx_url(&app, url);
    e200_calc *c = &app.calc;
    /* Offline: Currency keeps the rates it has. */
    press(E200_KEY_CHAR, 'o', E200_MOD_CTRL);
    press(E200_KEY_CHAR, 'c', 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK_EQ(c->screen, E200_CALC_CONV);
    settle(false);
    CHECK(app.fx_job == NULL);
    CHECK_STR(all(c->cur[1].rate), "123");
    /* A rate typed on the Edit screen, then online: the fetch comes by
     * itself, and leaves the typed rate. */
    press(E200_KEY_F2, 0, 0);
    press(E200_KEY_DOWN, 0, 0); /* Yen */
    press(E200_KEY_CHAR, '1', 0);
    press(E200_KEY_CHAR, '3', 0);
    press(E200_KEY_CHAR, '0', 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(c->cur[1].typed);
    press(E200_KEY_ESC, 0, 0);
    e200_calc_host_app.tick(&app, 10, true);
    CHECK(app.fx_job != NULL);
    CHECK_STR(app.msg, "Fetching rates...");
    settle(true);
    CHECK_STR(c->fx_date, "2026-11-27");
    CHECK(!c->fx_ecb); /* not the ECB's own URL */
    CHECK_STR(app.msg, "Rates of 2026-11-27");
    CHECK_STR(all(c->cur[1].rate), "130");
    CHECK_STR(all(c->cur[5].rate), "0.76210641599");
    /* Not again within the day. */
    clock_now += 3600;
    e200_calc_host_app.tick(&app, 10, true);
    CHECK(app.fx_job == NULL);
    /* Del on the Edit screen: back to the fetched rate. */
    press(E200_KEY_F2, 0, 0);
    c->cur_row = 1;
    press(E200_KEY_DELETE, 0, 0);
    CHECK(!c->cur[1].typed);
    CHECK_STR(all(c->cur[1].rate), "159.541845396");
    press(E200_KEY_ESC, 0, 0);
    /* Update from the menu against a garbled answer: nothing changes, and
     * a box says so. */
    static char bad[128];
    url_of(bad, sizeof bad, "/garbled");
    e200_calc_app_set_fx_url(&app, bad);
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 'o', 0);
    press(E200_KEY_CHAR, 'r', 0);
    CHECK(app.fx_job != NULL);
    settle(true);
    CHECK_EQ(app.box, E200_CALC_BOX_INFO);
    CHECK_STR(app.box_text, "Rates not updated: not rates");
    CHECK_STR(c->fx_date, "2026-11-27");
    CHECK_STR(all(c->cur[1].rate), "159.541845396");
    /* Kept with the calculator. */
    char path[] = "/tmp/e200-fx-XXXXXX";
    int fd = mkstemp(path);
    if (fd >= 0) close(fd);
    CHECK(e200_calc_save(c, path));
    e200_calc back;
    e200_calc_init(&back);
    CHECK(e200_calc_load(&back, path));
    CHECK_STR(back.fx_date, "2026-11-27");
    CHECK_EQ(back.fx_time, 1795867200);
    CHECK_STR(back.cur[1].code, "JPY");
    CHECK_STR(all(back.cur[1].fetched), "159.541845396");
    CHECK(!back.cur[1].typed);
    unlink(path);
    /* Off: no menu item, no fetch. */
    e200_calc_app_set_fx_url(&app, "off");
    clock_now += 2 * 24 * 3600;
    e200_calc_host_app.tick(&app, 10, true);
    CHECK(app.fx_job == NULL);
}

int main(void)
{
    load_fixture();
    test_parse();
    test_apply();
    start_server();
    test_fetch();
    test_app();
    return check_report("test_fx");
}
