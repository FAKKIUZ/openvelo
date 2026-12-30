/* SPDX-License-Identifier: GPL-3.0-or-later
 * Dijkstra from the rider outwards: it stops at the first road that touches the track, so only the
 * neighbourhood needed is read from the card and kept in memory. */
#include "ov_router.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define BIG_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#else
#define BIG_ALLOC(n) malloc(n)
#endif

#define CACHE_TILES 32
#define CACHE_BYTES (900 * 1024)
#define VISIT_SLOTS 32768u              /* power of two; the search gives up at 3/4 */
#define HEAP_MAX    32768
#define CELL_LAT    200                 /* microdegrees: about 22 m, the cells that mark the track */
#define CELL_LON    280
#define SNAP_M      100.0f
#define M_LAT       0.11132f            /* metres per microdegree */
#define NONE        0xffffffffu

const float ov_road_cost[4][7] = {      /* per metre: big, mid, road, cycleway, gravel, path, steps */
    { 1.5f, 1.15f, 1.1f, 1.0f, 4.0f, 6.0f, 30.0f },
    { 3.0f, 1.6f, 1.15f, 1.0f, 1.1f, 2.5f, 20.0f },
    { 4.0f, 2.2f, 1.5f, 1.3f, 1.0f, 1.1f, 10.0f },
    { 2.5f, 1.4f, 1.1f, 1.0f, 1.4f, 2.5f, 20.0f },
};

typedef struct { uint16_t y, x, first; } node_t;
typedef struct { uint16_t to_tile, to_node, len; uint8_t cls, nshape; uint32_t shape; } edge_t;
typedef struct {
    uint32_t id, used, bytes;
    uint16_t nnodes, nedges;
    uint8_t *data;
    const node_t *node;
    const edge_t *edge;
    const int16_t *shape;               /* pairs dlat, dlon */
    int32_t lat0, lon0;
} tile_t;
typedef struct { uint32_t key, parent; float g; uint16_t edge; uint8_t done, seed; } visit_t;
typedef struct { float f; uint32_t slot; } item_t;

struct ov_router {
    FILE *f;
    uint16_t nx, ny;
    int32_t lat0, lon0, dlat, dlon;
    uint32_t *off;
    tile_t cache[CACHE_TILES];
    uint32_t clock, cached_bytes;
    visit_t *visit;
    uint32_t nvisit;
    item_t *heap;
    int nheap;
    uint32_t *cells;                    /* hash set of the cells the track crosses */
    uint32_t cell_mask;
    float m_lon;
};

ov_router_t *ov_router_open(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t h[28];
    ov_router_t *r = NULL;
    if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "OVRD\1\0", 6) || !(r = calloc(1, sizeof *r))) goto fail;
    r->f = f;
    memcpy(&r->nx, h + 6, 2);
    memcpy(&r->ny, h + 8, 2);
    memcpy(&r->lat0, h + 12, 4);
    memcpy(&r->lon0, h + 16, 4);
    memcpy(&r->dlat, h + 20, 4);
    memcpy(&r->dlon, h + 24, 4);
    size_t n = (size_t)r->nx * r->ny + 1;
    if (!r->nx || !r->ny || n > 65536 || r->dlat <= 0 || r->dlat > 65535 || r->dlon <= 0 || r->dlon > 65535) goto fail;
    r->off = BIG_ALLOC(n * 4);
    if (!r->off || fread(r->off, 4, n, f) != n) goto fail;
    return r;
fail:
    if (r) { free(r->off); free(r); }
    fclose(f);
    return NULL;
}

bool ov_router_covers(const char *path, ov_pt_t p)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[28];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "OVRD\1\0", 6);
    fclose(f);
    if (!ok) return false;
    uint16_t nx, ny;
    int32_t lat0, lon0, dlat, dlon;
    memcpy(&nx, h + 6, 2);
    memcpy(&ny, h + 8, 2);
    memcpy(&lat0, h + 12, 4);
    memcpy(&lon0, h + 16, 4);
    memcpy(&dlat, h + 20, 4);
    memcpy(&dlon, h + 24, 4);
    int64_t y = (int64_t)p.lat - lat0, x = (int64_t)p.lon - lon0;
    return y >= 0 && x >= 0 && y < (int64_t)ny * dlat && x < (int64_t)nx * dlon;
}

