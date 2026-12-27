/* PC tool: draws one frame of app/main/mapview.c (the firmware rasteriser) into a PPM file.
 * Usage: mapshot MAP LAT LON ZOOM light|dark OUT.ppm ROUTE.txt|- [HEADING]
 *        mapshot MAP LAT LON arms          (prints the roads around a point, and the roundabout there)
 * (ROUTE.txt: "lat lon" per line; HEADING in degrees draws the heading-up view)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../../../app/main/mapview.c"

app_cfg_t *config_get(void) { static app_cfg_t c; return &c; }   /* defaults: all names on */

static int32_t *s_rx, *s_ry;
static size_t s_rn;
void route_lock(void) {}
void route_unlock(void) {}
size_t route_points(const int32_t **x, const int32_t **y) { *x = s_rx; *y = s_ry; return s_rn; }
size_t route_profile(const float **cum, const int32_t **ele)   /* nothing ridden: the metres do not matter */
{
    static float *zero;
    free(zero);
    *cum = zero = calloc(s_rn + 1, sizeof *zero);
    *ele = NULL;
    return s_rn;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
int xSemaphoreTake(SemaphoreHandle_t m, unsigned t) { (void)m; (void)t; return 1; }
int xSemaphoreGive(SemaphoreHandle_t m) { (void)m; return 1; }

static int arms(const char *map, double lat, double lon)
{
    if (mapfile_open(&s_maps[0].mf, map) != ESP_OK) return 1;
    s_nmaps = 1;
    s_mtx = xSemaphoreCreateMutex();
    ov_arms_t a = { 0 };
    if (!mapview_arms(lat, lon, &a)) return 1;
    printf("%.5f %.5f: %d arms, %s:", lat, lon, a.n, ov_arms_junction(&a) ? "junction" : "no junction");
    for (int i = 0; i < a.n; i++) printf(" [%.0f %s]", a.bearing[i], a.name[i]);
    printf("\n");
    static ov_roads_t roads;
    ov_ring_t g;
    if (!mapview_roads(lat, lon, &roads)) return 1;
    printf("%d roads, %d points: ", roads.n, roads.n_pts);
    if (ov_ring_find(&roads, &g)) printf("ring %.0f m east, %.0f m north, radius %.0f m\n", g.east, g.north, g.r);
    else printf("no ring\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 5 && strcmp(argv[4], "arms") == 0) return arms(argv[1], atof(argv[2]), atof(argv[3]));
    if (argc < 7) return 2;
    lv_init();   /* glyph decoding needs it; on the device the UI has done it already */
    double lat = atof(argv[2]), lon = atof(argv[3]);
    uint8_t zoom = (uint8_t)atoi(argv[4]);
    s_dark = strcmp(argv[5], "dark") == 0;
    s_w = 240;
    s_h = 320;
    s_back = malloc((size_t)s_w * s_h * 2);
    s_prio = calloc((size_t)s_w * s_h, 1);
    s_edges = malloc(EDGE_MAX * sizeof *s_edges);
    s_active = malloc(EDGE_MAX * sizeof *s_active);
    s_xs = malloc(EDGE_MAX * sizeof *s_xs);
    map_t *m = &s_maps[0];
    if (mapfile_open(&m->mf, argv[1]) != ESP_OK) return 1;
    for (int i = 0; i < s_w * s_h; i++) s_back[i] = s_dark ? k_bg_dark : k_bg_light;
    mapnames_reset(s_w, s_h);
    float heading = argc > 8 ? (float)atof(argv[8]) : 0;
    rotate_view(heading, argc > 8);
    if (!render_map(m, lat, lon, zoom, (1u << L_COUNT) - 1)) return 1;
    if (argc > 7 && strcmp(argv[7], "-") != 0) {
        FILE *f = fopen(argv[7], "r");
        if (!f) return 1;
        double a, o;
        while (fscanf(f, "%lf %lf", &a, &o) == 2) {
            s_rx = realloc(s_rx, (s_rn + 1) * sizeof *s_rx);
            s_ry = realloc(s_ry, (s_rn + 1) * sizeof *s_ry);
            s_rx[s_rn] = (int32_t)mapfile_lon_to_px(o, 20);
            s_ry[s_rn++] = (int32_t)mapfile_lat_to_py(a, 20);
        }
        fclose(f);
        draw_route(mapfile_lon_to_px(lon, 20), mapfile_lat_to_py(lat, 20), zoom, 0, 0, 0);
    }
    mapnames_draw(s_back, s_prio, P_ROUTE_CASING, s_dark ? RGB(0xe8, 0xe8, 0xe8) : RGB(0x22, 0x22, 0x22),
                  s_dark ? k_bg_dark : k_bg_light);
    draw_marker_compass(heading, argc > 8, s_w / 2.0f, s_mid_y);
    FILE *out = fopen(argv[6], "wb");
    if (!out) return 1;
    fprintf(out, "P6\n%d %d\n255\n", (int)s_w, (int)s_h);
    for (int i = 0; i < s_w * s_h; i++) {
        unsigned c = s_back[i], r = c >> 11, g = (c >> 5) & 63, b = c & 31;
        unsigned char px[3] = { (unsigned char)(r << 3 | r >> 2), (unsigned char)(g << 2 | g >> 4),
                                (unsigned char)(b << 3 | b >> 2) };
        fwrite(px, 1, 3, out);
    }
    return fclose(out) != 0;
}
