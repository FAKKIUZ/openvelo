/* Host test of app/main/ov_mapdl.c and ov_sha256.c, with a fake network. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include "ov_mapflow.h"
#include "ov_mapdl.h"
#include "ov_sha256.h"

static char root[] = "/tmp/ovmapdlXXXXXX";
static char map[5000], roads[3000];

static void hash(const void *p, size_t n, char hex[65])
{
    ov_sha256_t s;
    uint8_t d[32];
    ov_sha256_init(&s);
    ov_sha256_update(&s, p, n);
    ov_sha256_finish(&s, d);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
}

/* the fake server: drops after `cut` bytes (0 = never), may ignore Range */
static size_t cut;
static int ignore_range, calls;
static uint32_t last_from;

static bool get(void *ctx, const char *url, uint32_t from,
                bool (*begin)(void *, bool), bool (*data)(void *, const void *, size_t), void *arg)
{
    const char *body = strstr(url, ".ovroads") ? roads : map;
    size_t size = strstr(url, ".ovroads") ? sizeof roads : sizeof map;
    calls++;
    last_from = from;
    size_t at = from && !ignore_range ? from : 0, sent = 0;
    if (!begin(arg, at > 0)) return false;
    while (at < size) {
        size_t n = size - at < 700 ? size - at : 700;
        if (cut && sent + n > cut) return false;
        if (!data(arg, body + at, n)) return false;
        at += n;
        sent += n;
    }
    return true;
}

static bool stop(void *ctx, uint32_t done, uint32_t total) { return false; }

static long size_of(const char *rel)
{
    char p[256];
    snprintf(p, sizeof p, "%s/europe/italy/lombardia/%s", root, rel);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

/* index of the countries, "update available", deletion at the next start */
static void index_and_delete(void)
{
    static ov_mapdl_index_t ix;
    const char *ok = "{\"version\":1,\"countries\":[{\"path\":\"europe/italy\",\"date\":\"2026-12-16\","
        "\"catalog\":\"https://github.com/FAKKIUZ/openvelo-maps/releases/download/europe-italy-8/catalog.json\"}]}";
    assert(ov_mapdl_parse_index(ok, strlen(ok), &ix) && ix.n == 1 && !strcmp(ix.country[0].path, "europe/italy"));
    const char *bad = "{\"version\":1,\"countries\":[{\"path\":\"europe/italy\",\"catalog\":\"https://example.com/c.json\"}]}";
    assert(!ov_mapdl_parse_index(bad, strlen(bad), &ix));
    const char *path = "{\"version\":1,\"countries\":[{\"path\":\"../x\",\"catalog\":\"https://github.com/FAKKIUZ/openvelo-maps/releases/download/a/c.json\"}]}";
    assert(!ov_mapdl_parse_index(path, strlen(path), &ix));
    assert(!ov_mapdl_parse_index("{}", 2, &ix));
    static char big[32768];   /* a full index is read; one country more is refused */
    for (int extra = 0; extra <= 1; extra++) {
        int n = snprintf(big, sizeof big, "{\"version\":1,\"countries\":[");
        for (int i = 0; i < OV_MAPDL_COUNTRIES + extra; i++)
            n += snprintf(big + n, sizeof big - n, "%s{\"path\":\"africa/c\",\"catalog\":\"https://github.com/FAKKIUZ/openvelo-maps/releases/download/a/c.json\"}", i ? "," : "");
        n += snprintf(big + n, sizeof big - n, "]}");
        assert(n < (int)sizeof big && ov_mapdl_parse_index(big, n, &ix) == !extra);
    }

    char dir[] = "/tmp/ovmapdelXXXXXX", p[256], cmd[512];
    assert(mkdtemp(dir));
    snprintf(cmd, sizeof cmd, "mkdir -p %s/europe/italy/molise && cd %s/europe/italy/molise && printf map > molise.map && printf road > molise.ovroads", dir, dir);
    assert(system(cmd) == 0);
    ov_mapdl_area_t a = { .path = "europe/italy/molise", .n = 1 };
    strcpy(a.file[0].name, "molise.map");
    a.file[0].size = 3;
    memset(a.file[0].sha256, 'a', 64);
    assert(!ov_mapdl_outdated(dir, &a));                 /* copied by hand: nothing to compare */
    snprintf(p, sizeof p, "%s/europe/italy/molise/molise.map.sha", dir);
    FILE *f = fopen(p, "w");
    assert(f && fputs(a.file[0].sha256, f) >= 0 && fclose(f) == 0);
    assert(!ov_mapdl_outdated(dir, &a));
    a.file[0].sha256[0] = 'b';
    assert(ov_mapdl_outdated(dir, &a));
    a.file[0].sha256[0] = 'a';

    snprintf(p, sizeof p, "%s/europe/italy/molise/molise.map", dir);
    assert(!ov_mapdl_removed(p) && !ov_mapdl_remove("/tmp/x.txt"));
    assert(ov_mapdl_remove(p) && ov_mapdl_removed(p));
    assert(access(p, F_OK) == 0);                        /* still there: it may be open */
    assert(!ov_mapdl_have(dir, a.path, &a.file[0]));     /* can be downloaded again */
    assert(ov_mapdl_apply(dir) == 0);
    assert(access(p, F_OK) != 0 && !ov_mapdl_removed(p));
    snprintf(p, sizeof p, "%s/europe/italy/molise/molise.ovroads", dir);
    assert(access(p, F_OK) != 0);
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);
}

