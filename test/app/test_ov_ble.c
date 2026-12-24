/* Host test of who may pair (app/main/ov_ble.c) against a fake NimBLE that raises the events in the order of the real one
 * (ble_sm.c of ESP-IDF 5.4.2: pairing complete, keys stored, encryption change). It proves our side, not the radio.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_ble_copy.c"

/* ---- card, screen ---- */
static uint8_t s_file[512], s_prev[512];   /* newest slot, other slot */
static size_t s_file_len, s_prev_len;
static bool s_card = true, s_late;   /* s_late: the save that fails has written, only the check after it failed */
static int s_fail_at;                 /* the n-th save from now fails */
static int s_attr_asked, s_closed;
static bool s_ready = true;
bool ov_store_ready(void) { return s_ready; }
bool ov_store_dir(const char *d) { (void)d; return s_card; }
size_t ov_slot_load(const char *a, const char *b, void *d, size_t n) { (void)a; (void)b; if (s_file_len > n) return 0; memcpy(d, s_file, s_file_len); return s_file_len; }
bool ov_slot_save(const char *a, const char *b, const void *d, size_t n) { (void)a; (void)b; assert(n <= sizeof s_file); bool bad = s_fail_at && --s_fail_at == 0; if (bad && !s_late) { s_prev_len = 0; return false; } memcpy(s_prev, s_file, s_file_len); s_prev_len = s_file_len; memcpy(s_file, d, n); s_file_len = n; return !bad; }
static int s_shown, s_named;
static char s_shown_name[OV_NOTIFY_APP_MAX];   /* of the last notification */
void ui_notify_push(const ov_notify_t *n) { memcpy(s_shown_name, n->name, sizeof s_shown_name); s_shown++; }
void ui_notify_app_name(const char *a, const char *n) { assert(!strcmp(a, "a") && !strcmp(n, "App")); s_named++; }
size_t ov_notify_clean(char *d, size_t cap, const char *s, size_t max) { (void)max; return (size_t)snprintf(d, cap, "%s", s); }
bool ui_notify_wire(const uint8_t *r, size_t n) { (void)r; (void)n; return true; }
void ui_show_pair(uint32_t c, void (*a)(bool)) { (void)c; (void)a; }
void ui_pair_close(void) {}
bool ov_notify_make(ov_notify_t *n, uint32_t id, const char *a, const char *t, const char *x) { memset(n, 0, sizeof *n); (void)id; (void)a; (void)t; (void)x; return true; }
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
static bool s_adv_on, s_stuck, s_no_term;
int ble_gap_conn_find(uint16_t c, struct ble_gap_conn_desc *o) { (void)c; if (!s_up) return BLE_HS_ENOENT; *o = s_link; return 0; }
int ble_gap_adv_start(uint8_t o, const ble_addr_t *d, int32_t ms, const struct ble_gap_adv_params *p, int (*cb)(struct ble_gap_event *, void *), void *a)
{ (void)o; (void)d; (void)ms; (void)p; (void)cb; (void)a; s_adv++; s_adv_on = true; return 0; }
int ble_gap_adv_stop(void) { s_adv_on = false; return 0; }
static uint16_t s_mtu = 185;
uint16_t ble_att_mtu(uint16_t c) { (void)c; return s_mtu; }
static int s_write_rc, s_asked_uid;   /* last request to the Control Point */
static ble_gatt_attr_fn *s_wrote;
static void *s_wrote_arg;
int ble_gattc_write_flat(uint16_t c, uint16_t h, const void *d, uint16_t n, ble_gatt_attr_fn *cb, void *a)
{ (void)c; (void)h; (void)n; if (s_write_rc) return s_write_rc; s_asked_uid = ((const uint8_t *)d)[1]; s_wrote = cb; s_wrote_arg = a; s_attr_asked++; return 0; }
int ble_sm_inject_io(uint16_t c, struct ble_sm_io *io) { (void)c; (void)io; return 0; }
static void leave(void)
{
    if (!s_up) return;
    s_up = false;
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_DISCONNECT }, NULL);
}
static bool s_term;   /* the disconnection comes after the event that asked for it */
int ble_gap_terminate(uint16_t c, uint8_t r) { (void)c; (void)r; if (!s_up) return BLE_HS_ENOTCONN; if (s_no_term) return BLE_HS_ETIMEOUT; if (s_term) return BLE_HS_EALREADY; s_term = true; s_closed++; return 0; }
static void settle(void) { if (s_term) { s_term = false; leave(); } }

int ble_store_util_bonded_peers(ble_addr_t *o, int *n, int max) { assert(max > 0); *n = s_has[0]; if (*n) o[0] = s_ram[0].peer_addr; return 0; }
int ble_gap_unpair(const ble_addr_t *a)   /* the phone gave an identity key */
{
    assert(!s_up);
    if (s_adv_on || s_stuck) return BLE_HS_EBUSY;
    return ble_store_util_delete_peer(a);
}

