/* Host test: how app/main/mapview.c draws roads and point symbols. SPDX-License-Identifier: GPL-3.0-or-later */
#include "../../app/main/mapview.c"

#undef NDEBUG
#include <assert.h>

#define W 240
#define H 320
#define BG 0x1234

static app_cfg_t cfg;
app_cfg_t *config_get(void) { return &cfg; }
int64_t esp_timer_get_time(void) { return 0; }
void mapnames_begin(const char *name) { (void)name; }
void mapnames_point(float x, float y) { (void)x; (void)y; }

static int32_t route_x[5], route_y[5];
static float route_cum[5];
static size_t route_n = 2;
void route_lock(void) {}
void route_unlock(void) {}
size_t route_points(const int32_t **x, const int32_t **y) { *x = route_x; *y = route_y; return route_n; }
size_t route_profile(const float **cum, const int32_t **ele) { *cum = route_cum; *ele = NULL; return route_n; }
static ride_mode_t mode;
ride_mode_t ride_mode(void) { return mode; }
static uint32_t gen = 1;
uint32_t route_generation(void) { return gen; }
float route_length_m(void) { return 1000; }
static float left_m, off_m;
bool route_remaining(float *l, float *o) { *l = left_m; *o = off_m; return true; }

static uint16_t buf[W * H], want[W * H];
static uint8_t prio[W * H];

static void clear(void)
{
    for (int i = 0; i < W * H; i++) buf[i] = BG;
    memset(prio, 0, sizeof prio);
}

/* Draws one level road across the screen; returns its thickness, *mid = colour in the middle. */
static int road(const char *tag, uint8_t zoom, uint16_t *mid)
{
    char *tags[] = { (char *)tag };
    map_t map = { .mf = { .n_way_tags = 1, .way_tags = tags } };
    map_apply_layers(&map, ~0u);
    render_t r = { .map = &map, .zoom = zoom, .sx = 1, .sy = 1 };
    int32_t lat[] = { -100, -100 }, lon[] = { -50, W + 50 };
    mapfile_way_t w = { .tag_count = 1, .n_blocks = 1, .n_points = 2, .lat = lat, .lon = lon };
    clear();
    way_cb(&w, &r);
    free(map.tag_style);
    int n = 0;
    for (int y = 0; y < H; y++) n += buf[y * W + W / 2] != BG;
    *mid = buf[100 * W + W / 2];
    return n;
}

/* Pixels touched by a level line w px wide: an even width ends half way in one more pixel. */
static int span(int w) { return w + (w % 2 == 0); }

static void test_roads(void)
{
    static const struct { const char *tag; int w[5]; bool main; } k[] = {   /* widths at 500, 200, 100, 50, 20 m */
        { "highway=primary",       { 3, 5, 6, 8, 10 }, true },
        { "highway=secondary",     { 2, 4, 5, 7, 9 }, true },
        { "highway=tertiary",      { 1, 3, 5, 6, 8 }, true },
        { "highway=residential",   { 1, 2, 4, 5, 7 }, false },
        { "highway=unclassified",  { 1, 2, 4, 5, 7 }, false },
        { "highway=living_street", { 1, 2, 4, 5, 7 }, false },
        { "highway=service",       { 1, 1, 2, 3, 4 }, false },
        { "highway=pedestrian",    { 1, 1, 2, 3, 4 }, false },
    };
    uint16_t c;
    for (int dark = 0; dark < 2; dark++) {
        s_dark = dark;
        for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
            for (int z = 0; z < 5; z++) {
                int w = k[i].w[z], n = road(k[i].tag, (uint8_t)(14 + z), &c);
                bool thin = w == 1 && !k[i].main;                        /* no casing, by day in its colour */
                assert(n == (thin ? 1 : span(w + 2)));
                if (k[i].main) assert(c == (dark ? C_MAIN_D : C_MAIN_L));
                else assert(c == (dark ? C_ROAD_D : thin ? C_RCASE_L : C_ROAD_L));
                if (z) assert(w >= k[i].w[z - 1]);                       /* never thicker when zoomed out */
                if (i) assert(w <= k[i - 1].w[z]);                       /* never thicker than a more important road */
            }
        }
        for (int z = 14; z <= MAP_ZOOM_MAX; z++) assert(road("railway=rail", (uint8_t)z, &c) == 1);
    }
    s_dark = false;
    s_snap = true;                                                       /* pictures of a track keep their own look */
    assert(road("highway=service", 15, &c) == 1 && c == C_ROAD_L);
    s_snap = false;
}

