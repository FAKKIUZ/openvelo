/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bluetooth radio (docs/NOTIFICHE.md), built when OV_BLE is set (the default, BLE=0 in tools/app_build/run.sh leaves it out).
 * Peripheral that asks the iPhone to connect (ANCS service solicitation), bonds (keys kept in RAM by NimBLE and copied to
 * openvelo/ble/ on eMMC, never to NVS), then subscribes to ANCS, cleans each new notification with ov_notify and queues it. The console shows only the
 * app id and the text lengths, never the text.
 * Also a GATT server "OpenVelo Notify" for the Android app (docs/NOTIFICHE-ANDROID.md): one write characteristic that
 * takes the phone's records, only from a link paired with a code (numeric comparison, shown by ui_show_pair). */
#ifdef OV_BLE
#include "ov_ble.h"
#include "ov_ancs.h"
#include "ov_notify.h"
#include "ov_notify_wire.h"
#include "ui.h"
#include "ov_blebond.h"
#include "ov_conn.h"
#include "ov_slot.h"
#include "ov_store.h"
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
#include "services/gatt/ble_svc_gatt.h"
#include "store/config/ble_store_config.h"

void ble_store_config_init(void);   /* in the NimBLE store, not in its header */

static const char *TAG = "ble";

/* ANCS UUIDs (Apple public specification), little-endian byte order as NimBLE wants */
static const ble_uuid128_t UUID_ANCS = BLE_UUID128_INIT(0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79);
static const ble_uuid128_t UUID_NS = BLE_UUID128_INIT(0xBD, 0x1D, 0xA2, 0x99, 0xE6, 0x25, 0x58, 0x8C, 0xD9, 0x42, 0x01, 0x63, 0x0D, 0x12, 0xBF, 0x9F);
static const ble_uuid128_t UUID_CP = BLE_UUID128_INIT(0xD9, 0xD9, 0xAA, 0xFD, 0xBD, 0x9B, 0x21, 0x98, 0xA8, 0x49, 0xE1, 0x45, 0xF3, 0xD8, 0xD1, 0x69);
static const ble_uuid128_t UUID_DS = BLE_UUID128_INIT(0xFB, 0x7B, 0x7C, 0xCE, 0x6A, 0xB3, 0x44, 0xBE, 0xB5, 0x4B, 0xD6, 0x24, 0xE9, 0xC6, 0xEA, 0x22);

/* "OpenVelo Notify" 8015aab7-c60a-49dd-a06a-3a2631789ee1 (write ...aab8, caps ...aab9), little-endian byte order */
static const ble_uuid128_t UUID_OVN_SVC   = BLE_UUID128_INIT(0xE1, 0x9E, 0x78, 0x31, 0x26, 0x3A, 0x6A, 0xA0, 0xDD, 0x49, 0x0A, 0xC6, 0xB7, 0xAA, 0x15, 0x80);
static const ble_uuid128_t UUID_OVN_WRITE = BLE_UUID128_INIT(0xE1, 0x9E, 0x78, 0x31, 0x26, 0x3A, 0x6A, 0xA0, 0xDD, 0x49, 0x0A, 0xC6, 0xB8, 0xAA, 0x15, 0x80);
static const ble_uuid128_t UUID_OVN_CAPS  = BLE_UUID128_INIT(0xE1, 0x9E, 0x78, 0x31, 0x26, 0x3A, 0x6A, 0xA0, 0xDD, 0x49, 0x0A, 0xC6, 0xB9, 0xAA, 0x15, 0x80);

#define ANCS_EVT_ADDED     0
#define ANCS_FLAG_PREEXIST 0x04
#define RX_MAX     256