/* leftovers of interrupted downloads, and the back arrow of the download page */
static void partial_and_back(void)
{
    char dir[] = "/tmp/ovmappartXXXXXX", p[256], cmd[512];
    assert(mkdtemp(dir));
    snprintf(cmd, sizeof cmd, "cd %s && touch molise.map molise.map.aaaaaaaa.part molise.ovroads.bbbbbbbb.part veneto.map.cccccccc.part", dir);
    assert(system(cmd) == 0);
    snprintf(p, sizeof p, "%s/molise.map", dir);
    ov_mapdl_discard(p);
    assert(access(p, F_OK) == 0);
    snprintf(p, sizeof p, "%s/molise.map.aaaaaaaa.part", dir);
    assert(access(p, F_OK) != 0);
    snprintf(p, sizeof p, "%s/molise.ovroads.bbbbbbbb.part", dir);
    assert(access(p, F_OK) != 0);
    snprintf(p, sizeof p, "%s/veneto.map.cccccccc.part", dir);
    assert(access(p, F_OK) == 0);                        /* another area: untouched */
    snprintf(cmd, sizeof cmd, "touch %s/molise.map.dddddddd.part", dir);
    assert(system(cmd) == 0);
    snprintf(p, sizeof p, "%s/molise.map", dir);
    assert(ov_mapdl_remove(p));                          /* deleting a map takes its leftovers with it */
    snprintf(p, sizeof p, "%s/molise.map.dddddddd.part", dir);
    assert(access(p, F_OK) != 0);
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);

    assert(ov_mapdl_is_part("molise.map.0a1b2c3d.part") && ov_mapdl_is_part("x.ovroads.aaaaaaaa.part"));
    assert(!ov_mapdl_is_part("upload.part") && !ov_mapdl_is_part("molise.map.part") && !ov_mapdl_is_part("molise.map.zzzzzzzz.part"));

    assert(ov_mapflow_back(MF_DL, OV_MAPNET_DOWNLOADING) == MF_BACK_ASK);
    assert(ov_mapflow_back(MF_DL, OV_MAPNET_ERROR) == MF_REG);
    assert(ov_mapflow_back(MF_DL, OV_MAPNET_DONE) == MF_REG);
    assert(ov_mapflow_back(MF_CONFIRM, OV_MAPNET_READY) == MF_REG);
    assert(ov_mapflow_back(MF_REG, OV_MAPNET_ERROR) == MF_STATE);
    assert(ov_mapflow_back(MF_STATE, OV_MAPNET_READY) == MF_CONT);
    assert(ov_mapflow_back(MF_CONT, OV_MAPNET_READY) == MF_BACK_EXIT);
    assert(ov_mapflow_back(MF_NET, OV_MAPNET_ERROR) == MF_BACK_EXIT);
    assert(ov_mapflow_back(MF_NET, OV_MAPNET_CONNECTING) == MF_BACK_EXIT);
    assert(ov_mapflow_back(MF_REG, OV_MAPNET_NO_WIFI) == MF_BACK_EXIT);
}