static void join(uint8_t who)
{
    s_adv_on = false;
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
static bool empty(const uint8_t *f, size_t len)
{
    secs_t a, b;
    return ov_blebond_unpack(f, len, sizeof(struct ble_store_value_sec), a.rec, &a.n, b.rec, &b.n) && a.n == 0 && b.n == 0;
}
static bool forgotten(void)   /* nowhere: RAM, both slots; and visible again */
{
    return !s_has[0] && !s_has[1] && empty(s_file, s_file_len) && empty(s_prev, s_prev_len) && ov_ble_phone() == OV_BT_PHONE_NONE &&
           ov_ble_forget_state() == OV_BT_FORGET_DONE && !s_up;
}
static bool grey(void) { return ov_conn_bt(true) == OV_CONN_IDLE; }
static void pass(uint32_t ms)
{
    if (s_trust_timer.on && s_trust_timer.left <= ms) { s_trust_timer.on = false; s_trust_timer.ev.fn(&s_trust_timer.ev); settle(); }
    else if (s_trust_timer.on) s_trust_timer.left -= ms;
}
static void notified(uint8_t uid)
{
    struct os_mbuf m = { .data = { 0, 0, 0, 0, uid }, .len = 8 };
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_NOTIFY_RX, .notify_rx = { &m, 20 } }, NULL);
}
static void notification(void) { notified(1); }
static void wrote(uint16_t status) { s_wrote(1, &(struct ble_gatt_error){ status }, NULL, s_wrote_arg); }
static void answer(uint8_t uid, int from, int to)   /* bytes from..to of the answer (17 in all) */
{
    const uint8_t r[17] = { 0, uid, 0, 0, 0, 0, 1, 0, 'a', 1, 1, 0, 't', 3, 1, 0, 'x' };
    struct os_mbuf m = { .len = (uint16_t)(to - from) };
    memcpy(m.data, r + from, m.len);
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_NOTIFY_RX, .notify_rx = { &m, 22 } }, NULL);
}
static void name_answer(void)
{
    struct os_mbuf m = { .data = { 1, 'a', 0, 0, 3, 0, 'A', 'p', 'p' }, .len = 9 };
    gap_event(&(struct ble_gap_event){ .type = BLE_GAP_EVENT_NOTIFY_RX, .notify_rx = { &m, 22 } }, NULL);
}
static void silence(void) { assert(s_ancs_timer.on && s_ancs_timer.left == ANCS_MS); s_ancs_timer.on = false; s_ancs_timer.ev.fn(&s_ancs_timer.ev); }

/* the phone is connected: one request at a time, whatever happens to it */
static void requests(void)
{
    int asked = s_attr_asked;
    s.h_ns = 20; s.h_ds = 22;
    notified(1); notified(2); notified(3); notified(4); notified(5);
    assert(s_attr_asked == asked + 1 && s_asked_uid == 1);
    wrote(0); answer(1, 0, 9); assert(s_shown == 0);
    answer(1, 9, 17); assert(s_shown == 1 && s_asked_uid == 2);       /* the answer was not lost, the next one goes */
    s_ancs_timer.ev.fn(&s_ancs_timer.ev); assert(s_asked_uid == 2);   /* the time of the first ended just as its answer came: not for this one */
    wrote(0xA2); assert(s_asked_uid == 3);                            /* gone from the phone */
    silence(); assert(s_asked_uid == 4);
    answer(4, 0, 17); assert(s_shown == 2 && s_asked_uid == 4);
    wrote(0); assert(s_asked_uid == 5);
    void *old = s_wrote_arg;
    s_write_rc = BLE_HS_EBUSY; wrote(0xA2); notified(6); s_write_rc = 0;   /* not sent: nothing stays blocked */
    assert(!s.ancs.busy && !s_ancs_timer.on);
    notified(7); assert(s_asked_uid == 7);
    notified(8); leave();
    assert(!s_ancs_timer.on && !s.ancs.busy && !s.ancs.count && s_attr_asked == asked + 6);
    s_wrote_arg = old; wrote(7); assert(s_attr_asked == asked + 6);   /* results that come after the phone left */
}

/* the name of the app: asked after the notification is shown, once for each connection, only if the link takes the command */
static void names(void)
{
    for (int i = 0; i < 2; i++) {
        join(1); restored(); s.h_ns = 20; s.h_ds = 22;
        int asked = s_attr_asked, shown = s_shown, came = s_named;
        s_mtu = 6;
        notified(1); wrote(0); answer(1, 0, 17);
        assert(s_shown == shown + 1 && s_attr_asked == asked + 1);
        s_mtu = 185;
        notified(2); wrote(0); answer(2, 0, 17);
        assert(s_shown == shown + 2 && s_attr_asked == asked + 3 && s_asked_uid == 'a');
        assert(!s_shown_name[0] && s_named == came);
        wrote(0); name_answer();
        assert(s_named == came + 1 && !s.ancs.busy && !s_ancs_timer.on && s_shown == shown + 2);
        notified(3); wrote(0); answer(3, 0, 17);
        assert(s_shown == shown + 3 && !strcmp(s_shown_name, "App") && s_named == came + 1 && s_attr_asked == asked + 4 && !s.ancs.busy);
        leave();
    }
}