static struct {
    bool running;           /* switched on: advertising / connected */
    bool inited;            /* NimBLE started once; it is never torn down (nimble_port_stop + deinit + init panics, see docs/NOTIFICHE.md) */
    uint16_t conn;          /* BLE_HS_CONN_HANDLE_NONE when not connected */
    uint16_t svc_start, svc_end, h_ns, h_cp, h_ds;
    bool ready;             /* both subscriptions written */
    bool trusted;           /* encrypted with keys confirmed by the code: only then the phone's data is read */
    bool refused;           /* paired without the code (a device with no screen): its keys are not stored */
    bool repairing;         /* the stored phone pairs again: its old keys are out of RAM but still on eMMC until the new ones come */
    bool forgetting;        /* the rider deletes the pairing: the file is already empty, the keys in RAM go when the link is down */
    ov_ancs_t ancs;         /* requests to the iPhone, used only in the host task */
    uint32_t n_seen;
    uint16_t pair_conn;     /* connection waiting for the answer to the pairing code */
} s = { .conn = BLE_HS_CONN_HANDLE_NONE };

/* ---- bond keys on eMMC (F1 step 2): NimBLE keeps them in RAM, we copy them to openvelo/ble/ after every change ---- */

#define BOND_DIR  OV_ROOT "/ble"
#define BOND_A    BOND_DIR "/bond-a.bin"
#define BOND_B    BOND_DIR "/bond-b.bin"

typedef struct { struct ble_store_value_sec rec[OV_BLEBOND_MAX]; int n; } secs_t;

static int collect_cb(int obj_type, union ble_store_value *val, void *cookie)
{
    secs_t *c = cookie;
    if (c->n < OV_BLEBOND_MAX) c->rec[c->n++] = val->sec;
    return 0;
}

static int (*s_write_orig)(int, const union ble_store_value *);
static int (*s_delete_orig)(int, const union ble_store_key *);
static bool s_loading;

/* One work area for load and save (they never run together: the first load is before the host starts, the rest is in its task). It holds keys: wiped after use. */
static struct { secs_t our, peer; uint8_t blk[sizeof(secs_t) * 2 + 16]; } s_bond;

static void bond_wipe(void) { memset(&s_bond, 0, sizeof s_bond); }

/* Read by the UI task, so it does not touch the NimBLE store */
static volatile bool s_bonded;
static volatile bool s_bond_read;   /* the file was looked at: "no phone" is true, not just not known */
static int count_cb(int obj_type, union ble_store_value *val, void *cookie) { (void)obj_type; (void)val; ++*(int *)cookie; return 0; }
static int keys_in_ram(void)
{
    int n = 0;
    ble_store_iterate(BLE_STORE_OBJ_TYPE_OUR_SEC, count_cb, &n);
    ble_store_iterate(BLE_STORE_OBJ_TYPE_PEER_SEC, count_cb, &n);
    return n;
}
static void bonded_update(void) { s_bonded = s.repairing || keys_in_ram() > 0; }

static void bond_save(void)
{
    if (s_loading) return;
    if (!ov_store_dir(BOND_DIR)) { ESP_LOGW(TAG, "bond not saved: eMMC not ready"); return; }
    s_bond.our.n = s_bond.peer.n = 0;
    ble_store_iterate(BLE_STORE_OBJ_TYPE_OUR_SEC, collect_cb, &s_bond.our);
    ble_store_iterate(BLE_STORE_OBJ_TYPE_PEER_SEC, collect_cb, &s_bond.peer);
    size_t n = ov_blebond_pack(s_bond.blk, sizeof s_bond.blk, sizeof(struct ble_store_value_sec), s_bond.our.rec, s_bond.our.n,
                               s_bond.peer.rec, s_bond.peer.n);
    if (n == 0 || n > OV_SLOT_MAX || !ov_slot_save(BOND_A, BOND_B, s_bond.blk, n)) ESP_LOGW(TAG, "bond not saved");
    bond_wipe();
}

static bool is_sec(int obj_type) { return obj_type == BLE_STORE_OBJ_TYPE_OUR_SEC || obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC; }

static int store_write(int obj_type, const union ble_store_value *val)
{
    if (s.forgetting) return BLE_HS_EAUTHEN;   /* a pairing that ends while the link goes down */
    if (s.refused) return BLE_HS_EAUTHEN;   /* before the store is asked: with one place it would drop the rider's phone */
    int rc = s_write_orig(obj_type, val);
    if (rc == 0 && is_sec(obj_type)) {
        if (!s_loading) s.repairing = false;
        bond_save();
        bonded_update();
    }
    return rc;
}

