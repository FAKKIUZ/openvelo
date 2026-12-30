/* openvelo: see ov_mapdl.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include "cJSON.h"
#include "ov_mapdl.h"
#include "ov_mapfiles.h"
#include "ov_sha256.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define BASE_PREFIX "https://github.com/FAKKIUZ/openvelo-maps/releases/download/"

/* ---- catalog ---- */

static bool chars_ok(const char *s, const char *extra)
{
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || strchr(extra, *s))) return false;
    return true;
}

static bool text(const cJSON *o, const char *key, char *out, size_t size)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsString(v) || !v->valuestring[0] || strlen(v->valuestring) >= size) return false;
    strcpy(out, v->valuestring);
    return true;
}

static bool path_ok(const char *p)
{
    int levels = 1;
    if (!chars_ok(p, "/") || p[0] == '/' || p[strlen(p) - 1] == '/' || strstr(p, "//")) return false;
    for (; *p; p++) levels += *p == '/';
    return levels >= 2 && levels <= 3;
}

static bool name_ok(const char *n)
{
    const char *dot = strrchr(n, '.');
    return chars_ok(n, ".") && n[0] != '.' && dot &&
           (!strcmp(dot, ".map") || !strcmp(dot, ".ovroads") || !strcmp(dot, ".ovtowns"));
}

static bool area(const cJSON *o, ov_mapdl_area_t *a, bool named)
{
    if (named && !text(o, "name", a->name, sizeof a->name)) return false;
    if (!text(o, "path", a->path, sizeof a->path) || !path_ok(a->path)) return false;
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(o, "files"), *f;
    a->n = 0;
    cJSON_ArrayForEach(f, files) {
        if (a->n == OV_MAPDL_FILES) return false;
        ov_mapdl_file_t *d = &a->file[a->n++];
        const cJSON *size = cJSON_GetObjectItemCaseSensitive(f, "size");
        if (!text(f, "name", d->name, sizeof d->name) || !name_ok(d->name)) return false;
        if (!text(f, "sha256", d->sha256, sizeof d->sha256) || strlen(d->sha256) != 64) return false;
        if (strspn(d->sha256, "0123456789abcdef") != 64) return false;
        if (!cJSON_IsNumber(size) || size->valuedouble < 1 || size->valuedouble > 2147483647.0) return false;
        d->size = (uint32_t)size->valuedouble;
    }
    return a->n > 0;
}

bool ov_mapdl_parse(const char *json, size_t len, ov_mapdl_catalog_t *out)
{
    memset(out, 0, sizeof *out);
    cJSON *root = cJSON_ParseWithLength(json, len);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "version"), *i;
    bool ok = cJSON_IsNumber(v) && v->valuedouble == 1 &&
              text(root, "date", out->date, sizeof out->date) && text(root, "base", out->base, sizeof out->base) &&
              !strncmp(out->base, BASE_PREFIX, strlen(BASE_PREFIX)) && out->base[strlen(out->base) - 1] == '/' &&
              !strstr(out->base, "..");
    if (ok) cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(root, "regions")) {
        ok = out->n_areas < OV_MAPDL_AREAS && area(i, &out->area[out->n_areas++], true);
        if (!ok) break;
    }
    if (ok) cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(root, "shared")) {
        ok = out->n_shared < 8 && area(i, &out->shared[out->n_shared++], false);
        if (!ok) break;
    }
    cJSON_Delete(root);
    return ok && out->n_areas > 0;
}

bool ov_mapdl_parse_index(const char *json, size_t len, ov_mapdl_index_t *out)
{
    memset(out, 0, sizeof *out);
    cJSON *root = cJSON_ParseWithLength(json, len);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "version"), *i;
    bool ok = cJSON_IsNumber(v) && v->valuedouble == 1;
    if (ok) cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(root, "countries")) {
        if (out->n == OV_MAPDL_COUNTRIES) { ok = false; break; }
        ov_mapdl_country_t *c = &out->country[out->n++];
        ok = text(i, "path", c->path, sizeof c->path) && path_ok(c->path) &&
             text(i, "catalog", c->catalog, sizeof c->catalog) &&
             !strncmp(c->catalog, BASE_PREFIX, strlen(BASE_PREFIX)) && !strstr(c->catalog, "..");
        if (!ok) break;
    }
    cJSON_Delete(root);
    return ok && out->n > 0;
}

