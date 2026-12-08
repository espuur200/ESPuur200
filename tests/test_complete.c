/* Text completion: settings, the request, the answer stream, the client
 * against a stub server on this machine, and the editor's ghost text.
 *
 * Nothing here contacts a real service, and the API key is a made-up one. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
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
#include "e200/complete.h"
#include "e200/dict.h"
#include "e200/kkc.h"
#include "e200/llmconv.h"
#include "e200/net.h"
#include "e200/settings.h"

#define FAKE_KEY "test-key-123"

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* ---- Settings ----------------------------------------------------------- */

static void test_settings(void)
{
    const char *path = "tc_settings.env";
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fputs("# a comment\n"
          "\n"
          "OPENROUTER_API_KEY = " FAKE_KEY "  \r\n"
          "export E200_MODEL=\"vendor/some-model\"\n"
          "E200_COMPLETE_DELAY_MS=250\n"
          "E200_COMPLETE=off\n"
          "E200_REASONING='low'\n"
          "UNKNOWN_NAME=1\n"
          "E200_COMPLETE_DELAY_MS=soon\n" /* not a number: the 250 stays */
          "no equals sign here\n"
          "E200_WIFI_SSID=Cafe 2.4G\n"
          "E200_WIFI_PASSWORD=\"pass word\"\n"
          "E200_API_URL=http://127.0.0.1:8080/v1/chat/completions", /* no final newline */
          f);
    fclose(f);

    e200_settings s;
    e200_settings_defaults(&s);
    CHECK(s.api_key[0] == '\0');
    CHECK(strcmp(s.model, "openai/gpt-6-luna") == 0);
    CHECK(strcmp(s.api_url, "https://openrouter.ai/api/v1/chat/completions") == 0);
    CHECK(s.complete);

    CHECK(e200_settings_load(&s, path));
    CHECK(strcmp(s.api_key, FAKE_KEY) == 0);
    CHECK(strcmp(s.model, "vendor/some-model") == 0);
    CHECK(strcmp(s.reasoning, "low") == 0);
    CHECK(strcmp(s.api_url, "http://127.0.0.1:8080/v1/chat/completions") == 0);
    CHECK_EQ(s.complete_delay_ms, 250);
    CHECK(!s.complete);
    CHECK(strcmp(s.wifi[0].ssid, "Cafe 2.4G") == 0);
    CHECK(strcmp(s.wifi[0].password, "pass word") == 0);
    remove(path);

    CHECK(!e200_settings_load(&s, "tc_no_such_file.env"));
    CHECK(strcmp(s.api_key, FAKE_KEY) == 0); /* untouched */

    CHECK(!e200_settings_set(&s, "E200_MODEL", ""));
    CHECK(!e200_settings_set(&s, "E200_COMPLETE", "maybe"));
    CHECK(!e200_settings_set(&s, "NOPE", "x"));
    CHECK_EQ(s.wrap_column, 0); /* the window's width */
    CHECK(e200_settings_set(&s, "E200_WRAP_COLUMN", "72"));
    CHECK_EQ(s.wrap_column, 72);
    CHECK(!e200_settings_set(&s, "E200_WRAP_COLUMN", "251"));
    CHECK(!e200_settings_set(&s, "E200_WRAP_COLUMN", "wide"));
    CHECK_EQ(s.wrap_column, 72);
    char big[E200_SETTING_MAX + 8];
    memset(big, 'k', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    CHECK(!e200_settings_set(&s, "OPENROUTER_API_KEY", big));
    CHECK(strcmp(s.api_key, FAKE_KEY) == 0);

    /* Wi-Fi: an SSID is at most 32 bytes; a password is empty, 8 to 63
     * characters, or 64 hex digits. A refused value changes nothing. */
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID", ""));
    CHECK(e200_settings_set(&s, "E200_WIFI_SSID", "0123456789abcdef0123456789abcdef"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID", "0123456789abcdef0123456789abcdef!"));
    CHECK(strcmp(s.wifi[0].ssid, "0123456789abcdef0123456789abcdef") == 0);
    CHECK(!e200_settings_set(&s, "E200_WIFI_PASSWORD", "short"));
    CHECK(strcmp(s.wifi[0].password, "pass word") == 0);
    CHECK(e200_settings_set(&s, "E200_WIFI_PASSWORD", "12345678"));
    char psk[65];
    memset(psk, 'a', 64);
    psk[64] = '\0';
    CHECK(e200_settings_set(&s, "E200_WIFI_PASSWORD", psk));
    psk[10] = 'g'; /* not a hex digit */
    CHECK(!e200_settings_set(&s, "E200_WIFI_PASSWORD", psk));
    psk[63] = '\0';
    CHECK(e200_settings_set(&s, "E200_WIFI_PASSWORD", psk)); /* 63: a passphrase */
    CHECK(e200_settings_set(&s, "E200_WIFI_PASSWORD", ""));
    CHECK(s.wifi[0].password[0] == '\0');

    /* More networks, in order of preference: _2 to _4, each checked as the
     * first; other suffixes are not settings. */
    CHECK(e200_settings_set(&s, "E200_WIFI_SSID_2", "office"));
    CHECK(e200_settings_set(&s, "E200_WIFI_PASSWORD_2", "office pass"));
    CHECK(e200_settings_set(&s, "E200_WIFI_SSID_4", "phone"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_PASSWORD_4", "short"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID_3", ""));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID_1", "x"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID_5", "x"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID_22", "x"));
    CHECK(!e200_settings_set(&s, "E200_WIFI_SSID2", "x"));
    CHECK(strcmp(s.wifi[1].ssid, "office") == 0);
    CHECK(strcmp(s.wifi[1].password, "office pass") == 0);
    CHECK(s.wifi[2].ssid[0] == '\0');
    CHECK(strcmp(s.wifi[3].ssid, "phone") == 0);
    CHECK(s.wifi[3].password[0] == '\0');
    CHECK(strcmp(s.wifi[0].ssid, "0123456789abcdef0123456789abcdef") == 0);

    /* A keyboard's layout: US unless set. */
    e200_settings d;
    e200_settings_defaults(&d);
    CHECK(strcmp(d.keyboard, "us") == 0);
    CHECK(e200_settings_set(&s, "E200_KEYBOARD", "jis"));
    CHECK(!e200_settings_set(&s, "E200_KEYBOARD", "dvorak"));
    CHECK(strcmp(s.keyboard, "jis") == 0);

    /* Which keyboard the target starts: its own default unless set. */
    CHECK(d.keyboard_source[0] == '\0');
    CHECK(e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "ble"));
    CHECK(strcmp(s.keyboard_source, "ble") == 0);
    CHECK(!e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "usb"));
    CHECK(!e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "I2C"));

    /* The tailnet: off, named esp200 and with nothing to check unless set. */
    CHECK(!d.tailnet);
    CHECK(strcmp(d.tailnet_name, "esp200") == 0);
    CHECK(d.tailnet_auth_key[0] == '\0' && d.tailnet_test[0] == '\0');
    CHECK(e200_settings_set(&s, "E200_TAILNET", "on"));
    CHECK(s.tailnet);
    CHECK(!e200_settings_set(&s, "E200_TAILNET", "yes"));
    CHECK(s.tailnet);
    CHECK(e200_settings_set(&s, "E200_TAILNET_AUTH_KEY", "tskey-auth-k1-abc"));
    CHECK(strcmp(s.tailnet_auth_key, "tskey-auth-k1-abc") == 0);
    CHECK(e200_settings_set(&s, "E200_TAILNET_NAME", "pocket-1"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_NAME", "pocket 1"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_NAME", "-x"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_NAME", ""));
    CHECK(strcmp(s.tailnet_name, "pocket-1") == 0);
    CHECK(e200_settings_set(&s, "E200_TAILNET_TEST", "server:8000"));
    CHECK(e200_settings_set(&s, "E200_TAILNET_TEST", "100.64.0.5:80"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST", "server"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST", ":80"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST", "server:0"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST", "server:70000"));
    CHECK(strcmp(s.tailnet_test, "100.64.0.5:80") == 0);
    CHECK(e200_settings_set(&s, "E200_TAILNET_TEST", ""));
    CHECK(d.tailnet_test_every == 10 && !d.tailnet_test_relay);
    CHECK(e200_settings_set(&s, "E200_TAILNET_TEST_EVERY", "400"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST_EVERY", "0"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST_EVERY", "3601"));
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST_EVERY", "5s"));
    CHECK(s.tailnet_test_every == 400);
    CHECK(e200_settings_set(&s, "E200_TAILNET_TEST_RELAY", "on"));
    CHECK(s.tailnet_test_relay);
    CHECK(!e200_settings_set(&s, "E200_TAILNET_TEST_RELAY", "yes"));
    CHECK(strcmp(s.keyboard_source, "ble") == 0);
    CHECK(e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "none"));
    CHECK(e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "any"));
    CHECK(strcmp(s.keyboard_source, "any") == 0);
    CHECK(!e200_settings_set(&s, "E200_KEYBOARD_SOURCE", "i2c,ble"));
    CHECK(e200_settings_set(&s, "E200_KEYBOARD_SOURCE", ""));
    CHECK(s.keyboard_source[0] == '\0');
}