static int store_delete(int obj_type, const union ble_store_key *key)
{
    int rc = s_delete_orig(obj_type, key);
    if (rc == 0 && is_sec(obj_type)) {
        if (!s.repairing && !s.forgetting) bond_save();
        bonded_update();
    }
    return rc;
}

/* Keys made without the code (possible up to 0.2.0) are left out: that phone pairs again */
static bool with_code(const struct ble_store_value_sec *k) { return !k->ltk_present || k->authenticated; }

/* Copies the keys on eMMC to the RAM store. A missing or damaged file means no bond. */
static void bond_load(void)
{
    s_bond_read = ov_store_ready();
    if (!s_bond_read) return;
    size_t len = ov_slot_load(BOND_A, BOND_B, s_bond.blk, sizeof s_bond.blk);
    if (len && ov_blebond_unpack(s_bond.blk, len, sizeof(struct ble_store_value_sec), s_bond.our.rec, &s_bond.our.n,
                                 s_bond.peer.rec, &s_bond.peer.n)) {
        int used = 0;
        s_loading = true;
        for (int i = 0; i < s_bond.our.n; i++)
            if (with_code(&s_bond.our.rec[i])) { ble_store_write_our_sec(&s_bond.our.rec[i]); used++; }
        for (int i = 0; i < s_bond.peer.n; i++)
            if (with_code(&s_bond.peer.rec[i])) { ble_store_write_peer_sec(&s_bond.peer.rec[i]); used++; }
        s_loading = false;
        ESP_LOGI(TAG, "bond loaded: %d of %d keys", used, s_bond.our.n + s_bond.peer.n);
    }
    bond_wipe();
    bonded_update();
}

/* Puts back the block bond_erase() left in the work area */
static void bond_unerase(size_t len)
{
    if (len && !ov_slot_save(BOND_A, BOND_B, s_bond.blk, len)) ESP_LOGW(TAG, "bond not put back");
}

/* Writes "no phone" over both slots: after one save the other slot would still hold the old keys. False: not done, the
 * old block is put back (a save may fail after it has written). The old block stays in s_bond.blk, *old_len bytes, for
 * bond_unerase(): the caller wipes it. */
static bool bond_erase(size_t *old_len)
{
    *old_len = 0;
    if (!ov_store_dir(BOND_DIR)) return false;
    uint8_t blk[16];
    size_t n = ov_blebond_pack(blk, sizeof blk, sizeof(struct ble_store_value_sec), NULL, 0, NULL, 0);
    if (!n) return false;
    *old_len = ov_slot_load(BOND_A, BOND_B, s_bond.blk, sizeof s_bond.blk);
    if (ov_slot_save(BOND_A, BOND_B, blk, n) && ov_slot_save(BOND_A, BOND_B, blk, n)) return true;
    bond_unerase(*old_len);
    return false;
}

/* Called after ble_store_config_init() and before the host starts */
static void bond_init(void)
{
    s_write_orig = ble_hs_cfg.store_write_cb;
    s_delete_orig = ble_hs_cfg.store_delete_cb;
    ble_hs_cfg.store_write_cb = store_write;
    ble_hs_cfg.store_delete_cb = store_delete;
    bond_load();
}

static void advertise(void);
static int gap_event(struct ble_gap_event *ev, void *arg);

/* ---- ANCS requests: one at a time (ov_ancs.h), all in the host task ---- */

#define ANCS_MS 5000   /* from the request to the complete answer */
static struct ble_npl_callout s_ancs_timer;

static void ancs_pump(void);

static int on_write(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    (void)conn; (void)attr;
    if (err->status) ESP_LOGW(TAG, "write status %d", err->status);
    ov_ancs_written(&s.ancs, (uint32_t)(uintptr_t)arg, err->status == 0);
    ancs_pump();
    return 0;
}

