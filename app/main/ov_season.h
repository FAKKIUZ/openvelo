/* openvelo: the days when the boot screen is dressed for Christmas. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* From 8 December to 6 January, both included. `local_s`: Unix seconds already moved to local time. */
bool ov_season_christmas(int64_t local_s);
