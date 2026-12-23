/* Host test of app/main/ov_newver.c (included, to power it on again) against a card in memory: a version is announced
 * once, the mark stays until it is installed. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "ov_newver.c"

#define UTC 1798000000u
static uint8_t s_card[64];
static size_t s_len;
static bool s_ready = true, s_broken, s_full;
static int s_saves, s_loads;
static int64_t s_us;
int64_t esp_timer_get_time(void) { return s_us; }
static void (*s_during)(void);   /* another task, while this one is writing */

size_t ov_store_load_checked(const char *name, void *data, size_t size, bool *failed)
{
    assert(!strcmp(name, "newver"));
    s_loads++;
    *failed = !s_ready || s_broken;
    if (*failed || s_len > size) return 0;
    memcpy(data, s_card, s_len);
    return s_len;
}
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
bool ov_store_save_cache(const char *name, const void *data, size_t len)
{
    assert(!strcmp(name, "newver") && len <= sizeof s_card);
    pthread_mutex_lock(&s_lock);
    void (*f)(void) = s_during;
    s_during = NULL;
    pthread_mutex_unlock(&s_lock);
    if (f) f();
    if (!s_ready || s_full) return false;
    pthread_mutex_lock(&s_lock);
    memcpy(s_card, data, s_len = len);
    s_saves++;
    pthread_mutex_unlock(&s_lock);
    return true;
}

static void power_on(void) { memset(&s, 0xA5, sizeof s); s_loaded = false; s_retry_at = 0; }
static void new_card(void) { s_len = 0; power_on(); }

static char v[OV_NEWVER_LEN];
static uint32_t age;

static void once(void)
{
    new_card();
    assert(!ov_newver_available("0.2.0", v) && !v[0] && !ov_newver_take("0.2.0", v) && !ov_newver_age(UTC, &age));
    assert(ov_newver_found("0.2.0", UTC));                 /* the installed one */
    assert(!ov_newver_available("0.2.0", v) && !ov_newver_take("0.2.0", v));
    assert(ov_newver_found("0.3.0", UTC));
    assert(ov_newver_available("0.2.0", v) && !strcmp(v, "0.3.0"));
    v[0] = 0;
    assert(ov_newver_take("0.2.0", v) && !strcmp(v, "0.3.0") && !ov_newver_take("0.2.0", v) && !v[0]);
    power_on();
    assert(!ov_newver_take("0.2.0", v) && ov_newver_available("0.2.0", v));
    assert(ov_newver_found("0.3.0", UTC + 86400) && !ov_newver_take("0.2.0", v));
    assert(ov_newver_found("0.10.0", UTC) && ov_newver_take("0.2.0", v) && !strcmp(v, "0.10.0"));
    assert(ov_newver_found("0.2.0", UTC));                 /* 0.10.0 withdrawn: the mark goes */
    assert(!ov_newver_available("0.2.0", v) && !ov_newver_take("0.2.0", v));
    assert(ov_newver_found("0.3.0", UTC));                 /* lower than the one told, but news */
    assert(ov_newver_take("0.2.0", v) && !strcmp(v, "0.3.0") && !ov_newver_take("0.2.0", v));
    power_on();
    assert(!ov_newver_available("0.3.0", v) && !ov_newver_available("0.4.0", v));   /* installed */
}

static void when(void)
{
    new_card();
    assert(ov_newver_found("0.3.0", 0) && !ov_newver_age(UTC, &age));
    assert(ov_newver_found("0.3.0", UTC) && ov_newver_age(UTC, &age) && age == 0);
    assert(ov_newver_found("0.3.0", 0));                   /* time not known: the last one stays */
    power_on();
    assert(ov_newver_age(UTC + 3600, &age) && age == 3600);
    assert(!ov_newver_age(UTC - 1, &age) && !ov_newver_age(0, &age));
}

/* the same answer, asked again by hand, does not wear the card */
static void writes(void)
{
    new_card();
    assert(ov_newver_found("0.3.0", UTC));
    int saves = s_saves;
    assert(ov_newver_found("0.3.0", UTC + 3599) && ov_newver_found("0.3.0", 0) && s_saves == saves);
    assert(ov_newver_age(UTC + 3599, &age) && age == 3599);
    assert(ov_newver_found("0.3.0", UTC + 3600) && s_saves == saves + 1);
    assert(ov_newver_found("0.3.0", UTC) && s_saves == saves + 2);          /* the clock was ahead */
    assert(ov_newver_found("0.4.0", UTC) && s_saves == saves + 3);
}