int ov_router_each(const char *paths, size_t stride, int n, ov_pt_t here, const char *first,
                   ov_router_try_t try_file, void *ctx, int *tried)
{
    int result = 0;
    *tried = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) {
            const char *p = paths + (size_t)i * stride;
            if (!strcmp(p, first) != !pass || !ov_router_covers(p, here)) continue;
            int got = try_file(p, ctx);
            ++*tried;
            if (got >= 2) return got;
            if (!result || result == OV_ROUTER_NO_ROAD) result = got;
        }
    return result;
}

static void drop(ov_router_t *r, tile_t *t)
{
    if (t->data) r->cached_bytes -= t->bytes;
    free(t->data);
    memset(t, 0, sizeof *t);
}

void ov_router_close(ov_router_t *r)
{
    if (!r) return;
    for (int i = 0; i < CACHE_TILES; i++) drop(r, &r->cache[i]);
    fclose(r->f);
    free(r->off);
    free(r);
}

/* The returned tile stays valid until the next call. NULL: empty, damaged or no memory. */
static const tile_t *tile(ov_router_t *r, uint32_t id)
{
    if (id >= (uint32_t)r->nx * r->ny) return NULL;
    tile_t *slot = &r->cache[0];
    for (int i = 0; i < CACHE_TILES; i++) {
        tile_t *t = &r->cache[i];
        if (t->data && t->id == id) { t->used = ++r->clock; return t; }
        if (!t->data) slot = t;
        else if (slot->data && t->used < slot->used) slot = t;
    }
    uint32_t bytes = r->off[id + 1] - r->off[id];
    if (bytes < 8 || bytes > CACHE_BYTES) return NULL;
    drop(r, slot);
    while (r->cached_bytes + bytes > CACHE_BYTES) {
        tile_t *old = NULL;
        for (int i = 0; i < CACHE_TILES; i++)
            if (r->cache[i].data && (!old || r->cache[i].used < old->used)) old = &r->cache[i];
        drop(r, old);
    }
    uint8_t *d = BIG_ALLOC(bytes);
    if (!d || fseek(r->f, (long)r->off[id], SEEK_SET) || fread(d, 1, bytes, r->f) != bytes) { free(d); return NULL; }
    uint16_t nn, ne;
    uint32_t ns;
    memcpy(&nn, d, 2);
    memcpy(&ne, d + 2, 2);
    memcpy(&ns, d + 4, 4);
    size_t nodes = ((size_t)nn + 1) * sizeof(node_t), edges = (size_t)ne * sizeof(edge_t);
    /* the node table may end on a 2 byte boundary: move edges and shape to a 4 byte one */
    size_t eat = (8 + nodes + 3) & ~(size_t)3;
    if (8 + nodes + edges + (size_t)ns * 4 != bytes) { free(d); return NULL; }
    uint8_t *a = BIG_ALLOC(eat + edges + (size_t)ns * 4);
    if (!a) { free(d); return NULL; }
    memcpy(a, d, 8 + nodes);
    memcpy(a + eat, d + 8 + nodes, edges + (size_t)ns * 4);
    free(d);
    const node_t *node = (const node_t *)(a + 8);
    const edge_t *edge = (const edge_t *)(a + eat);
    for (int i = 0; i < nn; i++) if (node[i].first > node[i + 1].first || node[i + 1].first > ne) { free(a); return NULL; }
    for (int i = 0; i < ne; i++) if ((uint64_t)edge[i].shape + edge[i].nshape > ns || edge[i].cls > 6) { free(a); return NULL; }
    *slot = (tile_t){ .id = id, .used = ++r->clock, .bytes = bytes, .nnodes = nn, .nedges = ne, .data = a, .node = node, .edge = edge,
                      .shape = (const int16_t *)(a + eat + edges), .lat0 = r->lat0 + (int32_t)(id / r->nx) * r->dlat, .lon0 = r->lon0 + (int32_t)(id % r->nx) * r->dlon };
    r->cached_bytes += bytes;
    return slot;
}