/* progress of the whole area, space still needed, and giving up after the last byte */
static int pr_calls, pr_stop_at;
static uint32_t pr_first, pr_total;
static bool pr_get(void *ctx, const char *url, uint32_t from,
                   bool (*begin)(void *arg, bool partial), bool (*data)(void *arg, const void *p, size_t n), void *arg)
{
    (void)ctx; (void)url;
    return begin(arg, from > 0) && data(arg, "roads" + from, 5 - from);
}
static bool pr_progress(void *ctx, uint32_t done, uint32_t total)
{
    (void)ctx;
    if (!pr_calls++) pr_first = done;
    pr_total = total;
    return pr_calls != pr_stop_at;
}
static void area_progress(void)
{
    char dir[] = "/tmp/ovmapprogXXXXXX", p[256], cmd[512];
    assert(mkdtemp(dir));
    ov_mapdl_area_t a = { .path = "europe/x", .n = 2 };
    strcpy(a.file[0].name, "x.map");
    strcpy(a.file[1].name, "x.ovroads");
    static const char zeros[200];
    const void *body[2] = { zeros, "roads" };
    a.file[0].size = 200; a.file[1].size = 5;
    for (int i = 0; i < 2; i++) {
        ov_sha256_t h; uint8_t d[32];
        ov_sha256_init(&h); ov_sha256_update(&h, body[i], a.file[i].size); ov_sha256_finish(&h, d);
        for (int k = 0; k < 32; k++) sprintf(a.file[i].sha256 + 2 * k, "%02x", d[k]);
    }
    assert(ov_mapdl_remaining(dir, &a) == 205);
    snprintf(cmd, sizeof cmd, "mkdir -p %s/europe/x && head -c 200 /dev/zero > %s/europe/x/x.map.%.8s.part", dir, dir, a.file[0].sha256);
    assert(system(cmd) == 0);
    assert(ov_mapdl_remaining(dir, &a) == 5);

    ov_mapdl_net_t net = { .get = pr_get, .progress = pr_progress };
    /* calls: check of the map, the 5 bytes of the roads, check of the roads, the last one before the files move */
    for (pr_stop_at = 1; pr_stop_at <= 4; pr_stop_at++) {
        snprintf(p, sizeof p, "%s/europe/x/x.ovroads.%.8s.part", dir, a.file[1].sha256);
        remove(p);                                       /* every try: the map is there, the roads are not */
        pr_calls = 0;
        assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_STOPPED);
        assert(pr_total == 205);
        snprintf(p, sizeof p, "%s/europe/x/x.map.new", dir);
        assert(access(p, F_OK) != 0);                    /* nothing installed */
        snprintf(p, sizeof p, "%s/europe/x/x.map.%.8s.part", dir, a.file[0].sha256);
        assert(access(p, F_OK) == 0);                    /* and nothing lost */
    }
    pr_stop_at = 0; pr_calls = 0;
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_OK);
    assert(pr_first == 200);                             /* starts from what was already there */
    assert(ov_mapdl_remaining(dir, &a) == 0);
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);
}

