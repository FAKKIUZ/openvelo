/* Host test: route_scan_step gives the same summary as route_scan, whatever the slice size; original routes
 * (NAVIGATION/route_<n>.bin, made here: no real data) and the list of both kinds. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <utime.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/semphr.h"
#include "route.h"
#include "ov_vroute.h"
#include "esp_timer.h"

static const char *s_dir;
extern FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *p, const char *m)   /* every route file lives in the test directory */
{
    char b[512];
    const char *s = strrchr(p, '/');
    snprintf(b, sizeof b, "%s/%s", s_dir, s ? s + 1 : p);
    return __real_fopen(b, m);
}
static const char *in_dir(const char *p, char *b, size_t n)   /* the card folders are one directory here */
{
    const char *s = strrchr(p, '/');
    if (!strcmp(s, "/routes") || !strcmp(s, "/NAVIGATION")) return s_dir;
    snprintf(b, n, "%s/%s", s_dir, s + 1);
    return b;
}
extern DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *p) { char b[512]; return __real_opendir(in_dir(p, b, sizeof b)); }
extern int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *p, struct stat *st) { char b[512]; return __real_stat(in_dir(p, b, sizeof b), st); }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { return 1; }

static void write_gpx(const char *name, int n, int with_ele)
{
    char b[512];
    snprintf(b, sizeof b, "%s/%s", s_dir, name);
    FILE *f = __real_fopen(b, "w");
    assert(f);
    fputs("<?xml version=\"1.0\"?>\n<gpx version=\"1.1\"><trk><trkseg>\n", f);
    for (int i = 0; i < n; i++) {
        double lat = 45.6943 + i * 0.00008 + 0.0003 * sin(i / 90.0), lon = 9.6598 + i * 0.00011 + 0.0003 * cos(i / 70.0);
        if (with_ele) fprintf(f, "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele><time>2026-12-18T08:00:00Z</time></trkpt>\n", lat, lon, 250 + 80 * sin(i / 400.0));
        else fprintf(f, "<trkpt lat=\"%.6f\" lon=\"%.6f\"/>\n", lat, lon);
    }
    fputs("</trkseg></trk></gpx>\n", f);
    fclose(f);
}

/* ---- a made-up original route ---- */

static size_t put_varint(uint8_t *p, uint32_t v)
{
    size_t n = 0;
    do { p[n] = (v & 0x7F) | (v > 0x7F ? 0x80 : 0); v >>= 7; n++; } while (v);
    return n;
}
static size_t put_field(uint8_t *p, unsigned num, int32_t v)   /* zigzag varint */
{
    size_t n = put_varint(p, num << 3);
    return n + put_varint(p + n, (uint32_t)(v << 1) ^ (uint32_t)(v >> 31));
}
static void put_u32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }

/* `blocks` blocks of `per` points, each block repeating the last point of the one before; `cut`: the file stops short */
static void write_vroute(const char *file, const char *name, uint32_t created, int blocks, int per, int cut)
{
    char b[512];
    snprintf(b, sizeof b, "%s/%s", s_dir, file);
    FILE *f = __real_fopen(b, "wb");
    assert(f);
    uint8_t head[128] = { 0 };
    memcpy(head, &created, 4);
    memcpy(head + 4, name, strlen(name) < 32 ? strlen(name) : 32);
    memcpy(head + 124, "\xA5\x5A\x55\xAA", 4);
    fwrite(head, 1, sizeof head, f);
    for (int k = 0; k < blocks; k++) {
        static uint8_t msg[60000];
        size_t len = 0;
        msg[len++] = 0x0a; msg[len++] = 2; msg[len++] = 0x08; msg[len++] = 0x01;   /* a turn instruction, skipped */
        for (int j = 0; j <= per; j++) {
            int i = k * per + j - (k ? 1 : 0);
            if (!k && j == per) break;
            uint8_t pt[64];
            size_t n = put_field(pt, 1, (int32_t)((45.0 + i * 0.0001) * 2147483648.0 / 180));
            n += put_field(pt + n, 2, (int32_t)(9.0 * 2147483648.0 / 180));
            n += put_field(pt + n, 3, 2500 + i);        /* 250 m, 10 cm a point */
            pt[n++] = 0x45; memset(pt + n, 0, 4); n += 4;   /* heading, a float: skipped */
            msg[len++] = 0x1a;
            len += put_varint(msg + len, (uint32_t)n);
            memcpy(msg + len, pt, n);
            len += n;
        }
        put_u32(f, (uint32_t)len);
        fwrite(msg, 1, len, f);
    }
    if (!cut) put_u32(f, 0xFFFFFFFFu);
    fclose(f);
}

