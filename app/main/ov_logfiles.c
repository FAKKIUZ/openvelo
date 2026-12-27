/* openvelo: files of the technical log, see ov_logfiles.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "ov_logfiles.h"

#define NUMBER_MAX 9999
#define HALF       5000

int ov_logfile_number(const char *name)
{
    if (strlen(name) != 11 || strncasecmp(name, "log", 3) || strcasecmp(name + 7, ".txt")) return 0;
    int n = 0;
    for (int i = 3; i < 7; i++) {
        if (!isdigit((unsigned char)name[i])) return 0;
        n = n * 10 + name[i] - '0';
    }
    return n;
}

typedef struct {
    int count;                 /* files; a folder with such a name only takes its number */
    int lowest[2], highest[2]; /* [0]: numbers below HALF, [1]: the others; 0 = none */
    bool last;                 /* the file NUMBER_MAX is there: numbers start again, the ones below HALF are newer */
} logs_t;

static bool scan(const char *dir, logs_t *l)
{
    *l = (logs_t){ 0 };
    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *e;
    while (errno = 0, (e = readdir(d)) != NULL) {
        int n = ov_logfile_number(e->d_name), h = n >= HALF;
        if (!n) continue;
        if (n > l->highest[h]) l->highest[h] = n;
        if (e->d_type == DT_DIR) continue;
        if (!l->lowest[h] || n < l->lowest[h]) l->lowest[h] = n;
        if (n == NUMBER_MAX) l->last = true;
        l->count++;
    }
    bool ok = errno == 0;   /* a list read halfway must not decide what to delete */
    closedir(d);
    return ok;
}

bool ov_logfiles_make_room(const char *dir, int keep, int *next)
{
    logs_t l;
    if (!scan(dir, &l)) return false;
    *next = (l.highest[1] && !l.last ? l.highest[1] : l.highest[0]) + 1;
    if (*next > NUMBER_MAX) return false;
    for (int left = l.count - keep + 1; left > 0; left--) {
        char path[96];
        int oldest = l.last || !l.lowest[0] ? l.lowest[1] : l.lowest[0];
        int n = snprintf(path, sizeof path, "%s/log%04d.txt", dir, oldest);
        if (n < 0 || n >= (int)sizeof path || unlink(path) != 0) return false;
        if (!scan(dir, &l)) return false;
    }
    return l.count < keep;
}

bool ov_logretry_due(const ov_logretry_t *r, int64_t now_ms)
{
    return !r->failed || now_ms - r->at_ms >= OV_LOG_RETRY_MS;
}

bool ov_logretry_result(ov_logretry_t *r, int64_t now_ms, bool ok)
{
    bool first = !ok && !r->failed;
    r->failed = !ok;
    r->at_ms = now_ms;
    return first;
}
