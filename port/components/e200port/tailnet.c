/* The tailnet through MicroLink (CONFIG_ESP200_TAILNET; steps 13i and 12).
 *
 * With E200_TAILNET=on in the settings, a task waits for Wi-Fi (hal_net.c),
 * then starts MicroLink, which joins the tailnet as E200_TAILNET_NAME: with
 * E200_TAILNET_AUTH_KEY the first time, or by an interactive login whose URL
 * it logs when there is no key. MicroLink keeps the node's keys and the peers
 * it has seen in NVS, so later starts need neither.
 *
 * The tunnel is an lwIP netif for 100.64.0.0/10 with no default route, so
 * ordinary sockets reach tailnet addresses through it and everything else
 * (completion) goes out as before. A socket's first packet to a peer with no
 * WireGuard session makes MicroLink start one, through the DERP relay and
 * any direct path (third_party/microlink/README.md), so a connect to an idle
 * peer works without the peer sending first; TCP's retransmission carries it.
 *
 * To check that, and the path, with E200_TAILNET_TEST=host:port the task
 * fetches that service over HTTP every E200_TAILNET_TEST_EVERY seconds (10 by
 * default) with a plain lwIP socket, and logs one line per fetch:
 *
 *   tailnet: probe 12 ok, direct, connect 41 ms, first byte 63 ms, all 64 ms,
 *            1234 B; internal free 97000 min 90000 largest 65536
 *
 * State changes are logged with the time since Wi-Fi came up. When Wi-Fi
 * comes back after a drop (a lost link, or short idle's Wi-Fi off), the
 * session is moved onto the new link with microlink_rebind. */
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "microlink.h"

#include "e200/hal.h"
#include "e200/safefile.h"
#include "e200/settings.h"
#include "port.h"

static const char *TAG = "tailnet";

#define CONNECT_MS     15000
#define READ_MS        15000

static microlink_t *ml;
static int64_t up_us;            /* when Wi-Fi last came up */
static char test_host[E200_SETTING_MAX];
static uint16_t test_port;
static uint32_t test_ip;         /* the test peer, once known */
static int64_t probe_ms;         /* E200_TAILNET_TEST_EVERY */
static _Atomic int shown = E200_TAILNET_NONE; /* port_tailnet_state */

e200_tailnet_state port_tailnet_state(void)
{
    return (e200_tailnet_state)atomic_load(&shown);
}

/* What the status row shows for MicroLink's state, with Wi-Fi up. */
static e200_tailnet_state shown_for(microlink_state_t st)
{
    switch (st) {
    case ML_STATE_CONNECTED: return E200_TAILNET_UP;
    case ML_STATE_ERROR:
    case ML_STATE_AUTH_FAILED:
    case ML_STATE_NEEDS_LOGIN: return E200_TAILNET_FAILED;
    default: return E200_TAILNET_JOINING;
    }
}

static const char *state_name(microlink_state_t s)
{
    static const char *const names[] = {"idle",      "wifi wait",    "connecting",
                                        "registering", "connected", "reconnecting",
                                        "error",     "auth failed",  "needs login"};
    return (unsigned)s < sizeof names / sizeof names[0] ? names[s] : "?";
}

static long long ms_since_up(void)
{
    return (long long)((esp_timer_get_time() - up_us) / 1000);
}

