/* openvelo: which files of the technical log (dbglog.c) stay on the eMMC, and when to try again after a failure.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_LOG_RETRY_MS 60000   /* pause after a failure: the card is not read or written meanwhile */

/* The number of a log file, 1..9999; 0 for any other name. Exactly "logNNNN.txt", in any case: on FAT "LOG0001.TXT"
 * is the same file. */
int ov_logfile_number(const char *name);

/* Makes room for one more log in `dir`: while there are `keep` or more, deletes the oldest, the lowest number. Only
 * files that ov_logfile_number() knows are counted or deleted, never a folder. *next: the number of the new file,
 * after the highest; after 9999 it starts again from 1, and as long as 9999 is there the numbers from 5000 up are the
 * older ones. False, and nothing more is deleted, when the folder cannot be read or a file cannot be deleted. */
bool ov_logfiles_make_room(const char *dir, int keep, int *next);

/* After a failure: no new try for OV_LOG_RETRY_MS. All zero = no failure. */
typedef struct {
    bool failed;
    int64_t at_ms;
} ov_logretry_t;

bool ov_logretry_due(const ov_logretry_t *r, int64_t now_ms);
/* The result of a try. True when it is the first failure in a row: the one to report. */
bool ov_logretry_result(ov_logretry_t *r, int64_t now_ms, bool ok);