static float dist(const ov_router_t *r, ov_pt_t a, ov_pt_t b)
{
    return hypotf((float)(a.lat - b.lat) * M_LAT, (float)(a.lon - b.lon) * r->m_lon);
}

static ov_pt_t node_pos(const tile_t *t, int n)
{
    return (ov_pt_t){ t->lat0 + t->node[n].y, t->lon0 + t->node[n].x };
}

/* Points of edge `e` of tile `t` leaving node `from`, both ends included. `to` is the far node. */
static int edge_points(const tile_t *t, int from, int e, ov_pt_t to, ov_pt_t *p)
{
    const edge_t *g = &t->edge[e];
    int n = 0;
    p[n++] = node_pos(t, from);
    for (int i = 0; i < g->nshape; i++) {
        p[n] = (ov_pt_t){ p[n - 1].lat + t->shape[2 * (g->shape + i)], p[n - 1].lon + t->shape[2 * (g->shape + i) + 1] };
        n++;
    }
    p[n++] = to;
    return n;
}

/* ---- the track as a set of cells ------------------------------------------ */
static uint32_t cell_key(int32_t cy, int32_t cx) { return ((uint32_t)(cy & 0xffff) << 16) | (uint32_t)(cx & 0xffff); }

static void cell_add(ov_router_t *r, uint32_t k)
{
    for (uint32_t i = k * 2654435761u & r->cell_mask;; i = (i + 1) & r->cell_mask) {
        if (r->cells[i] == k) return;
        if (r->cells[i] == NONE) { r->cells[i] = k; return; }
    }
}

static bool on_track(const ov_router_t *r, ov_pt_t p)
{
    uint32_t k = cell_key(p.lat / CELL_LAT, p.lon / CELL_LON);
    for (uint32_t i = k * 2654435761u & r->cell_mask;; i = (i + 1) & r->cell_mask) {
        if (r->cells[i] == k) return true;
        if (r->cells[i] == NONE) return false;
    }
}

static bool mark_track(ov_router_t *r, const ov_pt_t *t, size_t n)
{
    float len = 0;
    for (size_t i = 1; i < n; i++) len += dist(r, t[i - 1], t[i]);
    uint32_t want = 64;
    while (want < (uint32_t)(len / 8.0f + n) && want < (1u << 18)) want *= 2;
    if (want >= (1u << 18)) want = 1u << 18;
    r->cells = BIG_ALLOC(want * 4);
    if (!r->cells) return false;
    memset(r->cells, 0xff, want * 4);
    r->cell_mask = want - 1;
    uint32_t used = 0;
    for (size_t i = 0; i < n && used < want / 2; i++) {
        ov_pt_t a = t[i], b = i + 1 < n ? t[i + 1] : t[i];
        int steps = 1 + (int)(dist(r, a, b) / 10.0f);
        for (int k = 0; k < steps && used < want / 2; k++, used++)
            cell_add(r, cell_key((a.lat + (int64_t)(b.lat - a.lat) * k / steps) / CELL_LAT,
                                 (a.lon + (int64_t)(b.lon - a.lon) * k / steps) / CELL_LON));
    }
    return true;
}

/* ---- search ---------------------------------------------------------------- */
static uint32_t visit_slot(ov_router_t *r, uint32_t key)
{
    for (uint32_t i = key * 2654435761u >> 17;; i++) {
        i &= VISIT_SLOTS - 1;
        if (r->visit[i].key == key) return i;
        if (r->visit[i].key == NONE) {
            if (r->nvisit >= VISIT_SLOTS * 3 / 4) return NONE;
            r->nvisit++;
            r->visit[i] = (visit_t){ .key = key, .g = INFINITY };
            return i;
        }
    }
}

static void push(ov_router_t *r, float f, uint32_t slot)
{
    if (r->nheap >= HEAP_MAX) return;
    int i = r->nheap++;
    while (i && r->heap[(i - 1) / 2].f > f) { r->heap[i] = r->heap[(i - 1) / 2]; i = (i - 1) / 2; }
    r->heap[i] = (item_t){ f, slot };
}