/* Sends the next request if none is out */
static void ancs_pump(void)
{
    uint8_t cmd[OV_ANCS_CMD_MAX];
    size_t n;
    uint16_t mtu = ble_att_mtu(s.conn);
    while ((n = ov_ancs_next(&s.ancs, cmd, mtu > 3 ? mtu - 3 : 0)) > 0) {   /* 3: header of a write */
        int rc = ble_gattc_write_flat(s.conn, s.h_cp, cmd, (uint16_t)n, on_write, (void *)(uintptr_t)s.ancs.tag);
        if (rc == 0) {
            ble_npl_callout_reset(&s_ancs_timer, ble_npl_time_ms_to_ticks32(ANCS_MS));
            return;
        }
        ESP_LOGW(TAG, "control point write rc=%d", rc);
        ov_ancs_written(&s.ancs, s.ancs.tag, false);
    }
    if (!s.ancs.busy) ble_npl_callout_stop(&s_ancs_timer);
}

static void ancs_timeout(struct ble_npl_event *ev)
{
    (void)ev;
    /* Stopping the timer does not take back an event already in the queue: if it runs, this one is of an earlier request */
    if (!s.ancs.busy || ble_npl_callout_is_active(&s_ancs_timer)) return;
    ESP_LOGW(TAG, "ANCS request not finished in time");
    ov_ancs_timeout(&s.ancs);
    ancs_pump();
}

static void ancs_reset(void)
{
    ov_ancs_reset(&s.ancs);
    ble_npl_callout_stop(&s_ancs_timer);
}

/* A piece of the Data Source. Not inlined: its texts must not be on the stack while ancs_pump() is in NimBLE. */
static __attribute__((noinline)) void ancs_take(const uint8_t *p, size_t len)
{
    ov_ancs_msg_t m = { 0 };
    ov_ancs_got_t got = ov_ancs_data(&s.ancs, p, len, &m);
    m.app[OV_NOTIFY_APP_MAX - 1] = 0;   /* a long id is cut, with no "..." */
    if (got == OV_ANCS_NAME) {
        ui_notify_app_name(m.app, m.name);
        printf("NOTIF name of %s: %u bytes\n", m.app, (unsigned)strlen(m.name));
    } else if (got == OV_ANCS_NOTIF) {
        ov_notify_t n;
        bool ok = ov_notify_make(&n, m.uid, m.app, m.title, m.msg);
        ov_notify_clean(n.name, sizeof n.name, m.name, sizeof n.name - 1);
        if (ok) ui_notify_push(&n);
        /* The text is never printed: only the app and the lengths. */
        printf("NOTIF app=%s title=%u text=%u %s queue=%u\n", n.app, (unsigned)strlen(n.title), (unsigned)strlen(n.text),
               ok ? "queued" : "empty", ov_notify_count());
        /* Nothing of the text stays in RAM except the queue entry */
        memset(&n, 0, sizeof n);
        memset(&m, 0, sizeof m);
    }
}

static void ancs_data(const uint8_t *p, size_t len)
{
    ancs_take(p, len);
    ancs_pump();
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
        if (!s.svc_start) { ESP_LOGW(TAG, "ANCS not found (an Android phone, or Share System Notifications off)"); return 0; }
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

/* ---- GATT server: the Android app ---- */

static int ovn_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn; (void)attr; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t caps[4];
        ov_notify_wire_caps(caps);
        return os_mbuf_append(ctxt->om, caps, sizeof caps) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len > OV_WIRE_MAX_RECORD) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t buf[OV_WIRE_MAX_RECORD];
    if (os_mbuf_copydata(ctxt->om, 0, len, buf)) return BLE_ATT_ERR_UNLIKELY;
    bool ok = ui_notify_wire(buf, len);
    memset(buf, 0, sizeof buf);   /* the raw copy of the notification */
    /* A bad record gets no error back and no trace: only the verdict is printed, never the text. */
    printf("NOTIF android %s queue=%u\n", ok ? "taken" : "dropped", ov_notify_count());
    return 0;
}