static void report(const char *what)
{
    ESP_LOGI(TAG, "%s; internal free %u min %u largest %u; psram free %u", what,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

/* The stack margins of MicroLink's tasks, found by name. */
static void report_stacks(void)
{
    static const char *const names[] = {"ml_net_io", "ml_derp_tx", "ml_coord", "ml_wg_mgr"};
    char line[160];
    int len = snprintf(line, sizeof line, "stack margins:");
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        TaskHandle_t t = xTaskGetHandle(names[i]);
        len += snprintf(line + len, sizeof line - (size_t)len, " %s %d", names[i] + 3,
                        t ? (int)uxTaskGetStackHighWaterMark(t) : -1);
    }
    ESP_LOGI(TAG, "%s", line);
}

static void on_state(microlink_t *m, microlink_state_t s, void *ctx)
{
    (void)ctx;
    if (s == ML_STATE_CONNECTED) {
        char ip[16];
        microlink_ip_to_str(microlink_get_vpn_ip(m), ip);
        ESP_LOGI(TAG, "connected %lld ms after Wi-Fi as %s, %d peers", ms_since_up(), ip,
                 microlink_get_peer_count(m));
    } else if (s == ML_STATE_NEEDS_LOGIN) {
        /* Opening it adds this device to the tailnet: it goes only to the
         * console, as MicroLink's own example does. */
        char url[MICROLINK_AUTH_URL_MAX];
        if (microlink_get_auth_url(m, url, sizeof url) == ESP_OK)
            ESP_LOGW(TAG, "to add this device to the tailnet, open %s", url);
    }
}

static void on_peer(microlink_t *m, const microlink_peer_info_t *p, void *ctx)
{
    (void)m;
    (void)ctx;
    if (test_ip && p->vpn_ip == test_ip)
        ESP_LOGI(TAG, "test peer %s, %s, %lld ms after Wi-Fi", p->online ? "online" : "offline",
                 p->direct_path ? "direct" : "relayed", ms_since_up());
}

/* Whether the test peer has a direct path: 1 direct, 0 relayed (DERP), -1
 * not in the peer list. */
static int test_path(void)
{
    int n = microlink_get_peer_count(ml);
    for (int i = 0; i < n; i++) {
        microlink_peer_info_t p;
        if (microlink_get_peer_info(ml, i, &p) == ESP_OK && p.vpn_ip == test_ip)
            return p.direct_path ? 1 : 0;
    }
    return -1;
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* One HTTP GET of the test service over a plain socket. */
static void probe(int n)
{
    if (!test_ip) {
        test_ip = microlink_parse_ip(test_host);
        if (!test_ip) test_ip = microlink_resolve(ml, test_host);
        if (!test_ip) {
            ESP_LOGW(TAG, "probe %d: the test host is not in the peer list", n);
            return;
        }
    }
    const int path = test_path();
    const char *path_name = path > 0 ? "direct" : path == 0 ? "relayed" : "no peer";
    const int64_t t0 = now_ms();
    int64_t t_connect = -1, t_first = -1;
    size_t bytes = 0;
    const char *fail = NULL;

    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        ESP_LOGW(TAG, "probe %d: socket: errno %d", n, errno);
        return;
    }
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(test_port)};
    to.sin_addr.s_addr = htonl(test_ip);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    if (connect(fd, (struct sockaddr *)&to, sizeof to) < 0 && errno != EINPROGRESS) {
        fail = "connect";
    } else {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        struct timeval tv = {.tv_sec = CONNECT_MS / 1000};
        int err = 0;
        socklen_t len = sizeof err;
        if (select(fd + 1, NULL, &w, NULL, &tv) != 1)
            fail = "connect timeout";
        else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err)
            fail = "connect refused";
        else
            t_connect = now_ms();
    }
    if (!fail) {
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) & ~O_NONBLOCK);
        struct timeval tv = {.tv_sec = READ_MS / 1000};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char req[E200_SETTING_MAX + 64];
        int len = snprintf(req, sizeof req, "GET / HTTP/1.0\r\nHost: %s\r\n\r\n", test_host);
        if (send(fd, req, (size_t)len, 0) != len) fail = "send";
    }
    while (!fail) {
        char buf[512];
        ssize_t got = recv(fd, buf, sizeof buf, 0);
        if (got == 0) break;
        if (got < 0) {
            fail = errno == EAGAIN || errno == EWOULDBLOCK ? "read timeout" : "read";
            break;
        }
        if (t_first < 0) t_first = now_ms();
        bytes += (size_t)got;
    }
    close(fd);
    const int64_t t_end = now_ms();

    char line[200];
    if (fail)
        snprintf(line, sizeof line, "probe %d failed (%s) after %lld ms, %s", n, fail,
                 (long long)(t_end - t0), path_name);
    else
        snprintf(line, sizeof line,
                 "probe %d ok, %s, connect %lld ms, first byte %lld ms, all %lld ms, %u B", n,
                 path_name, (long long)(t_connect - t0),
                 (long long)(t_first < 0 ? -1 : t_first - t0), (long long)(t_end - t0),
                 (unsigned)bytes);
    report(line);
}

/* microlink_init and microlink_start, on a task of their own with its stack
 * in internal RAM: init writes the node's keys to NVS the first time, and a
 * task whose stack is in PSRAM must not write to flash (the cache is off
 * meanwhile). The task ends once MicroLink runs, giving the stack back. */
