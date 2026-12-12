/* A Bluetooth LE keyboard (step 13h), through ESP-IDF's HID host on NimBLE.
 *
 * A task scans until it sees a keyboard it may take: one it is bonded to,
 * advertising to be connected again, or, while pairing is allowed, any
 * keyboard advertising the HID service in discoverable (pairing) mode.
 * It connects, the HID host finds the reports and pairs if needed (Just
 * Works: the device has no way to show or take a passkey before the
 * keyboard works; the bond goes to NVS), and the keyboard's input reports
 * go to hal_keys.c as they are, to be decoded on the editor's task. When
 * the keyboard goes away the task scans again. The scan is fast after
 * start-up and just after a keyboard goes away, and slow otherwise
 * (start_scan).
 *
 * Pairing with a keyboard not yet bonded is allowed while none is bonded,
 * and for PAIR_WINDOW_MS after start-up, so that a neighbour's keyboard
 * left in pairing mode is not taken at any other time. Setup's Bluetooth
 * row (e200_hal_ble_kbd_*, hal.h) also opens such a window (Pair new),
 * in which the keyboards bonded are passed over, so that the one in use
 * does not come straight back; the first new keyboard opened in it
 * replaces the bonds, and when the window ends with none the bonded ones
 * are taken again. Its Forget clears the bonds and then allows no pairing
 * until Pair new or the next start: a forgotten keyboard still holds its
 * half of the bond, and ZMK's advertising to reconnect looks like its
 * pairing mode.
 *
 * The keyboard's name, which the bonds do not keep, is kept in NVS for
 * Setup to show while the keyboard is away.
 *
 * The keyboard's address is not logged in full; its name is. */
#include <string.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_hidh.h"
#include "esp_private/esp_hidh_private.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "e200/hal.h"
#include "e200/hidkbd.h"
#include "port.h"

/* A board whose controller is not on the chip (the Tab5's is on the
 * ESP32-C6, behind ESP-Hosted) brings it up here, before NimBLE starts. */
__attribute__((weak)) esp_err_t port_ble_controller_up(void)
{
    return ESP_OK;
}

static const char *TAG = "ble-kbd";

#define PAIR_WINDOW_MS   (2 * 60 * 1000)
#define HID_SERVICE_UUID 0x1812
#define APPEARANCE_HID   0x03C0 /* generic HID */
#define APPEARANCE_KBD   0x03C1
#define MAX_BONDS        8
/* The fast scan after a keyboard goes away, as it may come back at once. */
#define FAST_AFTER_LOSS_MS (30 * 1000)

void ble_store_config_init(void);

static SemaphoreHandle_t synced, wake;
static volatile bool connected;
/* A device the HID host opened after its link had gone (hidh_event). */
static esp_hidh_dev_t *volatile stale_dev;
/* What the scan found, for the task to open. */
static ble_addr_t found;
static volatile bool have_found;
static bool warned_report;

/* Started: Setup's row is listed. */
static volatile bool running;
/* The link up now (CONNECT to DISCONNECT), and the bonded identity of the
 * keyboard on it once encrypted: written by NimBLE's host task, read by
 * Setup's calls on the editor's. */
static volatile uint16_t link_handle = BLE_HS_CONN_HANDLE_NONE;
static ble_addr_t link_id;
static volatile bool have_link_id;
/* Setup's Pair new: open until pair_until_ms. After Forget: no pairing. */
static volatile bool pair_new, pair_hold;
static volatile uint32_t pair_until_ms;
/* The keyboard being opened was bonded already (the keyboard task). */
static volatile bool opening_known;
/* Bonds, counted on NimBLE's tasks for Setup to read (refresh_bonds). */
static volatile int bonds;
/* The keyboard opened (its reports read), its name, and the name kept in
 * NVS for the one bonded last; under names_lock. */
static portMUX_TYPE names_lock = portMUX_INITIALIZER_UNLOCKED;
static bool open_now;
static char open_name[40], kept_name[40];

