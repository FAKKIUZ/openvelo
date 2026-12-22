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

static int32_t route_x[2], route_y[2];
void route_lock(void) {}
void route_unlock(void) {}
size_t route_points(const int32_t **x, const int32_t **y) { *x = route_x; *y = route_y; return 2; }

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

/* The route is at least as wide as any road under it. */
static void test_route(void)
{
    uint16_t c;
    for (int z = 14; z <= MAP_ZOOM_MAX; z++) {
        int shift = 20 - z;
        for (int i = 0; i < 2; i++) { route_x[i] = (i ? 2000 : -2000) * (1 << shift); route_y[i] = 0; }
        clear();
        draw_route(0, 0, (uint8_t)z, 0, 0);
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

int main(void)
{
    s_w = W;
    s_h = H;
    s_back = buf;
    s_prio = prio;
    test_roads();
    test_route();
    test_joints();
    test_symbols();
    puts("test_mapdraw: ok");
    return 0;
}
