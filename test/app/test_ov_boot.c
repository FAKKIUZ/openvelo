/* Host test of app/main/ov_boot.c: the acknowledgement of another command is not the power-on reason, a cable start is
 * recognised once, and the power-on command is repeated only while it can help. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_boot.h"

/* control frame payloads: E2 02 id 00 00 reason */
static const uint8_t lcd_ack[] = { 0xE2, 0x02, 0x09, 0, 0, 0 };
static const uint8_t gps_ack[] = { 0xE2, 0x02, 0x07, 0, 0, 0 };
static const uint8_t cable[]   = { 0xE2, 0x02, 0x00, 0, 0, 4 };
static const uint8_t key[]     = { 0xE2, 0x02, 0x00, 0, 0, 6 };

int main(void)
{
    ov_boot_t b = { 0 };
    assert(ov_boot_answer(&b, lcd_ack, true) == OV_BOOT_OTHER);
    assert(ov_boot_answer(&b, gps_ack, true) == OV_BOOT_OTHER);
    assert(ov_boot_answer(&b, cable, true) == OV_BOOT_CABLE);    /* still the first reason after two answers */
    assert(ov_boot_answer(&b, cable, true) == OV_BOOT_REASON);   /* only once */

    b = (ov_boot_t){ 0 };
    assert(ov_boot_answer(&b, key, true) == OV_BOOT_REASON);
    assert(ov_boot_answer(&b, cable, true) == OV_BOOT_REASON);

    b = (ov_boot_t){ 0 };
    assert(ov_boot_answer(&b, cable, false) == OV_BOOT_REASON);  /* a ride is open */

    b = (ov_boot_t){ 0 };
    assert(!ov_boot_again(&b, false, 500, 500));                 /* too soon */
    assert(ov_boot_again(&b, false, 1000, 1000));
    assert(ov_boot_again(&b, false, 60000, 1000));               /* a silent nRF is asked for ever */
    assert(ov_boot_again(&b, true, 1000, 1000));                 /* answered something else: the reason is still awaited */
    assert(!ov_boot_again(&b, true, OV_BOOT_WAIT_MS, 1000));
    ov_boot_answer(&b, key, true);
    assert(!ov_boot_again(&b, true, 1000, 1000) && !ov_boot_again(&b, false, 1000, 1000));
    puts("test_ov_boot: ok");
    return 0;
}