#define NVS_SPACE "e200kbd"
#define NVS_NAME  "name"

static void refresh_bonds(void);

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    refresh_bonds();
    xSemaphoreGive(synced);
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset (%d)", reason);
}

static bool bonded(const ble_addr_t *addr)
{
    ble_addr_t peers[MAX_BONDS];
    int n = 0;
    if (ble_store_util_bonded_peers(peers, &n, MAX_BONDS) != 0) return false;
    for (int i = 0; i < n; i++)
        if (ble_addr_cmp(&peers[i], addr) == 0) return true;
    return false;
}

static int bond_count(void)
{
    ble_addr_t peers[MAX_BONDS];
    int n = 0;
    return ble_store_util_bonded_peers(peers, &n, MAX_BONDS) == 0 ? n : 0;
}

/* Count the bonds again, where they may have changed, for Setup. */
static void refresh_bonds(void)
{
    bonds = bond_count();
}

/* Setup's pairing window is open; when it has run out, it is closed. */
static bool pair_new_open(void)
{
    if (!pair_new) return false;
    if ((int32_t)(pair_until_ms - (uint32_t)e200_hal_millis()) > 0) return true;
    pair_new = false;
    ESP_LOGI(TAG, "no new keyboard paired; taking the bonded ones again");
    return false;
}

static bool pairing_allowed(void)
{
    if (pair_new_open()) return true;
    if (pair_hold) return false;
    return e200_hal_millis() < PAIR_WINDOW_MS || bond_count() == 0;
}

/* An advertisement from a keyboard to take: a bonded one (it advertises to
 * be connected again, often directed to this device), or a HID device in
 * pairing mode while pairing is allowed. */
static bool wanted(const struct ble_gap_disc_desc *d)
{
    if (d->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
        d->event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND)
        return false;
    if (bonded(&d->addr)) return !pair_new_open(); /* Pair new: a new one only */
    if (d->event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) return false;

    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0) return false;
    bool hid = f.appearance_is_present &&
               (f.appearance == APPEARANCE_KBD || f.appearance == APPEARANCE_HID);
    for (int i = 0; i < f.num_uuids16; i++)
        if (ble_uuid_u16(&f.uuids16[i].u) == HID_SERVICE_UUID) hid = true;
    if (!hid || !(f.flags & (BLE_HS_ADV_F_DISC_LTD | BLE_HS_ADV_F_DISC_GEN))) return false;
    if (!pairing_allowed()) {
        static bool told;
        if (!told) ESP_LOGI(TAG, "a keyboard is in pairing mode; Setup's Pair new takes it");
        told = true;
        return false;
    }
    return true;
}

static int on_scan(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        if (!have_found && wanted(&event->disc)) {
            found = event->disc.addr;
            have_found = true;
            ble_gap_disc_cancel(); /* no DISC_COMPLETE follows a cancel */
            xSemaphoreGive(wake);
        }
        return 0;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        xSemaphoreGive(wake);
        return 0;
    default:
        return 0;
    }
}

/* Until when (e200_hal_millis) the scan is the fast one: the first
 * PAIR_WINDOW_MS after start-up, and FAST_AFTER_LOSS_MS after a keyboard
 * goes away. Written by the HID host's event task, read by the keyboard
 * task; a torn read only picks the other scan for one round. */
static volatile uint32_t fast_until_ms = PAIR_WINDOW_MS;

