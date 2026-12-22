/* openvelo: the system clock, which dates the files on the card. SPDX-License-Identifier: GPL-3.0-or-later
 * FAT stamps a new file with the system clock in local time: left unset every file is 01/01/1980 and a route sent by
 * the phone sorts last. */
#pragma once
#include <stdint.h>

/* Keeps the system clock on our UTC (utc_now) and its time zone on the settings. Does nothing while no time is known. */
void ov_clock_sync(void);

/* The phone's clock, taken only while the unit has no time of its own (no network, nRF RTC or GPS); then syncs. */
void ov_clock_from_phone(uint32_t unix_s);