static const struct ble_gatt_svc_def k_svcs[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &UUID_OVN_SVC.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
          { .uuid = &UUID_OVN_WRITE.u, .access_cb = ovn_access,
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN },   /* AUTHEN: paired with the code */
          { .uuid = &UUID_OVN_CAPS.u, .access_cb = ovn_access,
            .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN },
          { 0 } } },
    { 0 }
};

/* ---- pairing code ---- */

/* The answer is injected in the host task: the UI task holds the LVGL lock when it calls us, and the host task may wait for that lock */
static struct ble_npl_event s_pair_ev;
static volatile bool s_pair_match;

static void pair_inject(struct ble_npl_event *ev)
{
    (void)ev;
    if (s.conn != s.pair_conn) return;   /* the phone left before the answer: nothing to inject */
    struct ble_sm_io io;
    memset(&io, 0, sizeof io);
    io.action = BLE_SM_IOACT_NUMCMP;
    io.numcmp_accept = s_pair_match;
    int rc = ble_sm_inject_io(s.pair_conn, &io);
    if (rc) ESP_LOGW(TAG, "pairing answer rc=%d", rc);
}

/* The rider touched "Corrisponde" / "Non corrisponde", or the dialog was refused (UI task, LVGL lock held) */
static void pair_answer(bool match)
{
    s_pair_match = match;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_pair_ev);
}

/* ---- forget the phone ---- */

static struct ble_npl_event s_forget_ev;
static volatile ov_bt_forget_t s_forget_state;

/* Second half, with no link. Advertising must be off: with it on, NimBLE refuses to delete a phone that gave an identity key. */
static void forget_keys(void)
{
    ble_addr_t peer[OV_BLEBOND_MAX];
    int n = 0;
    s.repairing = false;
    ble_gap_adv_stop();
    if (ble_store_util_bonded_peers(peer, &n, OV_BLEBOND_MAX)) n = 0;
    for (int i = 0; i < n; i++) {
        int rc = ble_gap_unpair(&peer[i]);
        if (rc) ESP_LOGW(TAG, "unpair rc=%d", rc);
    }
    bool gone = keys_in_ram() == 0;
    s.forgetting = false;
    if (gone) s_bond_read = true;   /* bond_erase() wrote the file */
    else bond_save();   /* the phone is still known: the file says so again */
    bonded_update();
    s_forget_state = gone ? OV_BT_FORGET_DONE : OV_BT_FORGET_FAILED;
}

/* First half, in the host task. The file goes first; if it cannot be written, or the link cannot be closed, the phone stays paired. */
static void forget_start(struct ble_npl_event *ev)
{
    (void)ev;
    size_t old_len;
    bool ok = bond_erase(&old_len);
    int rc = BLE_HS_ENOTCONN;
    if (ok && s.conn != BLE_HS_CONN_HANDLE_NONE) {
        rc = ble_gap_terminate(s.conn, BLE_ERR_REM_USER_CONN_TERM);
        if (rc != 0 && rc != BLE_HS_EALREADY && rc != BLE_HS_ENOTCONN) {
            bond_unerase(old_len);
            ok = false;
        }
    }
    bond_wipe();
    if (!ok) {
        ESP_LOGW(TAG, "phone not forgotten: rc=%d", rc);
        s_forget_state = OV_BT_FORGET_FAILED;
        return;
    }
    s.forgetting = true;
    if (rc != BLE_HS_ENOTCONN) return;   /* forget_keys() at the disconnection */
    forget_keys();
    if (s.running) advertise();
}

void ov_ble_forget(void)
{
    if (s_forget_state == OV_BT_FORGET_BUSY) return;
    if (!s.inited) { s_forget_state = OV_BT_FORGET_FAILED; return; }
    s_forget_state = OV_BT_FORGET_BUSY;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_forget_ev);
}

ov_bt_forget_t ov_ble_forget_state(void) { return s_forget_state; }
ov_bt_phone_t ov_ble_phone(void) { return s.trusted ? OV_BT_PHONE_LINKED : s_bonded ? OV_BT_PHONE_PAIRED : s_bond_read ? OV_BT_PHONE_NONE : OV_BT_PHONE_UNKNOWN; }