static void test_url(void)
{
    e200_url u;
    CHECK(e200_url_parse("https://openrouter.ai/api/v1/chat/completions", &u));
    CHECK(u.tls && strcmp(u.host, "openrouter.ai") == 0 && strcmp(u.port, "443") == 0);
    CHECK(strcmp(u.path, "/api/v1/chat/completions") == 0);
    CHECK(e200_url_parse("http://127.0.0.1:8080/x?y=1", &u));
    CHECK(!u.tls && strcmp(u.host, "127.0.0.1") == 0 && strcmp(u.port, "8080") == 0);
    CHECK(strcmp(u.path, "/x?y=1") == 0);
    CHECK(e200_url_parse("http://host", &u));
    CHECK(strcmp(u.port, "80") == 0 && strcmp(u.path, "/") == 0);
    CHECK(!e200_url_parse("ftp://host/", &u));
    CHECK(!e200_url_parse("https:///path", &u));
    CHECK(!e200_url_parse("http://host:port/", &u));
    CHECK(!e200_url_parse("http://host:/", &u));
    CHECK(!e200_url_parse("openrouter.ai", &u));

    /* Without a TLS provider an https URL cannot be opened. */
    CHECK(e200_url_parse("https://127.0.0.1:1/", &u));
    CHECK(e200_net_open(&u, 100) == NULL);
}

/* ---- Request ------------------------------------------------------------ */

static void test_request(void)
{
    e200_settings s;
    e200_settings_defaults(&s);
    const char text[] = "He said \"hi\"\\\n\tnext \xE6\x97\xA5\xFF end\x01";
    char *body = e200_complete_request(&s, text, sizeof text - 1);
    CHECK(body != NULL);
    if (!body) return;
    CHECK(strncmp(body, "{\"model\":\"openai/gpt-6-luna\",\"stream\":true,", 43) == 0);
    CHECK(strstr(body, "\"reasoning\":{\"effort\":\"none\"}") != NULL);
    CHECK(strstr(body, "\"role\":\"system\"") != NULL);
    /* Quotes, backslashes and control characters are escaped; a byte that
     * is not UTF-8 becomes U+FFFD; Japanese passes through. */
    CHECK(strstr(body, "{\"role\":\"user\",\"content\":\"He said \\\"hi\\\"\\\\\\n\\tnext "
                       "\xE6\x97\xA5\xEF\xBF\xBD end\\u0001\"}]}") != NULL);
    CHECK(strchr(body, '\n') == NULL);
    free(body);

    e200_settings_set(&s, "E200_REASONING", "off");
    e200_settings_set(&s, "E200_MODEL", "a/\"b\"");
    body = e200_complete_request(&s, "x", 1);
    CHECK(body != NULL);
    if (!body) return;
    CHECK(strstr(body, "reasoning") == NULL);
    CHECK(strncmp(body, "{\"model\":\"a/\\\"b\\\"\",", 19) == 0);
    free(body);
}

static void test_conv_request(void)
{
    e200_settings s;
    e200_settings_defaults(&s);
    char context[E200_LLMCONV_CONTEXT_MAX + 10];
    memset(context, 'x', sizeof context);
    memcpy(context + sizeof context - 6, "\xE6\x97\xA5" "end", 6); /* 日end */
    char *body = e200_llmconv_request(&s, context, sizeof context, "\xE3\x81\x82", 3);
    CHECK(body != NULL);
    if (!body) return;
    CHECK(strstr(body, "\"max_tokens\":400") != NULL);
    CHECK(strstr(body, "kana-kanji converter") != NULL);
    /* The context is cut to the most allowed, counted back from the end. */
    char want[E200_LLMCONV_CONTEXT_MAX + 64];
    int n = snprintf(want, sizeof want, "{\"role\":\"user\",\"content\":\"Context: ");
    memset(want + n, 'x', E200_LLMCONV_CONTEXT_MAX - 6);
    snprintf(want + n + E200_LLMCONV_CONTEXT_MAX - 6, sizeof want - (size_t)n - E200_LLMCONV_CONTEXT_MAX + 6,
             "\xE6\x97\xA5" "end\\nReading: \xE3\x81\x82\"}]}");
    CHECK(strstr(body, want) != NULL);
    free(body);
}