static TaskHandle_t start_waiter;
static e200_settings *start_settings;

static void start_task(void *arg)
{
    (void)arg;
    microlink_config_t cfg = {
        .auth_key = start_settings->tailnet_auth_key,
        .device_name = start_settings->tailnet_name,
    };
    microlink_t *m = microlink_init(&cfg);
    if (m) {
        if (start_settings->tailnet_test_relay) microlink_set_relay_only(m, true);
        microlink_set_state_callback(m, on_state, NULL);
        microlink_set_peer_callback(m, on_peer, NULL);
        if (microlink_start(m) != ESP_OK) m = NULL;
    }
    ESP_LOGI(TAG, "start task stack margin %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    ml = m;
    xTaskNotifyGive(start_waiter);
    vTaskDelete(NULL);
}

static void tailnet_task(void *arg)
{
    e200_settings *s = arg;
    bool was_up = false;
    microlink_state_t last = ML_STATE_IDLE;
    int64_t next_probe = 0;
    int n = 0;
    for (;;) {
        const bool up = e200_hal_net_state() == E200_NET_UP;
        if (up && !was_up) {
            up_us = esp_timer_get_time();
            if (!ml) {
                report("starting");
                /* MicroLink keeps the config's pointers, so `s` stays. */
                start_settings = s;
                start_waiter = xTaskGetCurrentTaskHandle();
                if (xTaskCreate(start_task, "tailnet start", 6144, NULL, 3, NULL) != pdPASS) {
                    ESP_LOGE(TAG, "no memory for the start task");
                    atomic_store(&shown, E200_TAILNET_FAILED);
                    break;
                }
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                if (!ml) {
                    ESP_LOGE(TAG, "MicroLink did not start");
                    atomic_store(&shown, E200_TAILNET_FAILED);
                    break;
                }
                report("started");
            } else {
                esp_err_t err = microlink_rebind(ml);
                ESP_LOGI(TAG, "Wi-Fi back; rebind: %s", esp_err_to_name(err));
            }
        } else if (!up && was_up) {
            ESP_LOGI(TAG, "Wi-Fi down");
        }
        was_up = up;

        if (!up) atomic_store(&shown, E200_TAILNET_JOINING);
        if (ml) {
            microlink_state_t st = microlink_get_state(ml);
            if (up) atomic_store(&shown, shown_for(st));
            if (st != last) {
                ESP_LOGI(TAG, "state %s, %lld ms after Wi-Fi", state_name(st), ms_since_up());
                last = st;
            }
            if (test_port && st == ML_STATE_CONNECTED && up && now_ms() >= next_probe) {
                probe(++n);
                next_probe = now_ms() + probe_ms;
                if (n % 6 == 1) report_stacks();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    memset(s, 0, sizeof *s);
    free(s);
    vTaskDeleteWithCaps(NULL);
}

esp_err_t port_tailnet_start(void)
{
    e200_settings *s = heap_caps_malloc(sizeof *s, MALLOC_CAP_SPIRAM);
    if (!s) return ESP_ERR_NO_MEM;
    e200_settings_read(s, e200_hal_settings_file());
    if (!s->tailnet) {
        free(s);
        return ESP_ERR_NOT_FOUND;
    }
    if (s->tailnet_test[0]) {
        char *colon = strrchr(s->tailnet_test, ':');
        *colon = '\0';
        strcpy(test_host, s->tailnet_test);
        test_port = (uint16_t)atoi(colon + 1);
        probe_ms = (int64_t)s->tailnet_test_every * 1000;
    }
    ESP_LOGI(TAG, "joining as %s once Wi-Fi is up%s%s%s", s->tailnet_name,
             s->tailnet_auth_key[0] ? " (auth key given)" : " (interactive login)",
             test_port ? "; a test service is set" : "",
             s->tailnet_test_relay ? "; DERP only (test)" : "");
    /* Its stack in PSRAM, as the BLE keyboard's: internal RAM is the scarce
     * kind, and MicroLink's own tasks already take 42 KB of it. */
    atomic_store(&shown, E200_TAILNET_JOINING);
    if (xTaskCreateWithCaps(tailnet_task, "tailnet", 6144, s, 3, NULL, MALLOC_CAP_SPIRAM) !=
        pdPASS) {
        atomic_store(&shown, E200_TAILNET_FAILED);
        free(s);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