static void bad(void)
{
    new_card();
    const char *const no[] = { "", "0.3", "v0.3.0", "0.3.0-rc1", "1000.0.0", "0.3.0.0" };
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) assert(!ov_newver_found(no[i], UTC));
    assert(s_len == 0 && ov_newver_found("999.999.999", UTC) && ov_newver_available("0.2.0", v) && !strcmp(v, "999.999.999"));
    /* what is on the card is not ours or is damaged: as if there were nothing */
    state_t t = { .format = FORMAT, .checked = UTC, .latest = "0.3.0", .told = "" };
    memcpy(s_card, &t, s_len = sizeof t);
    power_on(); assert(ov_newver_available("0.2.0", v));
    s_len = sizeof t - 1; power_on(); assert(!ov_newver_available("0.2.0", v));
    s_len = sizeof t;
    t.format = FORMAT + 1; memcpy(s_card, &t, sizeof t); power_on(); assert(!ov_newver_available("0.2.0", v));
    t.format = FORMAT; memset(t.latest, '1', sizeof t.latest); memcpy(s_card, &t, sizeof t); power_on(); assert(!ov_newver_available("0.2.0", v));
    strcpy(t.latest, "0.3.0"); strcpy(t.told, "x"); memcpy(s_card, &t, sizeof t); power_on(); assert(!ov_newver_available("0.2.0", v));
}

static void card(void)
{
    new_card();
    assert(ov_newver_found("0.3.0", UTC) && ov_newver_take("0.2.0", v));
    int saves = s_saves;
    power_on();
    s_ready = false;                                       /* not there yet: nothing known, nothing written */
    assert(!ov_newver_found("0.4.0", UTC) && !ov_newver_available("0.2.0", v) && !ov_newver_take("0.2.0", v) && !ov_newver_age(UTC, &age));
    s_ready = s_broken = true;
    assert(!ov_newver_found("0.4.0", UTC) && s_saves == saves);
    s_broken = false;
    int loads = s_loads;
    s_us += RETRY_US - 1;                                  /* the screen does not read the card at every look */
    assert(!ov_newver_available("0.2.0", v) && !ov_newver_take("0.2.0", v) && s_loads == loads);
    s_us++;
    assert(ov_newver_available("0.2.0", v) && s_loads == loads + 1 && !strcmp(v, "0.3.0") && !ov_newver_take("0.2.0", v));
    s_full = true;                                         /* not saved: still once until the restart */
    assert(ov_newver_found("0.4.0", UTC) && ov_newver_take("0.2.0", v) && !ov_newver_take("0.2.0", v));
    s_full = false;
    power_on();
    assert(ov_newver_available("0.2.0", v) && !strcmp(v, "0.3.0"));
}

/* the wait is for the screen only: the check still reaches the card, and what it finds is seen at once */
static void found_meanwhile(void)
{
    new_card();
    s_ready = false;
    assert(!ov_newver_available("0.2.0", v));
    s_ready = true;
    assert(!ov_newver_available("0.2.0", v));
    assert(ov_newver_found("0.3.0", UTC) && ov_newver_take("0.2.0", v) && !strcmp(v, "0.3.0"));
}

/* the screen announces the version while the other task is still writing: the card ends with both */
static void screen(void) { char w[OV_NEWVER_LEN]; assert(ov_newver_take("0.2.0", w)); }
static void together(void)
{
    new_card();
    s_during = screen;
    assert(ov_newver_found("0.3.0", UTC));
    power_on();
    assert(ov_newver_available("0.2.0", v) && !ov_newver_take("0.2.0", v));
}

static void *checks(void *arg)
{
    for (int i = 0; i < 20000; i++) assert(ov_newver_found(i & 1 ? "0.3.0" : "111.111.111", UTC + (uint32_t)i));
    return arg;
}
static void threads(void)
{
    new_card();
    pthread_t t;
    assert(!pthread_create(&t, NULL, checks, NULL));
    for (int i = 0; i < 20000; i++) {
        char w[OV_NEWVER_LEN];
        if (ov_newver_available("0.2.0", w)) assert(!strcmp(w, "0.3.0") || !strcmp(w, "111.111.111"));
        ov_newver_take("0.2.0", w);
    }
    pthread_join(t, NULL);
    assert(!memcmp(s_card, &s, sizeof s));
}

int main(void)
{
    once();
    when();
    writes();
    bad();
    card();
    found_meanwhile();
    together();
    threads();
    puts("ov_newver: all passed");
    return 0;
}
