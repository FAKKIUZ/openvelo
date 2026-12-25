/* Host test of app/main/ov_climb.c on a synthetic route. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "datasource.h"
#include "ov_climb.h"

#define N 401          /* a point every 10 m: 1 km flat, 2 km at 6 %, 1 km down */

static char s_dir[] = "/tmp/openvelo_climb_XXXXXX";    /* own folder: several runs at the same time do not meet */

static const char *file(const char *name)
{
    static char path[2][64];
    static int k;
    k ^= 1;
    snprintf(path[k], sizeof path[k], "%s/%s", s_dir, name);
    return path[k];
}

static double num(ds_id_t id)
{
    ds_sample_t s;
    ds_read(id, &s);
    return s.state == DS_VALID ? s.value.number : -1;
}

static void load(int reverse)
{
    static int32_t x[N], y[N], e[N];
    static float cum[N];
    for (int i = 0; i < N; i++) {
        int k = reverse ? N - 1 - i : i;
        x[i] = (1 << 27) + k * 70;
        y[i] = 96000000;
        cum[i] = i * 10.0f;
        e[i] = k < 100 ? 20000 : k <= 300 ? 20000 + (k - 100) * 60 : 32000 - (k - 300) * 60;
    }
    e[150] = OV_ELE_UNKNOWN;                                    /* a gap is interpolated */
    assert(ov_climb_load(x, y, cum, e, N));
}

static double lon_of(int k) { return (((1 << 27) + k * 70) / 268435456.0) * 360 - 180; }

/* waypoints on the synthetic route: out of order, one far away, one with an accent */
static void waypoints(void)
{
    ov_point_t p;
    const ov_track_t *t = ov_climb_track();
    assert(t->at(t->ctx, 0, &p));
    double lat = p.lat / 1e7;
    FILE *f = fopen(file("wpt.gpx"), "w");
    assert(f);
    fprintf(f, "<?xml version=\"1.0\"?>\n<gpx version=\"1.1\" creator=\"test\">\n");
    fprintf(f, "<wpt lat=\"%.7f\" lon=\"%.7f\"><name>Citt\xc3\xa0 &amp; bar</name></wpt>\n", lat, lon_of(300));
    fprintf(f, "<wpt lat=\"%.7f\" lon=\"%.7f\"><name>Fontana</name></wpt>\n", lat + 0.0003, lon_of(100));
    fprintf(f, "<wpt lat=\"%.7f\" lon=\"%.7f\"><name>Lontano</name></wpt>\n", lat + 0.01, lon_of(200));
    fprintf(f, "<wpt lat=\"%.7f\" lon=\"%.7f\"><name>ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789</name></wpt>\n", lat + 0.02, lon_of(50));
    fprintf(f, "<trk><trkseg><trkpt lat=\"%.7f\" lon=\"%.7f\"/><trkpt lat=\"%.7f\" lon=\"%.7f\"/></trkseg></trk></gpx>\n",
            lat, lon_of(0), lat, lon_of(400));
    fclose(f);
    assert(ov_climb_waypoints(file("wpt.gpx")) == 2);
    const char *name;
    uint32_t at;
    assert(t->next_point(t->ctx, 0, &name, &at) && !strcmp(name, "Fontana") && at > 99000 && at < 101000);
    assert(t->next_point(t->ctx, at, &name, &at) && !strcmp(name, "Citta & bar") && at > 299000 && at < 301000);
    assert(!t->next_point(t->ctx, at, &name, &at));
    ov_climb_wpt_t w[OV_WPT_MAX];   /* all four <wpt> are kept for the map, also the ones far from the route */
    assert(ov_climb_wpts(w) == 4 && !strcmp(w[2].name, "Lontano") && w[2].lat > 0 && w[2].lon > 0);
    assert(!strcmp(w[3].name, "ABCDEFGHIJKLMNOPQRSTUVW"));
    assert(ov_climb_waypoints(file("missing.gpx")) == -1 && !t->next_point(t->ctx, 0, &name, &at));
    assert(ov_climb_wpts(w) == 0);                              /* nothing left of the previous file */
    remove(file("wpt.gpx"));
}

/* The map reads the waypoints while the interface changes the route: the list is always whole and of one file. */
static atomic_bool s_stop;
static atomic_int s_seen[2];

static void *reader(void *arg)
{
    while (!atomic_load(&s_stop)) {
        ov_climb_wpt_t w[OV_WPT_MAX];
        int n = ov_climb_wpts(w), which = n && w[0].lat < 0;
        assert(n == 0 || n == OV_WPT_MAX);
        char want[OV_WPT_NAME_LEN];
        memset(want, which ? 'b' : 'A', sizeof want - 1);
        want[sizeof want - 1] = 0;
        for (int i = 0; i < n; i++)
            assert(!strcmp(w[i].name, want) && w[i].lat == (which ? -100000000 : 100000000) && w[i].lon == w[i].lat);
        if (n) atomic_fetch_add(&s_seen[which], 1);
    }
    return NULL;
}

static void near(void)                                          /* a profile, or the message in its place */
{
    const char *why;
    const ov_track_t *t = ov_climb_track();
    assert(t && ov_climb_track_near(true, 0, &why) == t && ov_climb_track_near(true, 50, &why) == t);
    assert(!ov_climb_track_near(true, 50.5f, &why) && !strcmp(why, "Fuori percorso"));
    assert(!ov_climb_track_near(false, 0, &why) && !strcmp(why, "Cerco il GPS..."));
}