/* What the filter lets through, before the points of a way are decoded. */
static bool passes(const char *tag, uint8_t zoom)
{
    char *tags[] = { (char *)tag };
    map_t map = { .mf = { .n_way_tags = 1, .way_tags = tags }, .zoom = zoom };
    map_apply_layers(&map, ~0u);
    const uint16_t id = 0;
    bool ok = way_filter(&id, 1, &map);
    free(map.tag_style);
    return ok;
}

static void test_snapshot_filter(void)
{
    assert(passes("highway=residential", 14) && passes("natural=wood", 14) && passes("highway=track", 14));   /* the live map: all */
    s_snap = true;
    assert(!passes("highway=residential", 14) && !passes("highway=track", 14) && passes("highway=residential", 15));
    for (uint8_t z = OV_FIT_ZMIN; z <= OV_FIT_ZMAX; z++) {
        assert(!passes("natural=wood", z) && !passes("landuse=meadow", z));
        assert(passes("highway=primary", z) && passes("highway=tertiary", z) && passes("natural=water", z) && passes("waterway=river", z));
    }
    s_snap = false;
}

/* The route is at least as wide as any road under it. */
static void test_route(void)
{
    uint16_t c;
    for (int z = 14; z <= MAP_ZOOM_MAX; z++) {
        int shift = 20 - z;
        for (int i = 0; i < 2; i++) { route_x[i] = (i ? 2000 : -2000) * (1 << shift); route_y[i] = 0; }
        clear();
        draw_route(0, 0, (uint8_t)z, 0, 0, 0);
        int n = 0, x = 0;
        for (; x < W; x++) {                                             /* a column without an arrow */
            bool arrow = false;
            n = 0;
            for (int y = 0; y < H; y++) { n += buf[y * W + x] != BG; arrow |= prio[y * W + x] == P_ARROW; }
            if (!arrow) break;
        }
        int rw = z == 18 ? 10 : z == 17 ? 8 : z == 16 ? 6 : z == 15 ? 5 : 4;
        assert(x < W && n == span(rw + 2));
        assert(n >= road("highway=primary", (uint8_t)z, &c));
    }
}

static int arrow_pixels(int x0, int x1)
{
    int n = 0;
    for (int y = 0; y < H; y++) for (int x = x0; x < x1; x++) n += prio[y * W + x] == P_ARROW;
    return n;
}

/* Colour of the route at column x, away from the arrows. */
static uint16_t route_at(int x)
{
    while (prio[H / 2 * W + x] == P_ARROW) x++;
    return buf[H / 2 * W + x];
}

