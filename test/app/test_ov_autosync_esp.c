/* Host test of app/main/ov_autosync_esp.c: which jobs its task does, in which order, and that it stops at every step without
 * keeping the link or counting it as a failure. The jobs themselves are stand-ins. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fake_wifi.h"
#include "agnss.h"
#include "gps.h"
#include "ov_mapdl_esp.h"
#include "ov_net.h"
#include "ov_newver.h"
#include "ov_update.h"
#include "ov_update_sig.h"
#include "utc.h"
#include "wifi_aid.h"

static struct {
    void (*task)(void *);
    bool no_task, no_net, no_download, no_gps, no_card, fix, no_utc;      /* no_utc: only the nRF RTC, until the network time */
    uint32_t copy_age;                    /* 0 = no copy */
    uint32_t checked;                     /* Unix time of the last version check, 0 = never */
    ov_update_check_t answer;             /* to the version check */
    int found;                            /* versions remembered */
    int step, stop_at;                    /* what happens at the stop_at-th step, see stops() */
    enum { RIDE, TAKEN } why;
    char log[16];                         /* T time, D download, V version, A to the receiver, U the time alone, each when it begins */
} f;
static uint32_t s_ticks = 5000;
#define UTC 1798000000u

uint32_t xTaskGetTickCount(void) { return s_ticks; }
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *out)
{
    assert(!f.task && prio < 5);          /* below wifi_aid.c */
    if (f.no_task) return 0;
    f.task = fn;
    return pdPASS;
}
void vTaskDelete(void *t) { assert(!t); }
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = { .version = "0.2.0" }; return &d; }
const char *esp_err_to_name(esp_err_t e) { return ""; }
void gps_get(gps_fix_t *g) { memset(g, 0, sizeof *g); g->valid = f.fix; g->last_rx_ms = s_ticks + 300; }
bool utc_from_network(uint32_t *u) { *u = UTC + s_ticks / 1000; return !f.no_utc; }

#include "../../app/main/ov_autosync_esp.c"

static void tick(void) { ov_autosync_tick(true, true, false); }
static esp_err_t steps(char what, int n, bool (*keep)(void *), void *arg, bool fails)
{
    f.log[strlen(f.log)] = what;
    for (int i = 0; i < n; i++) {
        if (++f.step == f.stop_at) {
            if (f.why == RIDE) ov_autosync_tick(true, true, true);
            else { assert(ov_net_claim(OV_NET_SCAN)); ov_net_reclaim(); ov_autosync_tick(true, true, false); }
        }
        if (!keep(arg)) return ESP_ERR_NOT_FINISHED;
    }
    return fails ? ESP_FAIL : ESP_OK;
}
esp_err_t wifi_aid_ntp(bool (*keep)(void *), void *arg)
{
    assert(!ov_net_lent());               /* borrowed */
    esp_err_t err = steps('T', 3, keep, arg, f.no_net);
    if (err == ESP_OK) f.no_utc = false;
    return err;
}
esp_err_t gps_assist_utc(uint32_t utc) { assert(utc == UTC + s_ticks / 1000); f.log[strlen(f.log)] = 'U'; return ESP_OK; }
bool agnss_copy_age(uint32_t *age) { *age = f.copy_age; return f.copy_age != 0; }
esp_err_t agnss_download(unsigned ms, bool (*keep)(void *), void *arg)
{
    assert(ms <= 5000 && !ov_net_lent());
    esp_err_t err = steps('D', 3, keep, arg, f.no_net || f.no_download);
    if (err == ESP_OK) f.copy_age = 1;
    return err;
}
esp_err_t agnss_apply_cached(uint32_t utc, unsigned *n, uint32_t *until, bool (*keep)(void *), void *arg)
{
    assert(utc == UTC + s_ticks / 1000 && !ov_net_borrow_ok());   /* the link is not kept meanwhile */
    *n = 0;
    *until = utc + 3600;
    if (!f.copy_age) return ESP_ERR_NOT_FOUND;
    return steps('A', 3, keep, arg, f.no_gps);
}

bool ov_mapdl_esp_get_brief(void *ctx, const char *url, uint32_t from, bool (*begin)(void *, bool),
                            bool (*data)(void *, const void *, size_t), void *arg) { assert(false); return false; }
bool ov_update_sig_ok(const void *msg, size_t len, const void *sig, size_t sig_len) { assert(false); return false; }
ov_update_check_t ov_update_check(const ov_mapdl_net_t *net, ov_update_verify_t verify, const char *installed, ov_update_t *out)
{
    const ov_mapdl_esp_brief_t *how = net->ctx;
    assert(net->get == ov_mapdl_esp_get_brief && verify == ov_update_sig_ok && installed);
    assert(how->timeout_ms > 0 && how->timeout_ms <= 5000 && !ov_net_lent());
    memset(out, 0, sizeof *out);
    if (steps('V', 3, how->keep, how->arg, f.no_net) != ESP_OK) return OV_UPDATE_NET;
    if (f.answer == OV_UPDATE_AVAILABLE || f.answer == OV_UPDATE_NONE) strcpy(out->version, "0.3.0");
    return f.answer;
}
bool ov_newver_found(const char *latest, uint32_t utc)
{
    assert(!strcmp(latest, "0.3.0") && utc == (f.no_utc ? 0 : UTC + s_ticks / 1000));
    if (f.no_card) return false;
    f.found++;
    f.checked = utc;
    return true;
}
bool ov_newver_age(uint32_t utc, uint32_t *age)
{
    if (!f.checked || f.checked > utc) return false;
    *age = utc - f.checked;
    return true;
}

