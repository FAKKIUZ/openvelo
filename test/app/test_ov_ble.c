/* Host test of who may pair (app/main/ov_ble.c) against a fake NimBLE that raises the events in the order of the real one
 * (ble_sm.c of ESP-IDF 5.4.2: pairing complete, keys stored, encryption change). It proves our side, not the radio.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_ble_copy.c"

/* ---- card, screen ---- */
static uint8_t s_file[512];
static size_t s_file_len;
static int s_attr_asked, s_closed;
bool ov_store_ready(void) { return true; }
bool ov_store_dir(const char *d) { (void)d; return true; }
size_t ov_slot_load(const char *a, const char *b, void *d, size_t n) { (void)a; (void)b; if (s_file_len > n) return 0; memcpy(d, s_file, s_file_len); return s_file_len; }
bool ov_slot_save(const char *a, const char *b, const void *d, size_t n) { (void)a; (void)b; assert(n <= sizeof s_file); memcpy(s_file, d, n); s_file_len = n; return true; }
void ui_notify_push(const ov_notify_t *n) { (void)n; }
bool ui_notify_wire(const uint8_t *r, size_t n) { (void)r; (void)n; return true; }
void ui_show_pair(uint32_t c, void (*a)(bool)) { (void)c; (void)a; }
void ui_pair_close(void) {}
bool ov_notify_make(ov_notify_t *n, uint32_t id, const char *a, const char *t, const char *x) { (void)n; (void)id; (void)a; (void)t; (void)x; return true; }
unsigned ov_notify_count(void) { return 0; }
void ov_notify_wire_caps(uint8_t o[4]) { memset(o, 0, 4); }

/* ---- RAM key store with one place, like ble_store_config.c with MAX_BONDS=1 ---- */
struct ble_hs_cfg ble_hs_cfg;
static struct ble_store_value_sec s_ram[2];
static bool s_has[2];
static int ram_write(int t, const union ble_store_value *v)
{
    int i = t - BLE_STORE_OBJ_TYPE_OUR_SEC;
    if (s_has[i] && memcmp(&s_ram[i].peer_addr, &v->sec.peer_addr, sizeof(ble_addr_t))) return BLE_HS_ESTORE_CAP;
    s_ram[i] = v->sec;
    s_has[i] = true;
    return 0;
}
static int ram_delete(int t, const union ble_store_key *k)
{
    int i = t - BLE_STORE_OBJ_TYPE_OUR_SEC;
    if (!s_has[i] || memcmp(&s_ram[i].peer_addr, &k->sec.peer_addr, sizeof(ble_addr_t))) return BLE_HS_ENOENT;
    s_has[i] = false;
    return 0;
}
void ble_store_config_init(void) { ble_hs_cfg.store_write_cb = ram_write; ble_hs_cfg.store_delete_cb = ram_delete; }
int ble_store_iterate(int t, int (*cb)(int, union ble_store_value *, void *), void *cookie)
{
    int i = t - BLE_STORE_OBJ_TYPE_OUR_SEC;
    union ble_store_value v = { .sec = s_ram[i] };
    return s_has[i] ? cb(t, &v, cookie) : 0;
}
int ble_store_util_delete_peer(const ble_addr_t *a)
{
    union ble_store_key k = { .sec = { *a } };
    ble_hs_cfg.store_delete_cb(BLE_STORE_OBJ_TYPE_OUR_SEC, &k);
    ble_hs_cfg.store_delete_cb(BLE_STORE_OBJ_TYPE_PEER_SEC, &k);
    return 0;
}
static int store(int t, const struct ble_store_value_sec *v)   /* full: the oldest phone goes, then again */
{
    union ble_store_value u = { .sec = *v };
    int rc = ble_hs_cfg.store_write_cb(t, &u);
    if (rc != BLE_HS_ESTORE_CAP) return rc;
    ble_addr_t old = s_ram[t - BLE_STORE_OBJ_TYPE_OUR_SEC].peer_addr;
    ble_store_util_delete_peer(&old);
    return ble_hs_cfg.store_write_cb(t, &u);
}
int ble_store_write_our_sec(const struct ble_store_value_sec *v) { return store(BLE_STORE_OBJ_TYPE_OUR_SEC, v); }
int ble_store_write_peer_sec(const struct ble_store_value_sec *v) { return store(BLE_STORE_OBJ_TYPE_PEER_SEC, v); }

