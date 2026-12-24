/* Stand-in for the parts of NimBLE, FreeRTOS, ui.h and ov_store.h that app/main/ov_ble.c uses, for test_ov_ble.c. Only what
 * the test needs behaves; names and field names are those of the real API (written from its use, no code copied).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ov_notify.h"

/* FreeRTOS, heap, card, screen */
#define pdMS_TO_TICKS(ms) (ms)
#define MALLOC_CAP_INTERNAL 1u
#define MALLOC_CAP_SPIRAM 2u
#define OV_ROOT "/openvelo"
typedef int esp_err_t;
static inline void vTaskDelay(int t) { (void)t; }
static inline unsigned uxTaskGetStackHighWaterMark(void *t) { (void)t; return 0; }
static inline void *heap_caps_calloc(size_t n, size_t size, unsigned c) { (void)c; static uint8_t mem[8192]; return n * size <= sizeof mem ? memset(mem, 0, n * size) : NULL; }   /* asked once */
static inline size_t heap_caps_get_free_size(unsigned c) { (void)c; return 0; }
static inline size_t heap_caps_get_minimum_free_size(unsigned c) { (void)c; return 0; }
static inline size_t heap_caps_get_largest_free_block(unsigned c) { (void)c; return 0; }
bool ov_store_ready(void);
bool ov_store_dir(const char *dir);
void ui_notify_push(const ov_notify_t *n);
void ui_notify_app_name(const char *app, const char *name);
bool ui_notify_wire(const uint8_t *rec, size_t len);
void ui_show_pair(uint32_t code, void (*answer)(bool match));
void ui_pair_close(void);

/* codes */
enum { BLE_HS_EALREADY = 2, BLE_HS_ENOENT = 5, BLE_HS_ENOTCONN = 7, BLE_HS_ETIMEOUT = 13, BLE_HS_EDONE = 14, BLE_HS_EBUSY = 15, BLE_HS_EAUTHEN = 23, BLE_HS_ESTORE_CAP = 27 };
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_HS_FOREVER INT32_MAX
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_ATT_ERR_UNLIKELY 1
#define BLE_ATT_ERR_INSUFFICIENT_RES 2
#define BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN 3
enum { BLE_GAP_REPEAT_PAIRING_RETRY = 1, BLE_GAP_REPEAT_PAIRING_IGNORE = 2 };
enum { BLE_GAP_EVENT_CONNECT, BLE_GAP_EVENT_DISCONNECT, BLE_GAP_EVENT_PASSKEY_ACTION, BLE_GAP_EVENT_ENC_CHANGE, BLE_GAP_EVENT_REPEAT_PAIRING,
       BLE_GAP_EVENT_ADV_COMPLETE, BLE_GAP_EVENT_NOTIFY_RX, BLE_GAP_EVENT_PARING_COMPLETE };
enum { BLE_SM_IOACT_NONE, BLE_SM_IOACT_NUMCMP };
enum { BLE_STORE_OBJ_TYPE_OUR_SEC = 1, BLE_STORE_OBJ_TYPE_PEER_SEC, BLE_STORE_OBJ_TYPE_CCCD };
enum { BLE_HS_IO_DISPLAY_YESNO = 1 };
#define BLE_SM_PAIR_KEY_DIST_ENC 1
#define BLE_SM_PAIR_KEY_DIST_ID 2
#define BLE_HS_ADV_F_DISC_GEN 2
#define BLE_HS_ADV_F_BREDR_UNSUP 4
#define BLE_GAP_CONN_MODE_UND 2
#define BLE_GAP_DISC_MODE_GEN 2
#define BLE_OWN_ADDR_PUBLIC 0