/* a file of several reads: right, then with one wrong byte at the end; the times are reported both ways */
static uint8_t big[20001];
static int tm_calls;
static uint32_t tm_bytes;
static bool big_get(void *ctx, const char *url, uint32_t from, bool (*begin)(void *arg, bool partial),
                    bool (*data)(void *arg, const void *p, size_t n), void *arg)
{
    return begin(arg, from > 0) && data(arg, big + from, 7000) && data(arg, big + from + 7000, sizeof big - from - 7000);
}
static void tm(void *ctx, const char *name, const ov_mapdl_times_t *t)
{
    assert(!strcmp(name, "x.map") && t->write <= t->body);
    tm_calls++;
    tm_bytes = t->bytes;
}
static void long_file(void)
{
    char dir[] = "/tmp/ovmaplongXXXXXX", p[256], cmd[128];
    assert(mkdtemp(dir));
    for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i * 7 + i / 251);
    ov_mapdl_area_t a = { .path = "europe/x", .n = 1 };
    strcpy(a.file[0].name, "x.map");
    a.file[0].size = sizeof big;
    hash(big, sizeof big, a.file[0].sha256);
    ov_mapdl_net_t net = { .get = big_get, .times = tm };
    big[sizeof big - 1] ^= 1;
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_BAD && tm_calls == 1 && tm_bytes == sizeof big);
    snprintf(p, sizeof p, "%s/europe/x/x.map.%.8s.part", dir, a.file[0].sha256);
    assert(access(p, F_OK) != 0);
    big[sizeof big - 1] ^= 1;
    FILE *f = fopen(p, "wb");                            /* continued from byte 5000 */
    assert(f && fwrite(big, 1, 5000, f) == 5000 && fclose(f) == 0);
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_OK && tm_calls == 2 && tm_bytes == sizeof big - 5000);
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);
}

/* pieces of odd sizes, dropped and continued at odd places: every byte received is on the card, and in its place */
static size_t odd_cut;
static bool odd_get(void *ctx, const char *url, uint32_t from, bool (*begin)(void *arg, bool partial),
                    bool (*data)(void *arg, const void *p, size_t n), void *arg)
{
    static const size_t piece[] = { 1, 700, 8192, 3, 4096, 9000 };
    if (!begin(arg, from > 0)) return false;
    for (size_t at = from, k = 0; at < sizeof big; k++) {
        size_t end = at < odd_cut ? odd_cut : sizeof big, n = piece[k % 6];
        if (n > end - at) n = end - at;
        if (!data(arg, big + at, n)) return false;
        at += n;
        if (at == odd_cut) return false;
    }
    return true;
}
static void blocks_and_drops(void)
{
    static const size_t cuts[] = { 1, 5001, 8191, 8192, 8193, 16384, 20000 };
    char dir[] = "/tmp/ovmapblockXXXXXX", p[256], cmd[128];
    assert(mkdtemp(dir));
    ov_mapdl_area_t a = { .path = "europe/x", .n = 1 };
    strcpy(a.file[0].name, "x.map");
    a.file[0].size = sizeof big;
    hash(big, sizeof big, a.file[0].sha256);
    ov_mapdl_net_t net = { .get = odd_get };
    struct stat st;
    snprintf(p, sizeof p, "%s/europe/x/x.map.%.8s.part", dir, a.file[0].sha256);
    for (int i = 0; i < 7; i++) {                        /* every drop leaves exactly what had arrived */
        odd_cut = cuts[i];
        assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_NET);
        assert(stat(p, &st) == 0 && st.st_size == (off_t)cuts[i]);
    }
    odd_cut = 0;
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_OK);

    /* a full card, on a whole block and on the rest at the end: said as such, never a finished file */
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit was, small;
    assert(getrlimit(RLIMIT_FSIZE, &was) == 0);
    snprintf(cmd, sizeof cmd, "rm %s/europe/x/x.map*", dir);
    assert(system(cmd) == 0);
    for (int i = 0; i < 2; i++) {
        small = was;
        small.rlim_cur = i ? 20000 : 10000;
        assert(setrlimit(RLIMIT_FSIZE, &small) == 0);
        ov_mapdl_err_t e = ov_mapdl_fetch(dir, "http://x/", &a, &net);
        assert(setrlimit(RLIMIT_FSIZE, &was) == 0);
        assert(e == OV_MAPDL_DISK);
        snprintf(p, sizeof p, "%s/europe/x/x.map.new", dir);
        assert(access(p, F_OK) != 0);
    }
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_OK);   /* room again: it continues */
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);
}

