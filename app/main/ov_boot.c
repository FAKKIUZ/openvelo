/* openvelo: why the unit started. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_boot.h"

#define REASON_CABLE  4   /* seen on the unit (the vendor notes say the opposite); 5 / 6 = the key */

ov_boot_answer_t ov_boot_answer(ov_boot_t *b, const uint8_t *p, bool idle)
{
    if (p[2] != 0x00) return OV_BOOT_OTHER;
    bool first = !b->reason_seen;
    b->reason_seen = true;
    return first && idle && p[5] == REASON_CABLE ? OV_BOOT_CABLE : OV_BOOT_REASON;
}

bool ov_boot_again(const ov_boot_t *b, bool alive, uint32_t since_asked_ms, uint32_t since_sent_ms)
{
    if (b->reason_seen || since_sent_ms < OV_BOOT_AGAIN_MS) return false;
    /* bounded once the nRF answers: every power-on command makes it drop its ANT channels */
    return !alive || since_asked_ms < OV_BOOT_WAIT_MS;
}