/* Lowest free stack the host task has seen (bytes in ESP-IDF), to size CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE */
static void stack_log(const char *where)
{
    ESP_LOGI(TAG, "host stack free min %u B at %s", (unsigned)uxTaskGetStackHighWaterMark(NULL), where);
}

/* ---- GAP ---- */

/* The keys of this link were confirmed by the rider with the code. sm_mitm only asks for it: NimBLE still pairs without a
 * code with a device that says it has no screen and no keys. */
static bool link_with_code(uint16_t conn)
{
    struct ble_gap_conn_desc d;
    return ble_gap_conn_find(conn, &d) == 0 && d.sec_state.encrypted && d.sec_state.authenticated;
}

/* There is one connection: whoever takes it and does not finish the pairing would keep the rider's phone out */
#define TRUST_MS 60000   /* from the connection to the keys; the stack gives each step of the pairing 30 s */
static struct ble_npl_callout s_trust_timer;

static void trust_timeout(struct ble_npl_event *ev)
{
    (void)ev;
    if (s.conn == BLE_HS_CONN_HANDLE_NONE || s.trusted) return;
    ESP_LOGW(TAG, "not paired in time: disconnected");
    ble_gap_terminate(s.conn, BLE_ERR_REM_USER_CONN_TERM);
}

static void trust_wait(void) { ble_npl_callout_reset(&s_trust_timer, ble_npl_time_ms_to_ticks32(TRUST_MS)); }

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s.conn = ev->connect.conn_handle;
            s.trusted = s.refused = false;
            ESP_LOGI(TAG, "connected");
            stack_log("connect");
            trust_wait();
            ble_gap_security_initiate(s.conn);
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected reason %d", ev->disconnect.reason);
        s.conn = BLE_HS_CONN_HANDLE_NONE;
        s.ready = false;
        s.trusted = s.refused = false;
        ancs_reset();
        ble_npl_callout_stop(&s_trust_timer);
        ov_conn_bt_link(false);
        if (s.forgetting) {
            forget_keys();
        } else if (s.repairing) {   /* it left without new keys: the old ones are good again */
            s.repairing = false;
            bond_load();
        }
        ui_pair_close();
        if (s.running) advertise();
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (ev->passkey.params.action == BLE_SM_IOACT_NUMCMP) {
            s.pair_conn = ev->passkey.conn_handle;
            trust_wait();   /* the rider is comparing the code: the full time again */
            stack_log("passkey before dialog");
            ui_show_pair(ev->passkey.params.numcmp, pair_answer);
            stack_log("passkey after dialog");
        } else {
            ESP_LOGW(TAG, "pairing action %d not supported", ev->passkey.params.action);   /* the pairing times out */
        }
        break;
    case BLE_GAP_EVENT_PARING_COMPLETE:   /* comes before the keys are stored */
        s.refused = ev->pairing_complete.status == 0 && !link_with_code(ev->pairing_complete.conn_handle);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "encryption status %d", ev->enc_change.status);
        stack_log("encryption change");
        ui_pair_close();
        if (ev->enc_change.status == 0 && !link_with_code(ev->enc_change.conn_handle)) {
            ESP_LOGW(TAG, "paired without the code: refused");
            ble_gap_terminate(ev->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        } else if (ev->enc_change.status == 0) {
            s.trusted = true;
            ble_npl_callout_stop(&s_trust_timer);
            ov_conn_bt_link(true);
            start_discovery(ev->enc_change.conn_handle);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc d;
        if (!ev->repeat_pairing.new_authenticated) return BLE_GAP_REPEAT_PAIRING_IGNORE;   /* no code: the stored phone stays */
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) {
            s.repairing = true;   /* NimBLE goes on only without the old keys; the file keeps them until the code is confirmed */
            ble_store_util_delete_peer(&d.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s.running && s.conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (!s.trusted) break;   /* the handles below may still be those of the last phone */
        uint16_t len = OS_MBUF_PKTLEN(ev->notify_rx.om);
        uint8_t buf[RX_MAX];
        if (len > sizeof buf) len = sizeof buf;
        os_mbuf_copydata(ev->notify_rx.om, 0, len, buf);
        if (ev->notify_rx.attr_handle == s.h_ns && len >= 8) {
            s.n_seen++;
            if (buf[0] == ANCS_EVT_ADDED && !(buf[1] & ANCS_FLAG_PREEXIST)) {
                uint32_t uid = (uint32_t)buf[4] | ((uint32_t)buf[5] << 8) | ((uint32_t)buf[6] << 16) | ((uint32_t)buf[7] << 24);
                ov_ancs_add(&s.ancs, uid);
                ancs_pump();
            }
        } else if (ev->notify_rx.attr_handle == s.h_ds) {
            ancs_data(buf, len);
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
    struct ble_hs_adv_fields r;        /* the advertising data is full (name + ANCS UUID): our service goes in the scan response */
    memset(&r, 0, sizeof r);
    r.uuids128 = &UUID_OVN_SVC;
    r.num_uuids128 = 1;
    r.uuids128_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&r);
    if (rc) ESP_LOGW(TAG, "scan response rc=%d", rc);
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
    if (s.running) advertise();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset %d", reason);
    ov_conn_bt_link(false);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

int ov_ble_start(void)
{
    if (s.running) return 0;
    if (s.inited) {   /* switched off earlier: the stack is still up, only advertise again */
        s.running = true;
        s.conn = BLE_HS_CONN_HANDLE_NONE;
        s.n_seen = 0;
        s.ready = false;
        if (ble_hs_synced()) advertise();
        return 0;
    }
    esp_err_t err = nimble_port_init();
    if (err) { ESP_LOGW(TAG, "nimble_port_init %d", (int)err); return -1; }
    ble_npl_event_init(&s_pair_ev, pair_inject, NULL);
    ble_npl_event_init(&s_forget_ev, forget_start, NULL);
    ble_npl_callout_init(&s_trust_timer, nimble_port_get_dflt_eventq(), trust_timeout, NULL);
    ble_npl_callout_init(&s_ancs_timer, nimble_port_get_dflt_eventq(), ancs_timeout, NULL);
    s.ancs.names = heap_caps_calloc(OV_ANCS_NAMES, sizeof *s.ancs.names, MALLOC_CAP_SPIRAM);   /* kept like the stack; none: the names are not asked */
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_YESNO;     /* with sm_mitm every phone gets the code (numeric comparison) */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_mitm = 1;   /* always ask for protection against a man in the middle: iPhone and Android both show the code */
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("OpenVelo");
    int grc = ble_gatts_count_cfg(k_svcs);
    if (!grc) grc = ble_gatts_add_svcs(k_svcs);
    if (grc) ESP_LOGW(TAG, "gatt server rc=%d (Android app will not work)", grc);
    ble_store_config_init();                            /* RAM store (NVS_PERSIST is off); bond_init wraps it with the eMMC copy */
    bond_init();
    s.running = true;
    s.inited = true;
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    s.n_seen = 0;
    nimble_port_freertos_init(host_task);
    return 0;
}

void ov_ble_stop(void)
{
    if (!s.running) return;
    s.running = false;
    if (s.conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s.conn, BLE_ERR_REM_USER_CONN_TERM);
        for (int i = 0; i < 50 && s.conn != BLE_HS_CONN_HANDLE_NONE; i++) vTaskDelay(pdMS_TO_TICKS(20));   /* wait for the disconnect event */
    }
    ble_gap_adv_stop();   /* the stack stays up: tearing it down and starting it again panics the host task */
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    s.ready = false;
    s.trusted = false;
    ov_conn_bt_link(false);
}

void ov_ble_status(void)
{
    printf("ble running=%d conn=%d ancs_ready=%d seen=%u\n", s.running, s.conn != BLE_HS_CONN_HANDLE_NONE, s.ready,
           (unsigned)s.n_seen);
    printf("heap int free %u min %u largest %u psram free %u\n",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
#endif
