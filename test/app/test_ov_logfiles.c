/* Host test of app/main/ov_logfiles.c: which logs are deleted to make room, and the pause after a failure.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "ov_logfiles.h"

static char s_dir[] = "/tmp/ov_logfiles_XXXXXX";
static int s_unlinks;
static bool s_locked;   /* no file can be deleted */

#undef unlink
extern int unlink(const char *path);
int test_unlink(const char *path) { s_unlinks++; return s_locked ? -1 : unlink(path); }

static const char *at(const char *name)
{
    static char p[128];
    snprintf(p, sizeof p, "%s/%s", s_dir, name);
    return p;
}
static void put(const char *name) { FILE *f = fopen(at(name), "w"); assert(f); fclose(f); }
static void put_n(int n) { char s[16]; snprintf(s, sizeof s, "log%04d.txt", n); put(s); }
static bool has(const char *name) { return access(at(name), F_OK) == 0; }
static bool has_n(int n) { char s[16]; snprintf(s, sizeof s, "log%04d.txt", n); return has(s); }
static void fresh(void)
{
    char cmd[160];
    snprintf(cmd, sizeof cmd, "rm -rf %s", s_dir);
    assert(system(cmd) == 0 && mkdir(s_dir, 0700) == 0);
    s_unlinks = 0;
    s_locked = false;
}

int main(void)
{
    assert(mkdtemp(s_dir));
    int next;

    assert(ov_logfile_number("log0001.txt") == 1 && ov_logfile_number("LOG9999.TXT") == 9999);
    const char *foreign[] = { "", "log.txt", "log0000.txt", "log001.txt", "log00001.txt", "log0001.txt.bak", "log0001.tx",
                              "log-001.txt", "log 001.txt", "mylog0001.txt", "log0001.csv", "log00a1.txt" };
    for (size_t i = 0; i < sizeof foreign / sizeof *foreign; i++) assert(ov_logfile_number(foreign[i]) == 0);

    fresh();   /* empty */
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 1 && s_unlinks == 0);

    fresh();   /* 9: nothing to delete */
    for (int i = 1; i <= 9; i++) put_n(i);
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 10 && s_unlinks == 0);

    fresh();   /* 10: only the oldest goes */
    for (int i = 1; i <= 10; i++) put_n(i);
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 11 && s_unlinks == 1);
    assert(!has_n(1));
    for (int i = 2; i <= 10; i++) assert(has_n(i));

    fresh();   /* 12, with missing numbers: the three lowest go */
    int gaps[] = { 3, 7, 8, 20, 21, 22, 23, 24, 25, 300, 301, 4000 };
    for (int i = 0; i < 12; i++) put_n(gaps[i]);
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 4001 && s_unlinks == 3);
    for (int i = 0; i < 12; i++) assert(has_n(gaps[i]) == (i >= 3));

    fresh();   /* foreign files and a folder: neither counted nor deleted */
    for (int i = 2; i <= 10; i++) put_n(i);
    put("log0001.txt.bak");
    put("notes.txt");
    put("log1.txt");
    assert(mkdir(at("log0001.txt"), 0700) == 0);
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 11 && s_unlinks == 0);
    put_n(11);
    assert(ov_logfiles_make_room(s_dir, 10, &next) && next == 12 && s_unlinks == 1);
    assert(!has_n(2) && has("log0001.txt") && has("log0001.txt.bak") && has("notes.txt") && has("log1.txt"));

    fresh();   /* a file that cannot be deleted: one try, all still there */
    for (int i = 1; i <= 12; i++) put_n(i);
    s_locked = true;
    assert(!ov_logfiles_make_room(s_dir, 10, &next) && s_unlinks == 1);
    for (int i = 1; i <= 12; i++) assert(has_n(i));

    fresh();   /* past 9999: from 1 again, always the oldest goes; the last ten stay at every step */
    for (int i = 9985; i <= 9994; i++) put_n(i);
    for (int i = 9995; i < 9995 + 40; i++) {
        int want = i > 9999 ? i - 9999 : i, gone = i - 10 > 9999 ? i - 10 - 9999 : i - 10;
        s_unlinks = 0;
        assert(has_n(gone) && ov_logfiles_make_room(s_dir, 10, &next) && next == want && s_unlinks == 1 && !has_n(gone));
        put_n(next);
    }
    assert(!ov_logfiles_make_room("/tmp/ov_logfiles_none", 10, &next));

    ov_logretry_t r = { 0 };
    assert(ov_logretry_due(&r, 0));
    assert(ov_logretry_result(&r, 1000, false));            /* the first failure is reported */
    assert(!ov_logretry_due(&r, 1000 + OV_LOG_RETRY_MS - 1));
    assert(ov_logretry_due(&r, 1000 + OV_LOG_RETRY_MS));
    assert(!ov_logretry_result(&r, 61000, false));          /* the next ones are not */
    assert(!ov_logretry_due(&r, 61001));
    assert(!ov_logretry_result(&r, 121000, true) && ov_logretry_due(&r, 121000));
    assert(ov_logretry_result(&r, 122000, false));          /* a new trouble is */

    fresh();
    assert(rmdir(s_dir) == 0);
    puts("test_ov_logfiles: ok");
    return 0;
}
