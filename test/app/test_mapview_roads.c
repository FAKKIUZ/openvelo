/* Host test: mapview_roads() (app/main/mapview.c), the roads around a point. SPDX-License-Identifier: GPL-3.0-or-later */
#include "../../app/main/mapview.c"

#undef NDEBUG
#include <assert.h>

static int taken;
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { (void)s; (void)wait; assert(!taken); return taken = 1; }
int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; assert(taken); taken = 0; return 1; }

/* The map file is replaced (the linker's --wrap): one level road through the middle of every tile asked for. */
static int tiles_read, tile_fails;   /* the tile_fails-th tile cannot be read, 0 = none */
static uint32_t tile_x0, tile_x1, tile_y0, tile_y1;
esp_err_t __wrap_mapfile_read_base_tile(mapfile_t *mf, const mapfile_zoom_interval_t *z, uint32_t btx, uint32_t bty,
                                        uint8_t zoom, bool *water, mapfile_way_cb_t cb, void *ctx)
{
    (void)zoom; (void)water;
    assert(taken);
    assert(!mf->filter && !mf->poi);
    if (!tiles_read++) tile_x0 = tile_x1 = btx, tile_y0 = tile_y1 = bty;
    if (btx < tile_x0) tile_x0 = btx;
    if (btx > tile_x1) tile_x1 = btx;
    if (bty < tile_y0) tile_y0 = bty;
    if (bty > tile_y1) tile_y1 = bty;
    if (tiles_read == tile_fails) return ESP_FAIL;
    int32_t la = (int32_t)(mapfile_py_to_lat((bty + 0.5) * 256, z->base_zoom) * 1e6);
    int32_t lat[] = { la, la }, lon[] = { (int32_t)(mapfile_px_to_lon(btx * 256.0, z->base_zoom) * 1e6),
                                          (int32_t)(mapfile_px_to_lon((btx + 1) * 256.0, z->base_zoom) * 1e6) };
    mapfile_way_t w = { .tag_count = 1, .n_blocks = 1, .n_points = 2, .lat = lat, .lon = lon };
    cb(&w, ctx);
    w.tags[0] = 1;                       /* a path in the same place: not for roundabouts */
    cb(&w, ctx);
    return ESP_OK;
}

static ov_roads_t roads;
static bool roads_at(double px, double py)   /* pixels at zoom 14 */
{
    tiles_read = 0;
    return mapview_roads(mapfile_py_to_lat(py, 14), mapfile_px_to_lon(px, 14), &roads);
}

/* The roads for the roundabouts: which tiles are read, what is kept, when the answer is no. */
static void test_roads_around(void)
{
    char *tags[] = { "highway=primary", "highway=path" };
    const uint32_t bx = 8600, by = 5800;     /* a tile at 47 degrees north: 1.7 km, 6.5 m a pixel */
    const double x = bx * 256.0, y = by * 256.0;
    s_maps[0] = (map_t){ .mf = { .f = stdin, .min_lat = 40000000, .max_lat = 50000000, .min_lon = 5000000, .max_lon = 15000000,
                                 .n_zoom = 1, .n_way_tags = 2, .way_tags = tags,
                                 .zoom = { { .base_zoom = 14, .min_zoom = 12, .max_zoom = 15, .tx0 = bx - 2, .ty0 = by - 2, .tw = 5, .th = 5 } } } };
    s_nmaps = 1;
    s_mtx = NULL;
    assert(!roads_at(x + 128, y + 128) && tiles_read == 0);     /* before mapview_init */
    static int mtx;
    s_mtx = (SemaphoreHandle_t)&mtx;

    assert(roads_at(x + 128, y + 128) && tiles_read == 1);
    assert(roads.n == 1 && roads.n_pts == 2 && fabsf(roads.north[0]) < 1 && fabsf(roads.east[0] + roads.east[1]) < 2);
    const float half = (float)(20037508.34 / 16384 * cos(mapfile_py_to_lat(y + 128, 14) * M_PI / 180));
    assert(fabsf(roads.east[1] - half) < 0.01f * half);         /* metres */
    assert(roads_at(x + 128, y + 60) && roads.n == 0);          /* 440 m from the road: out of reach, but read */

    assert(roads_at(x + 15, y + 128) && tiles_read == 2 && tile_x0 == bx - 1 && tile_x1 == bx);     /* 100 m from a side */
    assert(roads.n == 2);
    assert(roads_at(x + 128, y + 256 - 15) && tiles_read == 2 && tile_y0 == by && tile_y1 == by + 1);
    assert(roads_at(x + 25, y + 128) && tiles_read == 1);       /* 160 m */
    assert(roads_at(x + 5, y + 5) && tiles_read == 4);          /* a corner */
    assert(roads_at(x - 2 * 256 + 5, y + 128) && tiles_read == 1);   /* the edge of the map */

    for (tile_fails = 1; tile_fails <= 4; tile_fails++) assert(!roads_at(x + 5, y + 5) && tiles_read == 4);
    tile_fails = 0;
    s_maps[0].mf.max_lat = 41000000;                            /* no map there */
    assert(!roads_at(x + 128, y + 128) && tiles_read == 0 && roads.n == 0);
    s_nmaps = 0;
    s_mtx = NULL;
}

int main(void)
{
    test_roads_around();
    assert(!taken);
    puts("test_mapview_roads: ok");
    return 0;
}