/* ---- the link ---- */
static struct ble_gap_conn_desc s_link;
static bool s_up;
static int s_adv;
int ble_gap_conn_find(uint16_t c, struct ble_gap_conn_desc *o) { (void)c; if (!s_up) return BLE_HS_ENOENT; *o = s_link; return 0; }
int ble_gap_adv_start(uint8_t o, const ble_addr_t *d, int32_t ms, const struct ble_gap_adv_params *p, int (*cb)(struct ble_gap_event *, void *), void *a)
{ (void)o; (void)d; (void)ms; (void)p; (void)cb; (void)a; s_adv++; return 0; }
int ble_gattc_write_flat(uint16_t c, uint16_t h, const void *d, uint16_t n, ble_gatt_attr_fn *cb, void *a)
{ (void)c; (void)h; (void)d; (void)n; (void)cb; (void)a; s_attr_asked++; return 0; }
int ble_sm_inject_io(uint16_t c, struct ble_sm_io *io) { (void)c; (void)io; return 0; }
static void leave(void)
{
    if (!s_up) return;
    s_up = false;
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_DISCONNECT }, NULL);
}
static bool s_term;   /* the disconnection comes after the event that asked for it */
int ble_gap_terminate(uint16_t c, uint8_t r) { (void)c; (void)r; s_term = true; s_closed++; return 0; }
static void settle(void) { if (s_term) { s_term = false; leave(); } }

static void join(uint8_t who)
{
    s_up = true;
    s_link = (struct ble_gap_conn_desc){ .peer_id_addr = { 0, { who } } };
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_CONNECT, .connect = { 0, 1 } }, NULL);
}
static void encrypted(bool code)
{
    s_link.sec_state.encrypted = 1;
    s_link.sec_state.authenticated = code;
}
static bool ask(bool code)   /* pairing request; false: ignored */
{
    while (s_has[1] && s_ram[1].peer_addr.val[0] == s_link.peer_id_addr.val[0]) {
        struct ble_gap_event e = { .type = BLE_GAP_EVENT_REPEAT_PAIRING, .repeat_pairing = { 1, code } };
        if (gap_event(&e, NULL) != BLE_GAP_REPEAT_PAIRING_RETRY) return false;
    }
    return true;
}
static void done(bool code, uint8_t key)
{
    encrypted(code);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_PARING_COMPLETE, .pairing_complete = { 0, 1 } }, NULL);
    struct ble_store_value_sec v = { .peer_addr = s_link.peer_id_addr, .ltk = { key }, .ltk_present = 1, .authenticated = code };
    ble_store_write_our_sec(&v);
    ble_store_write_peer_sec(&v);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = { 0, 1 } }, NULL);
    settle();
}
static void restored(void)   /* a known phone comes back with its keys */
{
    encrypted(s_ram[0].authenticated);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_PARING_COMPLETE, .pairing_complete = { 0, 1 } }, NULL);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = { 0, 1 } }, NULL);
    settle();
}
static bool in_ram(uint8_t who, uint8_t key)
{
    for (int i = 0; i < 2; i++) if (!s_has[i] || s_ram[i].peer_addr.val[0] != who || s_ram[i].ltk[0] != key) return false;
    return true;
}
static bool in_file(uint8_t who, uint8_t key)
{
    secs_t a, b;
    return ov_blebond_unpack(s_file, s_file_len, sizeof(struct ble_store_value_sec), a.rec, &a.n, b.rec, &b.n) && a.n == 1 && b.n == 1 &&
           a.rec[0].peer_addr.val[0] == who && b.rec[0].peer_addr.val[0] == who && a.rec[0].ltk[0] == key && b.rec[0].ltk[0] == key;
}
static bool grey(void) { return ov_conn_bt(true) == OV_CONN_IDLE; }
static void pass(uint32_t ms)
{
    if (s_trust_timer.on && s_trust_timer.left <= ms) { s_trust_timer.on = false; s_trust_timer.ev.fn(&s_trust_timer.ev); settle(); }
    else if (s_trust_timer.on) s_trust_timer.left -= ms;
}
static void notification(void)
{
    struct os_mbuf m = { .data = { 0, 0, 0, 0, 1 }, .len = 8 };
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_NOTIFY_RX, .notify_rx = { &m, 20 } }, NULL);
}

