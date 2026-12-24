/* Host test of app/main/ov_store.c, with a folder in place of the card: a setting that could not be saved is told once,
 * a cache and a store not ready are not. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/semphr.h"
#include "ov_store.h"

static const char *s_dir;
static sdcard_info_t s_card = { .mounted = true };
const sdcard_info_t *sdcard_info(void) { return &s_card; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_card; }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { return s && wait; }
int xSemaphoreGive(SemaphoreHandle_t s) { return s != NULL; }

FILE *__real_fopen(const char *path, const char *mode);
int __real_mkdir(const char *path, mode_t mode);
int __real_stat(const char *path, struct stat *st);
int __real_remove(const char *path);
int __real_rmdir(const char *path);
static const char *here(const char *path)
{
    static char p[256];
    assert(!strncmp(path, SD_MOUNT_POINT "/", strlen(SD_MOUNT_POINT) + 1));
    snprintf(p, sizeof p, "%s%s", s_dir, path + strlen(SD_MOUNT_POINT));
    return p;
}
static bool s_no_new_file;         /* the card refuses new files */
static bool s_full;                /* new files are made but nothing fits in them */
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (s_full && mode[0] == 'w') {
        FILE *f = __real_fopen(here(path), mode);
        assert(f && fclose(f) == 0);
        return __real_fopen("/dev/full", "w");
    }
    return s_no_new_file && mode[0] == 'w' ? NULL : __real_fopen(here(path), mode);
}
int __wrap_mkdir(const char *path, mode_t mode) { return __real_mkdir(here(path), mode); }
int __wrap_stat(const char *path, struct stat *st) { return __real_stat(here(path), st); }
int __wrap_remove(const char *path) { return __real_remove(here(path)); }
int __wrap_rmdir(const char *path) { return __real_rmdir(here(path)); }

#define SLOT_A OV_CONFIG_DIR "/x-a.bin"
#define SLOT_B OV_CONFIG_DIR "/x-b.bin"
static void clean(void)            /* what an earlier run may have left */
{
    static const char *const k[] = { SLOT_A, SLOT_B, OV_CONFIG_DIR, OV_ROOT "/LAYOUT", OV_ROOT };
    for (int i = 0; i < 5; i++) __wrap_remove(k[i]);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    s_dir = argv[1];
    __real_mkdir(s_dir, 0775);
    clean();

    char got[8];
    bool failed = false;
    assert(!ov_store_save("x", "one", 4) && !ov_store_take_failed());      /* not ready: told at the start, not here */
    assert(ov_store_load_checked("x", got, sizeof got, &failed) == 0 && failed);

    s_card.mounted = false;
    assert(!ov_store_can_create() && ov_store_create() == OV_STORE_FAILED);
    s_card.mounted = true;
    assert(__wrap_mkdir(OV_ROOT, 0775) == 0);                              /* a folder that is not ours: left alone */
    struct stat st;
    assert(!ov_store_can_create() && ov_store_create() == OV_STORE_FOREIGN && __wrap_stat(OV_ROOT, &st) == 0);
    assert(__wrap_remove(OV_ROOT) == 0 && ov_store_can_create());
    s_no_new_file = true;                                                  /* half made: taken back, it can be tried again */
    assert(ov_store_create() == OV_STORE_FAILED && ov_store_can_create());
    s_no_new_file = false;
    s_full = true;                                                         /* LAYOUT there, but not written */
    assert(ov_store_create() == OV_STORE_FAILED && ov_store_can_create());
    s_full = false;
    assert(ov_store_create() == OV_STORE_CREATED && !ov_store_can_create());
    assert(ov_store_load_checked("x", got, sizeof got, &failed) == 0 && !failed);
    assert(ov_store_save("x", "one", 4) && !ov_store_take_failed());

    assert(__wrap_mkdir(SLOT_B, 0775) == 0);                               /* a slot that cannot be read */
    assert(ov_store_load_checked("x", got, sizeof got, &failed) == 4 && failed);
    assert(!ov_store_save_cache("x", "two", 4) && !ov_store_take_failed());
    assert(!ov_store_save("x", "two", 4) && !ov_store_save("x", "two", 4));
    assert(ov_store_take_failed() && !ov_store_take_failed());             /* once */
    assert(ov_store_load("x", got, sizeof got) == 4 && !strcmp(got, "one"));

    assert(!ov_store_save("x", "two", 4));                                 /* a later good save does not hide it */
    assert(__wrap_remove(SLOT_B) == 0);
    assert(ov_store_save("x", "two", 4) && ov_store_take_failed() && !ov_store_take_failed());
    assert(ov_store_load_checked("x", got, sizeof got, &failed) == 4 && !failed && !strcmp(got, "two"));

    s_card.mounted = false;
    assert(!ov_store_save("x", "six", 4) && !ov_store_take_failed());
    clean();
    puts("test_ov_store: ok");
    return 0;
}
