/* openvelo: host test of ov_clock.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "config.h"
#include "ov_clock.h"
#include "utc.h"

static uint32_t s_utc, s_sys, s_net;
static int32_t s_tz = 7200;
static int s_sets;

bool utc_now(uint32_t *t) { *t = s_utc; return s_utc != 0; }
void utc_set_network(uint32_t t) { s_net = t; s_utc = t; }
int32_t config_tz_s(uint32_t utc) { (void)utc; return s_tz; }
time_t __wrap_time(time_t *t) { if (t) *t = s_sys; return s_sys; }
int __wrap_settimeofday(const struct timeval *tv, const struct timezone *z) { (void)z; s_sys = tv->tv_sec; s_sets++; return 0; }

int main(void)
{
    ov_clock_sync();                       /* no time known: the clock is left alone */
    assert(s_sets == 0);
    ov_clock_from_phone(0);                /* a phone with no date */
    ov_clock_from_phone(1000);
    assert(s_sets == 0 && s_net == 0);
    ov_clock_from_phone(1800000000u);      /* the only source: taken */
    assert(s_sets == 1 && s_sys == 1800000000u && s_net == 1800000000u);
    assert(!strcmp(getenv("TZ"), "LOC-2:00"));
    ov_clock_from_phone(1900000000u);      /* the unit has a time now: the phone is ignored */
    assert(s_sys == 1800000000u && s_net == 1800000000u);
    s_utc += 2; ov_clock_sync();           /* within 2 s: not set again */
    assert(s_sets == 1);
    s_utc += 10; ov_clock_sync();
    assert(s_sets == 2 && s_sys == s_utc);
    s_tz = -(3 * 3600 + 1800); ov_clock_sync();
    assert(!strcmp(getenv("TZ"), "LOC+3:30"));
    puts("ov_clock: ok");
    return 0;
}
