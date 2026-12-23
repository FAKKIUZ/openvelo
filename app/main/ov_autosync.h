/* openvelo: what to update by itself and when: time, GPS help, notice of a new version. No radio, no file and no task here
 * (autosync-test). The state belongs to one task. Times are a millisecond counter that may wrap.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_AUTOSYNC_DAY_MS (24u * 3600 * 1000)

typedef enum {
    OV_AUTO_TIME,      /* network time */
    OV_AUTO_GPS,       /* download of the GPS data, days of them in 6-hour blocks */
    OV_AUTO_VERSION,   /* is there a new version? */
    OV_AUTO_APPLY,     /* the block of now from the saved copy to the receiver: no network */
    OV_AUTO_N
} ov_auto_job_t;
#define OV_AUTO_BIT(job) (1u << (job))

typedef struct {
    struct {
        uint32_t last_ms, wait_ms;   /* 0, 0 = due */
        uint8_t step;
    } job[OV_AUTO_N];
    uint32_t applied_until;          /* Unix time, end of the block the receiver has; 0 = none */
} ov_autosync_t;                     /* all zero at power-on: everything is due */

typedef struct {
    bool ready;        /* ov_netkeep_ready() */
    bool switch_on;    /* "Aggiornamenti automatici" */
    bool riding;       /* a pause is still a ride */
    bool in_use;       /* ov_net_in_use(): a function has the radio, perhaps the same job asked by hand */
    bool linked;       /* the idle link is up */
    bool fix;          /* the receiver has its position: the saved copy is of no use to it */
    uint32_t utc;      /* Unix time, 0 = not known for sure: the nRF RTC alone does not count */
} ov_autosync_in_t;

/* Also while a job runs, with in_use false: once it says false the job has to stop. */
bool ov_autosync_allowed(const ov_autosync_in_t *in);
/* OV_AUTO_BIT of the jobs to do now, 0 = none. Those of the network come together: one turn of the radio for all. */
unsigned ov_autosync_due(const ov_autosync_t *a, const ov_autosync_in_t *in, uint32_t now_ms);

/* Done: again in a day. Not for OV_AUTO_APPLY, that has ov_autosync_applied(). A job that was stopped is neither done nor failed: say nothing, it stays due. */
void ov_autosync_done(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms);
/* Done `age_s` seconds ago, before this power-on. Not for OV_AUTO_APPLY either. */
void ov_autosync_was_done(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms, uint32_t age_s);
/* Again in 30 minutes, then every 2 hours; the first time OV_AUTO_APPLY after 1 minute, the receiver may be starting. */
void ov_autosync_failed(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms);
/* The receiver took the block that ends at `until` (Unix time), from the network or from the copy. */
void ov_autosync_applied(ov_autosync_t *a, uint32_t until);