static item_t pop(ov_router_t *r)
{
    item_t top = r->heap[0], last = r->heap[--r->nheap];
    int i = 0;
    for (;;) {
        int c = 2 * i + 1;
        if (c >= r->nheap) break;
        if (c + 1 < r->nheap && r->heap[c + 1].f < r->heap[c].f) c++;
        if (r->heap[c].f >= last.f) break;
        r->heap[i] = r->heap[c];
        i = c;
    }
    if (r->nheap) r->heap[i] = last;
    return top;
}

typedef struct {                        /* the nearest road to the rider */
    float d;
    uint32_t tile;
    int node, edge, seg;                /* seg: the point of the edge before the foot */
    ov_pt_t foot;
} snap_t;

static void snap(ov_router_t *r, ov_pt_t from, snap_t *s, ov_pt_t *p)
{
    s->d = SNAP_M;
    s->node = -1;
    int cy = (from.lat - r->lat0) / r->dlat, cx = (from.lon - r->lon0) / r->dlon;
    for (int y = cy - 1; y <= cy + 1; y++)
        for (int x = cx - 1; x <= cx + 1; x++) {
            if (y < 0 || x < 0 || y >= r->ny || x >= r->nx) continue;
            uint32_t id = (uint32_t)(y * r->nx + x);
            const tile_t *t = tile(r, id);
            if (!t) continue;
            for (int n = 0; n < t->nnodes; n++) {
                for (int e = t->node[n].first; e < t->node[n + 1].first; e++) {
                    /* the far end may be in another tile: its last piece is skipped here, the
                     * opposite edge (or the node itself) covers it */
                    int np = edge_points(t, n, e, node_pos(t, n), p) - 1;
                    if (t->edge[e].to_tile == id && t->edge[e].to_node < t->nnodes) p[np++] = node_pos(t, t->edge[e].to_node);
                    for (int i = 0; i + 1 < np; i++) {
                        float ax = (float)(p[i].lon - from.lon) * r->m_lon, ay = (float)(p[i].lat - from.lat) * M_LAT;
                        float bx = (float)(p[i + 1].lon - from.lon) * r->m_lon, by = (float)(p[i + 1].lat - from.lat) * M_LAT;
                        float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
                        float u = l2 > 0 ? fmaxf(0, fminf(1, -(ax * dx + ay * dy) / l2)) : 0;
                        float d = hypotf(ax + u * dx, ay + u * dy);
                        if (d < s->d)
                            *s = (snap_t){ d, id, n, e, i, { p[i].lat + (int32_t)(u * (p[i + 1].lat - p[i].lat)),
                                                             p[i].lon + (int32_t)(u * (p[i + 1].lon - p[i].lon)) } };
                    }
                }
            }
        }
}

static float turn_cost(const ov_router_t *r, ov_pt_t a, ov_pt_t b, float course)
{
    if (course < 0 || (a.lat == b.lat && a.lon == b.lon)) return 0;
    float h = atan2f((float)(b.lon - a.lon) * r->m_lon, (float)(b.lat - a.lat) * M_LAT) * 57.29578f;
    return fabsf(remainderf(h - course, 360.0f)) > 120.0f ? 150.0f : 0;   /* turning back costs as 150 m */
}

typedef struct { ov_pt_t *p; int n, cap; } line_t;

static bool add(line_t *l, ov_pt_t p)
{
    if (l->n && l->p[l->n - 1].lat == p.lat && l->p[l->n - 1].lon == p.lon) return true;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 512;
        ov_pt_t *q = realloc(l->p, (size_t)cap * sizeof *q);
        if (!q) return false;
        l->p = q;
        l->cap = cap;
    }
    l->p[l->n++] = p;
    return true;
}

/* Where the search can end: part of an edge (from its node `slot`) up to point `upto` of its list. */
typedef struct { float g; uint32_t parent; int edge, upto; bool first; int dir; } goal_t;

