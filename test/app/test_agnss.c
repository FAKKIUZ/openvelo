/* Host test of app/main/agnss.c: when the GPS data is saved, and that both halves stop when told. Fake server and
 * receiver, made-up data. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <utime.h>
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "agnss.h"
#include "epo.h"
#include "gps.h"
#include "ov_store.h"

#undef OV_CACHE_DIR
#define OV_CACHE_DIR TEST_CACHE
#ifndef ESP_ERR_TIMEOUT
#define ESP_ERR_TIMEOUT 0x107
#endif
#ifndef ESP_ERR_INVALID_CRC
#define ESP_ERR_INVALID_CRC 0x109
#endif
#ifndef ESP_ERR_NOT_FINISHED
#define ESP_ERR_NOT_FINISHED 0x10C
#endif

#define GPS_EPOCH 315964800u
#define HOUR0 412000u                                  /* first hour of the made-up archive */
#define UTC (GPS_EPOCH + HOUR0 * 3600u + 3600u)        /* one hour into its first block */
#define GPS_FILE (12 * EPO_GPS_SET_SIZE)
#define ARCHIVE (224 + 4 + 5 * GPS_FILE)

static struct {
    bool offline, cut, bad_status, no_store, open;
    int timeout_ms, reads;
    size_t sent;
    unsigned utcs, records, refuse_at;                 /* the receiver gives no answer from this request on, 0 = never */
    int left;                                          /* keep() says true this many times */
} f;
static uint32_t s_time;
static uint8_t s_archive[ARCHIVE];

/* the server */
typedef struct { const char *url; int (*crt_bundle_attach)(void *); int timeout_ms, buffer_size, buffer_size_tx; } esp_http_client_config_t;
typedef void *esp_http_client_handle_t;
static int esp_crt_bundle_attach(void *c) { return 0; }
static esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    f.timeout_ms = c->timeout_ms; f.open = true; f.sent = 0;
    return &f;
}
static esp_err_t esp_http_client_open(esp_http_client_handle_t c, int n) { return f.offline ? ESP_FAIL : ESP_OK; }
static int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return ARCHIVE; }
static int esp_http_client_get_status_code(esp_http_client_handle_t c) { return f.bad_status ? 500 : 200; }
static int esp_http_client_read(esp_http_client_handle_t c, char *out, int max)
{
    size_t n = ARCHIVE - f.sent;
    if (n > 20000) n = 20000;
    assert(max > 0 && n <= (size_t)max);
    if (f.cut && f.reads >= 2) return 0;
    f.reads++;
    memcpy(out, s_archive + f.sent, n);
    f.sent += n;
    return (int)n;
}
static bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return f.sent == ARCHIVE; }
static void esp_http_client_close(esp_http_client_handle_t c) {}
static void esp_http_client_cleanup(esp_http_client_handle_t c) { f.open = false; }
static inline size_t heap_caps_get_free_size(unsigned c) { return 0; }
static inline size_t heap_caps_get_largest_free_block(unsigned c) { return 0; }

/* the receiver, the card, the clock */
static esp_err_t answer(void) { return f.refuse_at && f.utcs + f.records >= f.refuse_at ? ESP_ERR_TIMEOUT : ESP_OK; }
esp_err_t gps_assist_utc(uint32_t t) { assert(t == s_time); f.utcs++; return answer(); }
esp_err_t gps_assist_epo(const uint8_t r[72]) { assert(epo_record_valid(r)); f.records++; return answer(); }
bool ov_store_dir(const char *dir) { return !f.no_store; }
#define pdMS_TO_TICKS(ms) (ms)
static int s_delays;
void vTaskDelay(unsigned ms) { if (++s_delays == 3) agnss_card_open(); }   /* the reader ends */
static time_t fake_now(void) { return s_time; }
#define time(p) fake_now()

#include "../../app/main/agnss.c"

static bool keep(void *arg) { assert(arg == &f); return f.left-- > 0; }

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static void make_archive(uint32_t hour0)
{
    memset(s_archive, 0, sizeof s_archive);
    s_archive[0] = 6;
    for (int i = 0; i < 6; i++) {
        uint8_t *e = s_archive + 1 + i * 32;
        if (i) snprintf((char *)e, 28, "EPO_GPS_3_%d.DAT", i);
        else strcpy((char *)e, "EPO_BDS_3.DAT");
        put32(e + 28, i ? GPS_FILE : 4);
    }
    put32(s_archive + 216, 1);
    put32(s_archive + 220, 0xaa555aa5);
    for (uint32_t set = 0; set < 60; set++)
        for (uint32_t sv = 0; sv < 32; sv++) {
            uint8_t *r = s_archive + 228 + (set * 32 + sv) * EPO_RECORD_SIZE;
            uint32_t head = (hour0 + set * 6) | (sv + 1) << 24;
            put32(r, head);
            put32(r + 4, set);
            put32(r + 68, head ^ set);
        }
}

static void reset(void) { memset(&f, 0, sizeof f); s_time = UTC; }
static void forget(void) { remove(CACHE); remove(CACHE_OLD); remove(CACHE_TMP); }
static bool saved(void)     /* the copy is the archive of now, and nothing is left behind */
{
    static uint8_t got[ARCHIVE + 1];
    FILE *x = fopen(CACHE_TMP, "rb");
    assert(!x);
    x = fopen(CACHE, "rb");
    if (!x) return false;
    size_t n = fread(got, 1, sizeof got, x);
    fclose(x);
    return n == ARCHIVE && !memcmp(got, s_archive, n);
}