/* ---- Answer stream ------------------------------------------------------ */

#define DELTA(text) \
    "data: {\"id\":\"gen-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"," \
    "\"content\":\"" text "\"},\"finish_reason\":null}]}\n\n"

/* Wrap a body in chunked transfer encoding, `piece` bytes at a time. */
static size_t chunked(const char *body, size_t piece, char *out, size_t cap)
{
    size_t len = strlen(body), n = 0;
    for (size_t at = 0; at < len; at += piece) {
        size_t take = len - at < piece ? len - at : piece;
        n += (size_t)snprintf(out + n, cap - n, "%zx\r\n%.*s\r\n", take, (int)take, body + at);
    }
    n += (size_t)snprintf(out + n, cap - n, "0\r\n\r\n");
    return n;
}

static e200_stream_status feed_in_steps(e200_stream *st, const char *data, size_t n, size_t step)
{
    e200_stream_status status = E200_STREAM_MORE;
    for (size_t at = 0; at < n && status == E200_STREAM_MORE; at += step)
        status = e200_stream_feed(st, data + at, n - at < step ? n - at : step);
    return status;
}

static void test_stream(void)
{
    static char response[200000], out[256];
    const char *head = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                       "Transfer-Encoding: chunked\r\n\r\n";
    const char *events =
        ": OPENROUTER PROCESSING\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"\",\"reasoning_details\":"
        "[{\"type\":\"x\",\"data\":\"a\\\"}]{b\"}]}}]}\n\n"
        DELTA(" lazy") DELTA(" \\\"dog\\\"\\n")
        "data: {\"choices\":[{\"delta\":{\"content\":\"\\u3042\\ud83d\\ude00\xE8\xAA\x9E\"}}]}\r\n\r\n"
        "data: {\"choices\":[],\"usage\":{\"total_tokens\":9}}\n\n"
        "data: [DONE]\n\n";
    const char *expect = " lazy \"dog\"\n\xE3\x81\x82\xF0\x9F\x98\x80\xE8\xAA\x9E";

    /* The same response cut into pieces of every awkward size. */
    static const size_t steps[] = {1, 2, 3, 7, 64, 100000};
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        size_t n = (size_t)snprintf(response, sizeof response, "%s", head);
        n += chunked(events, 5 + i * 13, response + n, sizeof response - n);
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        CHECK_EQ(feed_in_steps(&st, response, n, steps[i]), E200_STREAM_DONE);
        CHECK_EQ(st.http_status, 200);
        CHECK(st.keep_alive && st.text_done && !st.api_error);
        CHECK(strcmp(out, expect) == 0);
        CHECK_EQ(st.out_len, strlen(expect));
        e200_stream_free(&st);
    }

    /* A line too long to keep is skipped, and the stream carries on. */
    {
        static char body[90000];
        size_t n = (size_t)snprintf(body, sizeof body, DELTA("one") "data: {\"pad\":\"");
        memset(body + n, 'x', 70000);
        n += 70000;
        snprintf(body + n, sizeof body - n, "\"}\n\n" DELTA(" two") "data: [DONE]\n\n");
        size_t len = (size_t)snprintf(response, sizeof response, "%s", head);
        len += chunked(body, 4096, response + len, sizeof response - len);
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        CHECK_EQ(feed_in_steps(&st, response, len, 1000), E200_STREAM_DONE);
        CHECK(strcmp(out, "one two") == 0);
        e200_stream_free(&st);
    }

    /* The answer is cut when the caller's buffer is full. */
    {
        char small[8];
        size_t n = (size_t)snprintf(response, sizeof response, "%s", head);
        n += chunked(DELTA("12345") DELTA("6789") DELTA("ab"), 50, response + n,
                     sizeof response - n);
        e200_stream st;
        e200_stream_init(&st, small, sizeof small);
        CHECK_EQ(feed_in_steps(&st, response, n, 9), E200_STREAM_DONE);
        CHECK(strcmp(small, "1234567") == 0); /* full: "89" and "ab" are dropped */
        CHECK(!st.text_done);
        e200_stream_free(&st);
    }

    /* An error object in the stream. */
    {
        size_t n = (size_t)snprintf(response, sizeof response, "%s", head);
        n += chunked("data: {\"error\":{\"message\":\"Rate limited\",\"code\":429}}\n\n", 50,
                     response + n, sizeof response - n);
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        feed_in_steps(&st, response, n, 11);
        CHECK(st.api_error);
        CHECK_EQ(st.http_status, 429);
        CHECK_EQ(st.out_len, 0);
        e200_stream_free(&st);
    }

    /* A refusal with a plain body and a length. */
    {
        const char *r = "HTTP/1.1 401 Unauthorized\r\ncontent-length: 27\r\n"
                        "Connection: close\r\n\r\n{\"error\":{\"message\":\"no\"}}\n";
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        CHECK_EQ(feed_in_steps(&st, r, strlen(r), 5), E200_STREAM_DONE);
        CHECK_EQ(st.http_status, 401);
        CHECK(!st.keep_alive);
        CHECK_EQ(st.out_len, 0);
        e200_stream_free(&st);
    }

    /* No length and no chunks: the body runs until the connection closes. */
    {
        const char *r = "HTTP/1.0 200 OK\r\n\r\n" DELTA("abc");
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        CHECK_EQ(feed_in_steps(&st, r, strlen(r), 4), E200_STREAM_MORE);
        CHECK(st.until_close && !st.keep_alive);
        CHECK(strcmp(out, "abc") == 0);
        e200_stream_free(&st);
    }

    /* Not HTTP at all. */
    {
        const char *r = "SSH-2.0-OpenSSH\r\n";
        e200_stream st;
        e200_stream_init(&st, out, sizeof out);
        CHECK_EQ(feed_in_steps(&st, r, strlen(r), 100), E200_STREAM_FAILED);
        e200_stream_free(&st);
    }
}

static bool cleans_to(const char *tail, const char *raw, bool final, const char *expect)
{
    char out[64];
    size_t n = e200_complete_clean(raw, strlen(raw), tail, strlen(tail), final, out, sizeof out);
    if (n != strlen(expect) || strcmp(out, expect) != 0) {
        fprintf(stderr, "  \"%s\" + \"%s\" gave \"%s\", expected \"%s\"\n", tail, raw, out, expect);
        return false;
    }
    return true;
}

