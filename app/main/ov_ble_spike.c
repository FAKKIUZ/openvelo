/* SPDX-License-Identifier: GPL-3.0-or-later
 * BLE spike, phase F0 of docs/NOTIFICHE.md. Development only (-DOV_BLE_SPIKE).
 * Peripheral that asks the iPhone to connect (ANCS service solicitation), bonds in RAM only (no NVS, nothing on
 * eMMC), then subscribes to ANCS, cleans each new notification with ov_notify and queues it. The console shows only the
 * app id and the text lengths, never the text. */
#ifdef OV_BLE_SPIKE
#include "ov_ble_spike.h"
#include "ov_notify.h"
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "store/config/ble_store_config.h"

void ble_store_config_init(void);   /* in the NimBLE store, not in its header */

static const char *TAG = "ble";

/* ANCS UUIDs (Apple public specification), little-endian byte order as NimBLE wants */
static const ble_uuid128_t UUID_ANCS = BLE_UUID128_INIT(0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79);
static const ble_uuid128_t UUID_NS = BLE_UUID128_INIT(0xBD, 0x1D, 0xA2, 0x99, 0xE6, 0x25, 0x58, 0x8C, 0xD9, 0x42, 0x01, 0x63, 0x0D, 0x12, 0xBF, 0x9F);
static const ble_uuid128_t UUID_CP = BLE_UUID128_INIT(0xD9, 0xD9, 0xAA, 0xFD, 0xBD, 0x9B, 0x21, 0x98, 0xA8, 0x49, 0xE1, 0x45, 0xF3, 0xD8, 0xD1, 0x69);
static const ble_uuid128_t UUID_DS = BLE_UUID128_INIT(0xFB, 0x7B, 0x7C, 0xCE, 0x6A, 0xB3, 0x44, 0xBE, 0xB5, 0x4B, 0xD6, 0x24, 0xE9, 0xC6, 0xEA, 0x22);

#define ANCS_EVT_ADDED     0
#define ANCS_FLAG_PREEXIST 0x04
#define ATTR_APP   0
#define ATTR_TITLE 1
#define ATTR_MSG   3
#define MAX_TITLE  40
#define MAX_MSG    100
#define RX_MAX     256

static struct {
    bool running;
    uint16_t conn;          /* BLE_HS_CONN_HANDLE_NONE when not connected */
    uint16_t svc_start, svc_end, h_ns, h_cp, h_ds;
    bool ready;             /* both subscriptions written */
    uint8_t rx[RX_MAX];
    uint16_t rx_len;
    uint32_t n_seen;
} s = { .conn = BLE_HS_CONN_HANDLE_NONE };

static void advertise(void);
static int gap_event(struct ble_gap_event *ev, void *arg);

/* ---- ANCS attribute response (Data Source), may arrive in pieces ---- */

/* Returns 1 and prints when the buffer holds a full response; 0 if more bytes are needed. */
static int parse_response(void)
{
    if (s.rx_len < 5 || s.rx[0] != 0) return 0;
    const uint8_t *p = s.rx + 5, *end = s.rx + s.rx_len;
    char app[48] = "", title[MAX_TITLE + 8] = "", msg[MAX_MSG + 8] = "";
    ov_notify_t n;
    int done = 0;
    memset(&n, 0, sizeof n);
    for (int i = 0; i < 3; i++) {
        if (end - p < 3) goto out;
        uint8_t id = p[0];
        uint16_t len = (uint16_t)(p[1] | (p[2] << 8));
        p += 3;
        if (end - p < len) goto out;
        char *dst = id == ATTR_APP ? app : id == ATTR_TITLE ? title : id == ATTR_MSG ? msg : NULL;
        size_t cap = id == ATTR_APP ? sizeof app : id == ATTR_TITLE ? sizeof title : sizeof msg;
        if (dst) { size_t m = len < cap - 1 ? len : cap - 1; memcpy(dst, p, m); dst[m] = 0; }
        p += len;
    }
    uint32_t uid = (uint32_t)s.rx[1] | ((uint32_t)s.rx[2] << 8) | ((uint32_t)s.rx[3] << 16) | ((uint32_t)s.rx[4] << 24);
    bool ok = ov_notify_from_ancs(&n, uid, app, title, msg);
    if (ok) ov_notify_push(&n);
    /* The text is never printed: only the app and the lengths. */
    printf("NOTIF app=%s title=%u text=%u %s queue=%u\n", n.app, (unsigned)strlen(n.title), (unsigned)strlen(n.text),
           ok ? "queued" : "empty", ov_notify_count());
    done = 1;
out:
    /* Nothing of the text stays in RAM except the queue entry: wipe every copy, also on the early exits. */
    memset(&n, 0, sizeof n);
    memset(app, 0, sizeof app);
    memset(title, 0, sizeof title);
    memset(msg, 0, sizeof msg);
    if (done) memset(s.rx, 0, sizeof s.rx);
    return done;
}

