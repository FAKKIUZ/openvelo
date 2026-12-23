/* openvelo: see ov_autosync.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_autosync.h"

/* estimates; the network jobs start from the second one */
static const uint32_t k_retry_ms[] = { 60000, 1800000, 7200000 };
#define N_RETRY (sizeof k_retry_ms / sizeof k_retry_ms[0])
#define BLOCK_S  (6 * 3600)
#define MARGIN_S 120   /* epo_select_gps() leaves a block this long before its end */

bool ov_autosync_allowed(const ov_autosync_in_t *in)
{
    return in->ready && in->switch_on && !in->riding && !in->in_use;
}

static bool waited(const ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms)
{
    return now_ms - a->job[job].last_ms >= a->job[job].wait_ms;
}

/* An end further away than a block is long was worked out with a clock that was ahead: it does not count. */
static bool block_over(const ov_autosync_t *a, uint32_t utc)
{
    return (uint64_t)utc + MARGIN_S >= a->applied_until || a->applied_until - utc > BLOCK_S;
}

unsigned ov_autosync_due(const ov_autosync_t *a, const ov_autosync_in_t *in, uint32_t now_ms)
{
    unsigned due = 0;
    if (!ov_autosync_allowed(in)) return 0;
    if (in->linked)
        for (int j = OV_AUTO_TIME; j <= OV_AUTO_VERSION; j++)
            if (waited(a, j, now_ms)) due |= OV_AUTO_BIT(j);
    /* a download sends its block too; if it fails the copy has its turn later */
    if (!(due & OV_AUTO_BIT(OV_AUTO_GPS)) && !in->fix && in->utc && block_over(a, in->utc)
        && waited(a, OV_AUTO_APPLY, now_ms))
        due |= OV_AUTO_BIT(OV_AUTO_APPLY);
    return due;
}

void ov_autosync_done(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms)
{
    ov_autosync_was_done(a, job, now_ms, 0);
}

void ov_autosync_was_done(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms, uint32_t age_s)
{
    a->job[job].last_ms = now_ms;
    a->job[job].wait_ms = age_s < OV_AUTOSYNC_DAY_MS / 1000 ? OV_AUTOSYNC_DAY_MS - age_s * 1000 : 0;
    a->job[job].step = 0;
    if (job == OV_AUTO_GPS) {   /* a new copy: what the old one could not give is worth another try */
        a->job[OV_AUTO_APPLY].wait_ms = 0;
        a->job[OV_AUTO_APPLY].step = 0;
    }
}

void ov_autosync_failed(ov_autosync_t *a, ov_auto_job_t job, uint32_t now_ms)
{
    unsigned step = a->job[job].step;
    if (job != OV_AUTO_APPLY && !step) step = 1;
    a->job[job].last_ms = now_ms;
    a->job[job].wait_ms = k_retry_ms[step];
    a->job[job].step = step + 1 < N_RETRY ? step + 1 : step;
}

void ov_autosync_applied(ov_autosync_t *a, uint32_t until)
{
    a->applied_until = until;
    a->job[OV_AUTO_APPLY].wait_ms = 0;   /* from here on the end of the block counts */
    a->job[OV_AUTO_APPLY].step = 0;
}