static void test_clean(void)
{
    /* The model repeats the note's last word; what follows it is the
     * suggestion, spaced as written. */
    CHECK(cleans_to("I think that", "that it will work.", true, " it will work."));
    CHECK(cleans_to("was resched", "rescheduled for Monday.", true, "uled for Monday."));
    CHECK(cleans_to("up by 3% (which", "which is a lot).", true, " is a lot)."));
    CHECK(cleans_to("apples, oranges,", "oranges, and pears.", true, " and pears."));
    CHECK(cleans_to("It was late. ", "It was late. We went home.", true, "We went home."));
    CHECK(cleans_to("the end", " end of it", true, " of it")); /* a space before the repeat */
    /* 話 + 話し合う: Japanese joins with no space. */
    CHECK(cleans_to("\xE8\xA9\xB1", "\xE8\xA9\xB1\xE3\x81\x97\xE5\x90\x88\xE3\x81\x86", true,
                    "\xE3\x81\x97\xE5\x90\x88\xE3\x81\x86"));
    /* More than the last word may be repeated, even whole lines. */
    CHECK(cleans_to("# T\n\nwe went to the", "# T\n\nwe went to the shop.\nNext", true, " shop."));
    /* Not a repeat: "a" is the end of a longer word in one, a word in the other. */
    CHECK(cleans_to("banana", "a day", true, " a day"));
    CHECK(cleans_to("eat a", "a day", true, " day"));

    /* Nothing but a repeat is no suggestion; while the answer is arriving
     * it may yet become one. */
    CHECK(cleans_to("I think that", "that", false, ""));
    CHECK(cleans_to("I think that", "that", true, ""));
    CHECK(cleans_to("I think that", "th", false, ""));
    CHECK(cleans_to("It was late. ", "It was late.", true, ""));

    /* No repeat. A space the model wrote is kept; one it left out between
     * two words is put in; after a blank none is wanted. */
    CHECK(cleans_to("over the", " lazy dog.", true, " lazy dog."));
    CHECK(cleans_to("over the", "lazy dog.", true, " lazy dog."));
    CHECK(cleans_to("oranges,", "and pears.", true, " and pears."));
    CHECK(cleans_to("over the ", " lazy dog.", true, "lazy dog."));
    CHECK(cleans_to("line\n", "lazy dog.", true, "lazy dog."));
    CHECK(cleans_to("see (", "the note)", true, "the note)"));
    CHECK(cleans_to("\xE6\x95\xA3\xE6\xAD\xA9\xE3\x81\xAB", "\xE8\xA1\x8C\xE3\x81\x8F", true,
                    "\xE8\xA1\x8C\xE3\x81\x8F")); /* 散歩に + 行く */
    CHECK(cleans_to("Kyoto", "\xE3\x81\xAB\xE8\xA1\x8C\xE3\x81\x8F", true,
                    "\xE3\x81\xAB\xE8\xA1\x8C\xE3\x81\x8F")); /* Kyoto + に行く */
    CHECK(cleans_to("the end", ".", true, "."));

    /* One line only. A reply that starts on a new line, or starts a new
     * list item, means this line is complete. */
    CHECK(cleans_to("see", " this line\nand more", true, " this line"));
    CHECK(cleans_to("see", "\nnext line", true, ""));
    CHECK(cleans_to("see", "see\nnext line", true, ""));
    CHECK(cleans_to("see ", " \nnext line", true, ""));
    CHECK(cleans_to("- milk\n- buy eggs", "- buy bread", true, ""));
    CHECK(cleans_to("1. milk\n2. eggs", "3. bread", true, ""));
    CHECK(cleans_to("- milk\n- buy", "buy eggs", true, " eggs"));
    CHECK(cleans_to("- milk\n- ", "buy eggs", true, "buy eggs"));
    CHECK(cleans_to("a - b", "- c", true, "- c")); /* not a list: left as it is */

    CHECK(cleans_to("x ", "one\r\ntwo", true, "one"));
    CHECK(cleans_to("x ", "a\tb\x01" "c\x7F", true, "a bc"));
    CHECK(cleans_to("x", " word  ", false, " word  ")); /* more may follow a space */
    CHECK(cleans_to("x", " word  ", true, " word"));
    CHECK(cleans_to("x", "", true, ""));
    CHECK(cleans_to("x ", "   ", true, ""));
    CHECK(cleans_to("", "start", true, "start"));
    /* Half a character at the end waits for the rest; in the middle, or at
     * the end of a finished answer, a bad byte is dropped. */
    CHECK(cleans_to("x ", "\xE6\x97\xA5\xE6\x9C", false, "\xE6\x97\xA5"));
    CHECK(cleans_to("x ", "\xE6\x97\xA5\xE6\x9C", true, "\xE6\x97\xA5"));
    CHECK(cleans_to("x ", "a\xFF" "bcdef", false, "abcdef"));

    /* Cut to fit on a character boundary. */
    char out[8];
    size_t n = e200_complete_clean("ab\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", 11, " ", 1, true, out,
                                   sizeof out);
    CHECK_EQ(n, 5);
    CHECK(strcmp(out, "ab\xE6\x97\xA5") == 0);
}

/* ---- Stub server -------------------------------------------------------- */

enum { SRV_OK, SRV_REFUSE };

static int srv_listen = -1, srv_port;
static pthread_t srv_thread;
static pthread_mutex_t srv_lock = PTHREAD_MUTEX_INITIALIZER;
static bool srv_stop;
static int srv_mode, srv_delay_ms;
static int srv_connections, srv_requests, srv_auth_ok;
static char srv_body[16384];
static const char *const *srv_pieces; /* JSON-escaped texts, NULL-terminated */

static const char *const pieces_dog[] = {" lazy", " dog", " sleeps.", NULL};
static const char *const pieces_tea[] = {" warm", " tea", " helps.", NULL};
static const char *const pieces_echo[] = {"th", "e", " quick", " fox.", NULL};
static const char *const pieces_ja[] = {"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE",
                                        "\xE6\x96\x87\xE7\xAB\xA0\xE3\x81\xA7\xE3\x81\x99"
                                        "\xE3\x80\x82\xE3\x82\xAB\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A",
                                        NULL}; /* 日本語の | 文章です。カタカナ */

/* A conversion, cut inside a phrase. */
static const char *const pieces_conv[] = {"\xE6\xB1\xBD\xE8\xBB\x8A\xE3\x81\x8C|"
                                          "\xE3\x81\x8D\xE3\x81\x97\xE3\x82\x83",
                                          "\xE3\x81\x8C\\n\xE5\xB8\xB0\xE7\xA4\xBE"
                                          "\xE3\x81\xA7|\xE3\x81\x8D\xE3\x81\x97"
                                          "\xE3\x82\x83\xE3\x81\xA7",
                                          NULL}; /* 汽車が|きしゃ | が\n帰社で|きしゃで */

static int srv_get(const int *value)
{
    pthread_mutex_lock(&srv_lock);
    int v = *value;
    pthread_mutex_unlock(&srv_lock);
    return v;
}