/* a card that cannot be read says nothing about the file: it must stay. A folder opens but every read of it fails. */
static void unreadable_part(void)
{
    char dir[] = "/tmp/ovmapreadXXXXXX", p[256];
    assert(mkdtemp(dir));
    ov_mapdl_area_t a = { .path = "europe/x", .n = 1 };
    strcpy(a.file[0].name, "x.map");
    memset(a.file[0].sha256, 'a', 64);
    snprintf(p, sizeof p, "%s/europe", dir);
    assert(mkdir(p, 0700) == 0);
    snprintf(p, sizeof p, "%s/europe/x", dir);
    assert(mkdir(p, 0700) == 0);
    snprintf(p, sizeof p, "%s/europe/x/x.map.aaaaaaaa.part", dir);
    assert(mkdir(p, 0700) == 0);
    struct stat st;
    assert(stat(p, &st) == 0);
    a.file[0].size = (uint32_t)st.st_size;   /* "already complete": straight to the sha256 check */
    ov_mapdl_net_t net = { .get = pr_get };
    assert(ov_mapdl_fetch(dir, "http://x/", &a, &net) == OV_MAPDL_DISK);
    assert(access(p, F_OK) == 0);
    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    assert(system(cmd) == 0);
}

int main(void)
{
    long_file();
    blocks_and_drops();
    unreadable_part();
    area_progress();
    partial_and_back();
    index_and_delete();
    char hex[65];
    hash("abc", 3, hex);
    assert(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    hash("", 0, hex);
    assert(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);
    assert(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));

    for (size_t i = 0; i < sizeof map; i++) map[i] = (char)(i * 7);
    for (size_t i = 0; i < sizeof roads; i++) roads[i] = (char)(i * 11);
    char hm[65], hr[65], json[1024];
    hash(map, sizeof map, hm);
    hash(roads, sizeof roads, hr);
    const char *fmt = "{\"version\":%d,\"date\":\"2026-12-16\","
        "\"base\":\"%s\",\"shared\":[],\"regions\":[{\"name\":\"Lombardia\",\"path\":\"%s\",\"files\":["
        "{\"name\":\"%s\",\"size\":5000,\"sha256\":\"%s\"},{\"name\":\"lombardia.ovroads\",\"size\":3000,\"sha256\":\"%s\"}]}]}";
    const char *base = "https://github.com/FAKKIUZ/openvelo-maps/releases/download/maps-2026-12/";
    static ov_mapdl_catalog_t c;
#define PARSE(v, b, p, n) (snprintf(json, sizeof json, fmt, v, b, p, n, hm, hr), ov_mapdl_parse(json, strlen(json), &c))
    assert(!PARSE(2, base, "europe/italy/lombardia", "lombardia.map"));
    assert(!PARSE(1, "https://example.com/", "europe/italy/lombardia", "lombardia.map"));
    assert(!PARSE(1, base, "../config", "lombardia.map"));
    assert(!PARSE(1, base, "/europe/italy", "lombardia.map"));
    assert(!PARSE(1, base, "europe", "lombardia.map"));
    assert(!PARSE(1, base, "europe/italy/lombardia", "../x.map"));
    assert(!PARSE(1, base, "europe/italy/lombardia", "x.bin"));
    assert(!ov_mapdl_parse("{", 1, &c));
    assert(PARSE(1, base, "europe/slovenia", "slovenia.map"));
    assert(PARSE(1, base, "europe/italy/lombardia", "lombardia.map"));
    assert(c.n_areas == 1 && c.area[0].n == 2 && c.area[0].file[0].size == 5000);

    assert(mkdtemp(root));
    const ov_mapdl_area_t *a = &c.area[0];
    ov_mapdl_net_t net = { .get = get };
    char part[96], rpart[96];
    snprintf(part, sizeof part, "lombardia.map.%.8s.part", hm);
    snprintf(rpart, sizeof rpart, "lombardia.ovroads.%.8s.part", hr);

    cut = 2100;   /* the line drops */
    assert(ov_mapdl_fetch(root, c.base, a, &net) == OV_MAPDL_NET);
    assert(size_of(part) == 2100 && size_of("lombardia.map.new") < 0);
    assert(!ov_mapdl_have(root, a->path, &a->file[0]));
    cut = 2900;   /* resumes, finishes the map, drops in the roads: nothing is offered for installation */
    assert(ov_mapdl_fetch(root, c.base, a, &net) == OV_MAPDL_NET);
    assert(size_of(part) == 5000 && size_of("lombardia.map.new") < 0 && size_of(rpart) > 0);
    cut = 0;
    calls = 0;
    assert(ov_mapdl_fetch(root, c.base, a, &net) == OV_MAPDL_OK);
    assert(calls == 1 && last_from > 0);   /* only the rest of the roads */
    assert(size_of("lombardia.map.new") == 5000 && size_of("lombardia.ovroads.new") == 3000);
    assert(ov_mapdl_have(root, a->path, &a->file[0]));
    calls = 0;
    assert(ov_mapdl_fetch(root, c.base, a, &net) == OV_MAPDL_OK && calls == 0);

    assert(ov_mapdl_apply(root) == 2);
    assert(size_of("lombardia.map") == 5000 && size_of("lombardia.map.new") < 0);
    assert(ov_mapdl_have(root, a->path, &a->file[0]));
    assert(ov_mapdl_apply(root) == 0);

    /* a new release of the map: wrong bytes are refused, the installed one stays */
    ov_mapdl_area_t next = *a;
    map[10] ^= 1;
    hash(map, sizeof map, next.file[0].sha256);
    map[10] ^= 1;
    assert(ov_mapdl_fetch(root, c.base, &next, &net) == OV_MAPDL_BAD);
    assert(size_of("lombardia.map") == 5000 && size_of("lombardia.map.new") < 0);

    /* the rider cancels */
    map[10] ^= 1;
    hash(map, sizeof map, next.file[0].sha256);
    net.progress = stop;
    assert(ov_mapdl_fetch(root, c.base, &next, &net) == OV_MAPDL_STOPPED);
    net.progress = NULL;

    /* a server that ignores Range sends the whole file again */
    ignore_range = 1;
    assert(ov_mapdl_fetch(root, c.base, &next, &net) == OV_MAPDL_OK && last_from == 700);
    assert(ov_mapdl_apply(root) == 1 && size_of("lombardia.map") == 5000);

    /* a file from the phone: in place at once if new, at the next start if it replaces one */
    char up[256], dst[256], waiting[256];
    snprintf(up, sizeof up, "%s/upload.part", root);
    snprintf(dst, sizeof dst, "%s/My_Ride.map", root);
    snprintf(waiting, sizeof waiting, "%s/My_Ride.map.new", root);
    struct stat st;
    FILE *u = fopen(up, "w");
    assert(u && fputs("one", u) >= 0 && fclose(u) == 0);
    assert(ov_mapdl_stage(up, dst) && stat(dst, &st) == 0 && st.st_size == 3);
    u = fopen(up, "w");
    assert(u && fputs("second", u) >= 0 && fclose(u) == 0);
    assert(ov_mapdl_stage(up, dst));
    assert(stat(dst, &st) == 0 && st.st_size == 3 && stat(waiting, &st) == 0 && st.st_size == 6);
    assert(ov_mapdl_apply(root) == 1);
    assert(stat(dst, &st) == 0 && st.st_size == 6 && stat(waiting, &st) != 0);

    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -r %s", root);
    assert(system(cmd) == 0);
    puts("ok ov_mapdl");
    return 0;
}
