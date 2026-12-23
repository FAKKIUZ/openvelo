/* openvelo: the saved Wi-Fi set on the card (firmware and simulator only; the list logic is in ov_wifi.c). SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ov_wifi.h"
#include "ov_store.h"

static ov_wifi_set_t s_set;
static bool s_loaded;
static atomic_uint s_changes;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   /* s_set while it changes, s_loaded; never held on the card */

/* false: the card is not ready or cannot be read. An empty set taken for the saved one would delete the others at the next save. */
static bool load(void)
{
    taskENTER_CRITICAL(&s_mux);
    bool loaded = s_loaded;
    taskEXIT_CRITICAL(&s_mux);
    if (loaded) return true;
    ov_wifi_set_t t;
    bool failed;
    size_t n = ov_store_load_checked("wifi", &t, sizeof t, &failed);
    if (failed) return false;
    if (n != sizeof t || !ov_wifi_set_valid(&t)) ov_wifi_set_init(&t);
    taskENTER_CRITICAL(&s_mux);
    if (!s_loaded) s_set = t;   /* else another task was faster, and the set may have changed since */
    s_loaded = true;
    taskEXIT_CRITICAL(&s_mux);
    return true;
}

static void set(const ov_wifi_set_t *t)
{
    taskENTER_CRITICAL(&s_mux);
    s_set = *t;
    taskEXIT_CRITICAL(&s_mux);
    atomic_fetch_add(&s_changes, 1);
}

unsigned ov_wifi_changes(void) { return atomic_load(&s_changes); }

bool ov_wifi_copy(ov_wifi_set_t *out)
{
    if (!load()) return false;
    taskENTER_CRITICAL(&s_mux);
    *out = s_set;
    taskEXIT_CRITICAL(&s_mux);
    return true;
}

int ov_wifi_count(void) { return load() ? s_set.n : 0; }

const ov_wifi_net_t *ov_wifi_get(int i)
{
    return load() && i >= 0 && i < s_set.n ? &s_set.net[i] : 0;
}

ov_wifi_add_t ov_wifi_add(const char *ssid, const char *pass)
{
    if (!load()) return OV_WIFI_FAILED;
    ov_wifi_set_t t = s_set;
    if (!ov_wifi_set_add(&t, ssid, pass)) {
        ov_wifi_set_init(&t);   /* would an empty list take it? */
        return ov_wifi_set_add(&t, ssid, pass) ? OV_WIFI_FULL : OV_WIFI_INVALID;
    }
    if (!ov_store_save("wifi", &t, sizeof t)) return OV_WIFI_FAILED;
    set(&t);
    return OV_WIFI_ADDED;
}

bool ov_wifi_remove(int i)
{
    if (!load()) return false;
    ov_wifi_set_t t = s_set;
    ov_wifi_set_remove(&t, i);
    if (!ov_store_save("wifi", &t, sizeof t)) return false;
    set(&t);
    return true;
}
