/* openvelo: the days when the boot screen is dressed for Christmas. SPDX-License-Identifier: GPL-3.0-or-later */
#include <time.h>
#include "ov_season.h"

bool ov_season_christmas(int64_t local_s)
{
    time_t t = (time_t)local_s;
    struct tm d;
    if (!gmtime_r(&t, &d)) return false;
    return (d.tm_mon == 11 && d.tm_mday >= 8) || (d.tm_mon == 0 && d.tm_mday <= 6);
}