static void same(const route_info_t *a, const route_info_t *b)
{
    assert(a->npoints == b->npoints && a->n == b->n && a->has_ele == b->has_ele && !a->is_fit && !b->is_fit);
    assert(a->len_m == b->len_m && a->climb_m == b->climb_m && a->descent_m == b->descent_m);
    assert(a->min_ele_m == b->min_ele_m && a->max_ele_m == b->max_ele_m);
    assert(a->min_lat == b->min_lat && a->max_lat == b->max_lat && a->min_lon == b->min_lon && a->max_lon == b->max_lon);
    for (size_t i = 0; i < a->n; i++) assert(a->x20[i] == b->x20[i] && a->y20[i] == b->y20[i] && a->ele[i] == b->ele[i] && a->dist_m[i] == b->dist_m[i]);
    assert(a->dist_m[0] == 0 && a->dist_m[a->n - 1] == a->len_m);   /* up to the end, however few the points */
    for (size_t i = 1; i < a->n; i++) assert(a->dist_m[i] >= a->dist_m[i - 1]);
}

static void sliced(const char *name, size_t max_points, size_t slice, route_info_t *out, int *steps)
{
    route_scan_t *s = route_scan_begin(name, max_points);
    assert(s);
    int r, n = 0;
    while ((r = route_scan_step(s, slice, out)) == ROUTE_SCAN_MORE) n++;
    assert(r == 0);
    *steps = n + 1;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    s_dir = argv[1];
    write_gpx("ele.gpx", 3000, 1);
    write_gpx("flat.gpx", 500, 0);
    const size_t points[] = { 24, 100, 4000 };
    const size_t slices[] = { 1, 4096, 20000, (size_t)1 << 30 };
    write_vroute("route_7.bin", "Giro finto", 1700000000u, 40, 30, 0);
    write_vroute("route_8.bin", "Un nome molto lungo che finisce \xC3\xA8", 1900000000u, 2, 10, 0);
    write_vroute("route_9.bin", "Rotto", 2000000000u, 3, 10, 1);
    write_vroute("reroute_use.bin", "no", 2000000000u, 1, 10, 0);
    for (const char *const *nm = (const char *[]){ "ele.gpx", "flat.gpx", "NAVIGATION/route_7.bin", NULL }; *nm; nm++) {
        for (unsigned p = 0; p < 3; p++) {
            route_info_t whole;
            assert(route_scan(*nm, points[p], &whole) == 0 && whole.npoints > 100 && whole.n <= points[p]);
            route_info_t all;                                            /* every point: the thinned track ends in the same place */
            assert(route_scan(*nm, 4000, &all) == 0 && all.n == all.npoints);
            assert(all.x20[all.n - 1] == whole.x20[whole.n - 1] && all.y20[all.n - 1] == whole.y20[whole.n - 1]);
            assert(all.ele[all.n - 1] == whole.ele[whole.n - 1]);
            route_info_free(&all);
            for (unsigned k = 0; k < 4; k++) {
                route_info_t part;
                int steps;
                sliced(*nm, points[p], slices[k], &part, &steps);
                same(&whole, &part);
                if (k == 0) assert(steps > (**nm == 'e' ? 50 : 3));   /* a 4 KB slice really is many calls on a 330 KB / 22 KB file */
                if (k == 3) assert(steps == 1);
                route_info_free(&part);
            }
            route_info_free(&whole);
        }
    }
    /* a file without a track point: an error, the same as route_scan */
    char b[512];
    snprintf(b, sizeof b, "%s/empty.gpx", s_dir);
    FILE *f = __real_fopen(b, "w");
    fputs("<gpx></gpx>\n", f);
    fclose(f);
    route_info_t e;
    assert(route_scan("empty.gpx", 24, &e) != 0);
    route_scan_t *s = route_scan_begin("empty.gpx", 24);
    assert(s && route_scan_step(s, 1 << 20, &e) != 0 && e.x20 == NULL);
    assert(route_scan_begin("missing.gpx", 24) == NULL);           /* no such file */
    assert(route_scan_begin("ride.fit", 24) == NULL);               /* FIT: use route_scan */
    s = route_scan_begin("ele.gpx", 24);                             /* stopped halfway: released, nothing to free by hand */
    assert(s && route_scan_step(s, 4096, &e) == ROUTE_SCAN_MORE);
    route_scan_cancel(s);
    route_scan_cancel(NULL);
    {   /* max_bytes 0 still advances: the loop ends */
        route_info_t z;
        s = route_scan_begin("ele.gpx", 24);
        int r, n = 0;
        while ((r = route_scan_step(s, 0, &z)) == ROUTE_SCAN_MORE) assert(++n < 1000);
        assert(r == 0);
        route_info_free(&z);
    }
    /* the original route: every point once, names, a cut file refused */
    assert(ov_vroute_is("NAVIGATION/route_7.bin") && !ov_vroute_is("NAVIGATION/reroute_use.bin") && !ov_vroute_is("FITS/FIT/1.fit"));
    route_info_t v;
    assert(route_scan("NAVIGATION/route_7.bin", 4000, &v) == 0);
    assert(v.npoints == 1200 && v.has_ele && fabsf(v.len_m - 1199 * 11.12f) < 20);
    assert(fabsf(v.min_ele_m - 250) < 0.2f && fabsf(v.max_ele_m - 369.9f) < 0.2f && v.climb_m > 110);
    route_info_free(&v);
    assert(route_scan("NAVIGATION/route_9.bin", 100, &v) != 0);
    route_scan_t *cut = route_scan_begin("NAVIGATION/route_9.bin", 100);
    int r;
    while ((r = route_scan_step(cut, 100, &v)) == ROUTE_SCAN_MORE) {}
    assert(r != 0);
    assert(route_load("NAVIGATION/route_7.bin", false) == 0 && route_loaded() && route_length_m() > 13000);
    /* the age of the position on the route; without a new one the distance left stays */
    float left, still;
    assert(!route_tracked_within(UINT32_MAX) && !route_remaining(&left, NULL));
    sim_clock_set_us(5000000);
    route_track(45.7, 9.67, -1, 0);
    assert(route_tracked_within(0) && route_remaining(&left, NULL));
    sim_clock_advance_ms(30000);
    assert(route_tracked_within(30000) && !route_tracked_within(29999) && route_remaining(&still, NULL) && still == left);
    route_track(45.7, 9.67, -1, 0);
    assert(route_tracked_within(0));
    route_clear();
    assert(!route_tracked_within(UINT32_MAX));
    char t[64];
    route_title("NAVIGATION/route_7.bin", t, sizeof t);
    assert(!strcmp(t, "Giro finto"));
    route_title("NAVIGATION/route_8.bin", t, sizeof t);
    assert(!strncmp(t, "Un nome molto lungo", 19) && ((unsigned char)t[strlen(t) - 1]) != 0xC3);
    route_title("flat.gpx", t, sizeof t);
    assert(!strcmp(t, "flat.gpx"));

    /* one list, newest first: ours by file date, theirs by the date inside */
    char path[512];
    snprintf(path, sizeof path, "%s/ele.gpx", s_dir);
    utime(path, &(struct utimbuf){ 1800000000, 1800000000 });
    snprintf(path, sizeof path, "%s/flat.gpx", s_dir);
    utime(path, &(struct utimbuf){ 1600000000, 1600000000 });
    snprintf(path, sizeof path, "%s/empty.gpx", s_dir);
    utime(path, &(struct utimbuf){ 1500000000, 1500000000 });
    char names[8][ROUTE_NAME_MAX];
    int total = 0;
    assert(route_list(names, 8, &total) == 6 && total == 6);   /* empty.gpx comes from the cases above; a cut route is listed, then refused */
    assert(!strcmp(names[0], "NAVIGATION/route_9.bin") && !strcmp(names[1], "NAVIGATION/route_8.bin"));
    assert(!strcmp(names[2], "ele.gpx") && !strcmp(names[3], "NAVIGATION/route_7.bin") && !strcmp(names[4], "flat.gpx"));
    assert(route_list(names, 2, &total) == 2 && total == 6 && !strcmp(names[1], "NAVIGATION/route_8.bin"));
    assert(route_list(names, 2, NULL) == 2);

    printf("PASS: route_scan_step equals route_scan for every slice size, errors and cancel\n");
    return 0;
}