static void start_scan(void)
{
    uint8_t own;
    if (ble_hs_id_infer_auto(0, &own) != 0) return;
    uint32_t now = (uint32_t)e200_hal_millis();
    int32_t fast_left = (int32_t)(fast_until_ms - now);
    /* Fast: 30 ms in every 120, active, so that a keyboard is found within
     * a fraction of a second while pairing or reconnecting is likely; the
     * radio stays on a quarter of the time (about 29 mA at 5 V, measured
     * 2026-11-19, and it keeps the chip out of light sleep in the
     * windows). Slow, the rest of the time: 60 ms in every 1.28 s,
     * passive, under 5 % of the time. A keyboard advertising to reconnect
     * (every 20-50 ms, or directed for 1.28 s) or in pairing mode is still
     * seen, within about 1.3 s; wanted() reads the advertisement only, so
     * a passive scan finds what an active one does. In short idle, slower
     * still: 120 ms in every 5.12 s (2.3 %), as the slow scan cost about
     * 7 mA at 5 V there with Wi-Fi off (15.8 against 8.7 mA without BLE,
     * 2026-11-26); a keyboard coming back is found within about 5 s. A
     * window that long holds one or more of a keyboard's advertisements
     * every 100-150 ms (ZMK's), so few windows miss it. The scan under way
     * when the screen goes off or on keeps its pace until it ends (30 s). */
    bool fast = fast_left > 0;
    bool idle = !fast && port_power_idle();
    const struct ble_gap_disc_params p = {
        .itvl = fast ? 0xC0 : idle ? 0x2000 : 0x800,  /* 120 ms : 5.12 s : 1.28 s */
        .window = fast ? 0x30 : idle ? 0xC0 : 0x60,   /* 30 ms : 120 ms : 60 ms */
        .filter_duplicates = 0,
        .passive = fast ? 0 : 1,
    };
    int32_t ms = fast && fast_left < 30000 ? fast_left : 30000;
    static int told = -1; /* the pace last logged: 0 fast, 1 slow, 2 idle */
    int pace = fast ? 0 : idle ? 2 : 1;
    if (pace != told && pace != 0) {
        ESP_LOGI(TAG, "%s until a keyboard appears",
                 idle ? "scanning in short idle (120 ms in every 5.12 s)"
                      : "scanning slowly (60 ms in every 1.28 s)");
    }
    told = pace;
    int rc = ble_gap_disc(own, ms, &p, on_scan, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "scan did not start (%d)", rc);
}

/* Encryption before the HID host looks at the keyboard.
 *
 * ESP-IDF's HID host (nimble_hidh.c) starts pairing when the link comes up
 * but reads the keyboard's services at once, without waiting for it. A
 * keyboard that lets only an encrypted link read its report map (HOGP asks
 * for that) then opens with no reports, and its keys never arrive; NimBLE's
 * GATTC_AUTO_PAIR does not help, as pairing is already under way.
 *
 * So the HID host's call to ble_gap_connect is wrapped (-Wl,--wrap in
 * CMakeLists.txt; nothing else here calls it): the link's events come here
 * first, encryption is started here, and the connect event goes on to the
 * HID host only once the link is encrypted, which then runs as usual (its
 * own security request on the encrypted link is refused as already done,
 * and it logs a warning about that). If
 * encryption fails or the link drops first, the HID host is told the
 * connection failed. Bonds are kept as before: a keyboard that has lost
 * its half of the bond is paired again only while pairing is allowed. */
int __real_ble_gap_connect(uint8_t own_addr_type, const ble_addr_t *peer_addr,
                           int32_t duration_ms, const struct ble_gap_conn_params *params,
                           ble_gap_event_fn *cb, void *cb_arg);
int __wrap_ble_gap_connect(uint8_t own_addr_type, const ble_addr_t *peer_addr,
                           int32_t duration_ms, const struct ble_gap_conn_params *params,
                           ble_gap_event_fn *cb, void *cb_arg);

/* One connection at a time, and only the host task touches these after
 * __wrap_ble_gap_connect has set them. */
static ble_gap_event_fn *hidh_cb;
static void *hidh_arg;
static bool awaiting;               /* connecting, no connect event yet */
static bool holding;                /* the connect event is held */
static struct ble_gap_event held;   /* the connect event */
static int64_t connect_us;

/* The link's timing: interval and timeout in ms, peripheral latency in
 * intervals. */
static void log_params(const char *what, uint16_t conn)
{
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(conn, &d) != 0) return;
    ESP_LOGI(TAG, "%s: interval %u.%02u ms, latency %u, timeout %u ms", what,
             d.conn_itvl * 125 / 100, d.conn_itvl * 125 % 100, d.conn_latency,
             d.supervision_timeout * 10);
}