/* ---- files ---- */

#define PATH_MAX_ OV_MAPFILE_PATH

static bool marked(const char *path)
{
    char p[PATH_MAX_ + 8];
    struct stat st;
    snprintf(p, sizeof p, "%s.del", path);
    return stat(p, &st) == 0;
}

static void unmark(const char *path)
{
    char p[PATH_MAX_ + 8];
    snprintf(p, sizeof p, "%s.del", path);
    remove(p);
}

static bool join(char *out, const char *root, const char *path, const char *name, const char *suffix)
{
    return snprintf(out, PATH_MAX_, "%s/%s/%s%s", root, path, name, suffix) < PATH_MAX_;
}

static long size_of(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long)st.st_size : -1;
}

bool ov_mapdl_have(const char *root, const char *path, const ov_mapdl_file_t *f)
{
    char p[PATH_MAX_], sha[65] = "";
    if (!join(p, root, path, f->name, "") || marked(p)) return false;
    if (!join(p, root, path, f->name, ".sha")) return false;
    FILE *s = fopen(p, "r");
    if (!s) return false;
    size_t n = fread(sha, 1, 64, s);
    fclose(s);
    if (n != 64 || memcmp(sha, f->sha256, 64)) return false;
    join(p, root, path, f->name, "");
    if (size_of(p) == (long)f->size) return true;
    join(p, root, path, f->name, ".new");
    return size_of(p) == (long)f->size;
}

bool ov_mapdl_outdated(const char *root, const ov_mapdl_area_t *a)
{
    bool known = false, same = true;
    for (int i = 0; i < a->n; i++) {
        char p[PATH_MAX_];
        if (join(p, root, a->path, a->file[i].name, ".sha") && size_of(p) == 64) known = true;
        if (!ov_mapdl_have(root, a->path, &a->file[i])) same = false;
    }
    return known && !same;
}

bool ov_mapdl_removed(const char *path) { return marked(path); }

bool ov_mapdl_is_part(const char *name)
{
    size_t n = strlen(name);
    if (n < 15 || strcasecmp(name + n - 5, ".part") || name[n - 14] != '.') return false;
    return strspn(name + n - 13, "0123456789abcdef") == 8;
}

void ov_mapdl_discard(const char *map_path)
{
    const char *slash = strrchr(map_path, '/');
    if (!slash || slash - map_path >= PATH_MAX_) return;
    const char *file = slash + 1;
    size_t stem = strcspn(file, ".") + 1;   /* with the dot: "molise." */
    char dir[PATH_MAX_];
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - map_path), map_path);
    for (;;) {   /* one at a time: the folder is not read while it changes */
        DIR *d = opendir(dir);
        if (!d) return;
        char victim[PATH_MAX_] = "";
        struct dirent *e;
        while (!victim[0] && (e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if (n < stem || strncasecmp(e->d_name, file, stem) || !ov_mapdl_is_part(e->d_name)) continue;
            if (snprintf(victim, sizeof victim, "%s/%s", dir, e->d_name) >= (int)sizeof victim) victim[0] = 0;
        }
        closedir(d);
        if (!victim[0] || remove(victim) != 0) return;
    }
}

bool ov_mapdl_remove(const char *map_path)
{
    size_t n = strlen(map_path);
    if (n < 5 || n >= PATH_MAX_ - 8 || strcasecmp(map_path + n - 4, ".map")) return false;
    ov_mapdl_discard(map_path);
    static const char *const kind[] = { "ovroads", "ovtowns", "map" };   /* the map last: it is what makes the area show */
    for (int k = 0; k < 3; k++) {
        char p[PATH_MAX_], mark[PATH_MAX_ + 8];
        snprintf(p, sizeof p, "%.*s%s", (int)(n - 3), map_path, kind[k]);
        snprintf(mark, sizeof mark, "%s.new", p);
        if (size_of(p) < 0 && size_of(mark) < 0) continue;
        snprintf(mark, sizeof mark, "%s.del", p);
        FILE *f = fopen(mark, "w");
        if (!f || fclose(f) != 0) return false;
    }
    return true;
}