/* event queue and timer */
struct ble_npl_event { void (*fn)(struct ble_npl_event *); };
struct ble_npl_callout { struct ble_npl_event ev; uint32_t left; bool on; };
struct ble_npl_eventq { int unused; };
static inline struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { static struct ble_npl_eventq q; return &q; }
static inline void ble_npl_event_init(struct ble_npl_event *e, void (*fn)(struct ble_npl_event *), void *a) { (void)a; e->fn = fn; }
static inline void ble_npl_eventq_put(struct ble_npl_eventq *q, struct ble_npl_event *e) { (void)q; e->fn(e); }
static inline int ble_npl_callout_init(struct ble_npl_callout *c, struct ble_npl_eventq *q, void (*fn)(struct ble_npl_event *), void *a) { (void)q; (void)a; c->ev.fn = fn; c->on = false; return 0; }
static inline uint32_t ble_npl_time_ms_to_ticks32(uint32_t ms) { return ms; }
static inline int ble_npl_callout_reset(struct ble_npl_callout *c, uint32_t t) { c->left = t; c->on = true; return 0; }
static inline bool ble_npl_callout_is_active(struct ble_npl_callout *c) { return c->on; }
static inline void ble_npl_callout_stop(struct ble_npl_callout *c) { c->on = false; }
static inline int nimble_port_init(void) { return 0; }
static inline void nimble_port_run(void) {}
static inline void nimble_port_freertos_deinit(void) {}
static inline void nimble_port_freertos_init(void (*task)(void *)) { (void)task; }

/* UUIDs and buffers */
typedef struct { int type; } ble_uuid_t;
typedef struct { ble_uuid_t u; uint8_t value[16]; } ble_uuid128_t;
typedef union { ble_uuid_t u; ble_uuid128_t u128; } ble_uuid_any_t;
#define BLE_UUID128_INIT(...) { .value = { __VA_ARGS__ } }
static inline int ble_uuid_cmp(const ble_uuid_t *a, const ble_uuid_t *b) { return memcmp(a, b, sizeof(ble_uuid128_t)); }
struct os_mbuf { uint8_t data[64]; uint16_t len; };
#define OS_MBUF_PKTLEN(m) ((m)->len)
static inline int os_mbuf_copydata(const struct os_mbuf *m, int off, int len, void *out) { memcpy(out, m->data + off, (size_t)len); return 0; }
static inline int os_mbuf_append(struct os_mbuf *m, const void *p, uint16_t n) { (void)m; (void)p; (void)n; return 0; }

/* key store */
typedef struct { uint8_t type, val[6]; } ble_addr_t;
struct ble_store_value_sec { ble_addr_t peer_addr; uint8_t ltk[16]; uint8_t ltk_present : 1; unsigned authenticated : 1; };
struct ble_store_key_sec { ble_addr_t peer_addr; };
union ble_store_value { struct ble_store_value_sec sec; };
union ble_store_key { struct ble_store_key_sec sec; };
struct ble_store_status_event;
int ble_store_iterate(int type, int (*cb)(int, union ble_store_value *, void *), void *cookie);
int ble_store_write_our_sec(const struct ble_store_value_sec *v);
int ble_store_write_peer_sec(const struct ble_store_value_sec *v);
int ble_store_util_delete_peer(const ble_addr_t *a);
int ble_store_util_bonded_peers(ble_addr_t *out, int *n, int max);
static inline int ble_store_util_status_rr(struct ble_store_status_event *e, void *a) { (void)e; (void)a; return 0; }

/* host */
extern struct ble_hs_cfg {
    int (*store_write_cb)(int, const union ble_store_value *);
    int (*store_delete_cb)(int, const union ble_store_key *);
    int (*store_status_cb)(struct ble_store_status_event *, void *);
    void (*reset_cb)(int);
    void (*sync_cb)(void);
    uint8_t sm_io_cap, sm_our_key_dist, sm_their_key_dist;
    unsigned sm_bonding : 1, sm_sc : 1, sm_mitm : 1;
} ble_hs_cfg;
struct ble_sm_io { uint8_t action; uint8_t numcmp_accept; };
int ble_sm_inject_io(uint16_t conn, struct ble_sm_io *io);
static inline int ble_hs_synced(void) { return 1; }
static inline int ble_hs_util_ensure_addr(int p) { (void)p; return 0; }

