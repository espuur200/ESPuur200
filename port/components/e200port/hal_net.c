/* Network: the Wi-Fi station, joined to a network named in the settings
 * (E200_WIFI_SSID and E200_WIFI_PASSWORD, then _2 to _4 in order of
 * preference), and the link state the core asks for. The core makes its
 * own TCP connections through lwIP's sockets and gets TLS from hal_tls.c.
 *
 * With one network the driver joins it, scanning every channel for the
 * strongest access point. With more, each join starts with a scan of its
 * own: the first network in the settings' order that is in range is
 * joined, on the access point heard best, and if that fails the next one
 * found in the same scan is tried at once. A network joined stays joined
 * while a preferred one comes into range; the next join, after a lost link
 * or Wi-Fi off in short idle, picks again. SSIDs are not logged, only the
 * network's number.
 *
 * The station keeps trying: after a lost link, or a join that failed on
 * every network found, it tries again after 1 s, doubling up to 30 s. The
 * credentials are given to the Wi-Fi driver with RAM storage, so they are
 * not copied into NVS. With one network the port keeps no copy of its
 * own; with more it keeps them in RAM, to give the driver the one to join.
 *
 * Short idle drops Wi-Fi after a while (power.c): the driver is stopped,
 * nothing retries until it is started again, and the join then starts
 * afresh.
 *
 * For the status row (e200_hal_net_status): a join that has failed, or a
 * link that dropped, counts as lost until the link is up again; Wi-Fi off
 * in short idle counts as off, and the join after it as joining. The
 * signal is read from the driver at most every RSSI_MS. */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "e200/safefile.h"
#include "e200/settings.h"
#include "port.h"

static const char *TAG = "net";

#define RETRY_FIRST_MS 1000
#define RETRY_MAX_MS   30000
#define RSSI_MS        5000

static _Atomic int state = E200_NET_DOWN;
static esp_timer_handle_t retry_timer;
static int retry_ms = RETRY_FIRST_MS;
static int64_t join_started_us;
static bool started;            /* port_net_start got Wi-Fi going */
static _Atomic bool paused;     /* port_net_pause: stopped on purpose */
static _Atomic bool failed;     /* a join failed or the link dropped, since it was last up */
static bool configured;         /* the settings name a network */

/* With more than one network: the settings' networks in order, and what
 * the last scan found of them, in the same order. */
static struct {
    char ssid[33];
    char password[65];
} nets[E200_WIFI_MAX];
static int net_count;
static struct {
    int net;
    uint8_t bssid[6];
    uint8_t channel;
} found[E200_WIFI_MAX];
static int found_count, found_next;
static int joining = -1; /* the network being joined or joined */

static void schedule_retry(void)
{
    esp_timer_stop(retry_timer);
    esp_timer_start_once(retry_timer, (uint64_t)retry_ms * 1000u);
    retry_ms = retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : retry_ms * 2;
}

static atomic_bool own_disconnect; /* the next disconnect event is the one join() asked for */

/* Join the next network the scan found. */
static void join_found(void)
{
    const int i = found[found_next].net;
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, nets[i].ssid, strlen(nets[i].ssid));
    memcpy(cfg.sta.password, nets[i].password, strlen(nets[i].password));
    cfg.sta.threshold.authmode = nets[i].password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.bssid_set = true;
    memcpy(cfg.sta.bssid, found[found_next].bssid, sizeof cfg.sta.bssid);
    cfg.sta.channel = found[found_next].channel;
    found_next++;
    joining = i;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof cfg);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
    else ESP_LOGI(TAG, "joining network %d of %d", i + 1, net_count);
}

static void join(void)
{
    atomic_store(&state, E200_NET_CONNECTING);
    join_started_us = esp_timer_get_time();
    esp_err_t err;
    if (net_count > 1) {
        /* The Tab5's ESP32-C6 joins the network it kept from last time by
         * itself, which makes the scan fail (ESP_ERR_WIFI_STATE) and then,
         * after the retry, drops that link: stop it first. Its disconnect
         * event is ours, not a failure. */
        if (esp_wifi_disconnect() == ESP_OK) atomic_store(&own_disconnect, true);
        const wifi_scan_config_t scan = {.show_hidden = false};
        err = esp_wifi_scan_start(&scan, false); /* WIFI_EVENT_SCAN_DONE goes on */
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "scan: %s", esp_err_to_name(err));
            atomic_store(&state, E200_NET_DOWN);
            atomic_store(&failed, true);
            schedule_retry();
        }
        return;
    }
    err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
}

/* The scan is over: note the networks in range, best first, and join the
 * first. */
static void scan_done(void)
{
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n > 32) n = 32;
    wifi_ap_record_t *ap = n ? calloc(n, sizeof *ap) : NULL;
    if (ap && esp_wifi_scan_get_ap_records(&n, ap) != ESP_OK) n = 0;
    if (!ap) {
        n = 0;
        esp_wifi_clear_ap_list();
    }
    found_count = found_next = 0;
    for (int i = 0; i < net_count; i++) {
        int best = -1;
        for (int j = 0; j < n; j++)
            if (strcmp((const char *)ap[j].ssid, nets[i].ssid) == 0 &&
                (best < 0 || ap[j].rssi > ap[best].rssi))
                best = j;
        if (best < 0) continue;
        found[found_count].net = i;
        memcpy(found[found_count].bssid, ap[best].bssid, sizeof found[0].bssid);
        found[found_count].channel = ap[best].primary;
        found_count++;
    }
    free(ap);
    ESP_LOGI(TAG, "scan in %lld ms: %d of %d networks in range",
             (long long)((esp_timer_get_time() - join_started_us) / 1000), found_count, net_count);
    if (atomic_load(&paused)) return;
    if (found_count == 0) {
        atomic_store(&state, E200_NET_DOWN);
        atomic_store(&failed, true);
        ESP_LOGW(TAG, "trying again in %d ms", retry_ms);
        schedule_retry();
        return;
    }
    join_found();
}

