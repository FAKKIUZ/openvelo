/* Host test of app/main/ov_netkeep_esp.c with real threads: the tick, its task, a rider who changes the networks and another
 * function that takes the radio over, a job that borrows the link, all at once. The radio here is one plain variable, so that ThreadSanitizer (make tsan)
 * reports two users of it at the same time, or the pauses touched by the tick while the task has them.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "ov_net.h"
#include "ov_conn.h"
#include "fake_wifi.h"

#ifdef OV_TEST_NO_ALIVE   /* negative control: the tick does not see that the task lives */
#undef atomic_load
#define atomic_load(p) ((const volatile void *)(p) != (const volatile void *)&s_alive && atomic_load_explicit(p, memory_order_seq_cst))
#endif
#include "../../app/main/ov_netkeep_esp.c"

#define TICKS 20000         /* at least; then until every case was seen, or MOST */
#define MOST  (TICKS * 100)
static bool s_radio;                                /* on; of whoever has the radio */
static atomic_uint s_clock, s_dice, s_tasks, s_links, s_drops, s_taken, s_handed, s_saves, s_borrowed, s_recalled, s_parked;
static atomic_bool s_quit;

static unsigned dice(unsigned n) { return (atomic_fetch_add(&s_dice, 1) * 2654435761u >> 16) % n; }

uint32_t xTaskGetTickCount(void) { return atomic_load_explicit(&s_clock, memory_order_relaxed); }
void vTaskDelay(unsigned ticks) { atomic_fetch_add_explicit(&s_clock, ticks, memory_order_relaxed); sched_yield(); }
void vTaskDelete(void *task) { assert(!task); }
static void *body(void *fn)
{
    ((void (*)(void *))fn)(NULL);
    atomic_fetch_sub(&s_tasks, 1);
    return NULL;
}
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *out)
{
    pthread_t t;
    if (dice(50) == 0) return 0;                    /* no memory */
    atomic_fetch_add(&s_tasks, 1);
    assert(pthread_create(&t, NULL, body, (void *)fn) == 0 && pthread_detach(t) == 0);
    return pdPASS;
}

/* saved networks */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static ov_wifi_set_t s_saved;
static atomic_uint s_count;
bool ov_wifi_copy(ov_wifi_set_t *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_saved;
    pthread_mutex_unlock(&s_lock);
    return true;
}
unsigned ov_wifi_changes(void) { return atomic_fetch_add(&s_count, 0); }

/* the radio; claims and handing over are the real ones of ov_net.c */
esp_err_t ov_net_keep_on(void)
{
    assert(!s_radio);
    s_radio = true;
    return ESP_OK;
}
esp_err_t ov_net_scan(ov_wifi_seen_t *list, int *count, int max)
{
    assert(s_radio);
    sched_yield();
    ov_wifi_seen_add(list, count, max, "home", -50, false);
    return dice(20) ? ESP_OK : ESP_FAIL;
}
esp_err_t ov_net_sta_join(const char *ssid, const char *pass, unsigned timeout_ms, bool (*keep)(void *arg), void *arg)
{
    assert(s_radio && !strcmp(ssid, "home") && strlen(pass) == 8);
    sched_yield();
    if (!keep(arg) || dice(10) == 0) return ESP_ERR_TIMEOUT;
    atomic_fetch_add(&s_links, 1);
    return ESP_OK;
}
bool ov_net_sta_linked(void)
{
    assert(s_radio);
    if (dice(50)) return true;
    atomic_fetch_add(&s_drops, 1);
    return false;
}
const char *ov_net_sta_ssid(void) { assert(s_radio); return "home"; }
void ov_conn_sta_poll(void) { assert(s_radio); }
void ov_net_keep_end(void)                          /* as in ov_net_esp.c */
{
    for (;;) {
        ov_net_user_t next = ov_net_user();
        if (next == OV_NET_KEEP || next == OV_NET_FREE) break;
        if (ov_net_hand_over(next)) return;
    }
    s_radio = false;
    ov_net_release(OV_NET_KEEP);
}

static void *rider(void *arg)
{
    for (int i = 0; !atomic_load(&s_quit); i++) {
        ov_wifi_set_t set;
        ov_wifi_set_init(&set);
        if (i % 8) assert(ov_wifi_set_add(&set, "home", i % 3 ? "password" : "p4ssw0rd"));
        pthread_mutex_lock(&s_lock);
        s_saved = set;
        pthread_mutex_unlock(&s_lock);
        atomic_fetch_add(&s_count, 1);
        atomic_fetch_add(&s_saves, 1);
        ov_netkeep_woken();
        for (int k = 0; k < 200; k++) sched_yield();
    }
    return arg;
}
static void *other(void *arg)
{
    while (!atomic_load(&s_quit)) {
        for (int k = 0; k < 100; k++) sched_yield();
        if (!ov_net_claim(OV_NET_SCAN)) continue;
        while (ov_net_keeping()) sched_yield();
        atomic_fetch_add(&s_taken, 1);
        if (s_radio) atomic_fetch_add(&s_handed, 1);
        s_radio = true;
        sched_yield();
        if (dice(2) && ov_net_park(OV_NET_SCAN)) { atomic_fetch_add(&s_parked, 1); continue; }   /* left on, as when joined */
        s_radio = false;
        ov_net_release(OV_NET_SCAN);
    }
    return arg;
}

static void *borrower(void *arg)                    /* as ov_autosync_esp.c */
{
    while (!atomic_load(&s_quit)) {
        sched_yield();
        if (!ov_net_borrow()) continue;
        atomic_fetch_add(&s_borrowed, 1);
        for (int k = dice(200); k > 0; k--) {
            assert(s_radio);                        /* on until it is given back, whoever asks for it */
            if (!ov_net_borrow_ok()) { atomic_fetch_add(&s_recalled, 1); break; }
            sched_yield();
        }
        assert(s_radio);
        ov_net_give_back();
    }
    return arg;
}

static bool enough(void) { return s_borrowed > 20 && s_recalled > 2 && s_links > 20 && s_drops > 2 && s_handed > 2 && s_parked > 2 && s_saves > 20; }

int main(void)
{
    pthread_t a, b, c;
    ov_wifi_set_init(&s_saved);
    assert(pthread_create(&a, NULL, rider, NULL) == 0 && pthread_create(&b, NULL, other, NULL) == 0);
    assert(pthread_create(&c, NULL, borrower, NULL) == 0);
    for (int i = 0; i < TICKS || (i < MOST && !enough()); i++) {
        ov_netkeep_tick(true, true, i % 400 >= 380);   /* a ride now and then */
        vTaskDelay(1000);
    }
    atomic_store(&s_quit, true);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    pthread_join(c, NULL);
    do {                                            /* the second time: a radio parked while the task was ending */
        ov_netkeep_tick(true, true, true);
        while (atomic_fetch_add(&s_tasks, 0)) sched_yield();
    } while (ov_net_user() != OV_NET_FREE);
    assert(ov_net_user() == OV_NET_FREE && !ov_net_keeping() && !s_radio);
    printf("ov_netkeep_mt: %u links, %u dropped, %u takeovers (%u with the radio on), %u left on, %u changes, borrowed %u (%u asked back)\n",
           s_links, s_drops, s_taken, s_handed, s_parked, s_saves, s_borrowed, s_recalled);
    assert(enough());
    return 0;
}