static void srv_set(int mode, const char *const *pieces, int delay_ms)
{
    pthread_mutex_lock(&srv_lock);
    srv_mode = mode;
    srv_pieces = pieces;
    srv_delay_ms = delay_ms;
    pthread_mutex_unlock(&srv_lock);
}

static bool srv_body_has(const char *text)
{
    pthread_mutex_lock(&srv_lock);
    bool has = strstr(srv_body, text) != NULL;
    pthread_mutex_unlock(&srv_lock);
    return has;
}

static bool srv_stopping(void)
{
    pthread_mutex_lock(&srv_lock);
    bool stop = srv_stop;
    pthread_mutex_unlock(&srv_lock);
    return stop;
}

static void srv_send(int fd, const char *s)
{
    send(fd, s, strlen(s), MSG_NOSIGNAL);
}

static void srv_chunk(int fd, const char *data)
{
    char head[32];
    snprintf(head, sizeof head, "%zx\r\n", strlen(data));
    srv_send(fd, head);
    srv_send(fd, data);
    srv_send(fd, "\r\n");
}

/* Read one request. Returns false when the client has gone. */
static bool srv_read_request(int fd)
{
    static char buf[32768];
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
        if (auth && auth < end && strncmp(buf, "POST /v1/chat/completions HTTP/1.1\r\n", 36) == 0)
            srv_auth_ok++;
        snprintf(srv_body, sizeof srv_body, "%s", end + 4);
        pthread_mutex_unlock(&srv_lock);
        return true;
    }
}

static void srv_respond(int fd)
{
    pthread_mutex_lock(&srv_lock);
    int mode = srv_mode, delay = srv_delay_ms;
    const char *const *pieces = srv_pieces;
    pthread_mutex_unlock(&srv_lock);

    if (mode == SRV_REFUSE) {
        srv_send(fd, "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\n"
                     "Content-Length: 43\r\n\r\n"
                     "{\"error\":{\"message\":\"No auth\",\"code\":401}}\n");
        return;
    }
    srv_send(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                 "Transfer-Encoding: chunked\r\n\r\n");
    srv_chunk(fd, ": OPENROUTER PROCESSING\n\n");
    for (; pieces && *pieces; pieces++) {
        char event[512];
        if (delay) sleep_ms(delay);
        snprintf(event, sizeof event,
                 "data: {\"id\":\"gen-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":"
                 "\"assistant\",\"content\":\"%s\"},\"finish_reason\":null}]}\n\n",
                 *pieces);
        srv_chunk(fd, event);
    }
    srv_chunk(fd, "data: [DONE]\n\n");
    srv_send(fd, "0\r\n\r\n");
}

static void *srv_main(void *arg)
{
    (void)arg;
    while (!srv_stopping()) {
        struct pollfd p = {srv_listen, POLLIN, 0};
        if (poll(&p, 1, 20) <= 0) continue;
        int fd = accept(srv_listen, NULL, NULL);
        if (fd < 0) continue;
        pthread_mutex_lock(&srv_lock);
        srv_connections++;
        pthread_mutex_unlock(&srv_lock);
        while (srv_read_request(fd)) srv_respond(fd);
        close(fd);
    }
    return NULL;
}

/* An unused port on this machine: bind to port 0 and see what was given. */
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

static bool srv_start(void)
{
    srv_listen = listen_local(&srv_port);
    if (srv_listen < 0) return false;
    return pthread_create(&srv_thread, NULL, srv_main, NULL) == 0;
}

static void srv_end(void)
{
    pthread_mutex_lock(&srv_lock);
    srv_stop = true;
    pthread_mutex_unlock(&srv_lock);
    pthread_join(srv_thread, NULL);
    close(srv_listen);
}

static void stub_settings(e200_settings *s, int port)
{
    char url[96];
    e200_settings_defaults(s);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/chat/completions", port);
    e200_settings_set(s, "E200_API_URL", url);
    e200_settings_set(s, "OPENROUTER_API_KEY", FAKE_KEY);
    s->complete_delay_ms = 30;
}

/* ---- Client ------------------------------------------------------------- */

static char got[E200_COMPLETE_TEXT_MAX];
static e200_complete_error got_err;
static int got_status;

/* Poll until the request is no longer in flight, for at most ten seconds. */
static e200_complete_state wait_answer(e200_complete *c)
{
    e200_complete_state state = E200_COMPLETE_BUSY;
    for (int i = 0; i < 10000 && state == E200_COMPLETE_BUSY; i++) {
        state = e200_complete_poll(c, got, sizeof got, NULL, &got_err, &got_status);
        if (state == E200_COMPLETE_BUSY) sleep_ms(1);
    }
    return state;
}

