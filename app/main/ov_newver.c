/* openvelo: see ov_newver.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "ov_newver.h"
#include "ov_store.h"
#include "ov_update.h"

#define NAME   "newver"
#define FORMAT 1
#define RETRY_US (30 * 1000000LL)   /* the screen asks every few seconds: a card that is not ready is not read each time */
#define SAME_S 3600   /* the same answer again within this time is not written to the card */

typedef struct {
    uint32_t format;
    uint32_t checked;             /* Unix time, 0 = not known */
    char latest[OV_NEWVER_LEN];   /* "" = none yet */
    char told[OV_NEWVER_LEN];
} state_t;
_Static_assert(sizeof(state_t) == 32, "saved as it is: a new layout needs a new FORMAT");
_Static_assert(sizeof ((ov_update_t *)0)->version == OV_NEWVER_LEN, "a version of the manifest must fit");

static state_t s;
static bool s_loaded;
static int64_t s_retry_at;        /* after a failed read, for the screen only */
static unsigned s_rev;            /* changes with s */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   /* all of the above; never held on the card */

static bool is_version(const char *v) { return ov_update_cmp(v, "") > 0; }
static bool sound(const char v[OV_NEWVER_LEN]) { return memchr(v, 0, OV_NEWVER_LEN) && (!v[0] || is_version(v)); }

static bool load(void)
{
    taskENTER_CRITICAL(&s_mux);
    bool loaded = s_loaded;
    taskEXIT_CRITICAL(&s_mux);
    if (loaded) return true;
    state_t t;
    bool failed;
    size_t n = ov_store_load_checked(NAME, &t, sizeof t, &failed);
    if (failed) return false;
    if (n != sizeof t || t.format != FORMAT || !sound(t.latest) || !sound(t.told)) t = (state_t){ .format = FORMAT };
    taskENTER_CRITICAL(&s_mux);
    if (!s_loaded) s = t;         /* else another task was faster */
    s_loaded = true;
    taskEXIT_CRITICAL(&s_mux);
    return true;
}

/* Two tasks may save at once: whoever finishes with an old copy saves again, so the last one written is the newest. A
 * failure is not told to the rider: at worst the same version is announced again after a restart. */
static void save(void)
{
    for (unsigned rev;;) {
        taskENTER_CRITICAL(&s_mux);
        state_t t = s;
        rev = s_rev;
        taskEXIT_CRITICAL(&s_mux);
        ov_store_save_cache(NAME, &t, sizeof t);
        taskENTER_CRITICAL(&s_mux);
        bool same = rev == s_rev;
        taskEXIT_CRITICAL(&s_mux);
        if (same) return;
    }
}

bool ov_newver_found(const char *latest, uint32_t utc)
{
    if (!is_version(latest) || !load()) return false;
    char v[OV_NEWVER_LEN] = "";
    strncpy(v, latest, sizeof v - 1);   /* a version is 11 characters at most */
    taskENTER_CRITICAL(&s_mux);
    bool same = !strcmp(s.latest, v) && (!utc || (s.checked && utc >= s.checked && utc - s.checked < SAME_S));
    if (!same) {
        memcpy(s.latest, v, sizeof v);
        if (utc) s.checked = utc;
        s_rev++;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!same) save();
    return true;
}

static bool newer(const char *installed, char out[OV_NEWVER_LEN], bool take)
{
    out[0] = 0;
    int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mux);
    bool wait = !s_loaded && now < s_retry_at;
    taskEXIT_CRITICAL(&s_mux);
    if (wait) return false;
    bool ok = load();
    taskENTER_CRITICAL(&s_mux);
    if (!ok) s_retry_at = now + RETRY_US;
    state_t t = s;
    taskEXIT_CRITICAL(&s_mux);
    if (!ok) return false;
    if (!t.latest[0] || ov_update_cmp(t.latest, installed) <= 0) return false;
    if (take) {
        if (!strcmp(t.latest, t.told)) return false;   /* not "older than": after a withdrawn 0.10.0 a 0.4.0 is news */
        taskENTER_CRITICAL(&s_mux);
        memcpy(s.told, t.latest, sizeof s.told);
        s_rev++;
        taskEXIT_CRITICAL(&s_mux);
        save();
    }
    memcpy(out, t.latest, OV_NEWVER_LEN);
    return true;
}

bool ov_newver_available(const char *installed, char out[OV_NEWVER_LEN]) { return newer(installed, out, false); }
bool ov_newver_take(const char *installed, char out[OV_NEWVER_LEN]) { return newer(installed, out, true); }

bool ov_newver_age(uint32_t utc, uint32_t *age_s)
{
    if (!utc || !load()) return false;
    taskENTER_CRITICAL(&s_mux);
    uint32_t checked = s.checked;
    taskEXIT_CRITICAL(&s_mux);
    if (!checked || checked > utc) return false;
    *age_s = utc - checked;
    return true;
}