static void retry_cb(void *arg)
{
    (void)arg;
    if (!atomic_load(&paused)) join();
}

/* SNTP has set the system clock (in lwIP's task): keep it in the RTC. */
static void on_time_sync(struct timeval *tv)
{
    port_clock_synced((int64_t)tv->tv_sec);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        join();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (net_count > 1) scan_done();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        if (atomic_exchange(&own_disconnect, false)) return;
        bool was_up = atomic_load(&state) == E200_NET_UP;
        atomic_store(&state, E200_NET_DOWN);
        if (atomic_load(&paused)) return; /* stopped by port_net_pause */
        if (was_up) retry_ms = RETRY_FIRST_MS;
        if (!was_up && net_count > 1 && found_next < found_count) {
            ESP_LOGW(TAG, "could not join network %d (reason %d); trying the next",
                     joining + 1, d ? (int)d->reason : -1);
            atomic_store(&state, E200_NET_CONNECTING);
            join_found();
            return;
        }
        atomic_store(&failed, true);
        ESP_LOGW(TAG, "%s (reason %d); trying again in %d ms",
                 was_up ? "link lost" : "could not join", d ? (int)d->reason : -1, retry_ms);
        schedule_retry();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "associated in %lld ms; waiting for DHCP",
                 (long long)((esp_timer_get_time() - join_started_us) / 1000));
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ip = data;
        wifi_ap_record_t ap = {0};
        esp_wifi_sta_get_ap_info(&ap);
        ESP_LOGI(TAG, "up in %lld ms on network %d of %d: " IPSTR ", channel %d, RSSI %d dBm",
                 (long long)((esp_timer_get_time() - join_started_us) / 1000),
                 net_count > 1 ? joining + 1 : 1, net_count > 1 ? net_count : 1,
                 IP2STR(&ip->ip_info.ip), (int)ap.primary, (int)ap.rssi);
        retry_ms = RETRY_FIRST_MS;
        atomic_store(&failed, false);
        atomic_store(&state, E200_NET_UP);
        /* The clock, for the launcher and for captures: set from the
         * network once it is up, kept by SNTP from then on, and written to
         * the RTC each time SNTP sets it, for the next start without a
         * network. */
        static bool sntp_started;
        if (!sntp_started) {
            esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            cfg.sync_cb = on_time_sync;
            sntp_started = esp_netif_sntp_init(&cfg) == ESP_OK;
        }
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
    net_count = 0;
    for (int i = 0; i < E200_WIFI_MAX; i++) {
        if (!s.wifi[i].ssid[0]) continue;
        memcpy(&nets[net_count], &s.wifi[i], sizeof nets[0]);
        net_count++;
    }
    memset(&s, 0, sizeof s);
    configured = net_count > 0;
    if (net_count == 0) {
        ESP_LOGI(TAG, "no Wi-Fi network in the settings (E200_WIFI_SSID); staying offline");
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

    if (net_count == 1) {
        /* One network: the driver keeps it, and the port's copy goes. */
        wifi_config_t cfg = {0};
        memcpy(cfg.sta.ssid, nets[0].ssid, strlen(nets[0].ssid));
        memcpy(cfg.sta.password, nets[0].password, strlen(nets[0].password));
        cfg.sta.threshold.authmode = nets[0].password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        cfg.sta.pmf_cfg.capable = true;
        cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        memset(nets, 0, sizeof nets);
        if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
        memset(&cfg, 0, sizeof cfg);
    }

    const esp_timer_create_args_t timer = {.callback = retry_cb, .name = "wifi retry"};
    if (err == ESP_OK) err = esp_timer_create(&timer, &retry_timer);
    if (err == ESP_OK)
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err == ESP_OK)
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) {
        atomic_store(&failed, true);
        ESP_LOGE(TAG, "Wi-Fi start-up failed (%s)", esp_err_to_name(err));
        return err;
    }
    if (net_count == 1)
        ESP_LOGI(TAG, "joining the network in the settings");
    else
        ESP_LOGI(TAG, "%d networks in the settings; scanning for them", net_count);
    started = true;
    return ESP_OK;
}

void port_net_pause(bool pause)
{
    if (!started || atomic_load(&paused) == pause) return;
    atomic_store(&paused, pause);
    atomic_store(&failed, false); /* off, then a fresh join */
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

void e200_hal_net_status(e200_net_status *out)
{
    static int rssi;
    static int64_t rssi_us = -1;
    memset(out, 0, sizeof *out);
    const int st = atomic_load(&state);
    if (!configured)
        out->wifi = E200_WIFI_NONE;
    else if (atomic_load(&paused))
        out->wifi = E200_WIFI_OFF;
    else if (st == E200_NET_UP)
        out->wifi = E200_WIFI_UP;
    else if (!started || atomic_load(&failed))
        out->wifi = E200_WIFI_LOST;
    else
        out->wifi = E200_WIFI_CONNECTING;
    if (out->wifi == E200_WIFI_UP) {
        const int64_t now = esp_timer_get_time();
        if (rssi_us < 0 || now - rssi_us >= (int64_t)RSSI_MS * 1000) {
            wifi_ap_record_t ap = {0};
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) rssi = ap.rssi;
            rssi_us = now;
        }
        out->rssi = rssi;
    } else {
        rssi_us = -1; /* read it afresh when the link is next up */
    }
#if CONFIG_ESP200_TAILNET
    out->tailnet = port_tailnet_state();
#endif
}