static int on_write(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    (void)conn; (void)attr; (void)arg;
    if (err->status) ESP_LOGW(TAG, "write status %d", err->status);
    return 0;
}

static void request_attrs(uint32_t uid)
{
    uint8_t cmd[] = { 0, (uint8_t)uid, (uint8_t)(uid >> 8), (uint8_t)(uid >> 16), (uint8_t)(uid >> 24),
                      ATTR_APP, ATTR_TITLE, MAX_TITLE & 0xff, MAX_TITLE >> 8, ATTR_MSG, MAX_MSG & 0xff, MAX_MSG >> 8 };
    s.rx_len = 0;
    int rc = ble_gattc_write_flat(s.conn, s.h_cp, cmd, sizeof cmd, on_write, NULL);
    if (rc) ESP_LOGW(TAG, "control point write rc=%d", rc);
}

/* ---- discovery: service, characteristics, subscriptions ---- */

static int on_sub_ns(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    (void)conn; (void)attr; (void)arg;
    s.ready = err->status == 0;
    ESP_LOGI(TAG, "ANCS ready=%d (status %d)", s.ready, err->status);
    return 0;
}

static int on_sub_ds(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    (void)attr; (void)arg;
    if (err->status) { ESP_LOGW(TAG, "subscribe data source status %d", err->status); return 0; }
    const uint8_t on[2] = { 1, 0 };
    ble_gattc_write_flat(conn, s.h_ns + 1, on, 2, on_sub_ns, NULL);   /* CCCD follows the value (ANCS layout) */
    return 0;
}

static int on_chr(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    (void)arg;
    if (err->status == 0 && chr) {
        if (!ble_uuid_cmp(&chr->uuid.u, &UUID_NS.u)) s.h_ns = chr->val_handle;
        else if (!ble_uuid_cmp(&chr->uuid.u, &UUID_CP.u)) s.h_cp = chr->val_handle;
        else if (!ble_uuid_cmp(&chr->uuid.u, &UUID_DS.u)) s.h_ds = chr->val_handle;
    } else if (err->status == BLE_HS_EDONE) {
        if (!s.h_ns || !s.h_cp || !s.h_ds) { ESP_LOGW(TAG, "ANCS characteristics missing"); return 0; }
        const uint8_t on[2] = { 1, 0 };
        ble_gattc_write_flat(conn, s.h_ds + 1, on, 2, on_sub_ds, NULL);
    } else {
        ESP_LOGW(TAG, "chr discovery status %d", err->status);
    }
    return 0;
}

static int on_svc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    (void)arg;
    if (err->status == 0 && svc) {
        s.svc_start = svc->start_handle;
        s.svc_end = svc->end_handle;
    } else if (err->status == BLE_HS_EDONE) {
        if (!s.svc_start) { ESP_LOGW(TAG, "ANCS not found (Share System Notifications off?)"); return 0; }
        ble_gattc_disc_all_chrs(conn, s.svc_start, s.svc_end, on_chr, NULL);
    } else {
        ESP_LOGW(TAG, "service discovery status %d", err->status);
    }
    return 0;
}

static void start_discovery(uint16_t conn)
{
    s.svc_start = s.svc_end = s.h_ns = s.h_cp = s.h_ds = 0;
    s.ready = false;
    int rc = ble_gattc_disc_svc_by_uuid(conn, &UUID_ANCS.u, on_svc, NULL);
    if (rc) ESP_LOGW(TAG, "discovery start rc=%d", rc);
}

