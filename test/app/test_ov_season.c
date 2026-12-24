/* Host test of app/main/ov_season.c: first and last second of the Christmas days, in more than one year.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "ov_season.h"

#define DAY 86400

int main(void)
{
    const int64_t dec8[] = { 1796688000, 1828224000 };   /* 2026-12-08 and 2027-12-08, 00:00:00 */
    for (int i = 0; i < 2; i++) {
        int64_t first = dec8[i], end = first + 30 * DAY;   /* 24 days of December, 6 of January */
        assert(!ov_season_christmas(first - 1));
        assert(ov_season_christmas(first));
        assert(ov_season_christmas(first + 24 * DAY - 1));   /* 31 December */
        assert(ov_season_christmas(first + 24 * DAY));       /* 1 January */
        assert(ov_season_christmas(end - 1));                /* 6 January, 23:59:59 */
        assert(!ov_season_christmas(end));
        assert(!ov_season_christmas(first + 200 * DAY));
    }
    puts("test_ov_season: ok");
    return 0;
}