int ov_router_back(ov_router_t *r, ov_pt_t from, float course, const ov_pt_t *track, size_t ntrack,
                   int profile, ov_pt_t *out, int max, float *len_m)
{
    if (!r || ntrack < 1 || max < 2) return OV_ROUTER_ERROR;
    const float *cost = ov_road_cost[profile >= 0 && profile < 4 ? profile : 0];
    r->m_lon = M_LAT * cosf((float)from.lat * 1e-6f * 0.01745329f);
    int result = OV_ROUTER_ERROR;
    line_t line = {0};
    typedef struct { ov_pt_t p[260], start[260]; uint32_t chain[2048]; } scratch_t;   /* too big for a task stack */
    scratch_t *scratch = BIG_ALLOC(sizeof *scratch);
    if (!scratch) return OV_ROUTER_ERROR;
    ov_pt_t *p = scratch->p, *start = scratch->start;
    r->visit = BIG_ALLOC(VISIT_SLOTS * sizeof *r->visit);
    r->heap = BIG_ALLOC(HEAP_MAX * sizeof *r->heap);
    r->cells = NULL;
    if (!r->visit || !r->heap || !mark_track(r, track, ntrack)) goto done;
    for (uint32_t i = 0; i < VISIT_SLOTS; i++) r->visit[i].key = NONE;
    r->nvisit = 0;
    r->nheap = 0;

    snap_t s = {0};
    snap(r, from, &s, p);
    if (s.node < 0) { result = OV_ROUTER_NO_ROAD; goto done; }

    /* the snapped edge, whole, and its far node */
    const tile_t *t = tile(r, s.tile);
    if (!t) goto done;
    edge_t se = t->edge[s.edge];
    const tile_t *tt = tile(r, se.to_tile);
    if (!tt || se.to_node >= tt->nnodes) goto done;
    ov_pt_t b = node_pos(tt, se.to_node);
    if (!(t = tile(r, s.tile))) goto done;
    int ns = edge_points(t, s.node, s.edge, b, start);
    /* is the way back (towards the node the edge leaves) allowed? */
    bool both = false;
    if (!(tt = tile(r, se.to_tile))) goto done;
    for (int e = tt->node[se.to_node].first; e < tt->node[se.to_node + 1].first; e++)
        if (tt->edge[e].to_tile == s.tile && tt->edge[e].to_node == (uint16_t)s.node && tt->edge[e].len == se.len) both = true;

    goal_t goal = { .g = INFINITY };
    float ca = cost[se.cls];
    /* seeds: the two ends of the snapped edge, or the track met on the way to them */
    for (int dir = 1; dir >= -1; dir -= 2) {
        if (dir < 0 && !both) continue;
        ov_pt_t prev = s.foot;
        float g = turn_cost(r, s.foot, dir > 0 ? start[s.seg + 1] : start[s.seg], course);
        bool met = false;
        for (int i = dir > 0 ? s.seg + 1 : s.seg; i >= 0 && i < ns && !met; i += dir) {
            int steps = 1 + (int)(dist(r, prev, start[i]) / 10.0f);
            for (int k = 0; k <= steps && !met; k++) {
                ov_pt_t q = { prev.lat + (int32_t)((int64_t)(start[i].lat - prev.lat) * k / steps),
                              prev.lon + (int32_t)((int64_t)(start[i].lon - prev.lon) * k / steps) };
                if (on_track(r, q)) {
                    float gq = g + dist(r, prev, q) * ca;
                    if (gq < goal.g) goal = (goal_t){ gq, NONE, s.edge, i, true, dir };
                    met = true;
                }
            }
            g += dist(r, prev, start[i]) * ca;
            prev = start[i];
        }
        if (met) continue;
        uint32_t key = dir > 0 ? ((uint32_t)se.to_tile << 16 | se.to_node) : (s.tile << 16 | (uint32_t)s.node);
        uint32_t v = visit_slot(r, key);
        if (v == NONE) goto done;
        if (g < r->visit[v].g) {
            r->visit[v].g = g;
            r->visit[v].parent = NONE;
            r->visit[v].seed = dir > 0 ? 1 : 2;
            push(r, g, v);
        }
    }
    while (r->nheap) {
        item_t it = pop(r);
        if (it.f >= goal.g) break;
        if (r->visit[it.slot].done) continue;
        r->visit[it.slot].done = 1;
        uint32_t tid = r->visit[it.slot].key >> 16, n = r->visit[it.slot].key & 0xffff;
        if (!(t = tile(r, tid)) || n >= t->nnodes) continue;
        int first = t->node[n].first, last = t->node[n + 1].first;
        for (int e = first; e < last; e++) {
            if (!(t = tile(r, tid))) break;
            edge_t g = t->edge[e];
            const tile_t *far = tile(r, g.to_tile);
            if (!far || g.to_node >= far->nnodes) continue;
            ov_pt_t end = node_pos(far, g.to_node);
            if (!(t = tile(r, tid))) break;
            int np = edge_points(t, (int)n, e, end, p);
            float d = it.f, c = cost[g.cls];
            bool met = false;
            for (int i = 1; i < np && !met; i++) {
                int steps = 1 + (int)(dist(r, p[i - 1], p[i]) / 10.0f);
                for (int k = 0; k <= steps && !met; k++) {
                    ov_pt_t q = { p[i - 1].lat + (int32_t)((int64_t)(p[i].lat - p[i - 1].lat) * k / steps),
                                  p[i - 1].lon + (int32_t)((int64_t)(p[i].lon - p[i - 1].lon) * k / steps) };
                    if (on_track(r, q)) {
                        float gq = d + dist(r, p[i - 1], q) * c;
                        if (gq < goal.g) goal = (goal_t){ gq, it.slot, e, i, false, 1 };
                        met = true;
                    }
                }
                d += dist(r, p[i - 1], p[i]) * c;
            }
            if (met) continue;
            uint32_t v = visit_slot(r, (uint32_t)g.to_tile << 16 | g.to_node);
            if (v == NONE) { r->nheap = 0; break; }   /* too far: give up */
            if (!r->visit[v].done && d < r->visit[v].g) {
                r->visit[v].g = d;
                r->visit[v].parent = it.slot;
                r->visit[v].edge = (uint16_t)e;
                r->visit[v].seed = 0;
                push(r, d, v);
            }
        }
    }
    if (!isfinite(goal.g)) { result = OV_ROUTER_NO_WAY; goto done; }

    /* walk back from the goal, then write the line forwards */
    uint32_t *chain = scratch->chain;
    int nc = 0;
    for (uint32_t v = goal.parent; v != NONE && nc < 2048; v = r->visit[v].parent) chain[nc++] = v;
    if (!add(&line, from) || !add(&line, s.foot)) goto done;
    int seed = goal.first ? (goal.dir > 0 ? 1 : 2) : nc ? r->visit[chain[nc - 1]].seed : 0;
    int stop = goal.first ? goal.upto : (seed == 1 ? ns - 1 : 0);
    if (seed == 1) { for (int i = s.seg + 1; i <= stop; i++) if (!add(&line, start[i])) goto done; }
    else for (int i = s.seg; i >= stop; i--) if (!add(&line, start[i])) goto done;
    for (int k = nc - 2; k >= -1; k--) {
        /* edge from chain[k+1] to chain[k]; k == -1: the edge that reaches the track */
        if (k < 0 && goal.first) break;
        uint32_t fk = r->visit[chain[k + 1]].key, tid = fk >> 16;
        int e = k >= 0 ? r->visit[chain[k]].edge : goal.edge;
        if (!(t = tile(r, tid))) goto done;
        edge_t g = t->edge[e];
        const tile_t *far = tile(r, g.to_tile);
        if (!far) goto done;
        ov_pt_t end = node_pos(far, g.to_node);
        if (!(t = tile(r, tid))) goto done;
        int np = edge_points(t, (int)(fk & 0xffff), e, end, p);
        int upto = k >= 0 ? np - 1 : goal.upto;
        for (int i = 1; i <= upto; i++) if (!add(&line, p[i])) goto done;
    }
    float len = 0;
    for (int i = 1; i < line.n; i++) len += dist(r, line.p[i - 1], line.p[i]);
    if (len_m) *len_m = len;
    if (line.n < 2 && !add(&line, (ov_pt_t){ s.foot.lat + 1, s.foot.lon })) goto done;
    int step = line.n > max ? (line.n + max - 2) / (max - 1) : 1, o = 0;
    for (int i = 0; i < line.n - 1; i += step) out[o++] = line.p[i];
    out[o++] = line.p[line.n - 1];
    result = o;
done:
    free(scratch);
    free(line.p);
    free(r->visit);
    free(r->heap);
    free(r->cells);
    r->visit = NULL;
    r->heap = NULL;
    r->cells = NULL;
    return result;
}