static void two_threads(void)
{
    const char *const path[] = { file("a.gpx"), file("b.gpx") };
    for (int k = 0; k < 2; k++) {
        FILE *f = fopen(path[k], "w");
        assert(f);
        fprintf(f, "<gpx version=\"1.1\" creator=\"test\">\n");
        for (int i = 0; i < OV_WPT_MAX; i++)
            fprintf(f, "<wpt lat=\"%d.0\" lon=\"%d.0\"><name>%s</name></wpt>\n", k ? -10 : 10, k ? -10 : 10,
                    k ? "bbbbbbbbbbbbbbbbbbbbbbb" : "AAAAAAAAAAAAAAAAAAAAAAA");
        fprintf(f, "<trk><trkseg><trkpt lat=\"1\" lon=\"1\"/><trkpt lat=\"1\" lon=\"2\"/></trkseg></trk></gpx>\n");
        fclose(f);
    }
    pthread_t t;
    assert(!pthread_create(&t, NULL, reader, NULL));
    for (int i = 0; i < 100000 && (i < 1000 || !atomic_load(&s_seen[0]) || !atomic_load(&s_seen[1])); i++)
        assert(ov_climb_waypoints(path[i & 1]) == 0);          /* far from the route: only for the map */
    atomic_store(&s_stop, true);
    assert(!pthread_join(t, NULL));
    remove(path[0]);
    remove(path[1]);
    assert(atomic_load(&s_seen[0]) && atomic_load(&s_seen[1]));
}

int main(void)
{
    assert(mkdtemp(s_dir));
    assert(!ov_climb_load(NULL, NULL, NULL, NULL, 0) && !ov_climb_track() && ov_climb_at(10, true) == 0);
    load(0);
    const ov_track_t *t = ov_climb_track();
    assert(t && t->total_cm == 400000 && t->climb_count == 1);
    ovr_climb_t c;
    assert(t->climb(t->ctx, 0, &c) && !t->climb(t->ctx, 1, &c));
    assert(t->climb(t->ctx, 0, &c) && c.start_distance_cm > 90000 && c.start_distance_cm < 110000);
    assert(c.end_distance_cm > 290000 && c.end_distance_cm < 310000 && c.ascent_cm > 11700 && c.ascent_cm < 12100);
    ov_point_t p;
    assert(t->at(t->ctx, t->total_cm, &p) && t->max_elevation_cm >= p.elevation_cm && t->max_elevation_cm >= 30000 && t->max_elevation_cm < 40000);
    assert(t->at(t->ctx, 200000, &p) && p.elevation_cm == 26000 && p.lon >= t->min_lon && p.lon <= t->max_lon);

    assert(ov_climb_at(500, true) == 50000 && num(DS_CLIMB_DISTANCE_REM) < 0);   /* before */
    ov_climb_at(2000, true);
    double d = num(DS_CLIMB_DISTANCE_REM), up = num(DS_CLIMB_ASCENT_REM);
    assert(d > 990 && d < 1010 && up > 58 && up < 61);
    ov_climb_info_t ci;                                         /* what the climb page shows */
    assert(ov_climb_info(0, &ci) && ci.before && ci.index == 0 && ci.count == 1 && ci.category == 1);   /* +120 m: Cat. 4 */
    assert(ci.to_start_m > 900 && ci.to_start_m < 1100 && ci.left_m > 1900 && ci.left_m < 2100 && !ci.have_grade);
    assert(ci.have_up && ci.up_m > 115 && ci.up_m < 125 && ci.avg_pct > 5.5 && ci.avg_pct < 6.5);
    assert(ov_climb_info(2000, &ci) && !ci.before && ci.to_start_m == 0 && ci.left_m > 990 && ci.left_m < 1010);
    assert(ci.have_up && ci.up_m > 58 && ci.up_m < 61 && ci.have_grade && ci.grade_pct > 5.9 && ci.grade_pct < 6.1);
    assert(ov_climb_info(2990, &ci) && !ci.have_grade && ci.left_m < 20);   /* the last 20 m: no gradient */
    assert(!ov_climb_info(3100, &ci) && !ov_climb_info(-1, &ci));          /* nothing ahead after the top */
    ov_climb_at(2000, false);                                   /* off the route */
    assert(num(DS_CLIMB_DISTANCE_REM) < 0 && num(DS_CLIMB_ASCENT_REM) < 0);
    assert(ov_climb_at(9999, true) == 400000);

    ov_climb_keep_gain(11000);                                  /* the user filter: +120 m stays above 110 m, goes below 130 m */
    assert(ov_climb_track()->climb_count == 1);
    ov_climb_keep_gain(13000);
    assert(ov_climb_track()->climb_count == 0);
    load(0);

    near();
    waypoints();
    two_threads();
    load(1);                                                    /* ridden backwards: the descent is the climb */
    t = ov_climb_track();
    assert(t->climb_count == 1 && t->climb(t->ctx, 0, &c));
    assert(c.start_distance_cm < 10000 && c.ascent_cm > 5800 && c.end_distance_cm < 110000);
    assert(!ov_climb_load(NULL, NULL, NULL, NULL, 0) && !ov_climb_track());
    const char *why;
    assert(!ov_climb_track_near(true, 0, &why) && !strcmp(why, "Nessun percorso"));
    assert(!ov_climb_track_near(false, 0, &why) && !strcmp(why, "Nessun percorso"));   /* no route comes before no position */
    rmdir(s_dir);
    puts("test_ov_climb: ok");
    return 0;
}