static unsigned s_ok;
static uint32_t s_until;
static esp_err_t by_hand(void) { return agnss_update(&s_ok, &s_until); }
static esp_err_t copy(void) { return agnss_apply_cached(s_time, &s_ok, &s_until, keep, &f); }

static void button(void)
{
    forget(); reset();
    assert(by_hand() == ESP_OK && s_ok == 32 && s_until == UTC + 5 * 3600 && saved() && f.timeout_ms == 15000);

    forget(); reset(); f.refuse_at = 1;                /* silent from the start, or half way: the data is kept all the same */
    assert(by_hand() == ESP_ERR_TIMEOUT && s_ok == 0 && saved());
    forget(); reset(); f.refuse_at = 10;
    assert(by_hand() == ESP_ERR_TIMEOUT && s_ok == 8 && saved());

    reset(); f.offline = true;                         /* no server: the copy */
    assert(by_hand() == ESP_OK && s_ok == 32 && saved());
    forget(); reset(); f.offline = true;
    assert(by_hand() == ESP_FAIL && !f.utcs && !saved());

    reset(); f.no_store = true;                        /* memory not prepared: it goes to the receiver, not saved */
    assert(by_hand() == ESP_OK && s_ok == 32 && !saved());
}

static void halves(void)
{
    forget(); reset(); f.left = 1000;
    assert(agnss_download(5000, keep, &f) == ESP_OK && saved() && !f.utcs && !f.records && f.timeout_ms == 5000);
    reset();
    assert(agnss_download(5000, NULL, NULL) == ESP_OK && saved());   /* over an older copy */
    reset(); f.left = 1000;
    assert(copy() == ESP_OK && s_ok == 32 && f.utcs == 1);
    reset(); f.left = 1000; s_time += 6 * 3600;        /* the next block, from the same copy */
    assert(copy() == ESP_OK && s_until == UTC + 11 * 3600);

    /* bad data never takes the place of a good copy */
    uint8_t good = s_archive[5000];
    s_archive[5000] ^= 1;
    reset();
    assert(agnss_download(5000, NULL, NULL) == ESP_ERR_INVALID_CRC);
    s_archive[5000] = good;
    assert(saved());
    reset(); f.cut = true;        assert(agnss_download(5000, NULL, NULL) == ESP_FAIL && saved());
    reset(); f.bad_status = true; assert(agnss_download(5000, NULL, NULL) == ESP_FAIL && saved());
    reset(); f.offline = true;    assert(agnss_download(5000, NULL, NULL) == ESP_FAIL && saved());
    reset(); f.no_store = true;   assert(agnss_download(5000, NULL, NULL) == ESP_FAIL);   /* not saved is not done */
    reset(); s_time += 30 * 86400; assert(agnss_download(5000, NULL, NULL) == ESP_ERR_NOT_FOUND && saved());
    reset(); s_time = 1000;       assert(agnss_download(5000, NULL, NULL) == ESP_ERR_INVALID_ARG && saved());

    reset(); f.left = 1000; s_time += 30 * 86400;
    assert(copy() == ESP_ERR_NOT_FOUND && !f.utcs);
    forget(); reset(); f.left = 1000;
    assert(copy() == ESP_ERR_NOT_FOUND && !f.utcs);
}

/* told to stop at every point, one at a time */
static void stop(void)
{
    int k = 0;
    forget();
    for (;; k++) {
        reset(); f.left = k;
        esp_err_t err = agnss_download(5000, keep, &f);
        assert(!f.open);
        if (err == ESP_OK) break;
        assert(err == ESP_ERR_NOT_FINISHED && !saved() && f.reads == (k ? k - 1 : 0));
    }
    assert(k > 5 && saved());
    for (k = 0;; k++) {
        reset(); f.left = k;
        esp_err_t err = copy();
        if (err == ESP_OK) break;
        assert(err == ESP_ERR_NOT_FINISHED && f.utcs == (k ? 1u : 0u) && f.records == s_ok && s_ok == (unsigned)(k ? k - 1 : 0));
    }
    assert(k == 33);
    forget();
}

static bool age_is(uint32_t s)
{
    uint32_t age;
    struct utimbuf t = { UTC, UTC };
    if (utime(CACHE, &t) != 0) assert(errno == ENOENT);
    return agnss_copy_age(&age) && age == s;
}

static void age(void)
{
    forget(); reset();
    assert(!age_is(0));                                /* no copy */
    assert(agnss_download(5000, NULL, NULL) == ESP_OK && age_is(0));
    s_time += 90000; assert(age_is(90000));
    s_time = UTC - 1; assert(!age_is(0));              /* the clock was ahead when it was saved, or is not set */
    s_time = 1000;    assert(!age_is(0));
}

/* the card goes to the PC: nothing is read or written until it is back */
static void card(void)
{
    forget(); reset(); f.left = 1000;
    assert(agnss_download(5000, NULL, NULL) == ESP_OK);
    agnss_card_close();
    assert(!s_delays && !age_is(0) && copy() == ESP_ERR_NOT_FOUND && agnss_download(5000, NULL, NULL) == ESP_FAIL);
    assert(by_hand() == ESP_OK && s_ok == 32);         /* what comes from the network still goes to the receiver */
    agnss_card_close();                                /* in use: it waits */
    assert(s_delays == 3);
    agnss_card_open();
    assert(age_is(0) && copy() == ESP_OK);
    forget();
}

int main(void)
{
    make_archive(HOUR0);
    button();
    halves();
    stop();
    age();
    card();
    puts("test_agnss: ok");
    return 0;
}
