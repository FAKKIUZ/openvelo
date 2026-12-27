/* Host test of app/main/dbglog.c, included here: what its task does on the card when all goes well and when it does
 * not. SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "ov_store.h"

/* the folder of this test (current directory) in place of the one on the eMMC */
#undef OV_LOGS_DIR
#define OV_LOGS_DIR "logs"

/* the log goes through the hook, as on the device */
typedef int (*vprintf_like_t)(const char *, va_list);
static vprintf_like_t s_hook;
static vprintf_like_t esp_log_set_vprintf(vprintf_like_t f) { vprintf_like_t old = s_hook; s_hook = f; return old; }
static int s_warnings;
static void say(const char *fmt, ...) { va_list ap; va_start(ap, fmt); s_hook(fmt, ap); va_end(ap); }
#undef ESP_LOGI
#undef ESP_LOGW
#define ESP_LOGI(t, f, ...) say("I %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGW(t, f, ...) (s_warnings++, say("W %s: " f "\n", t, ##__VA_ARGS__))
#define xPortInIsrContext() 0
#define taskSCHEDULER_RUNNING 1
#define xTaskGetSchedulerState() taskSCHEDULER_RUNNING

/* the card: how many times a file is opened, and whether it can be written */
static int s_opens;
static bool s_bad_card;
static int card_open(const char *path, int flags, int mode) { s_opens++; return open(path, flags, mode); }
static ssize_t card_write(int fd, const void *p, size_t n) { return s_bad_card ? -1 : write(fd, p, n); }

#define OPEN_ARGS(path, flags, mode, ...) card_open(path, flags, mode)
#define open(path, ...) OPEN_ARGS(path, __VA_ARGS__, 0, 0)
#define write card_write
#include "../../app/main/dbglog.c"
#undef open
#undef write

static int s_ring_held, s_file_held;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int n; return n++ ? &s_file_held : &s_ring_held; }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { (void)wait; int *h = s; assert(!*h); *h = 1; return 1; }
int xSemaphoreGive(SemaphoreHandle_t s) { int *h = s; assert(*h); *h = 0; return 1; }
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *out)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio;
    *out = &s_opens;
    return pdPASS;
}
unsigned ulTaskNotifyTake(int clear, unsigned wait) { (void)clear; (void)wait; return 0; }
int xTaskNotifyGive(TaskHandle_t t) { (void)t; return 1; }

static int64_t s_ms = 1000;
int64_t esp_timer_get_time(void) { return s_ms * 1000; }
bool utc_now(uint32_t *t) { (void)t; return false; }
const sdcard_info_t *sdcard_info(void) { static sdcard_info_t i = { .mounted = true }; return &i; }
static bool s_no_store;
static int s_dir_asked;
bool ov_store_dir(const char *dir) { (void)dir; s_dir_asked++; return !s_no_store; }
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = { .version = "test" }; return &d; }

static void seconds(int n) { while (n--) { s_ms += 1000; writer_step(); } }
static int files(void)
{
    int n = 0;
    DIR *d = opendir("logs");
    assert(d);
    for (struct dirent *e; (e = readdir(d)) != NULL;) n += ov_logfile_number(e->d_name) > 0;
    closedir(d);
    return n;
}
static bool has(int n) { char p[32]; snprintf(p, sizeof p, "logs/log%04d.txt", n); return access(p, F_OK) == 0; }
static bool contains(int n, const char *text)
{
    static char buf[1 << 17];
    char p[32];
    snprintf(p, sizeof p, "logs/log%04d.txt", n);
    FILE *f = fopen(p, "r");
    assert(f);
    buf[fread(buf, 1, sizeof buf - 1, f)] = 0;
    fclose(f);
    return strstr(buf, text) != NULL;
}

static bool starts(int n, const char *text)
{
    char p[32], got[8] = "";
    snprintf(p, sizeof p, "logs/log%04d.txt", n);
    FILE *f = fopen(p, "r");
    assert(f && fgets(got, sizeof got, f));
    fclose(f);
    return !strncmp(got, text, strlen(text));
}

int main(void)
{
    char tmp[] = "/tmp/ov_dbglog_XXXXXX";
    assert(mkdtemp(tmp) && chdir(tmp) == 0 && mkdir("logs", 0700) == 0);
    for (int i = 1; i <= 10; i++) { char p[32]; snprintf(p, sizeof p, "logs/log%04d.txt", i); fclose(fopen(p, "w")); }

    /* ten files at power on: the log starts, the oldest goes */
    dbglog_init(true);
    seconds(1);
    assert(files() == 10 && !has(1) && has(2) && has(11));
    say("first line\n");
    seconds(1);
    assert(contains(11, "=== ") && contains(11, "first line") && s_warnings == 0);

    /* a card that cannot be written for ten minutes: one try a minute on the same file, one warning, no log lost */
    s_bad_card = true;
    say("lost\n");
    s_opens = 0;
    for (int i = 0; i < 600; i++) { say("line\n"); seconds(1); }
    assert(s_opens == 10 && s_warnings == 1 && files() == 10 && has(2) && !has(12));
    s_bad_card = false;
    seconds(60);
    say("again\n");
    seconds(1);
    assert(contains(11, "lost") && contains(11, "again") && files() == 10 && has(2) && !has(12));

    /* full file: the next one, and again only the oldest goes */
    s_file_bytes = DBGLOG_FILE_MAX;
    say("end\n");
    seconds(1);
    assert(contains(11, "end") && has(12) && !has(2) && has(3) && files() == 10);

    /* no folder: one try a minute; off and on again tries at once */
    dbglog_set_enabled(false);
    seconds(1);
    s_no_store = true;
    dbglog_set_enabled(true);
    s_dir_asked = s_warnings = 0;
    seconds(120);
    assert(s_dir_asked == 2 && s_warnings == 1 && !has(13));
    dbglog_set_enabled(false);
    seconds(1);
    s_no_store = false;
    dbglog_set_enabled(true);
    seconds(1);
    assert(has(13) && !has(3) && files() == 10);

    /* the very first write of a file fails: its first line and the others come later, in order */
    dbglog_set_enabled(false);
    seconds(1);
    s_bad_card = true;
    s_boot_header_done = false;
    dbglog_set_enabled(true);
    say("early\n");
    seconds(1);
    assert(has(14) && !contains(14, "==="));
    for (int i = 0; i < 9000; i++) say("filling the ring\n");   /* more than it holds */
    s_bad_card = false;
    seconds(60);
    assert(starts(14, "=== ") && contains(14, "reset: power-on") && contains(14, "early") && contains(14, "lines dropped]"));
    assert(s_dropped == 0 && s_head == s_tail && files() == 10);

    /* the last lines are written at power off, also during the pause */
    s_bad_card = true;
    say("x\n");
    seconds(1);
    s_bad_card = false;
    say("last line\n");
    dbglog_shutdown();
    assert(contains(14, "last line"));
    s_opens = 0;
    seconds(120);
    assert(s_opens == 0);

    char cmd[64];
    snprintf(cmd, sizeof cmd, "rm -rf %s", tmp);
    assert(chdir("/") == 0 && system(cmd) == 0);
    free(s_ring);
    free(s_chunk);
    puts("test_dbglog: ok");
    return 0;
}