static bool make_dirs(const char *root, const char *path)
{
    char p[PATH_MAX_];
    if (snprintf(p, sizeof p, "%s/%s", root, path) >= (int)sizeof p) return false;
    size_t skip = strlen(root);
    mkdir(root, 0775);
    for (char *c = p + skip + 1;; c++) {
        if (*c && *c != '/') continue;
        char was = *c;
        *c = 0;
        mkdir(p, 0775);
        *c = was;
        if (!was) break;
    }
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000);
}

/* The card is read and written in blocks of this size with read() and write(), not with stdio, which reads 128 bytes at a
 * time; and through internal RAM, because the card driver moves PSRAM one 512-byte sector at a time (as in mapfile.c). */
enum { CARD_BLOCK = 8192 };
static uint8_t *card_buf(void)
{
    uint8_t *b = NULL;
#ifdef ESP_PLATFORM
    b = heap_caps_malloc(CARD_BLOCK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
#endif
    return b ? b : malloc(CARD_BLOCK);
}

/* one transfer into the partial file */
typedef struct {
    const ov_mapdl_net_t *net;
    const char *part;
    int f;                  /* -1: not open */
    uint8_t *buf;           /* CARD_BLOCK, the bytes not written yet */
    size_t fill;
    uint32_t done, total;   /* done: received, `fill` included */
    uint32_t before, all;   /* of the area: bytes of the files before this one, and of all of them */
    ov_mapdl_err_t err;
    uint32_t began;         /* ms, when the body started */
    ov_mapdl_times_t t;
} xfer_t;

static bool write_out(xfer_t *x)
{
    uint32_t t0 = now_ms();
    bool ok = !x->fill || write(x->f, x->buf, x->fill) == (ssize_t)x->fill;
    x->t.write += now_ms() - t0;
    x->fill = 0;
    return ok;
}

static bool on_begin(void *arg, bool partial)
{
    xfer_t *x = arg;
    x->began = now_ms();
    if (!partial) x->done = 0;
    x->buf = card_buf();
    x->f = x->buf ? open(x->part, O_WRONLY | O_CREAT | (partial ? 0 : O_TRUNC), 0664) : -1;
    if (x->f < 0 || lseek(x->f, 0, SEEK_END) != (off_t)x->done) x->err = OV_MAPDL_DISK;
    return x->err == OV_MAPDL_OK;
}

static bool on_data(void *arg, const void *p, size_t n)
{
    xfer_t *x = arg;
    if (n > x->total - x->done) { x->err = OV_MAPDL_BAD; return false; }
    x->t.bytes += (uint32_t)n;
    for (const uint8_t *from = p; n;) {
        /* up to the next multiple of a block in the file, also when it was continued from the middle of one */
        size_t k = CARD_BLOCK - x->done % CARD_BLOCK;
        if (k > n) k = n;
        memcpy(x->buf + x->fill, from, k);
        x->fill += k;
        x->done += (uint32_t)k;
        from += k;
        n -= k;
        if (x->done % CARD_BLOCK == 0 && !write_out(x)) { x->err = OV_MAPDL_DISK; return false; }
    }
    if (x->net->progress && !x->net->progress(x->net->ctx, x->before + x->done, x->all)) { x->err = OV_MAPDL_STOPPED; return false; }
    return true;
}

/* OK, BAD (read to the end and it is not that file), DISK (could not be read: says nothing about the file) or STOPPED
 * (a large file takes a while, and the rider may give up meanwhile). Only BAD is a reason to delete it. */
static ov_mapdl_err_t check(const char *p, const char *want, const ov_mapdl_net_t *net, uint32_t done, uint32_t all)
{
    int f = open(p, O_RDONLY);
    if (f < 0) return OV_MAPDL_DISK;
    bool stopped = false;
    uint8_t *buf = card_buf(), d[32];
    ov_sha256_t h;
    ov_sha256_init(&h);
    ssize_t n = 0;
    while (buf && !stopped && (n = read(f, buf, CARD_BLOCK)) > 0) {
        ov_sha256_update(&h, buf, (size_t)n);
        stopped = net->progress && !net->progress(net->ctx, done, all);
    }
    bool ok = buf && n >= 0;
    close(f);
    free(buf);
    ov_sha256_finish(&h, d);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    if (stopped) return OV_MAPDL_STOPPED;
    if (!ok) return OV_MAPDL_DISK;
    return !strcmp(hex, want) ? OV_MAPDL_OK : OV_MAPDL_BAD;
}

static ov_mapdl_err_t one(const char *root, const char *base, const char *path, const ov_mapdl_file_t *f, const ov_mapdl_net_t *net,
                          uint32_t before, uint32_t all)
{
    char part[PATH_MAX_], url[224], suffix[16];
    /* the hash is in the name: a partial file of an older release is never continued */
    snprintf(suffix, sizeof suffix, ".%.8s.part", f->sha256);
    if (!join(part, root, path, f->name, suffix)) return OV_MAPDL_DISK;
    if (snprintf(url, sizeof url, "%s%s", base, f->name) >= (int)sizeof url) return OV_MAPDL_BAD;
    long had = size_of(part);
    if (had > (long)f->size) { remove(part); had = -1; }
    xfer_t x = { .net = net, .part = part, .f = -1, .done = had > 0 ? (uint32_t)had : 0, .total = f->size,
                 .before = before, .all = all };
    if (x.done < f->size) {
        uint32_t asked = now_ms();
        x.began = asked;
        bool whole = net->get(net->ctx, url, x.done, on_begin, on_data, &x);
        if (x.f >= 0) {   /* also after a drop or a stop: the next call continues from here */
            bool kept = write_out(&x);
            if ((close(x.f) != 0 || !kept) && x.err == OV_MAPDL_OK) x.err = OV_MAPDL_DISK;
        }
        free(x.buf);
        if (x.err == OV_MAPDL_BAD) remove(part);
        if (x.err != OV_MAPDL_OK) return x.err;
        if (!whole || x.done != f->size) return OV_MAPDL_NET;
        x.t.connect = x.began - asked;
        x.t.body = now_ms() - x.began;
    }
    uint32_t t0 = now_ms();
    ov_mapdl_err_t e = check(part, f->sha256, net, before + f->size, all);
    x.t.check = now_ms() - t0;
    if (net->times && (e == OV_MAPDL_OK || e == OV_MAPDL_BAD)) net->times(net->ctx, f->name, &x.t);
    if (e == OV_MAPDL_BAD) remove(part);
    return e;
}

uint32_t ov_mapdl_remaining(const char *root, const ov_mapdl_area_t *a)
{
    uint32_t left = 0;
    for (int i = 0; i < a->n; i++) {
        const ov_mapdl_file_t *f = &a->file[i];
        if (ov_mapdl_have(root, a->path, f)) continue;
        char part[PATH_MAX_], suffix[16];
        snprintf(suffix, sizeof suffix, ".%.8s.part", f->sha256);
        long had = join(part, root, a->path, f->name, suffix) ? size_of(part) : -1;
        left += had > 0 && had <= (long)f->size ? f->size - (uint32_t)had : f->size;
    }
    return left;
}

ov_mapdl_err_t ov_mapdl_fetch(const char *root, const char *base, const ov_mapdl_area_t *a, const ov_mapdl_net_t *net)
{
    if (!make_dirs(root, a->path)) return OV_MAPDL_DISK;
    bool need[OV_MAPDL_FILES];
    uint32_t before = 0, all = 0;
    for (int i = 0; i < a->n; i++) {
        need[i] = !ov_mapdl_have(root, a->path, &a->file[i]);
        if (need[i]) all += a->file[i].size;
    }
    for (int i = 0; i < a->n; i++) {
        if (!need[i]) continue;
        ov_mapdl_err_t e = one(root, base, a->path, &a->file[i], net, before, all);
        if (e != OV_MAPDL_OK) return e;
        before += a->file[i].size;
    }
    if (all && net->progress && !net->progress(net->ctx, all, all)) return OV_MAPDL_STOPPED;
    /* all verified: only now do they become ".new", so a map never arrives without its roads */
    for (int i = 0; i < a->n; i++) {
        if (!need[i]) continue;
        const ov_mapdl_file_t *f = &a->file[i];
        char part[PATH_MAX_], dst[PATH_MAX_], suffix[16];
        snprintf(suffix, sizeof suffix, ".%.8s.part", f->sha256);
        join(part, root, a->path, f->name, suffix);
        if (!join(dst, root, a->path, f->name, ".new")) return OV_MAPDL_DISK;
        remove(dst);
        if (rename(part, dst) != 0) return OV_MAPDL_DISK;
        if (join(dst, root, a->path, f->name, "")) unmark(dst);
        join(dst, root, a->path, f->name, ".sha");
        FILE *s = fopen(dst, "w");
        if (!s) return OV_MAPDL_DISK;
        bool ok = fwrite(f->sha256, 1, 64, s) == 64;
        if (fclose(s) != 0 || !ok) return OV_MAPDL_DISK;
    }
    char done[PATH_MAX_];
    for (int i = 0; i < a->n; i++)   /* partial files of older releases of this area */
        if (join(done, root, a->path, a->file[i].name, "")) ov_mapdl_discard(done);
    return OV_MAPDL_OK;
}

bool ov_mapdl_stage(const char *part, const char *dest)
{
    char p[PATH_MAX_];
    if (snprintf(p, sizeof p, "%s.sha", dest) >= (int)sizeof p) return false;
    remove(p);   /* what arrives is no longer the file of the catalog */
    unmark(dest);
    snprintf(p, sizeof p, "%s.new", dest);
    remove(p);
    return rename(part, size_of(dest) < 0 ? dest : p) == 0;
}

/* names from the catalog and from the phone: only the kind is checked here */
static bool kind_ok(const char *n)
{
    const char *dot = strrchr(n, '.');
    return dot && (!strcasecmp(dot, ".map") || !strcasecmp(dot, ".ovroads") || !strcasecmp(dot, ".ovtowns"));
}

int ov_mapdl_apply(const char *root)
{
    char (*paths)[OV_MAPFILE_PATH] = malloc(OV_MAPFILE_MAX * OV_MAPFILE_PATH);
    if (!paths) return 0;
    int n = ov_mapfiles_list_all(root, ".del", paths, OV_MAPFILE_MAX), done = 0;
    for (int i = 0; i < n; i++) {
        char file[OV_MAPFILE_PATH], side[OV_MAPFILE_PATH + 8];
        strcpy(file, paths[i]);
        file[strlen(file) - 4] = 0;
        if (!kind_ok(strrchr(file, '/') + 1)) continue;
        remove(file);
        snprintf(side, sizeof side, "%s.sha", file);
        remove(side);
        snprintf(side, sizeof side, "%s.new", file);
        remove(side);
        if (size_of(file) < 0) remove(paths[i]);   /* else: tried again at the next start */
    }
    n = ov_mapfiles_list_all(root, ".new", paths, OV_MAPFILE_MAX);
    for (int i = 0; i < n; i++) {
        char dst[OV_MAPFILE_PATH], old[OV_MAPFILE_PATH + 4];
        strcpy(dst, paths[i]);
        dst[strlen(dst) - 4] = 0;
        if (!kind_ok(strrchr(dst, '/') + 1)) continue;
        snprintf(old, sizeof old, "%s.old", dst);
        remove(old);
        bool had = rename(dst, old) == 0;   /* FatFS does not replace in rename() */
        if (rename(paths[i], dst) != 0) {
            if (had) rename(old, dst);
            continue;
        }
        if (had) remove(old);
        done++;
    }
    free(paths);
    return done;
}
