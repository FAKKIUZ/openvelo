/* openvelo: the task of the idle Wi-Fi link (when and which network: ov_netkeep.h; the radio: ov_net.h). It lives only
 * while it searches or is linked; the radio is off otherwise. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

/* Once a second, always from the same task. `ready`: start-up over, card in our hands; `riding`: also during a pause.
 * When the link is no longer wanted it is closed soon after, but a search under way takes some seconds to end. */
void ov_netkeep_tick(bool ready, bool switch_on, bool riding);
void ov_netkeep_woken(void);   /* the screen was woken; from any task */
