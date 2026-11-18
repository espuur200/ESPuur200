/* Network: the Wi-Fi station, joined to the network named in the settings
 * (E200_WIFI_SSID, E200_WIFI_PASSWORD), and the link state the core asks
 * for. The core makes its own TCP connections through lwIP's sockets and
 * gets TLS from hal_tls.c.
 *
 * The station keeps trying: after a lost link or a failed join it tries
 * again after 1 s, doubling up to 30 s. The credentials are given to the
 * Wi-Fi driver with RAM storage, so they are not copied into NVS, and the
 * port keeps no copy of its own.
 *
 * Short idle drops Wi-Fi after a while (power.c): the driver is stopped,
 * nothing retries until it is started again, and the join then starts
 * afresh. */
#include <stdatomic.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "e200/hal.h"
#include "e200/safefile.h"
#include "e200/settings.h"
#include "port.h"

static const char *TAG = "net";

#define RETRY_FIRST_MS 1000
#define RETRY_MAX_MS   30000

static _Atomic int state = E200_NET_DOWN;
static esp_timer_handle_t retry_timer;
static int retry_ms = RETRY_FIRST_MS;
static int64_t join_started_us;
static bool started;            /* port_net_start got Wi-Fi going */
static _Atomic bool paused;     /* port_net_pause: stopped on purpose */

static void join(void)
{
    atomic_store(&state, E200_NET_CONNECTING);
    join_started_us = esp_timer_get_time();
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
}

static void retry_cb(void *arg)
{
    (void)arg;
    if (!atomic_load(&paused)) join();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        join();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        bool was_up = atomic_load(&state) == E200_NET_UP;
        atomic_store(&state, E200_NET_DOWN);
        if (atomic_load(&paused)) return; /* stopped by port_net_pause */
        if (was_up) retry_ms = RETRY_FIRST_MS;
        ESP_LOGW(TAG, "%s (reason %d); trying again in %d ms",
                 was_up ? "link lost" : "could not join", d ? (int)d->reason : -1, retry_ms);
        esp_timer_stop(retry_timer);
        esp_timer_start_once(retry_timer, (uint64_t)retry_ms * 1000u);
        retry_ms = retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : retry_ms * 2;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "associated in %lld ms; waiting for DHCP",
                 (long long)((esp_timer_get_time() - join_started_us) / 1000));
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ip = data;
        wifi_ap_record_t ap = {0};
        esp_wifi_sta_get_ap_info(&ap);
        ESP_LOGI(TAG, "up in %lld ms: " IPSTR ", channel %d, RSSI %d dBm",
                 (long long)((esp_timer_get_time() - join_started_us) / 1000),
                 IP2STR(&ip->ip_info.ip), (int)ap.primary, (int)ap.rssi);
        retry_ms = RETRY_FIRST_MS;
        atomic_store(&state, E200_NET_UP);
    }
}

esp_err_t port_net_start(void)
{
    /* The settings file may have been left mid-replacement by console.c,
     * which writes it; the editor reads it after this. */
    static e200_settings s;
    const char *path = e200_hal_settings_file();
    if (path) e200_safe_recover(path);
    e200_settings_read(&s, path);
    if (!s.wifi_ssid[0]) {
        ESP_LOGI(TAG, "no Wi-Fi network in the settings (E200_WIFI_SSID); staying offline");
        memset(&s, 0, sizeof s);
        return ESP_ERR_NOT_FOUND;
    }

    /* The Wi-Fi driver keeps its calibration data in NVS. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err == ESP_OK) err = esp_netif_init();
    if (err == ESP_OK) {
        err = esp_event_loop_create_default();
        if (err == ESP_ERR_INVALID_STATE) err = ESP_OK; /* already there */
    }
    if (err == ESP_OK && !esp_netif_create_default_wifi_sta()) err = ESP_FAIL;
    /* The driver's info lines name the network and its access point; keep
     * them out of logs that may be pasted somewhere. */
    esp_log_level_set("wifi", ESP_LOG_WARN);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) err = esp_wifi_init(&init);
    if (err == ESP_OK) err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);

    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, s.wifi_ssid, strlen(s.wifi_ssid));
    memcpy(cfg.sta.password, s.wifi_password, strlen(s.wifi_password));
    cfg.sta.threshold.authmode = s.wifi_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    memset(&s, 0, sizeof s);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof cfg);

    const esp_timer_create_args_t timer = {.callback = retry_cb, .name = "wifi retry"};
    if (err == ESP_OK) err = esp_timer_create(&timer, &retry_timer);
    if (err == ESP_OK)
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err == ESP_OK)
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi start-up failed (%s)", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "joining the network in the settings");
    started = true;
    return ESP_OK;
}

void port_net_pause(bool pause)
{
    if (!started || atomic_load(&paused) == pause) return;
    atomic_store(&paused, pause);
    if (pause) {
        esp_timer_stop(retry_timer);
        esp_err_t err = esp_wifi_stop();
        atomic_store(&state, E200_NET_DOWN);
        ESP_LOGI(TAG, "Wi-Fi off (%s)", esp_err_to_name(err));
    } else {
        retry_ms = RETRY_FIRST_MS;
        esp_err_t err = esp_wifi_start(); /* the start event joins */
        ESP_LOGI(TAG, "Wi-Fi on again (%s)", esp_err_to_name(err));
    }
}

e200_net_state e200_hal_net_state(void)
{
    return (e200_net_state)atomic_load(&state);
}