int main(void)
{
    enum { PHONE = 1, OTHER = 2, THIEF = 9 };
    assert(ov_ble_phone() == OV_BT_PHONE_UNKNOWN);
    assert(ov_ble_start() == 0 && ov_ble_phone() == OV_BT_PHONE_NONE);

    /* first pairing with the code; the phone comes back; its notifications are read */
    join(PHONE); assert(grey() && ask(true)); done(true, 10);
    assert(s_up && !grey() && in_ram(PHONE, 10) && in_file(PHONE, 10));
    s.h_ns = 20;
    notification(); assert(s_attr_asked == 1);
    pass(10 * TRUST_MS); assert(s_up);              /* a trusted phone is never cut */
    leave(); assert(grey());
    join(PHONE); restored(); assert(s_up && !grey());
    int before = s_attr_asked;
    requests(); names(); s_attr_asked = before;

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

    /* forget the phone: not connected, then connected; it stays forgotten after a restart and can pair again */
    assert(ov_ble_phone() == OV_BT_PHONE_PAIRED && s_adv_on);
    ov_ble_forget(); assert(forgotten() && s_adv_on);
    ov_ble_forget(); assert(forgotten() && s_adv_on);                 /* nothing to forget */
    bond_load(); assert(!s_has[0] && !s_has[1]);
    join(PHONE); assert(ask(true)); done(true, 12);
    assert(ov_ble_phone() == OV_BT_PHONE_LINKED && in_file(PHONE, 12));
    ov_ble_forget(); assert(ov_ble_forget_state() == OV_BT_FORGET_BUSY && s_up);
    ov_ble_forget(); settle(); assert(forgotten() && s_adv_on && grey());

    /* while the stored phone pairs again: neither the old keys nor the new ones come back */
    join(PHONE); assert(ask(true)); done(true, 13); leave();
    join(PHONE); assert(ask(true) && ov_ble_phone() == OV_BT_PHONE_PAIRED);
    ov_ble_forget(); done(true, 14); assert(forgotten() && s_adv_on);

    /* the card does not answer or does not write: the phone stays, even connected */
    join(PHONE); assert(ask(true)); done(true, 15);
    s_card = false; ov_ble_forget(); settle();
    assert(ov_ble_forget_state() == OV_BT_FORGET_FAILED && s_up && in_ram(PHONE, 15) && in_file(PHONE, 15));
    s_card = true;
    for (int i = 0; i < 4; i++) {   /* first or second slot, not written or written and not confirmed */
        s_fail_at = 1 + i % 2; s_late = i >= 2;
        ov_ble_forget(); settle();
        assert(!s_fail_at && ov_ble_forget_state() == OV_BT_FORGET_FAILED && s_up && in_ram(PHONE, 15) && in_file(PHONE, 15));
    }

    /* the link cannot be closed: still paired and connected; the same while it pairs again, the old keys are kept */
    s_no_term = true; ov_ble_forget();
    assert(ov_ble_forget_state() == OV_BT_FORGET_FAILED && ov_ble_phone() == OV_BT_PHONE_LINKED && in_ram(PHONE, 15) && in_file(PHONE, 15));
    leave(); join(PHONE); assert(ask(true)); ov_ble_forget();
    assert(ov_ble_forget_state() == OV_BT_FORGET_FAILED && in_file(PHONE, 15));
    leave(); assert(in_ram(PHONE, 15));
    s_no_term = false;
    join(PHONE); restored();

    /* the stack does not delete: the phone is still known, in RAM and in the file */
    leave(); s_stuck = true; ov_ble_forget();
    assert(ov_ble_forget_state() == OV_BT_FORGET_FAILED && in_ram(PHONE, 15) && in_file(PHONE, 15) && s_adv_on);
    s_stuck = false;

    /* switched off while the link goes down: forgotten, and not visible */
    join(PHONE); restored(); ov_ble_forget(); s.running = false; s_adv_on = false; settle();
    assert(forgotten() && !s_adv_on);
    s.running = true;

    /* the card is not ready when the keys are read: not known, until a phone pairs or is forgotten */
    s_ready = false; bond_load(); assert(ov_ble_phone() == OV_BT_PHONE_UNKNOWN);
    join(PHONE); assert(ask(true)); done(true, 16); leave(); assert(ov_ble_phone() == OV_BT_PHONE_PAIRED);
    ov_ble_forget(); assert(forgotten());
    s_ready = true;

    /* keys of an old version, made without the code: not loaded */
    struct ble_store_value_sec old = { .peer_addr = { 0, { PHONE } }, .ltk = { 5 }, .ltk_present = 1 };
    s_file_len = ov_blebond_pack(s_file, sizeof s_file, sizeof old, &old, 1, &old, 1);
    s_has[0] = s_has[1] = false;
    bond_load(); assert(!s_has[0] && !s_has[1]);
    puts("test_ov_ble: ok");
    return 0;
}
