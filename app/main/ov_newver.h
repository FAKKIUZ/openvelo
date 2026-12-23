/* openvelo: what is remembered about new versions between one power-on and the next: the latest release seen, the one the
 * rider was told about, when it was last checked. It asks no server and installs nothing (ov_update.h does).
 * Any task may call these; each may read or write the card. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_NEWVER_LEN 12   /* "0.1.0", as in ov_update_t */

/* The latest release is `latest`, also when it is the installed one or older (a release may be withdrawn). `utc`: Unix
 * time of the check, 0 = not known. false: not a version, or the card is not ready or cannot be read, and nothing is
 * remembered: without the card an update cannot be downloaded either. */
bool ov_newver_found(const char *latest, uint32_t utc);
/* Is a version newer than `installed` known? Its number in `out`. If the card cannot be read, no for the next 30 s. */
bool ov_newver_available(const char *installed, char out[OV_NEWVER_LEN]);
/* The same, but true once per version, also across power-ons: the caller tells the rider now. Only the last version told
 * is remembered: one that comes back after another was withdrawn is told again. */
bool ov_newver_take(const char *installed, char out[OV_NEWVER_LEN]);
/* Seconds since the last check (up to an hour more, if it was repeated). false: never, or not known (also when the clock was ahead at the time). */
bool ov_newver_age(uint32_t utc, uint32_t *age_s);
