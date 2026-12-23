/* Host test of app/main/utc.c: which time is good enough for the receiver. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "gps.h"
#include "utc.h"

#define UTC 1798000000u
#define HOUR_MS (3600 * 1000LL)
void gps_get(gps_fix_t *g) { memset(g, 0, sizeof *g); }

int main(void)
{
    uint32_t t;
    sim_clock_set_us(1000000);
    assert(!utc_now(&t) && !utc_from_network(&t));
    utc_set_rtc(0, 0, 12, 1, 0, 126);                     /* the nRF clock: shown, but it can be an hour off */
    assert(utc_now(&t) && !utc_from_network(&t));
    utc_set_network(UTC);
    assert(utc_from_network(&t) && t == UTC && utc_now(&t) && t == UTC);
    sim_clock_advance_ms(30 * HOUR_MS);                   /* past the next daily update, late */
    assert(utc_from_network(&t) && t == UTC + 30 * 3600);
    sim_clock_advance_ms(18 * HOUR_MS);
    assert(!utc_from_network(&t) && utc_now(&t));
    utc_set_network(UTC);
    assert(utc_from_network(&t) && t == UTC);
    puts("test_utc: ok");
    return 0;
}
