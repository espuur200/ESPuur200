/* TLS for the core (e200_tls_ops), on ESP-IDF's mbedTLS with its bundle of
 * root certificates. The core connects the socket (non-blocking) and calls
 * these from the completion worker's thread.
 *
 * The server's certificate must chain to a root in the bundle and be for
 * the host asked for. Without CONFIG_MBEDTLS_HAVE_TIME_DATE mbedTLS does
 * not check certificate dates: the clock is not set yet (no SNTP), and a
 * check against 1970 would refuse every certificate.
 *
 * Each handshake is logged with its time, the internal heap and the
 * calling thread's stack margin, and the margin again when the session
 * ends, so that the worker's stack can be sized from measurements. */
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/poll.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "sdkconfig.h"

#include "e200/hal.h"

static const char *TAG = "tls";

typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_net_context net; /* only its fd: the socket is the core's to close */
} session;

/* One configuration for every session, made on first use. */
static mbedtls_ssl_config conf;
static bool conf_ready;
static pthread_mutex_t conf_lock = PTHREAD_MUTEX_INITIALIZER;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static bool setup_conf(void)
{
    pthread_mutex_lock(&conf_lock);
    if (!conf_ready) {
        mbedtls_ssl_config_init(&conf);
        int rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                             MBEDTLS_SSL_TRANSPORT_STREAM,
                                             MBEDTLS_SSL_PRESET_DEFAULT);
        if (rc == 0) {
            mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
            if (esp_crt_bundle_attach(&conf) != ESP_OK) rc = -1;
        }
        if (rc == 0)
            conf_ready = true;
        else {
            ESP_LOGE(TAG, "configuration failed (-0x%04x)", (unsigned)-rc);
            mbedtls_ssl_config_free(&conf);
        }
    }
    bool ok = conf_ready;
    pthread_mutex_unlock(&conf_lock);
    return ok;
}

/* After mbedTLS asked to wait for the socket: wait, at most until the
 * deadline. Returns false if the time is up or `rc` is a real error. */
static bool wait_for(const session *s, int rc, int64_t deadline)
{
    short events;
    if (rc == MBEDTLS_ERR_SSL_WANT_READ)
        events = POLLIN;
    else if (rc == MBEDTLS_ERR_SSL_WANT_WRITE)
        events = POLLOUT;
    else
        return false;
    int64_t left = deadline - now_ms();
    if (left <= 0) return false;
    struct pollfd p = {s->net.fd, events, 0};
    int n;
    do {
        n = poll(&p, 1, (int)left);
    } while (n < 0 && errno == EINTR);
    return n > 0;
}

static void tls_stop(void *session_ptr)
{
    session *s = session_ptr;
    if (!s) return;
    mbedtls_ssl_close_notify(&s->ssl); /* one attempt; the socket is closed next */
    mbedtls_ssl_free(&s->ssl);
    free(s);
    ESP_LOGI(TAG, "closed; stack margin %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

/* A handshake takes about 1.6 s of CPU at 240 MHz; frequency scaling
 * (power.c) would otherwise run it at 80. */
static void hold_full_speed(bool on)
{
#if CONFIG_PM_ENABLE
    static esp_pm_lock_handle_t lock;
    if (!lock && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "tls", &lock) != ESP_OK) return;
    if (on)
        esp_pm_lock_acquire(lock);
    else
        esp_pm_lock_release(lock);
#else
    (void)on;
#endif
}

static void *tls_start(int fd, const char *host, int timeout_ms)
{
    if (!setup_conf()) return NULL;
    session *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    mbedtls_ssl_init(&s->ssl);
    s->net.fd = fd;
    int64_t start = now_ms(), deadline = start + timeout_ms;
    int rc = mbedtls_ssl_setup(&s->ssl, &conf);
    /* The name to send (SNI) and to find in the certificate. */
    if (rc == 0) rc = mbedtls_ssl_set_hostname(&s->ssl, host);
    if (rc == 0) {
        mbedtls_ssl_set_bio(&s->ssl, &s->net, mbedtls_net_send, mbedtls_net_recv, NULL);
        hold_full_speed(true);
        while ((rc = mbedtls_ssl_handshake(&s->ssl)) != 0)
            if (!wait_for(s, rc, deadline)) break;
        hold_full_speed(false);
    }
    if (rc != 0) {
        uint32_t flags = mbedtls_ssl_get_verify_result(&s->ssl);
        ESP_LOGW(TAG, "handshake failed after %lld ms (-0x%04x, verify flags 0x%lx)",
                 (long long)(now_ms() - start), (unsigned)-rc,
                 flags == (uint32_t)-1 ? 0ul : (unsigned long)flags);
        mbedtls_ssl_free(&s->ssl); /* no close_notify: the handshake did not finish */
        free(s);
        return NULL;
    }
    ESP_LOGI(TAG, "handshake %lld ms, %s; internal free %u min %u; stack margin %u",
             (long long)(now_ms() - start), mbedtls_ssl_get_ciphersuite(&s->ssl),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return s;
}

static int tls_read(void *session_ptr, void *buf, size_t cap, int timeout_ms)
{
    session *s = session_ptr;
    int64_t deadline = now_ms() + timeout_ms;
    if (cap > 16384) cap = 16384;
    for (;;) {
        int n = mbedtls_ssl_read(&s->ssl, buf, cap);
        if (n > 0) return n;
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return -1;
        if (n != MBEDTLS_ERR_SSL_WANT_READ && n != MBEDTLS_ERR_SSL_WANT_WRITE) {
            ESP_LOGW(TAG, "read failed (-0x%04x)", (unsigned)-n);
            return -1;
        }
        if (!wait_for(s, n, deadline)) return 0;
    }
}

static bool tls_write(void *session_ptr, const void *buf, size_t n, int timeout_ms)
{
    session *s = session_ptr;
    const unsigned char *p = buf;
    int64_t deadline = now_ms() + timeout_ms;
    while (n > 0) {
        int sent = mbedtls_ssl_write(&s->ssl, p, n);
        if (sent > 0) {
            p += sent;
            n -= (size_t)sent;
        } else if (!wait_for(s, sent, deadline)) {
            if (sent != MBEDTLS_ERR_SSL_WANT_READ && sent != MBEDTLS_ERR_SSL_WANT_WRITE)
                ESP_LOGW(TAG, "write failed (-0x%04x)", (unsigned)-sent);
            return false;
        }
    }
    return true;
}

const e200_tls_ops *e200_hal_tls(void)
{
    static const e200_tls_ops ops = {tls_start, tls_read, tls_write, tls_stop};
    return &ops;
}