static void test_client(void)
{
    e200_settings s;
    stub_settings(&s, srv_port);

    /* No key, or a URL that is not one: no client. */
    e200_settings bad = s;
    bad.api_key[0] = '\0';
    CHECK(e200_complete_new(&bad) == NULL);
    bad = s;
    strcpy(bad.api_url, "openrouter.ai");
    CHECK(e200_complete_new(&bad) == NULL);
    bad = s;
    strcpy(bad.api_key, "two\r\nlines");
    CHECK(e200_complete_new(&bad) == NULL);

    e200_complete *c = e200_complete_new(&s);
    CHECK(c != NULL);
    if (!c) return;
    CHECK_EQ(e200_complete_poll(c, got, sizeof got, NULL, NULL, NULL), E200_COMPLETE_IDLE);

    srv_set(SRV_OK, pieces_dog, 0);
    CHECK(e200_complete_start(c, "The fox jumps over the", 22));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_DONE);
    CHECK(strcmp(got, " lazy dog sleeps.") == 0);
    CHECK(srv_body_has("\"content\":\"The fox jumps over the\"}]}"));
    CHECK(srv_body_has("\"model\":\"openai/gpt-6-luna\""));
    CHECK_EQ(srv_get(&srv_auth_ok), 1);

    /* The second request travels on the same connection. */
    CHECK(e200_complete_start(c, "Again", 5));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_DONE);
    CHECK(strcmp(got, " lazy dog sleeps.") == 0);
    CHECK_EQ(srv_get(&srv_requests), 2);
    CHECK_EQ(srv_get(&srv_connections), 1);

    /* Only the end of a long text is sent, from a character boundary. */
    {
        static char longtext[E200_COMPLETE_CONTEXT_MAX + 301];
        for (size_t i = 0; i + 3 <= sizeof longtext - 1; i += 3)
            memcpy(longtext + i, "\xE6\x97\xA5", 3);
        memcpy(longtext, "START", 5);
        CHECK(e200_complete_start(c, longtext, sizeof longtext - 2)); /* ends mid-character */
        CHECK_EQ(wait_answer(c), E200_COMPLETE_DONE);
        CHECK(!srv_body_has("START"));
        CHECK(srv_body_has("\"content\":\"\xE6\x97\xA5\xE6\x97\xA5"));
    }

    /* A slow answer shows up piece by piece, and can be cancelled. The
     * connection outlives the cancelled answer. */
    srv_set(SRV_OK, pieces_dog, 80);
    CHECK(e200_complete_start(c, "Slow", 4));
    e200_complete_state state = E200_COMPLETE_BUSY;
    size_t len = 0;
    for (int i = 0; i < 5000 && state == E200_COMPLETE_BUSY && len == 0; i++) {
        sleep_ms(1);
        state = e200_complete_poll(c, got, sizeof got, &len, NULL, NULL);
    }
    CHECK_EQ(state, E200_COMPLETE_BUSY);
    CHECK(strcmp(got, " lazy") == 0);
    e200_complete_cancel(c);
    CHECK_EQ(e200_complete_poll(c, got, sizeof got, &len, NULL, NULL), E200_COMPLETE_IDLE);
    CHECK_EQ(len, 0);
    srv_set(SRV_OK, pieces_ja, 0);
    CHECK(e200_complete_start(c, "Next", 4));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_DONE);
    CHECK(strncmp(got, "\xE6\x97\xA5\xE6\x9C\xAC", 6) == 0);
    CHECK_EQ(srv_get(&srv_connections), 1);

    /* A refusal is reported with its status. */
    srv_set(SRV_REFUSE, NULL, 0);
    CHECK(e200_complete_start(c, "Refused", 7));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_FAILED);
    CHECK_EQ(got_err, E200_COMPLETE_ERR_HTTP);
    CHECK_EQ(got_status, 401);
    srv_set(SRV_OK, pieces_dog, 0);
    CHECK(e200_complete_start(c, "Fine again", 10));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_DONE);
    e200_complete_free(c);

    /* Nothing listening: a connection failure. */
    int port = 0, fd = listen_local(&port);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    stub_settings(&s, port);
    c = e200_complete_new(&s);
    CHECK(c != NULL);
    if (!c) return;
    CHECK(e200_complete_start(c, "Hello", 5));
    CHECK_EQ(wait_answer(c), E200_COMPLETE_FAILED);
    CHECK_EQ(got_err, E200_COMPLETE_ERR_CONNECT);
    e200_complete_free(c);
}

/* ---- Ghost text in the editor ------------------------------------------- */

#define V "tc_vault"

static e200_app app;
static uint64_t now_ms = 1000;
static uint8_t fb_bits[E200_FB_BYTES(640, 200)];

static bool press(e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    return e200_app_handle_key(&app, &ev);
}

/* Text completion on or off, from the menus: Options, Text completion. */
static void toggle_ai(void)
{
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 'p', 0);
    press(E200_KEY_CHAR, 'c', 0);
}

/* The file browser, from the menus: File, Files. */
static void open_files(void)
{
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 'f', 0);
    press(E200_KEY_CHAR, 'f', 0);
}

static void type(const char *text)
{
    for (; *text; text++) press(E200_KEY_CHAR, (uint32_t)(unsigned char)*text, 0);
}

/* Let time pass until the app is neither waiting to ask nor receiving. */
static void settle(void)
{
    for (int i = 0; i < 10000; i++) {
        e200_app_tick(&app, now_ms, true);
        if (!e200_app_wants_tick(&app)) return;
        sleep_ms(1);
        now_ms++;
    }
}

static bool text_is(const char *expect)
{
    static char text[4096];
    size_t n = e200_buf_copy(&app.ed.buf, 0, sizeof text - 1, text);
    text[n] = '\0';
    if (strcmp(text, expect) == 0) return true;
    fprintf(stderr, "  text is \"%s\"\n", text);
    return false;
}

static bool ghost_is(const char *expect)
{
    if (strcmp(app.ghost, expect) == 0 && app.ghost_len == strlen(expect)) return true;
    fprintf(stderr, "  ghost is \"%s\"\n", app.ghost);
    return false;
}