/* Tell the HID host that the connection failed. */
static int fail_connect(int status)
{
    holding = false;
    awaiting = false;
    struct ble_gap_event ev = {.type = BLE_GAP_EVENT_CONNECT};
    ev.connect.status = status ? status : BLE_HS_ENOTCONN;
    ev.connect.conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ble_gap_event_fn *cb = hidh_cb;
    /* The HID host frees its device on this: nothing more goes to it from
     * this connection (a connect event after the cancel below, say). */
    hidh_cb = NULL;
    return cb != NULL ? cb(&ev, hidh_arg) : 0;
}

static int link_event(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        awaiting = false;
        if (ev->connect.status != 0) break;
        link_handle = ev->connect.conn_handle;
        have_link_id = false;
        connect_us = esp_timer_get_time();
        if (ble_gap_security_initiate(ev->connect.conn_handle) != 0) {
            ESP_LOGW(TAG, "encryption did not start; reading the keyboard anyway");
            break;
        }
        held = *ev;
        holding = true;
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        if (!holding) break;
        if (ev->enc_change.status == BLE_HS_ERR_HCI_BASE + BLE_ERR_PINKEY_MISSING &&
            pairing_allowed()) {
            /* The keyboard has forgotten the bond: pair again. */
            struct ble_gap_conn_desc d;
            if (ble_gap_conn_find(ev->enc_change.conn_handle, &d) == 0) {
                ESP_LOGI(TAG, "the keyboard lost its bond; pairing again");
                ble_store_util_delete_peer(&d.peer_id_addr);
                if (ble_gap_security_initiate(ev->enc_change.conn_handle) == 0) return 0;
            }
        }
        if (ev->enc_change.status != 0) {
            ESP_LOGW(TAG, "encryption failed (%d)", ev->enc_change.status);
            /* The disconnect event tells the HID host. */
            ble_gap_terminate(ev->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        ESP_LOGI(TAG, "encrypted %lld ms after connecting",
                 (long long)((esp_timer_get_time() - connect_us) / 1000));
        {
            struct ble_gap_conn_desc d;
            if (ble_gap_conn_find(ev->enc_change.conn_handle, &d) == 0) {
                link_id = d.peer_id_addr;
                have_link_id = true;
            }
        }
        log_params("link", ev->enc_change.conn_handle);
        refresh_bonds(); /* a new keyboard is bonded by now */
        holding = false;
        hidh_cb(&held, hidh_arg);
        break; /* and the HID host sees the change too */

    case BLE_GAP_EVENT_DISCONNECT:
        link_handle = BLE_HS_CONN_HANDLE_NONE;
        have_link_id = false;
        if (awaiting) {
            /* The link failed before NimBLE told of it: it holds the
             * connect event back until it has read the keyboard's version
             * and features, sends only this disconnect if the link goes
             * meanwhile (0x3E, seen when ZMK's controller was held up),
             * and starts connecting again by itself. The HID host, which
             * knows no link yet, would wait for good: the connect fails,
             * and the keyboard task scans afresh. */
            ESP_LOGI(TAG, "link lost before it was up (reason %d)", ev->disconnect.reason);
            ble_gap_conn_cancel();
            return fail_connect(ev->disconnect.reason);
        }
        if (holding) return fail_connect(ev->disconnect.reason);
        break;

    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ev->conn_update.status == 0) log_params("link changed", ev->conn_update.conn_handle);
        break;

    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* The keyboard asks to pair though it is bonded. */
        if (!pairing_allowed()) return BLE_GAP_REPEAT_PAIRING_IGNORE;
        {
            struct ble_gap_conn_desc d;
            if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0)
                ble_store_util_delete_peer(&d.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;

    default:
        break;
    }
    return hidh_cb != NULL ? hidh_cb(ev, hidh_arg) : 0;
}

/* The link's timing from the start, where the HID host leaves NimBLE's
 * default (30-50 ms, which the controller makes 50): a 15 ms interval with
 * a peripheral latency of 30 and a 4 s timeout, what ZMK asks for (Zephyr's
 * HID defaults). ZMK asks 5 s after connecting, but the change was seen to
 * land 2 to 45 s later, and until then a key took 49 ms median to show
 * instead of about 30, and the HID host's service discovery, a run of
 * round trips, took 3 s. The latency lets the keyboard skip events while
 * it has nothing to send; a keyboard that wants other values still asks
 * for them. */
static const struct ble_gap_conn_params conn_params = {
    .scan_itvl = 0x0010,
    .scan_window = 0x0010,
    .itvl_min = 0x000C, /* 15 ms, in 1.25 ms */
    .itvl_max = 0x000C,
    .latency = 30,
    .supervision_timeout = 400, /* 4 s, in 10 ms */
    .min_ce_len = 0,
    .max_ce_len = 0,
};

int __wrap_ble_gap_connect(uint8_t own_addr_type, const ble_addr_t *peer_addr,
                           int32_t duration_ms, const struct ble_gap_conn_params *params,
                           ble_gap_event_fn *cb, void *cb_arg)
{
    hidh_cb = cb;
    hidh_arg = cb_arg;
    holding = false;
    awaiting = true;
    return __real_ble_gap_connect(own_addr_type, peer_addr, duration_ms,
                                  params ? params : &conn_params, link_event, NULL);
}

/* Copy a name, cut on a character's boundary. */
static void copy_name(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Keep the name of the keyboard bonded last, when it changed (a write to
 * flash, so only then); "" takes it out. */
static void keep_name(const char *name)
{
    portENTER_CRITICAL(&names_lock);
    bool same = strcmp(kept_name, name) == 0;
    if (!same) copy_name(kept_name, sizeof kept_name, name);
    portEXIT_CRITICAL(&names_lock);
    if (same) return;
    nvs_handle_t h;
    if (nvs_open(NVS_SPACE, NVS_READWRITE, &h) != ESP_OK) return;
    if (name[0])
        nvs_set_str(h, NVS_NAME, name);
    else
        nvs_erase_key(h, NVS_NAME);
    nvs_commit(h);
    nvs_close(h);
}

/* Forget every bond but the keyboard on the link (Pair new done). */
static void forget_others(const ble_addr_t *keep)
{
    ble_addr_t peers[MAX_BONDS];
    int n = 0;
    if (ble_store_util_bonded_peers(peers, &n, MAX_BONDS) != 0) return;
    int gone = 0;
    for (int i = 0; i < n; i++)
        if (ble_addr_cmp(&peers[i], keep) != 0 && ble_store_util_delete_peer(&peers[i]) == 0) gone++;
    ESP_LOGI(TAG, "new keyboard paired; %d other bond(s) forgotten", gone);
}

static void hidh_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_hidh_event_data_t *p = data;
    switch ((esp_hidh_event_t)id) {
    case ESP_HIDH_OPEN_EVENT:
        if (p->open.status == ESP_OK && link_handle == BLE_HS_CONN_HANDLE_NONE) {
            /* The link went while the HID host read the keyboard's services
             * (seen when ZMK's controller was held up): ESP-IDF's HID host
             * then still reports the open and never a close, so the board
             * would wait for this keyboard for good, and keeps the device,
             * whose address it then refuses to open again ("Already
             * Connected"). The keyboard is gone; the keyboard task frees
             * the device before its next open (not here: had the link gone
             * just after the services were read, a close follows and frees
             * it). */
            ESP_LOGI(TAG, "keyboard gone during the open");
            stale_dev = p->open.dev;
            uint32_t until = (uint32_t)e200_hal_millis() + FAST_AFTER_LOSS_MS;
            if ((int32_t)(until - fast_until_ms) > 0) fast_until_ms = until;
            connected = false;
            xSemaphoreGive(wake);
        } else if (p->open.status == ESP_OK) {
            const uint8_t *a = esp_hidh_dev_bda_get(p->open.dev);
            const char *name = esp_hidh_dev_name_get(p->open.dev);
            ESP_LOGI(TAG, "keyboard \"%s\" (..:%02x:%02x) connected", name ? name : "",
                     a ? a[1] : 0, a ? a[0] : 0);
            connected = true;
            portENTER_CRITICAL(&names_lock);
            open_now = true;
            copy_name(open_name, sizeof open_name, name ? name : "");
            portEXIT_CRITICAL(&names_lock);
            if (pair_new_open() && opening_known) {
                /* A bonded keyboard found just before Pair new: let it go
                 * again, so that the window stays for a new one. */
                ESP_LOGI(TAG, "a bonded keyboard during Pair new; letting it go");
                uint16_t h = link_handle;
                if (h != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
            } else if (pair_new && have_link_id) {
                ble_addr_t keep = link_id;
                forget_others(&keep);
                pair_new = false;
            }
            refresh_bonds();
            if (name && name[0]) keep_name(name);
            port_report_memory("keyboard");
        }
        break;
    case ESP_HIDH_INPUT_EVENT:
        if (p->input.usage == ESP_HID_USAGE_KEYBOARD && p->input.length >= 8) {
            port_keys_post_report(p->input.data, p->input.length);
        } else if (p->input.usage == ESP_HID_USAGE_KEYBOARD && !warned_report) {
            ESP_LOGW(TAG, "keyboard report of %u bytes not understood", p->input.length);
            warned_report = true;
        }
        break;
    case ESP_HIDH_CLOSE_EVENT:
        ESP_LOGI(TAG, "keyboard gone (reason %d)", p->close.reason);
        port_keys_post_release();
        portENTER_CRITICAL(&names_lock);
        open_now = false;
        open_name[0] = '\0';
        portEXIT_CRITICAL(&names_lock);
        {
            /* Fast for a while, or longer while Pair new's window is. */
            uint32_t until = (uint32_t)e200_hal_millis() + FAST_AFTER_LOSS_MS;
            if ((int32_t)(until - fast_until_ms) > 0) fast_until_ms = until;
        }
        connected = false;
        xSemaphoreGive(wake);
        break;
    default:
        break;
    }
}

void port_ble_keyboard_forget(void)
{
    int rc = ble_store_clear();
    bonds = 0;
    keep_name("");
    ESP_LOGI(TAG, "bonds forgotten (%d); %d left", rc, bond_count());
}

/* ---- Setup's Bluetooth row (hal.h) ------------------------------------------ */

bool e200_hal_ble_kbd_state(e200_ble_kbd_state *st)
{
    memset(st, 0, sizeof *st);
    if (!running) return false;
    st->paired = bonds;
    portENTER_CRITICAL(&names_lock);
    st->connected = open_now;
    if (open_now)
        memcpy(st->name, open_name, sizeof st->name);
    else if (st->paired > 0)
        memcpy(st->name, kept_name, sizeof st->name);
    portEXIT_CRITICAL(&names_lock);
    if (pair_new_open()) {
        int32_t left = (int32_t)(pair_until_ms - (uint32_t)e200_hal_millis());
        st->pairing_s = (int)((left + 999) / 1000);
    }
    return true;
}

/* Let the keyboard on the link go (its close event scans again), or else
 * start the scan afresh at the pace now wanted. */
static void scan_again(void)
{
    uint16_t h = link_handle;
    if (h != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }
    if (ble_gap_disc_active()) ble_gap_disc_cancel(); /* no DISC_COMPLETE follows */
    xSemaphoreGive(wake);
}

void e200_hal_ble_kbd_forget(void)
{
    if (!running) return;
    pair_new = false;
    pair_hold = true;
    int rc = ble_store_clear();
    bonds = 0;
    keep_name("");
    ESP_LOGI(TAG, "Setup: bonds forgotten (%d); no pairing until Pair new", rc);
    uint16_t h = link_handle;
    if (h != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
}

void e200_hal_ble_kbd_pair(void)
{
    if (!running) return;
    uint32_t until = (uint32_t)e200_hal_millis() + PAIR_WINDOW_MS;
    pair_until_ms = until;
    fast_until_ms = until;
    pair_hold = false;
    pair_new = true;
    ESP_LOGI(TAG, "Setup: pairing a new keyboard for %d s", PAIR_WINDOW_MS / 1000);
    scan_again();
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void keyboard_task(void *arg)
{
    (void)arg;
    xSemaphoreTake(synced, portMAX_DELAY);
    ESP_LOGI(TAG, "looking for a keyboard (%d bonded)", bond_count());
    for (;;) {
        if (connected) {
            xSemaphoreTake(wake, portMAX_DELAY);
            continue;
        }
        if (!have_found) {
            start_scan();
            /* A scan lasts 30 s; the timeout covers one that did not start. */
            xSemaphoreTake(wake, pdMS_TO_TICKS(31000));
            if (!have_found) continue; /* the scan ended; start another */
        }
        esp_hidh_dev_t *stale = stale_dev;
        if (stale != NULL) {
            stale_dev = NULL;
            if (esp_hidh_dev_exists(stale)) esp_hidh_dev_free_inner(stale);
        }
        ble_addr_t addr = found;
        bool known = bonded(&addr);
        opening_known = known;
        ESP_LOGI(TAG, "%s keyboard (..:%02x:%02x); connecting", known ? "bonded" : "new",
                 addr.val[1], addr.val[0]);
        /* Set before the open: its open event comes on the HID host's own
         * task, maybe after the call returns, and scanning again before it
         * would find the keyboard's last advertisement and open it a second
         * time. A close event sets it back, also one that comes while the
         * open is still running (the link lost as the reports are being
         * subscribed to, found by dropping the link from a ZMK keyboard
         * right after it connected): set after the call, it would undo that
         * close, and the board would never look for the keyboard again. */
        connected = true;
        int64_t t0 = esp_timer_get_time();
        esp_hidh_dev_t *dev = esp_hidh_dev_open(addr.val, ESP_HID_TRANSPORT_BLE, addr.type);
        ESP_LOGI(TAG, "open %s after %lld ms", dev ? "done" : "failed",
                 (long long)((esp_timer_get_time() - t0) / 1000));
        have_found = false;
        if (!dev) {
            connected = false;
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}

esp_err_t port_ble_keyboard_start(void)
{
    /* Bonds are kept in NVS, beside the Wi-Fi driver's calibration. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "NVS");
    nvs_handle_t h;
    if (nvs_open(NVS_SPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof kept_name;
        if (nvs_get_str(h, NVS_NAME, kept_name, &len) != ESP_OK) kept_name[0] = '\0';
        nvs_close(h);
    }

    synced = xSemaphoreCreateBinary();
    wake = xSemaphoreCreateBinary();
    if (!synced || !wake) return ESP_ERR_NO_MEM;

    ESP_RETURN_ON_ERROR(port_ble_controller_up(), TAG, "BT controller");
    ESP_RETURN_ON_ERROR(nimble_port_init(), TAG, "NimBLE");
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();

    /* The HID host chains to the callbacks above, and sets pairing up for
     * a passkey typed on this device, with a fixed key; there is nothing to
     * type it on, so pair with Just Works instead, bonded, with the keys
     * that let a keyboard with a private address be found again. */
    const esp_hidh_config_t cfg = {
        .callback = hidh_event,
        .event_stack_size = 4096,
    };
    ESP_RETURN_ON_ERROR(esp_hidh_init(&cfg), TAG, "HID host");
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    nimble_port_freertos_init(host_task);
    /* Its stack in PSRAM: internal RAM is the scarce kind (the task never
     * runs while the flash is being written). */
    if (xTaskCreateWithCaps(keyboard_task, "ble kbd", 4096, NULL, 2, NULL, MALLOC_CAP_SPIRAM) !=
        pdPASS)
        return ESP_ERR_NO_MEM;
    running = true;
    return ESP_OK;
}