/* What is ridden is grey, what is still to be ridden is blue, paler on a ridden road that comes back later. */
static void test_ridden(void)
{
    enum { Z = 16, U = 1 << (20 - Z) };                                  /* U: one pixel of the screen */
    for (int dark = 0; dark < 2; dark++) {
        s_dark = dark;
        uint16_t blue = dark ? k_route_dark : k_route_light, grey = dark ? k_trail_dark : k_trail_light, again = dark ? k_again_dark : k_again_light;
        /* once along the road, from the left edge to the right one; a metre is a pixel */
        route_n = 2;
        route_x[0] = -120 * U; route_x[1] = 120 * U;
        route_y[0] = route_y[1] = 0;
        route_cum[1] = 240;
        clear();
        draw_route(0, 0, Z, 0, 0, 100);
        assert(route_at(50) == grey && route_at(90) == grey && route_at(110) == blue && route_at(200) == blue);
        assert(arrow_pixels(8, 95) == 0 && arrow_pixels(105, 230) > 0);  /* no arrows on the grey */
        clear();
        draw_route(0, 0, Z, 0, 0, 0);
        assert(route_at(10) == blue && arrow_pixels(8, 95) > 0);
        int once = arrow_pixels(8, 230);
        clear();
        draw_route(0, 0, Z, 0, 0, 240);
        assert(route_at(10) == grey && route_at(200) == grey);

        /* there and back on the same road, turning at the right edge */
        route_n = 3;
        route_x[2] = route_x[0]; route_y[2] = 0;
        route_cum[2] = 480;
        clear();
        draw_route(0, 0, Z, 0, 0, 100);                                  /* going: the road behind comes back later */
        assert(route_at(6) == again && route_at(50) == again && route_at(110) == blue && route_at(200) == blue);
        clear();
        draw_route(0, 0, Z, 0, 0, 0);                                    /* the arrows of the next passage only */
        assert(arrow_pixels(8, 230) == once);
        clear();
        draw_route(0, 0, Z, 0, 0, 380);                                  /* coming back, at column 100 */
        assert(route_at(50) == blue && route_at(110) == grey && route_at(200) == grey);

        /* up along column 120, then around and across it at the middle: a crossing is not a return */
        route_n = 4;
        route_x[0] = 0; route_y[0] = 100 * U;
        route_x[1] = 0; route_y[1] = -100 * U;
        route_x[2] = -100 * U; route_y[2] = 0;
        route_x[3] = 100 * U; route_y[3] = 0;
        route_cum[1] = 200; route_cum[2] = 341; route_cum[3] = 541;
        clear();
        draw_route(0, 0, Z, 0, 0, 250);
        for (int i = 0; i < W * H; i++) assert(prio[i] != P_ROUTE || buf[i] != again);
        assert(buf[(H / 2 + 50) * W + W / 2] == grey && route_at(60) == blue && route_at(180) == blue);

        /* out to column 120, a loop above, and home: on the loop the way home is paler, back on it full blue */
        route_n = 5;
        route_x[0] = route_x[4] = -120 * U; route_y[0] = route_y[4] = 0;
        route_x[1] = route_x[3] = 0; route_y[1] = route_y[3] = 0;
        route_x[2] = 0; route_y[2] = -100 * U;
        route_cum[1] = 120; route_cum[2] = 220; route_cum[3] = 320; route_cum[4] = 440;
        route_x[2] = 80 * U;
        clear();
        draw_route(0, 0, Z, 0, 0, 160);
        assert(route_at(20) == again && route_at(90) == again);
        clear();
        draw_route(0, 0, Z, 0, 0, 350);
        assert(route_at(20) == blue && route_at(110) == grey);

        /* there and back, the map dragged away from the rider, who is off the screen to the right */
        route_n = 3;
        route_x[0] = route_x[2] = -120 * U; route_x[1] = 1000 * U;
        route_y[0] = route_y[1] = route_y[2] = 0;
        route_cum[1] = 1120; route_cum[2] = 2240;
        clear();
        draw_route(0, 0, Z, 0, 0, 600);
        assert(route_at(20) == again && route_at(190) == again);
        clear();
        draw_route(0, 0, Z, 0, 0, 1640);
        assert(route_at(20) == blue && route_at(190) == blue);
    }
    s_dark = false;
    route_n = 2;
}

static void test_done(void)
{
    mode = RIDE_IDLE;
    left_m = 700;
    assert(route_done_m() == 0);                                         /* no ride: all blue */
    mode = RIDE_RIDING;
    assert(route_done_m() == 300);
    off_m = 80;
    left_m = 100;
    assert(route_done_m() == 300);                                       /* off the route: as it was */
    off_m = 10;
    assert(route_done_m() == 900);
    mode = RIDE_PAUSED;
    assert(route_done_m() == 900);
    off_m = 80;
    gen++;
    assert(route_done_m() == 0);                                         /* another route */
}