/* ---- GAP ---- */

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s.conn = ev->connect.conn_handle;
            ESP_LOGI(TAG, "connected");
            ble_gap_security_initiate(s.conn);
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected reason %d", ev->disconnect.reason);
        s.conn = BLE_HS_CONN_HANDLE_NONE;
        s.ready = false;
        if (s.running) advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "encryption status %d", ev->enc_change.status);
        if (ev->enc_change.status == 0) start_discovery(ev->enc_change.conn_handle);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s.running && s.conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint16_t len = OS_MBUF_PKTLEN(ev->notify_rx.om);
        uint8_t buf[RX_MAX];
        if (len > sizeof buf) len = sizeof buf;
        os_mbuf_copydata(ev->notify_rx.om, 0, len, buf);
        if (ev->notify_rx.attr_handle == s.h_ns && len >= 8) {
            s.n_seen++;
            if (buf[0] == ANCS_EVT_ADDED && !(buf[1] & ANCS_FLAG_PREEXIST)) {
                uint32_t uid = (uint32_t)buf[4] | ((uint32_t)buf[5] << 8) | ((uint32_t)buf[6] << 16) | ((uint32_t)buf[7] << 24);
                request_attrs(uid);
            }
        } else if (ev->notify_rx.attr_handle == s.h_ds) {
            if (s.rx_len + len > sizeof s.rx) {   /* too long for our buffer: drop this response */
                s.rx_len = 0;
                memset(s.rx, 0, sizeof s.rx);
                memset(buf, 0, sizeof buf);
                break;
            }
            memcpy(s.rx + s.rx_len, buf, len);
            s.rx_len += len;
            if (parse_response()) s.rx_len = 0;
        }
        memset(buf, 0, sizeof buf);   /* the raw copy of the notification */
        break;
    }
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields f;
    memset(&f, 0, sizeof f);
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (const uint8_t *)"OpenVelo";
    f.name_len = 8;
    f.name_is_complete = 1;
    f.sol_uuids128 = &UUID_ANCS;       /* asks the iPhone to connect so we can use ANCS */
    f.sol_num_uuids128 = 1;
    int rc = ble_gap_adv_set_fields(&f);
    if (rc) { ESP_LOGW(TAG, "adv fields rc=%d", rc); return; }
    struct ble_gap_adv_params p;
    memset(&p, 0, sizeof p);
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "adv start rc=%d", rc);
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    advertise();
}

static void on_reset(int reason) { ESP_LOGW(TAG, "host reset %d", reason); }

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

int ov_ble_spike_start(void)
{
    if (s.running) return 0;
    esp_err_t err = nimble_port_init();
    if (err) { ESP_LOGW(TAG, "nimble_port_init %d", (int)err); return -1; }
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;   /* "just works": the iPhone asks the user to accept */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gap_device_name_set("OpenVelo");
    ble_store_config_init();                            /* RAM store: NVS_PERSIST is off, the bond lasts until reboot */
    s.running = true;
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    s.n_seen = 0;
    s.rx_len = 0;
    nimble_port_freertos_init(host_task);
    return 0;
}

void ov_ble_spike_stop(void)
{
    if (!s.running) return;
    s.running = false;
    if (s.conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s.conn, BLE_ERR_REM_USER_CONN_TERM);
        for (int i = 0; i < 50 && s.conn != BLE_HS_CONN_HANDLE_NONE; i++) vTaskDelay(pdMS_TO_TICKS(20));   /* wait for the disconnect event */
    }
    ble_gap_adv_stop();
    nimble_port_stop();
    nimble_port_deinit();
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    s.ready = false;
}

void ov_ble_spike_status(void)
{
    printf("ble running=%d conn=%d ancs_ready=%d seen=%u\n", s.running, s.conn != BLE_HS_CONN_HANDLE_NONE, s.ready,
           (unsigned)s.n_seen);
    printf("heap int free %u min %u largest %u psram free %u\n",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
#endif