static void test_app(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    CHECK(profile != NULL);
    if (!profile) return;
    remove(V "/Note.md");
    rmdir(V);
    mkdir(V, 0777);

    e200_settings s;
    stub_settings(&s, srv_port);
    e200_complete *c = e200_complete_new(&s);
    CHECK(c != NULL);
    if (!c) return;

    /* Without a client the switch cannot be chosen (the menu stays open
     * until Esc) and nothing is ever asked. */
    CHECK(e200_app_open(&app, profile, V, V "/Note.md"));
    toggle_ai();
    CHECK_EQ(app.mode, E200_APP_MENU);
    CHECK(!app.ai_on);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    type("x");
    CHECK(!e200_app_wants_tick(&app));
    CHECK(!e200_app_tick(&app, now_ms, true));
    press(E200_KEY_BACKSPACE, 0, 0);

    e200_app_set_completion(&app, c, s.complete_delay_ms);
    srv_set(SRV_OK, pieces_dog, 0);
    int requests = srv_get(&srv_requests);

    /* A pause after typing brings a suggestion; the text is untouched. */
    type("The fox jumps over the");
    CHECK(app.ghost_len == 0);
    CHECK(e200_app_wants_tick(&app));
    settle();
    CHECK(ghost_is(" lazy dog sleeps."));
    CHECK(text_is("The fox jumps over the"));
    CHECK(srv_body_has("\"content\":\"The fox jumps over the\"}]}"));
    CHECK_EQ(srv_get(&srv_requests), ++requests);

    /* Drawing shows the ghost without changing the document. */
    {
        e200_fb fb;
        CHECK_EQ(e200_fb_init(&fb, fb_bits, sizeof fb_bits, 640, 200), 0);
        size_t cursor = app.ed.cursor;
        unsigned long edits = app.ed.edits;
        e200_app_render(&app, &fb);
        CHECK(text_is("The fox jumps over the"));
        CHECK_EQ(app.ed.cursor, cursor);
        CHECK_EQ(app.ed.edits, edits);
        CHECK(ghost_is(" lazy dog sleeps."));
    }

    /* Tab takes all of it, as one step that undo takes back. */
    press(E200_KEY_TAB, 0, 0);
    CHECK(text_is("The fox jumps over the lazy dog sleeps."));
    CHECK(app.ghost_len == 0);
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    CHECK(text_is("The fox jumps over the"));
    press(E200_KEY_CHAR, 'y', E200_MOD_CTRL);
    CHECK(text_is("The fox jumps over the lazy dog sleeps."));
    settle(); /* undo and redo ask for nothing */
    CHECK_EQ(srv_get(&srv_requests), requests);

    /* Accepting asks for what comes next. Esc dismisses that, and then
     * nothing is asked until the text changes again. */
    type("!");
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    press(E200_KEY_TAB, 0, 0);
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    CHECK(app.ghost_len == 0); /* the same words again are not offered */
    type("?");
    settle();
    CHECK(ghost_is(" lazy dog sleeps."));
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    press(E200_KEY_ESC, 0, 0);
    CHECK(app.ghost_len == 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    settle();
    CHECK_EQ(srv_get(&srv_requests), requests);
    CHECK(text_is("The fox jumps over the lazy dog sleeps.! lazy dog sleeps.?"));

    /* Word by word, and typing along with the suggestion. */
    press(E200_KEY_ENTER, 0, 0);
    type("A");
    settle();
    CHECK(ghost_is(" lazy dog sleeps."));
    requests++;
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL);
    CHECK(ghost_is(" dog sleeps."));
    type(" d");
    CHECK(ghost_is("og sleeps."));
    CHECK(text_is("The fox jumps over the lazy dog sleeps.! lazy dog sleeps.?\nA lazy d"));
    settle();
    CHECK_EQ(srv_get(&srv_requests), requests); /* the suggestion still stands */
    type("u"); /* not what it says: the suggestion goes, and a new one comes */
    CHECK(app.ghost_len == 0);
    settle();
    CHECK(ghost_is(" lazy dog sleeps."));
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL);
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL);
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL); /* the last word: all of it is taken */
    CHECK(app.ghost_len == 0);
    CHECK(text_is("The fox jumps over the lazy dog sleeps.! lazy dog sleeps.?\n"
                  "A lazy du lazy dog sleeps."));
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);

    /* Moving the cursor withdraws the suggestion and asks for nothing. */
    type("!");
    settle();
    requests++;
    CHECK(app.ghost_len > 0);
    press(E200_KEY_LEFT, 0, 0);
    CHECK(app.ghost_len == 0);
    settle();
    CHECK_EQ(srv_get(&srv_requests), requests);

    /* Nothing is asked in the middle of a line, or with completion off. */
    type("x");
    settle();
    CHECK(app.ghost_len == 0);
    CHECK_EQ(srv_get(&srv_requests), requests);
    press(E200_KEY_END, 0, 0);
    toggle_ai();
    CHECK(strcmp(app.msg, "AI off") == 0);
    type("y");
    settle();
    CHECK_EQ(srv_get(&srv_requests), requests);
    toggle_ai();
    CHECK(strcmp(app.msg, "AI on") == 0);

    /* After a blank, the suggestion's own leading space is dropped. */
    type(" ");
    settle();
    CHECK(ghost_is("lazy dog sleeps."));
    CHECK_EQ(srv_get(&srv_requests), ++requests);

    /* A suggestion that is still arriving can be taken as it comes; the
     * rest keeps coming. A key that is not part of it cancels the request. */
    srv_set(SRV_OK, pieces_tea, 60);
    press(E200_KEY_ENTER, 0, 0);
    type("B");
    for (int i = 0; i < 5000 && app.ghost_len == 0; i++) {
        e200_app_tick(&app, now_ms++, true);
        sleep_ms(1);
    }
    CHECK(ghost_is(" warm"));
    CHECK(app.ai_busy);
    press(E200_KEY_TAB, 0, 0);
    CHECK(app.ghost_len == 0 && app.ai_busy);
    settle();
    CHECK(ghost_is(" tea helps."));
    requests++;
    press(E200_KEY_ENTER, 0, 0);
    type("C");
    for (int i = 0; i < 5000 && app.ghost_len == 0; i++) {
        e200_app_tick(&app, now_ms++, true);
        sleep_ms(1);
    }
    CHECK(strncmp(app.ghost, " warm", 5) == 0 && app.ai_busy);
    requests++;
    press(E200_KEY_UP, 0, 0);
    CHECK(app.ghost_len == 0 && !app.ai_busy && !e200_app_wants_tick(&app) == false);
    settle();
    CHECK(app.ghost_len == 0);
    CHECK_EQ(srv_get(&srv_requests), requests);
    press(E200_KEY_END, 0, E200_MOD_CTRL);

    /* The model repeats the last word of the note. Nothing shows until the
     * answer goes past the repeat, and then only what is new. */
    srv_set(SRV_OK, pieces_echo, 40);
    press(E200_KEY_ENTER, 0, 0);
    type("Catch the");
    settle();
    requests++;
    CHECK(ghost_is(" quick fox."));
    press(E200_KEY_TAB, 0, 0);
    srv_set(SRV_OK, pieces_dog, 0);
    settle();
    requests++;
    press(E200_KEY_ESC, 0, 0);

    /* Japanese has no spaces: a word is cut where the script changes. */
    srv_set(SRV_OK, pieces_ja, 0);
    press(E200_KEY_ENTER, 0, 0);
    press(E200_KEY_CHAR, 0x3042, 0); /* あ */
    settle();
    requests++;
    CHECK(ghost_is("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\xE7\xAB\xA0"
                   "\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82\xE3\x82\xAB\xE3\x82\xBF\xE3\x82\xAB"
                   "\xE3\x83\x8A"));
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL); /* 日本語の */
    CHECK(ghost_is("\xE6\x96\x87\xE7\xAB\xA0\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82\xE3\x82\xAB"
                   "\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A"));
    press(E200_KEY_RIGHT, 0, E200_MOD_CTRL); /* 文章です。 */
    CHECK(ghost_is("\xE3\x82\xAB\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A"));
    press(E200_KEY_CHAR, 0x30AB, 0); /* typing カ keeps the rest */
    CHECK(ghost_is("\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A"));
    press(E200_KEY_ESC, 0, 0);

    /* A refusal is shown once, and then the server is left alone for a
     * while. */
    srv_set(SRV_REFUSE, NULL, 0);
    type("z");
    settle();
    requests++;
    CHECK(strcmp(app.msg, "AI key refused") == 0);
    CHECK(app.ghost_len == 0);
    type("z");
    CHECK(app.msg[0] == '\0');
    settle();
    CHECK_EQ(srv_get(&srv_requests), requests);
    srv_set(SRV_OK, pieces_dog, 0);
    now_ms += 31000;
    type("z");
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    CHECK(app.ghost_len > 0);

    /* Offline, nothing is asked. */
    press(E200_KEY_ESC, 0, 0);
    type("q");
    for (int i = 0; i < 100; i++) e200_app_tick(&app, now_ms++, false);
    CHECK(!e200_app_wants_tick(&app));
    CHECK_EQ(srv_get(&srv_requests), requests);

    /* Leaving the editor screen withdraws the suggestion. */
    type("w");
    settle();
    CHECK(app.ghost_len > 0);
    open_files();
    CHECK_EQ(app.mode, E200_APP_BROWSER);
    CHECK(app.ghost_len == 0);
    press(E200_KEY_ESC, 0, 0);

    /* Every request carried the key and went to the right path. */
    CHECK_EQ(srv_get(&srv_auth_ok), srv_get(&srv_requests));

    /* The start of each note linked before the cursor goes with the
     * request, in the system prompt; a web link or a missing note adds
     * nothing. */
    {
        FILE *f = fopen(V "/Rex.md", "wb");
        if (f) {
            fputs("Rex is the dog.\n", f);
            fclose(f);
        }
        f = fopen(V "/Park.md", "wb");
        if (f) {
            fputs("The park is by the river.\n", f);
            fclose(f);
        }
    }
    requests = srv_get(&srv_requests);
    press(E200_KEY_END, 0, E200_MOD_CTRL);
    press(E200_KEY_ENTER, 0, 0);
    type("[[Rex]] at [the park](Park.md) [w](https://x.org) [[Gone]] and");
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    CHECK(srv_body_has("They are background only"));
    CHECK(srv_body_has("### Park.md\\nThe park is by the river.\\n\\n### Rex.md\\nRex is the dog."));
    CHECK(!srv_body_has("### Gone"));
    /* E200_COMPLETE_LINKS=off leaves them out. (The stub server serves
     * one connection at a time, so the client's own copy of the settings
     * is changed rather than a second client made.) */
    ((e200_settings *)e200_complete_settings(c))->complete_links = false;
    press(E200_KEY_ESC, 0, 0);
    type(" so");
    settle();
    CHECK_EQ(srv_get(&srv_requests), ++requests);
    CHECK(!srv_body_has("background only"));
    CHECK(srv_body_has("and so\"}]}"));

    e200_app_close(&app);
    e200_complete_free(c);
    remove(V "/Note.md");
    remove(V "/Rex.md");
    remove(V "/Park.md");
    rmdir(V);
}