/* The early return for joints off the screen loses no pixel. */
static void test_joints(void)
{
    static const int xs[] = { 0, W - 1, W / 2 }, ys[] = { 0, H - 1, H / 2 };
    for (int width = 3; width <= 9; width++) {
        float rad = 0.5f * width - 0.5f;
        for (int k = 0; k < 9; k++) {
            for (int d = 0; d < 17 * 17; d++) {
                int cx = xs[k % 3] + d % 17 - 8, cy = ys[k / 3] + d / 17 - 8;
                clear();
                joint_disc((float)cx, (float)cy, width, 1, P_MINOR);
                for (int y = cy - 8 < 0 ? 0 : cy - 8; y <= cy + 8 && y < H; y++)
                    for (int x = cx - 8 < 0 ? 0 : cx - 8; x <= cx + 8 && x < W; x++) {
                        bool in = (float)((x - cx) * (x - cx) + (y - cy) * (y - cy)) <= rad * rad + 0.25f;
                        assert(buf[y * W + x] == (in ? 1 : BG));
                    }
            }
        }
    }
}

/* Every symbol, also cut by an edge, against the shape worked out pixel by pixel. */
static void test_symbols(void)
{
    static const int at[][2] = { { 120, 160 }, { 60, 90 }, { 3, 5 }, { W - 2, H - 4 } };
    for (int l = L_DRINKING_WATER; l < L_COUNT; l++) {
        for (int k = 0; k < 4; k++) {
            int x = at[k][0], y = at[k][1];
            clear();
            poi_draw(l, x, y);
            memcpy(want, buf, sizeof want);
            clear();
            for (int j = 0; j < 30; j++)
                for (int i = 0; i < 30; i++) {
                    put_aa(x - 15 + i, y - 15 + j, 0xffff, P_POINT, rrect_cover(i - 14.5f, j - 14.5f, 15, 9));
                    put_aa(x - 15 + i, y - 15 + j, k_poi_style[l].color, P_POINT, rrect_cover(i - 14.5f, j - 14.5f, 13, 7));
                }
            const lv_image_dsc_t *g = k_poi_style[l].big;
            int gw = (int)g->header.w, gh = (int)g->header.h, glyph = 0;
            for (int i = 0; i < W * H; i++) {
                int gx = i % W - (x - gw / 2), gy = i / W - (y - gh / 2);
                if (gx >= 0 && gy >= 0 && gx < gw && gy < gh) glyph += want[i] != buf[i];   /* the white picture */
                else assert(want[i] == buf[i]);
            }
            if (k < 2) assert(glyph > 0);
        }
    }
}

/* Where the position is on the screen, and the map area read for it: every point that lands on the screen is inside. */
static void test_view(void)
{
    for (int deg = 0; deg < 360; deg += 7) {
        for (int ahead = 0; ahead < 2; ahead++) {
            rotate_view((float)deg, ahead);
            float px = W / 2.0f, py = ahead ? H * 0.75f : H / 2.0f;
            assert(fabsf(s_mid_y - py) < 0.01f);
            float x = px, y = py;
            turn(&x, &y);
            assert(fabsf(x - px) < 0.01f && fabsf(y - py) < 0.01f);      /* it stays there whatever the heading */
            double x0, y0, x1, y1;
            view_box(&x0, &y0, &x1, &y1);
            int seen = 0;
            for (int dy = -400; dy <= 400; dy += 5) {
                for (int dx = -400; dx <= 400; dx += 5) {
                    x = px + dx;
                    y = py + dy;
                    turn(&x, &y);
                    if (x < 0 || y < 0 || x > W || y > H) continue;
                    seen++;
                    assert(dx >= x0 - 0.01 && dx <= x1 + 0.01 && dy >= y0 - 0.01 && dy <= y1 + 0.01);
                }
            }
            assert(seen > W * H / 25 * 9 / 10);
        }
    }
    rotate_view(0, false);
}

/* Recenter and the town sign: at their place when the arrow is away, else just above it; always on the map. */
static void test_low_place(void)
{
    const int w = 113, h = 32;
    assert(low_place(240, 230, 120, 60, w, h, 12) == 12);                /* the arrow is higher */
    assert(low_place(240, 230, 120, 300, w, h, 12) == 12);               /* it left the map from below */
    assert(low_place(240, 230, 20, 200, w, h, 12) == 12);                /* it is beside it */
    assert(low_place(240, 230, 120, 172.5f, w, 38, 12) == 78);           /* the sign over the arrow at three quarters */
    static const int mh[] = { 115, 172, 230, 288 };                      /* maps of 2 to 5 rows */
    for (int m = 0; m < 4; m++) {
        for (int ay = -40; ay < mh[m] + 40; ay++) {
            int up = low_place(240, mh[m], 120, (float)ay, w, h, 12);
            int top = mh[m] - up - h, sign = low_place(240, mh[m], 120, (float)ay, 222, 38, up + h + 4);
            assert(up >= 12 && top >= 0 && mh[m] - sign - 38 >= 0);
            assert(ay + 17 <= top || ay - 17 >= top + h);                /* Recenter never on the arrow */
            if (m > 0) assert(sign >= up + h);                           /* room for both, but on the smallest map */
        }
    }
    assert(low_place(240, 40, 120, 20, w, 60, 12) == 0);                 /* taller than the map */
}