/* GAP */
struct ble_gap_conn_desc { ble_addr_t peer_id_addr; struct { unsigned encrypted : 1, authenticated : 1, bonded : 1; } sec_state; };
struct ble_gap_event {
    uint8_t type;
    union {
        struct { int status; uint16_t conn_handle; } connect;
        struct { int reason; } disconnect;
        struct { uint16_t conn_handle; struct { uint8_t action; uint32_t numcmp; } params; } passkey;
        struct { int status; uint16_t conn_handle; } enc_change, pairing_complete;
        struct { uint16_t conn_handle; uint8_t new_authenticated : 1; } repeat_pairing;
        struct { struct os_mbuf *om; uint16_t attr_handle; } notify_rx;
    };
};
struct ble_hs_adv_fields { uint8_t flags; const uint8_t *name; uint8_t name_len; unsigned name_is_complete : 1, uuids128_is_complete : 1;
                           const ble_uuid128_t *sol_uuids128, *uuids128; uint8_t sol_num_uuids128, num_uuids128; };
struct ble_gap_adv_params { uint8_t conn_mode, disc_mode; };
int ble_gap_conn_find(uint16_t conn, struct ble_gap_conn_desc *out);
int ble_gap_terminate(uint16_t conn, uint8_t reason);
int ble_gap_adv_start(uint8_t own, const ble_addr_t *direct, int32_t ms, const struct ble_gap_adv_params *p, int (*cb)(struct ble_gap_event *, void *), void *arg);
int ble_gap_adv_stop(void);
int ble_gap_unpair(const ble_addr_t *peer);
static inline int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *f) { (void)f; return 0; }
static inline int ble_gap_adv_rsp_set_fields(const struct ble_hs_adv_fields *f) { (void)f; return 0; }
static inline int ble_gap_security_initiate(uint16_t conn) { (void)conn; return 0; }

/* GATT */
struct ble_gatt_error { uint16_t status; };
struct ble_gatt_attr { uint16_t handle; };
struct ble_gatt_svc { uint16_t start_handle, end_handle; };
struct ble_gatt_chr { uint16_t val_handle; ble_uuid_any_t uuid; };
struct ble_gatt_access_ctxt { uint8_t op; struct os_mbuf *om; };
enum { BLE_GATT_ACCESS_OP_READ_CHR, BLE_GATT_ACCESS_OP_WRITE_CHR };
enum { BLE_GATT_SVC_TYPE_PRIMARY = 1 };
enum { BLE_GATT_CHR_F_READ = 1, BLE_GATT_CHR_F_WRITE = 2, BLE_GATT_CHR_F_READ_ENC = 4, BLE_GATT_CHR_F_READ_AUTHEN = 8, BLE_GATT_CHR_F_WRITE_ENC = 16, BLE_GATT_CHR_F_WRITE_AUTHEN = 32 };
struct ble_gatt_chr_def { const ble_uuid_t *uuid; int (*access_cb)(uint16_t, uint16_t, struct ble_gatt_access_ctxt *, void *); uint16_t flags; };
struct ble_gatt_svc_def { uint8_t type; const ble_uuid_t *uuid; const struct ble_gatt_chr_def *characteristics; };
typedef int ble_gatt_attr_fn(uint16_t, const struct ble_gatt_error *, struct ble_gatt_attr *, void *);
uint16_t ble_att_mtu(uint16_t conn);
int ble_gattc_write_flat(uint16_t conn, uint16_t h, const void *d, uint16_t n, ble_gatt_attr_fn *cb, void *arg);
static inline int ble_gattc_disc_svc_by_uuid(uint16_t c, const ble_uuid_t *u, int (*cb)(uint16_t, const struct ble_gatt_error *, const struct ble_gatt_svc *, void *), void *a) { (void)c; (void)u; (void)cb; (void)a; return 0; }
static inline int ble_gattc_disc_all_chrs(uint16_t c, uint16_t s, uint16_t e, int (*cb)(uint16_t, const struct ble_gatt_error *, const struct ble_gatt_chr *, void *), void *a) { (void)c; (void)s; (void)e; (void)cb; (void)a; return 0; }
static inline int ble_gatts_count_cfg(const struct ble_gatt_svc_def *d) { (void)d; return 0; }
static inline int ble_gatts_add_svcs(const struct ble_gatt_svc_def *d) { (void)d; return 0; }
static inline void ble_svc_gap_init(void) {}
static inline void ble_svc_gatt_init(void) {}
static inline int ble_svc_gap_device_name_set(const char *n) { (void)n; return 0; }