static void fresh(void)                   /* as at power-on, linked */
{
    memset(&f, 0, sizeof f);
    memset(&s_auto, 0, sizeof s_auto);
    ov_net_lend();
}
/* one tick, and the task to its end if it made one: what it did */
static const char *run(void)
{
    f.step = 0;
    memset(f.log, 0, sizeof f.log);
    tick();
    if (f.task) {
        void (*t)(void *) = f.task;
        f.task = NULL;
        tick();
        assert(!f.task);                  /* one at a time */
        t(NULL);
        assert(!atomic_load(&s_alive));
    }
    return f.log;
}
#define DOES(what) assert(!strcmp(run(), what))
#define MIN 60000u

static void jobs(void)
{
    fresh();
    DOES("TDVA");
    assert(ov_net_lent());
    DOES("");
    s_ticks += 3600000 - 120000;          /* the end of the block */
    DOES("A");
    s_ticks += 24 * 60 * MIN;
    f.copy_age = 24 * 3600;
    DOES("TDVA");

    fresh(); f.fix = true;                /* it has its position */
    DOES("TDV");
    fresh(); f.copy_age = 3600;           /* downloaded an hour before the power-on: again 23 hours later */
    DOES("TVA");
    f.fix = true;
    s_ticks += 23 * 60 * MIN - 1;
    DOES("");
    s_ticks++;
    f.copy_age = 24 * 3600;
    DOES("D");
    fresh(); f.copy_age = 3600;           /* no link: the saved copy only */
    assert(ov_net_reclaim());
    DOES("A");
    fresh(); f.copy_age = 3600; f.no_utc = true;        /* the RTC may be wrong: nothing to the receiver before the network time */
    assert(ov_net_reclaim());
    DOES("");
    ov_net_lend();
    DOES("TVA");
}

/* the version check alone: the others were done, or fail in their own tests */
static void version(void)
{
    for (int r = OV_UPDATE_AVAILABLE; r <= OV_UPDATE_BAD; r++) {
        bool good = r == OV_UPDATE_AVAILABLE || r == OV_UPDATE_NONE;
        fresh(); f.answer = r;
        DOES("TDVA");
        assert(f.found == good);
        f.fix = true;
        s_ticks += 30 * MIN;
        DOES(good ? "" : "V");            /* no answer, wrong signature: again in 30 minutes, then every 2 hours */
        s_ticks += 120 * MIN - 1; DOES("");
        s_ticks++;                DOES(good ? "" : "V");
    }
    fresh(); f.no_card = true;            /* not remembered: again too */
    DOES("TDVA");
    f.no_card = false; f.fix = true;
    s_ticks += 30 * MIN;
    DOES("V");
    assert(f.found == 1);
    fresh(); f.checked = UTC + s_ticks / 1000 - 3600;   /* an hour before the power-on: again 23 hours later */
    DOES("TDA");
    f.fix = true; f.copy_age = 1;
    s_ticks += 23 * 60 * MIN - 1; DOES("");
    s_ticks++;                    DOES("V");
    fresh(); f.checked = UTC + s_ticks / 1000 + 3600;   /* the clock was ahead: not known */
    DOES("TDVA");
}

static void failures(void)
{
    fresh(); f.no_net = true;             /* no Internet: both again in 30 minutes, not before */
    f.no_utc = true;
    DOES("TDV");
    assert(ov_net_lent());
    s_ticks += 30 * MIN - 1; DOES("");
    s_ticks++;               DOES("TDV");
    fresh(); f.no_download = true;        /* the time but no data and no copy: the time alone */
    f.no_utc = true;
    DOES("TDVU");
    fresh(); f.no_net = true; f.copy_age = 48 * 3600;   /* the old copy goes all the same */
    DOES("TDVA");
    fresh(); f.no_gps = true;             /* the receiver is silent: in 1 minute, without the network */
    DOES("TDVA");
    s_ticks += MIN - 1; DOES("");
    s_ticks++;          DOES("A");
    fresh(); f.no_task = true;            /* no memory: at the next tick */
    DOES("");
    f.no_task = false;
    DOES("TDVA");
}

/* a ride, or a function that wants the radio, at every step: no other step is made, the link is free, nothing is lost */
static void stops(void)
{
    for (int why = RIDE; why <= TAKEN; why++)
        for (int k = 1; k <= 12; k++) {
            fresh(); f.why = why; f.stop_at = k;
            run();
            assert(f.step == k && !ov_net_borrow_ok());
            assert(!strcmp(f.log, k <= 3 ? "T" : k <= 6 ? "TD" : k <= 9 ? "TDV" : "TDVA"));
            if (why == TAKEN) {
                assert(ov_net_reclaim());
                DOES("");                 /* in use */
                ov_net_release(OV_NET_SCAN);
                ov_net_lend();
            } else assert(ov_net_lent());
            f.stop_at = 0;
            DOES(k <= 3 ? "TDVA" : k <= 6 ? "DVA" : k <= 9 ? "VA" : "A");
        }
    fresh();                              /* the link goes away between the tick and the task */
    tick();
    void (*t)(void *) = f.task;
    f.task = NULL;
    assert(ov_net_reclaim());
    t(NULL);
    assert(!strcmp(f.log, "U"));         /* no network step; no copy either */
    fresh();                              /* only the link drops: not a failure, and the copy still goes to the receiver */
    f.copy_age = 48 * 3600;
    ov_net_reclaim();
    DOES("A");
    ov_net_lend();
    DOES("TDV");
}

static void never(void)
{
    fresh();
    ov_autosync_tick(false, true, false);
    ov_autosync_tick(true, false, false);
    ov_autosync_tick(true, true, true);
    assert(!f.task);
}

int main(void)
{
    jobs();
    version();
    failures();
    stops();
    never();
    puts("test_ov_autosync_esp: ok");
    return 0;
}
