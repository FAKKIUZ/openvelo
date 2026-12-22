/* openvelo: km and minutes of the recorded rides, and how many rides there are, for the Home page.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

/* Looks at the ride folders again and, one file at a time on an LVGL timer, reads the rides not read yet.
 * The totals include the rides recorded by the maker's firmware (only their summary is read).
 * Call from the LVGL task or with the LVGL lock held. */
void ov_totals_update(void);
/* True when every ride found by the last update has been read. */
bool ov_totals_done(void);
/* While the start logo covers the screen: read one ride after the other, without the pause between them. */
void ov_totals_hurry(bool on);
