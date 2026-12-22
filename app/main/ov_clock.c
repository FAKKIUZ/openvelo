/* openvelo: the system clock, which dates the files on the card. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include "config.h"
#include "ov_clock.h"
#include "utc.h"

#define PHONE_MIN_UTC 1767225600u   /* 2026-01-01: anything older is a phone with no date */

/* POSIX TZ has the sign the other way round: UTC+2 is "LOC-2:00" */
static void set_zone(int32_t offset_s)
{
    static int32_t done = INT32_MIN;
    if (offset_s == done) return;
    done = offset_s;
    int m = abs((int)(offset_s / 60));
    char tz[16];
    snprintf(tz, sizeof tz, "LOC%c%d:%02d", offset_s < 0 ? '+' : '-', m / 60, m % 60);
    setenv("TZ", tz, 1);
    tzset();
}

void ov_clock_sync(void)
{
    uint32_t utc;
    if (!utc_now(&utc)) return;
    set_zone(config_tz_s(utc));
    int32_t d = (int32_t)(utc - (uint32_t)time(NULL));
    if (d >= -2 && d <= 2) return;
    struct timeval tv = {.tv_sec = utc};
    settimeofday(&tv, NULL);
}

void ov_clock_from_phone(uint32_t unix_s)
{
    uint32_t utc;
    if (unix_s < PHONE_MIN_UTC || utc_now(&utc)) return;
    utc_set_network(unix_s);
    ov_clock_sync();
}
