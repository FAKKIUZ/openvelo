/* openvelo: our area on the eMMC. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ov_slot.h"
#include "ov_store.h"

#define LAYOUT_LINE "openvelo-layout 1"

bool ov_store_ready(void)
{
    if (!sdcard_info()->mounted) return false;
    FILE *f = fopen(OV_ROOT "/LAYOUT", "rb");
    if (!f) return false;
    char line[32] = "";
    bool got = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    return got && !strcmp(line, LAYOUT_LINE);
}

bool ov_store_can_create(void)
{
    struct stat st;
    return sdcard_info()->mounted && stat(OV_ROOT, &st) != 0 && errno == ENOENT;
}

/* Takes back what a failed ov_store_create() made a moment ago: left there, the next try would find a foreign folder.
 * rmdir() only removes an empty one. */
static ov_store_create_t create_undo(bool file_made)
{
    if (file_made) remove(OV_ROOT "/LAYOUT");
    rmdir(OV_ROOT);
    return OV_STORE_FAILED;
}

ov_store_create_t ov_store_create(void)
{
    if (!sdcard_info()->mounted) return OV_STORE_FAILED;
    if (ov_store_ready()) return OV_STORE_READY;
    struct stat st;
    if (stat(OV_ROOT, &st) == 0) return OV_STORE_FOREIGN;   /* there, but not ours */
    if (mkdir(OV_ROOT, 0775) != 0) return OV_STORE_FAILED;
    FILE *f = fopen(OV_ROOT "/LAYOUT", "wx");
    if (!f) return create_undo(false);
    bool ok = fputs(LAYOUT_LINE "\n", f) >= 0;
    ok = fclose(f) == 0 && ok;
    return ok && ov_store_ready() ? OV_STORE_CREATED : create_undo(true);
}

bool ov_store_dir(const char *dir)
{
    return ov_store_ready() && (mkdir(dir, 0775) == 0 || errno == EEXIST);
}

/* settings are saved from more than one task */
static SemaphoreHandle_t lock(void)
{
    static StaticSemaphore_t buf;
    static SemaphoreHandle_t m;
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    taskENTER_CRITICAL(&mux);
    if (!m) m = xSemaphoreCreateMutexStatic(&buf);
    taskEXIT_CRITICAL(&mux);
    return m;
}

static void slot_paths(const char *name, char a[64], char b[64])
{
    snprintf(a, 64, OV_CONFIG_DIR "/%s-a.bin", name);
    snprintf(b, 64, OV_CONFIG_DIR "/%s-b.bin", name);
}

size_t ov_store_load_checked(const char *name, void *data, size_t size, bool *failed)
{
    *failed = true;
    if (!ov_store_ready()) return 0;
    char a[64], b[64];
    slot_paths(name, a, b);
    xSemaphoreTake(lock(), portMAX_DELAY);
    size_t n = ov_slot_load_checked(a, b, data, size, failed);
    xSemaphoreGive(lock());
    return n;
}

size_t ov_store_load(const char *name, void *data, size_t size)
{
    bool failed;
    return ov_store_load_checked(name, data, size, &failed);
}

void ov_store_remove(const char *name)
{
    if (!ov_store_ready()) return;
    char a[64], b[64];
    slot_paths(name, a, b);
    xSemaphoreTake(lock(), portMAX_DELAY);
    for (int i = 0; i < 2; i++) {
        const char *path = i ? b : a;
        if (remove(path) != 0 && errno != ENOENT) ESP_LOGW("store", "%s not removed", path);
    }
    xSemaphoreGive(lock());
}

static atomic_bool s_failed;

bool ov_store_save_cache(const char *name, const void *data, size_t len)
{
    if (!ov_store_dir(OV_CONFIG_DIR)) return false;
    char a[64], b[64];
    slot_paths(name, a, b);
    xSemaphoreTake(lock(), portMAX_DELAY);
    bool ok = ov_slot_save(a, b, data, len);
    xSemaphoreGive(lock());
    return ok;
}

bool ov_store_save(const char *name, const void *data, size_t len)
{
    if (ov_store_save_cache(name, data, len)) return true;
    ESP_LOGW("store", "%s not saved", name);
    if (ov_store_ready()) atomic_store(&s_failed, true);
    return false;
}

bool ov_store_take_failed(void) { return atomic_exchange(&s_failed, false); }