/* Japanese conversion by the model: asked for when a conversion starts,
 * offered on the candidates' row, taken with Tab. */
static void test_app_convert(void)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *k = e200_kkc_new(d);
    CHECK(profile != NULL && d != NULL && k != NULL);
    if (!profile || !d || !k) return;
    remove(V "/Note.md");
    rmdir(V);
    mkdir(V, 0777);
    e200_settings s;
    stub_settings(&s, srv_port);
    e200_complete *c = e200_complete_new(&s);
    CHECK(c != NULL);
    if (!c) return;
    CHECK(e200_app_open(&app, profile, V, V "/Note.md"));
    e200_app_set_completion(&app, c, s.complete_delay_ms);
    e200_app_set_japanese(&app, k);
    e200_fb fb;
    e200_fb_init(&fb, fb_bits, sizeof fb_bits, 640, 200);

    type("Note: ");
    press(E200_KEY_KANA, 0, 0);
    srv_set(SRV_OK, pieces_conv, 0);
    type("kishagakishade");
    settle(); /* no request while composing */
    int before = srv_get(&srv_requests);
    CHECK(app.ghost_len == 0);
    press(E200_KEY_CHAR, ' ', 0);
    CHECK(e200_app_wants_tick(&app));
    settle();
    CHECK_EQ(srv_get(&srv_requests), before + 1);
    CHECK(srv_body_has("Context: Note: \\nReading: \xE3\x81\x8D\xE3\x81\x97\xE3\x82\x83"
                       "\xE3\x81\x8C\xE3\x81\x8D\xE3\x81\x97\xE3\x82\x83\xE3\x81\xA7\"")); /* きしゃがきしゃで */
    const char *offer = e200_ime_offer_text(&app.ime);
    CHECK(offer != NULL && strcmp(offer, "\xE6\xB1\xBD\xE8\xBB\x8A\xE3\x81\x8C\xE5\xB8\xB0"
                                         "\xE7\xA4\xBE\xE3\x81\xA7") == 0); /* 汽車が帰社で */
    e200_app_render(&app, &fb);
    /* Stepping candidates asks nothing more; Tab takes the offer, Enter
     * puts it in the note. */
    press(E200_KEY_DOWN, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_CHAR, ' ', 0);
    settle();
    CHECK_EQ(srv_get(&srv_requests), before + 1);
    press(E200_KEY_TAB, 0, 0);
    CHECK(e200_ime_offer_text(&app.ime) == NULL);
    srv_set(SRV_OK, pieces_dog, 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(text_is("Note: \xE6\xB1\xBD\xE8\xBB\x8A\xE3\x81\x8C\xE5\xB8\xB0\xE7\xA4\xBE"
                  "\xE3\x81\xA7"));
    settle(); /* the usual suggestion follows */
    CHECK(ghost_is(" lazy dog sleeps."));

    /* A request whose kana changes is dropped. */
    srv_set(SRV_OK, pieces_conv, 300);
    type("kishagakishade ");
    e200_app_tick(&app, now_ms, true);
    CHECK(app.conv_busy);
    press(E200_KEY_ESC, 0, 0);
    type("a");
    e200_app_tick(&app, now_ms, true);
    CHECK(!app.conv_busy);
    press(E200_KEY_ESC, 0, 0);
    CHECK(!e200_ime_active(&app.ime));
    settle();

    /* Nothing is asked with AI switched off, or offline. */
    srv_set(SRV_OK, pieces_conv, 0);
    before = srv_get(&srv_requests);
    toggle_ai();
    CHECK(!app.ai_on);
    type("kishagakishade ");
    settle();
    CHECK(!e200_app_wants_tick(&app));
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    toggle_ai();
    type("kishagakishade ");
    e200_app_tick(&app, now_ms, false);
    CHECK(!app.conv_busy);
    CHECK_EQ(srv_get(&srv_requests), before);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);

    /* A refusal is reported, and the offline conversion carries on. */
    srv_set(SRV_REFUSE, NULL, 0);
    type("kishagakishade ");
    settle();
    CHECK(strcmp(app.msg, "AI key refused") == 0);
    CHECK(e200_ime_offer_text(&app.ime) == NULL);
    CHECK_EQ(app.ime.state, E200_IME_CONVERTING);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    srv_set(SRV_OK, pieces_dog, 0);

    e200_app_close(&app);
    e200_complete_free(c);
    e200_kkc_free(k);
    e200_dict_close(d);
    remove(V "/Note.md");
    rmdir(V);
}

int main(void)
{
    test_settings();
    test_url();
    test_request();
    test_conv_request();
    test_stream();
    test_clean();
    if (!srv_start()) {
        fprintf(stderr, "FAIL cannot start the stub server\n");
        return 1;
    }
    test_client();
    test_app();
    test_app_convert();
    srv_end();
    return check_report("test_complete");
}