theme_id_t theme_current(void) { return THEME_LIGHT; }
uint32_t ov_back_generation(void) { return 0; }
uint32_t trail_generation(void) { return 0; }
double mapfile_lon_to_px(double lon, uint8_t zoom) { return (lon + 180) / 360 * 256 * ldexp(1.0, zoom); }
double mapfile_px_to_lon(double px, uint8_t zoom) { return px / (256 * ldexp(1.0, zoom)) * 360 - 180; }
double mapfile_lat_to_py(double lat, uint8_t zoom) { return (0.5 - asinh(tan(lat * M_PI / 180)) / (2 * M_PI)) * 256 * ldexp(1.0, zoom); }
static bool asleep;
bool ov_power_asleep(void) { return asleep; }
static int woken;
int xTaskNotifyGive(TaskHandle_t t) { (void)t; return ++woken; }
static bool taken;
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { (void)s; assert(!taken || !wait); return !taken; }
int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return 1; }

/* The rider moved `px` pixels east at the zoom shown: is the map drawn again? */
static bool follows(double px)
{
    woken = 0;
    s_lon = mapfile_px_to_lon(mapfile_lon_to_px(s_shown_lon, s_zoom) + px, s_zoom);
    mapview_follow();
    return woken > 0;
}

/* While following, a step of FOLLOW_PX is enough; with the screen off the old MOVE_PX. Never twice at once. */
static void test_follow(void)
{
    s_visible = s_have_pos = s_shown = true;
    s_task = (TaskHandle_t)1;
    s_shown_zoom = s_zoom = 16;
    s_shown_lat = s_lat = 45.5;
    s_shown_lon = 9.8;
    s_shown_dark = theme_current() == THEME_DARK;
    s_shown_layers = stored_layers();
    s_shown_names = names_off();
    s_shown_route = route_generation() + (ov_back_generation() << 16);
    s_shown_trail = trail_generation();
    s_shown_heading_up = s_heading_up;
    s_shown_heading = s_heading = 0;
    assert(!follows(0) && !follows(FOLLOW_PX - 0.1) && follows(FOLLOW_PX + 0.1) && follows(-FOLLOW_PX - 0.1));
    /* 20 km/h at zoom 16: one fix (1 s) is a new picture, standing still with 1 m of GPS noise is not */
    double mpp = 40075016.686 * cos(45.5 * M_PI / 180.0) / (256.0 * ldexp(1.0, 16));
    assert(follows(20 / 3.6 / mpp) && !follows(1 / mpp));
    asleep = true;
    assert(!follows(MOVE_PX - 0.1) && follows(MOVE_PX + 0.1));
    asleep = false;
    s_busy = true;
    assert(!follows(100));
    s_busy = false;
    taken = true;                       /* a render has just started: no waiting */
    assert(!follows(100));
    taken = false;
    s_visible = false;
    assert(!follows(100));
    s_visible = true;
    s_heading = HEADING_REDRAW + 1;
    assert(follows(0));
    s_heading = 0;
    s_visible = s_have_pos = s_shown = false;
    s_task = NULL;
}

int main(void)
{
    s_w = W;
    s_h = H;
    rotate_view(0, false);
    s_back = buf;
    s_prio = prio;
    test_view();
    test_low_place();
    test_follow();
    test_roads();
    test_snapshot_filter();
    test_route();
    test_ridden();
    test_done();
    test_joints();
    test_symbols();
    puts("test_mapdraw: ok");
    return 0;
}