int main(void)
{
    enum { PHONE = 1, OTHER = 2, THIEF = 9 };
    assert(ov_ble_start() == 0);

    /* first pairing with the code; the phone comes back; its notifications are read */
    join(PHONE); assert(grey() && ask(true)); done(true, 10);
    assert(s_up && !grey() && in_ram(PHONE, 10) && in_file(PHONE, 10));
    s.h_ns = 20;
    notification(); assert(s_attr_asked == 1);
    pass(10 * TRUST_MS); assert(s_up);              /* a trusted phone is never cut */
    leave(); assert(grey());
    join(PHONE); restored(); assert(s_up && !grey());
    leave();

    /* no code: refused, the phone stays in RAM and on the card, nothing is read */
    join(THIEF); s.h_ns = 20;
    notification(); assert(s_attr_asked == 1);      /* handle left by the phone, link not encrypted */
    assert(ask(false)); done(false, 66);
    assert(!s_up && s_closed == 1 && grey() && in_ram(PHONE, 10) && in_file(PHONE, 10));
    join(PHONE); assert(!ask(false) && in_ram(PHONE, 10)); leave();   /* with the phone's own address */
    assert(in_ram(PHONE, 10) && in_file(PHONE, 10));

    /* the phone pairs again: the old keys go only when the new ones are there */
    join(PHONE); assert(ask(true) && !s_has[0] && in_file(PHONE, 10));
    leave(); assert(in_ram(PHONE, 10) && in_file(PHONE, 10));         /* refused or left: as before */
    join(PHONE); assert(ask(true)); done(true, 11);
    assert(!grey() && in_ram(PHONE, 11) && in_file(PHONE, 11));
    leave(); assert(in_ram(PHONE, 11));

    /* another phone, with the code, takes the place */
    join(OTHER); assert(ask(true)); done(true, 20);
    assert(s_up && in_ram(OTHER, 20) && in_file(OTHER, 20));
    leave();

    /* somebody who connects and does nothing is cut, and we are visible again; the code gives the time again */
    join(THIEF); pass(TRUST_MS - 1); assert(s_up);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_PASSKEY_ACTION, .passkey = { 1, { BLE_SM_IOACT_NUMCMP, 123456 } } }, NULL);
    pass(TRUST_MS - 1); assert(s_up);
    int adv = s_adv;
    pass(1); assert(!s_up && s_adv == adv + 1 && in_ram(OTHER, 20));
    pass(TRUST_MS); assert(s_closed == 2);          /* the timer does not outlive the link */

    /* keys of an old version, made without the code: not loaded */
    struct ble_store_value_sec old = { .peer_addr = { 0, { PHONE } }, .ltk = { 5 }, .ltk_present = 1 };
    s_file_len = ov_blebond_pack(s_file, sizeof s_file, sizeof old, &old, 1, &old, 1);
    s_has[0] = s_has[1] = false;
    bond_load(); assert(!s_has[0] && !s_has[1]);
    puts("test_ov_ble: ok");
    return 0;
}
