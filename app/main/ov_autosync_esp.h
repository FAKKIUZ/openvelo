/* openvelo: the task that updates time and GPS help and looks for a new version by itself (what and when: ov_autosync.h). It lives only while it works.
 * It borrows the idle Wi-Fi link (ov_net_borrow) and never claims the radio, so whatever the rider asks for comes first.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

/* Once a second, always from the same task, after everything is loaded. `ready`: ov_netkeep_ready(); `riding`: also during a
 * pause. When it may no longer work it stops between two steps; one step can take some seconds (see agnss.h). */
void ov_autosync_tick(bool ready, bool switch_on, bool riding);
