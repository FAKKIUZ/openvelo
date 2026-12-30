/* SPDX-License-Identifier: GPL-3.0-or-later
 * A*: the straight line to the destination is never longer than the road (every factor of ov_road_cost is >= 1), so the
 * route found is the cheapest one. Two things keep it small enough for the device:
 * - while searching, a tile is only its nodes and edges, packed; the shape of the roads is read again at the end, for the
 *   route alone;
 * - what is known of each node (8 bytes) is an array per tile, made when the search enters the tile. It stays; packed
 *   tiles are dropped, oldest first, when both together pass the budget. */
#include "ov_routeto.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define BIG_ALLOC(n)      heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define BIG_REALLOC(p, n) heap_caps_realloc((p), (n), MALLOC_CAP_SPIRAM)
#else
#define BIG_ALLOC(n)      malloc(n)
#define BIG_REALLOC(p, n) realloc((p), (n))
#endif

#define SNAP_M 100.0f
#define M_LAT  0.11132f                 /* metres per microdegree */
#define AT_NODE 1.0f                    /* metres: an end this near a crossing is on it, also when the road is one way */
#define REACH  7                        /* an edge ends at most this many tiles away, on each axis */
#define FAN    32                       /* edges of one node */
#define ISLAND 500                      /* fewer crossings than this, and no way out: a road apart from the others */
#define CHUNK  1024
#define NOCLS  7                        /* an edge the packed form cannot hold: not used */

/* in the file */
typedef struct { uint16_t y, x, first; } node_t;
typedef struct { uint16_t to_tile, to_node, len; uint8_t cls, nshape; uint32_t shape; } edge_t;
_Static_assert(sizeof(node_t) == 6 && sizeof(edge_t) == 12, "file layout");

/* in memory */
typedef struct { uint16_t to_node, len, way; } pedge_t;         /* way: class, tiles north + REACH, tiles east + REACH */
typedef struct { float g; uint32_t from; } state_t;             /* from: DONE, SEED, or tile step, edge and node it comes from */
typedef struct {
    uint32_t id, used;
    uint16_t nnodes, nedges;            /* known once read, kept when dropped */
    node_t *node;                       /* the packed tile: nnodes + 1 nodes, then the edges. NULL: dropped */
    const pedge_t *edge;
    state_t *state;
} tile_t;
#define DONE 0x80000000u
#define SEED 0x40000000u
#define MARK 0x20000000u                /* only while the two ends are chosen */

typedef struct { float f, g; uint32_t key; } item_t;            /* key: tile << 16 | node */

typedef struct { uint8_t *data; const node_t *node; const edge_t *edge; const int16_t *shape; uint32_t id, size; int nnodes, nedges; } raw_t;

/* the road nearest to one end of the route: its line from node a to node b, and the foot of the end on it */
typedef struct {
    uint32_t a, b;                      /* keys */
    ov_pt_t p[260], foot;
    int n, seg;                         /* the foot is between p[seg] and p[seg + 1] */
    float at, total;                    /* metres from a to the foot, and to b */
    uint8_t cls;
    bool back;                          /* may also be ridden from b to a */
} leg_t;

typedef struct {
    FILE *f;
    uint16_t nx, ny;
    int32_t lat0, lon0, dlat, dlon;
    uint32_t *off;
    uint16_t *index;                    /* tile id to 1 + its place in tiles[] */
    tile_t *tiles;
    int ntiles, cap;
    uint32_t clock, held, budget;
    item_t *heap;
    int nheap, heapcap;
    raw_t raw;
    edge_t *chunk;                      /* CHUNK edges on their way from the file */
    uint32_t pin;                       /* id of the tile that must not be dropped now */
    leg_t start, end;
    ov_pt_t p[260];                     /* the line of one road */
    uint32_t *mark;                     /* keys of the marked nodes */
    int nmark, markcap, linecap;
    float m_lon;
    int err;                            /* why something returned NULL */
    const ov_routeto_opt_t *opt;
    ov_routeto_t *out;
} ctx_t;

static void hold(ctx_t *c, uint32_t bytes)
{
    c->held += bytes;
    if (c->held > c->out->peak) c->out->peak = c->held;
}

static uint32_t packed_size(const tile_t *t) { return (uint32_t)((t->nnodes + 1u) * sizeof(node_t) + t->nedges * sizeof(pedge_t)); }

/* Drops the oldest packed tile, never the pinned one. */
static bool drop_one(ctx_t *c)
{
    tile_t *old = NULL;
    for (int i = 0; i < c->ntiles; i++)
        if (c->tiles[i].node && c->tiles[i].id != c->pin && (!old || c->tiles[i].used < old->used)) old = &c->tiles[i];
    if (!old) return false;
    free(old->node);
    old->node = NULL;
    c->held -= packed_size(old);
    return true;
}

/* Memory within the budget. */
static void *get(ctx_t *c, uint32_t bytes)
{
    while (c->held + bytes > c->budget)
        if (!drop_one(c)) { c->err = OV_ROUTETO_TOO_FAR; return NULL; }
    void *p;
    while (!(p = BIG_ALLOC(bytes)))
        if (!drop_one(c)) { c->err = OV_ROUTETO_TOO_FAR; return NULL; }
    hold(c, bytes);
    return p;
}

/* Room for one more in an array that doubles, within the budget. */
static bool grow(ctx_t *c, void *array, int n, int *cap, uint32_t size, int first)
{
    if (n < *cap) return true;
    int want = *cap ? *cap * 2 : first;
    void *old, *q;
    memcpy(&old, array, sizeof old);
    while (c->held + (uint32_t)want * size > c->budget)             /* old and new are both there for a moment */
        if (!drop_one(c)) { c->err = OV_ROUTETO_TOO_FAR; return false; }
    while (!(q = BIG_REALLOC(old, (uint32_t)want * size)))
        if (!drop_one(c)) { c->err = OV_ROUTETO_TOO_FAR; return false; }
    memcpy(array, &q, sizeof q);
    hold(c, (uint32_t)(want - *cap) * size);
    *cap = want;
    return true;
}

static bool go_on(ctx_t *c)
{
    if (!c->opt->tick || c->opt->tick(c->opt->ctx, c->out->nodes)) return true;
    c->err = OV_ROUTETO_STOPPED;
    return false;
}

static bool take(ctx_t *c, void *p, uint32_t bytes)
{
    c->out->reads++;
    c->out->bytes += bytes;
    if (fread(p, 1, bytes, c->f) == bytes) return true;
    c->err = OV_ROUTER_ERROR;
    return false;
}

static bool open_file(ctx_t *c, const char *path)
{
    uint8_t h[28];
    if (!(c->f = fopen(path, "rb")) || fread(h, 1, sizeof h, c->f) != sizeof h || memcmp(h, "OVRD\1\0", 6)) return false;
    memcpy(&c->nx, h + 6, 2);
    memcpy(&c->ny, h + 8, 2);
    memcpy(&c->lat0, h + 12, 4);
    memcpy(&c->lon0, h + 16, 4);
    memcpy(&c->dlat, h + 20, 4);
    memcpy(&c->dlon, h + 24, 4);
    size_t n = (size_t)c->nx * c->ny + 1;
    if (!c->nx || !c->ny || n > 65536 || c->dlat <= 0 || c->dlat > 65535 || c->dlon <= 0 || c->dlon > 65535) return false;
    c->off = BIG_ALLOC(n * 4);
    c->index = BIG_ALLOC(n * 2);
    c->chunk = BIG_ALLOC(CHUNK * sizeof *c->chunk);
    if (!c->off || !c->index || !c->chunk || fread(c->off, 4, n, c->f) != n) return false;
    memset(c->index, 0, n * 2);
    hold(c, (uint32_t)(n * 6 + CHUNK * sizeof *c->chunk));
    return true;
}

static uint32_t tile_bytes(const ctx_t *c, uint32_t id)
{
    if (id >= (uint32_t)c->nx * c->ny || c->off[id + 1] < c->off[id]) return 0;
    uint32_t b = c->off[id + 1] - c->off[id];
    return b < 8 || b > 4u << 20 ? 0 : b;
}

/* Goes to a tile and reads its counts. false with c->err 0: an empty tile. */
static bool tile_head(ctx_t *c, uint32_t id, uint16_t *nn, uint16_t *ne, uint32_t *ns)
{
    uint32_t bytes = tile_bytes(c, id);
    uint8_t h[8];
    if (!bytes) return false;
    if (fseek(c->f, (long)c->off[id], SEEK_SET)) { c->err = OV_ROUTER_ERROR; return false; }
    if (!take(c, h, sizeof h)) return false;
    memcpy(nn, h, 2);
    memcpy(ne, h + 2, 2);
    memcpy(ns, h + 4, 4);
    if (8 + (*nn + 1ull) * sizeof(node_t) + *ne * (uint64_t)sizeof(edge_t) + *ns * 4ull == bytes) return true;
    c->err = OV_ROUTER_ERROR;
    return false;
}

static bool nodes_ok(const node_t *n, int nn, int ne)
{
    for (int i = 0; i < nn; i++) if (n[i].first > n[i + 1].first) return false;
    return n[nn].first == ne;
}

static void raw_free(ctx_t *c)
{
    if (c->raw.data) c->held -= c->raw.size;
    free(c->raw.data);
    memset(&c->raw, 0, sizeof c->raw);
}

/* The whole tile as it is in the file, one at a time: for the two ends and for the shape of the route. */
static const raw_t *raw(ctx_t *c, uint32_t id)
{
    raw_t *w = &c->raw;
    if (w->data && w->id == id) return w;
    raw_free(c);
    uint16_t nn, ne;
    uint32_t ns;
    if (!tile_head(c, id, &nn, &ne, &ns)) return NULL;
    uint32_t nodes = (nn + 1u) * (uint32_t)sizeof(node_t), at = (nodes + 3) & ~3u, rest = ne * (uint32_t)sizeof(edge_t) + ns * 4;
    uint8_t *d = get(c, at + rest);
    if (!d) return NULL;
    *w = (raw_t){ .data = d, .node = (const node_t *)d, .edge = (const edge_t *)(d + at), .shape = (const int16_t *)(d + at + ne * sizeof(edge_t)),
                  .id = id, .size = at + rest, .nnodes = nn, .nedges = ne };
    bool ok = take(c, d, nodes) && take(c, d + at, rest) && nodes_ok(w->node, nn, ne);
    for (int i = 0; ok && i < ne; i++) ok = (uint64_t)w->edge[i].shape + w->edge[i].nshape <= ns && w->edge[i].cls < NOCLS;
    if (ok) return w;
    raw_free(c);
    c->err = OV_ROUTER_ERROR;
    return NULL;
}

/* The tile with its packed roads and the state of its nodes. NULL with c->err 0: an empty tile.
 * The pointer lasts until the next call, what it points to as long as the tile is pinned. */
static tile_t *tile(ctx_t *c, uint32_t id)
{
    if (id >= (uint32_t)c->nx * c->ny) return NULL;
    tile_t *t = c->index[id] ? &c->tiles[c->index[id] - 1] : NULL;
    if (t && t->node) { t->used = ++c->clock; return t; }
    uint16_t nn, ne;
    uint32_t ns;
    if (!tile_head(c, id, &nn, &ne, &ns)) return NULL;
    if (!t) {
        if (!grow(c, &c->tiles, c->ntiles, &c->cap, sizeof *c->tiles, 64)) return NULL;
        state_t *st = get(c, (nn + 1u) * sizeof *st);
        if (!st) return NULL;
        for (int i = 0; i < nn; i++) st[i] = (state_t){ INFINITY, 0 };
        t = &c->tiles[c->ntiles++];
        *t = (tile_t){ .id = id, .nnodes = nn, .nedges = ne, .state = st };
        c->index[id] = (uint16_t)c->ntiles;
        c->out->tiles++;
    }
    node_t *node = get(c, packed_size(t));
    if (!node) return NULL;
    pedge_t *edge = (pedge_t *)(node + nn + 1);
    bool ok = take(c, node, (nn + 1u) * sizeof *node) && nodes_ok(node, nn, ne);
    int y = (int)(id / c->nx), x = (int)(id % c->nx);
    for (int i = 0; ok && i < ne; i += CHUNK) {
        int m = ne - i < CHUNK ? ne - i : CHUNK;
        ok = take(c, c->chunk, (uint32_t)m * sizeof *c->chunk);
        for (int k = 0; ok && k < m; k++) {
            const edge_t *g = &c->chunk[k];
            int dy = g->to_tile / c->nx - y + REACH, dx = g->to_tile % c->nx - x + REACH;
            bool fits = dy >= 0 && dy <= 2 * REACH && dx >= 0 && dx <= 2 * REACH && g->cls < NOCLS;
            edge[i + k] = (pedge_t){ g->to_node, g->len, (uint16_t)(fits ? g->cls | dy << 4 | dx << 8 : NOCLS) };
        }
    }
    if (!ok) { free(node); c->held -= packed_size(t); c->err = OV_ROUTER_ERROR; return NULL; }
    t->node = node;
    t->edge = edge;
    t->used = ++c->clock;
    return t;
}

static float dist(const ctx_t *c, ov_pt_t a, ov_pt_t b)
{
    return hypotf((float)(a.lat - b.lat) * M_LAT, (float)(a.lon - b.lon) * c->m_lon);
}

static ov_pt_t pos(const ctx_t *c, uint32_t id, const node_t *n)
{
    return (ov_pt_t){ c->lat0 + (int32_t)(id / c->nx) * c->dlat + n->y, c->lon0 + (int32_t)(id % c->nx) * c->dlon + n->x };
}

/* The line of edge e of node n of a raw tile, without its far end. Returns the points. */
static int edge_line(const ctx_t *c, const raw_t *w, int n, int e, ov_pt_t *p)
{
    const edge_t *g = &w->edge[e];
    int k = 0;
    p[k++] = pos(c, w->id, &w->node[n]);
    for (int i = 0; i < g->nshape; i++, k++)
        p[k] = (ov_pt_t){ p[k - 1].lat + w->shape[2 * (g->shape + i)], p[k - 1].lon + w->shape[2 * (g->shape + i) + 1] };
    return k;
}

static bool far_end(ctx_t *c, uint32_t key, ov_pt_t *p)
{
    const tile_t *t = tile(c, key >> 16);
    if (!t || (key & 0xffff) >= t->nnodes) { if (!c->err) c->err = OV_ROUTER_ERROR; return false; }
    *p = pos(c, key >> 16, &t->node[key & 0xffff]);
    return true;
}

static bool marked(const ctx_t *c, uint32_t key)
{
    if (key >> 16 >= (uint32_t)c->nx * c->ny || !c->index[key >> 16]) return false;
    const tile_t *t = &c->tiles[c->index[key >> 16] - 1];
    return (key & 0xffff) < t->nnodes && (t->state[key & 0xffff].from & MARK);
}

static uint32_t far_key(const ctx_t *c, uint32_t id, pedge_t g)
{
    return (id + ((g.way >> 4 & 15u) - REACH) * c->nx + ((g.way >> 8 & 15u) - REACH)) << 16 | g.to_node;
}

/* The nearest road within SNAP_M that does not touch a marked node. Returns 0, `none` without one, or an error. */
static int snap(ctx_t *c, ov_pt_t at, leg_t *l, int none)
{
    static const int8_t near[9][2] = { {0,0}, {0,-1}, {0,1}, {-1,0}, {1,0}, {-1,-1}, {-1,1}, {1,-1}, {1,1} };
    float best = SNAP_M;
    int cy = (int)floorf((float)(at.lat - c->lat0) / (float)c->dlat), cx = (int)floorf((float)(at.lon - c->lon0) / (float)c->dlon);
    ov_pt_t *p = c->p;
    for (int k = 0; k < 9; k++) {
        if (!go_on(c)) return c->err;
        int y = cy + near[k][0], x = cx + near[k][1];
        if (y < 0 || x < 0 || y >= c->ny || x >= c->nx) continue;
        uint32_t id = (uint32_t)y * c->nx + (uint32_t)x;
        const raw_t *w = raw(c, id);
        if (!w) { if (c->err) return c->err; continue; }
        for (int n = 0; n < w->nnodes; n++)
            for (int e = w->node[n].first; e < w->node[n + 1].first; e++) {
                const edge_t *g = &w->edge[e];
                if (c->nmark && (marked(c, id << 16 | (uint32_t)n) || marked(c, (uint32_t)g->to_tile << 16 | g->to_node))) continue;
                int np = edge_line(c, w, n, e, p);
                if (g->to_tile == id) {
                    if (g->to_node >= w->nnodes) return OV_ROUTER_ERROR;
                    p[np++] = pos(c, id, &w->node[g->to_node]);
                } else if (!far_end(c, (uint32_t)g->to_tile << 16 | g->to_node, &p[np++])) return c->err;
                for (int i = 0; i + 1 < np; i++) {
                    float ax = (float)(p[i].lon - at.lon) * c->m_lon, ay = (float)(p[i].lat - at.lat) * M_LAT;
                    float dx = (float)(p[i + 1].lon - p[i].lon) * c->m_lon, dy = (float)(p[i + 1].lat - p[i].lat) * M_LAT;
                    float l2 = dx * dx + dy * dy, u = l2 > 0 ? fmaxf(0, fminf(1, -(ax * dx + ay * dy) / l2)) : 0;
                    float d = hypotf(ax + u * dx, ay + u * dy);
                    if (d >= best) continue;
                    best = d;
                    l->a = id << 16 | (uint32_t)n;
                    l->b = (uint32_t)g->to_tile << 16 | g->to_node;
                    l->n = np;
                    l->seg = i;
                    l->cls = g->cls;
                    l->foot.lat = p[i].lat + (int32_t)(u * (float)(p[i + 1].lat - p[i].lat));
                    l->foot.lon = p[i].lon + (int32_t)(u * (float)(p[i + 1].lon - p[i].lon));
                    memcpy(l->p, p, (size_t)np * sizeof *p);
                }
            }
    }
    if (best >= SNAP_M) return none;
    /* the same road the other way? */
    const raw_t *w = raw(c, l->b >> 16);
    if (!w) return c->err ? c->err : OV_ROUTER_ERROR;
    int n = (int)(l->b & 0xffff);
    l->back = false;
    for (int e = w->node[n].first; e < w->node[n + 1].first && !l->back; e++) {
        if (((uint32_t)w->edge[e].to_tile << 16 | w->edge[e].to_node) != l->a) continue;
        int np = edge_line(c, w, n, e, p);
        l->back = np == l->n - 1;
        for (int i = 0; i < np && l->back; i++) l->back = p[i].lat == l->p[l->n - 1 - i].lat && p[i].lon == l->p[l->n - 1 - i].lon;
    }
    if (l->back && l->b < l->a) {               /* one form for both ways, so that two ends on one road are recognised */
        uint32_t k = l->a;
        l->a = l->b;
        l->b = k;
        for (int i = 0, j = l->n - 1; i < j; i++, j--) { ov_pt_t q = l->p[i]; l->p[i] = l->p[j]; l->p[j] = q; }
        l->seg = l->n - 2 - l->seg;
    }
    l->total = 0;
    for (int i = 0; i + 1 < l->n; i++) {
        if (i == l->seg) l->at = l->total + dist(c, l->p[i], l->foot);
        l->total += dist(c, l->p[i], l->p[i + 1]);
    }
    return 0;
}

/* ---- roads apart from the others: a yard, a park, a path cut by the edge of the data ---- */
static void unmark(ctx_t *c)
{
    for (int i = 0; i < c->nmark; i++) c->tiles[c->index[c->mark[i] >> 16] - 1].state[c->mark[i] & 0xffff].from = 0;
    c->nmark = 0;
}

static bool mark(ctx_t *c, uint32_t key)
{
    const tile_t *t = tile(c, key >> 16);
    if (!t) return !c->err;
    if ((key & 0xffff) >= t->nnodes || (t->state[key & 0xffff].from & MARK)) return true;
    t->state[key & 0xffff].from = MARK;
    if (!grow(c, &c->mark, c->nmark, &c->markcap, sizeof *c->mark, ISLAND + FAN)) return false;
    c->mark[c->nmark++] = key;
    return true;
}

/* The nodes of a leg where a ride can leave it (or, `in`, arrive on it). */
static bool uses_a(const leg_t *l, bool in) { return in || l->back || l->at < AT_NODE; }
static bool uses_b(const leg_t *l, bool in) { return !in || l->back || l->total - l->at < AT_NODE; }
static bool meets(const ctx_t *c, const leg_t *l, bool in) { return (uses_a(l, in) && marked(c, l->a)) || (uses_b(l, in) && marked(c, l->b)); }

/* Marks what can be reached from a leg (or, `in`, what can reach it) and stops at ISLAND nodes: then it is no island. */
static bool flood(ctx_t *c, const leg_t *l, bool in, bool *island)
{
    int first = c->nmark;
    if ((uses_a(l, in) && !mark(c, l->a)) || (uses_b(l, in) && !mark(c, l->b))) return false;
    if (!in) {
        for (int i = first; i < c->nmark && c->nmark - first < ISLAND; i++) {
            uint32_t id = c->mark[i] >> 16, n = c->mark[i] & 0xffff;
            c->pin = id;
            const tile_t *t = tile(c, id);
            if (!t) return false;
            const node_t *node = t->node;
            const pedge_t *edge = t->edge;
            for (int e = node[n].first; e < node[n + 1].first; e++)
                if ((edge[e].way & 7) != NOCLS && !mark(c, far_key(c, id, edge[e]))) return false;
        }
    } else for (int before = -1; before != c->nmark && c->nmark - first < ISLAND;) {
        before = c->nmark;                      /* the file has no roads backwards: look around until nothing is added */
        int y0 = c->ny, y1 = 0, x0 = c->nx, x1 = 0;
        for (int i = first; i < c->nmark; i++) {
            int y = (int)((c->mark[i] >> 16) / c->nx), x = (int)((c->mark[i] >> 16) % c->nx);
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
        }
        for (int y = y0 ? y0 - 1 : 0; y <= y1 + 1 && y < c->ny; y++)
            for (int x = x0 ? x0 - 1 : 0; x <= x1 + 1 && x < c->nx; x++) {
                uint32_t id = (uint32_t)y * c->nx + (uint32_t)x;
                c->pin = id;
                const tile_t *t = tile(c, id);
                if (!t) { if (c->err) return false; continue; }
                const node_t *node = t->node;
                const pedge_t *edge = t->edge;
                for (uint32_t n = 0, nn = t->nnodes; n < nn && c->nmark - first < ISLAND; n++)
                    for (int e = node[n].first; e < node[n + 1].first; e++)
                        if ((edge[e].way & 7) != NOCLS && marked(c, far_key(c, id, edge[e]))) {
                            if (!mark(c, id << 16 | n)) return false;
                            break;
                        }
            }
    }
    c->pin = UINT32_MAX;
    *island = c->nmark - first < ISLAND;
    return true;
}

/* One end: on the nearest road that is not an island, unless the other end is on the same island. */
static int choose(ctx_t *c, ov_pt_t at, leg_t *l, const leg_t *other, bool in, int none)
{
    bool island;
    int result = 0;
    for (bool again = false;; again = true) {
        if (!flood(c, l, in, &island)) { result = c->err ? c->err : OV_ROUTER_ERROR; break; }
        if (!island || (!again && meets(c, other, !in))) break;
        if ((result = snap(c, at, l, none))) break;
    }
    unmark(c);
    return result;
}

static bool same_road(const leg_t *a, const leg_t *b)
{
    return a->a == b->a && a->b == b->b && a->n == b->n && !memcmp(a->p, b->p, (size_t)a->n * sizeof *a->p);
}

static int ends(ctx_t *c, ov_pt_t from, ov_pt_t to)
{
    int r;
    if ((r = snap(c, from, &c->start, OV_ROUTER_NO_ROAD)) || (r = snap(c, to, &c->end, OV_ROUTETO_NO_DEST))) return r;
    if (same_road(&c->start, &c->end)) return 0;
    if ((r = choose(c, from, &c->start, &c->end, false, OV_ROUTER_NO_ROAD))) return r;
    return choose(c, to, &c->end, &c->start, true, OV_ROUTETO_NO_DEST);
}

static bool push(ctx_t *c, item_t it)
{
    if (!grow(c, &c->heap, c->nheap, &c->heapcap, sizeof *c->heap, 1024)) return false;
    int i = c->nheap++;
    for (; i && c->heap[(i - 1) / 2].f > it.f; i = (i - 1) / 2) c->heap[i] = c->heap[(i - 1) / 2];
    c->heap[i] = it;
    return true;
}

static item_t pop(ctx_t *c)
{
    item_t top = c->heap[0], last = c->heap[--c->nheap];
    int i = 0;
    for (int k; (k = 2 * i + 1) < c->nheap; i = k) {
        if (k + 1 < c->nheap && c->heap[k + 1].f < c->heap[k].f) k++;
        if (c->heap[k].f >= last.f) break;
        c->heap[i] = c->heap[k];
    }
    if (c->nheap) c->heap[i] = last;
    return top;
}

static bool add(ctx_t *c, ov_pt_t p)
{
    ov_routeto_t *o = c->out;
    if (o->n && o->pt[o->n - 1].lat == p.lat && o->pt[o->n - 1].lon == p.lon) return true;
    if (!grow(c, &o->pt, o->n, &c->linecap, sizeof *o->pt, 1024)) return false;
    if (o->n) o->len_m += dist(c, o->pt[o->n - 1], p);
    o->pt[o->n++] = p;
    return true;
}

/* The points of a leg between its foot and one of its nodes. */
static bool add_leg(ctx_t *c, const leg_t *l, bool from_foot, bool to_b)
{
    if (from_foot) {
        if (!add(c, l->foot)) return false;
        if (to_b) { for (int i = l->seg + 1; i < l->n; i++) if (!add(c, l->p[i])) return false; }
        else for (int i = l->seg; i >= 0; i--) if (!add(c, l->p[i])) return false;
        return true;
    }
    if (to_b) { for (int i = l->n - 1; i > l->seg; i--) if (!add(c, l->p[i])) return false; }       /* arrives from b */
    else for (int i = 0; i <= l->seg; i++) if (!add(c, l->p[i])) return false;                      /* arrives from a */
    return add(c, l->foot);
}

/* Writes the line that ends with node `last`, reached at the end of the search. */
static int build(ctx_t *c, ov_pt_t from, uint32_t last)
{
    int n = 0;
    for (uint32_t k = last;; n++) {             /* count, then the keys from the start to the end */
        uint32_t st = c->tiles[c->index[k >> 16] - 1].state[k & 0xffff].from;
        if (st & SEED) break;
        k = ((k >> 16) - ((st >> 21 & 15) - REACH) * c->nx - ((st >> 25 & 15) - REACH)) << 16 | (st & 0xffff);
    }
    while (drop_one(c)) {}                      /* the search is over: its roads give their room to the line */
    uint32_t *chain = get(c, (uint32_t)(n + 1) * sizeof *chain);
    if (!chain) return c->err;
    chain[n] = last;
    for (int i = n; i > 0; i--) {
        uint32_t k = chain[i], st = c->tiles[c->index[k >> 16] - 1].state[k & 0xffff].from;
        chain[i - 1] = ((k >> 16) - ((st >> 21 & 15) - REACH) * c->nx - ((st >> 25 & 15) - REACH)) << 16 | (st & 0xffff);
    }
    ov_pt_t *p = c->p;
    bool ok = add(c, from) && add_leg(c, &c->start, true, chain[0] == c->start.b);
    for (int i = 0; i < n && ok; i++) {
        int e = (int)(c->tiles[c->index[chain[i + 1] >> 16] - 1].state[chain[i + 1] & 0xffff].from >> 16 & (FAN - 1));
        const raw_t *w = (i & 31) || go_on(c) ? raw(c, chain[i] >> 16) : NULL;
        if (!w) { ok = false; break; }
        int node = (int)(chain[i] & 0xffff), np = edge_line(c, w, node, w->node[node].first + e, p);
        for (int k = 0; k < np && ok; k++) ok = add(c, p[k]);
    }
    if (ok) ok = add_leg(c, &c->end, false, last == c->end.b);
    free(chain);
    return ok ? c->out->n : c->err ? c->err : OV_ROUTER_ERROR;
}

static int search(ctx_t *c, ov_pt_t from, const float *cost)
{
    const bool plain = c->opt->plain;
    const leg_t *s = &c->start, *d = &c->end;
    float sa = s->at, da = d->at, sw = s->total, dw = d->total;
    float best = INFINITY, fs = cost[s->cls], fd = cost[d->cls];
    uint32_t last = 0;
    bool direct = false;
    if (same_road(s, d) && (da >= sa || s->back)) {
        best = fabsf(da - sa) * fs;             /* both ends on one road */
        direct = true;
    }
    struct { uint32_t key; float g; bool ok; } seed[2] = { { s->b, (sw - sa) * fs, true }, { s->a, sa * fs, uses_a(s, false) } };
    for (int i = 0; i < 2; i++) {
        if (!seed[i].ok) continue;
        tile_t *t = tile(c, seed[i].key >> 16);
        if (!t) return c->err ? c->err : OV_ROUTER_ERROR;
        state_t *st = &t->state[seed[i].key & 0xffff];
        if (seed[i].g >= st->g) continue;
        *st = (state_t){ seed[i].g, SEED };
        float h = plain ? 0 : dist(c, pos(c, seed[i].key >> 16, &t->node[seed[i].key & 0xffff]), d->foot);
        if (!push(c, (item_t){ seed[i].g + h, seed[i].g, seed[i].key })) return c->err;
    }
    while (c->nheap) {
        item_t it = pop(c);
        if (it.f >= best) break;
        uint32_t id = it.key >> 16, n = it.key & 0xffff;
        state_t *st = &c->tiles[c->index[id] - 1].state[n];
        if (st->from & DONE) continue;
        st->from |= DONE;
        if (!(++c->out->nodes & 255) && !go_on(c)) return c->err;
        if (it.key == d->a && it.g + da * fd < best) { best = it.g + da * fd; last = it.key; direct = false; }
        if (it.key == d->b && uses_b(d, true) && it.g + (dw - da) * fd < best) { best = it.g + (dw - da) * fd; last = it.key; direct = false; }
        c->pin = id;
        const tile_t *t = tile(c, id);
        if (!t) return c->err ? c->err : OV_ROUTER_ERROR;
        const node_t *node = t->node;
        const pedge_t *edge = t->edge;
        ov_pt_t here = pos(c, id, &node[n]);
        for (int e = node[n].first; e < node[n + 1].first && e - node[n].first < FAN; e++) {
            pedge_t g = edge[e];
            if ((g.way & 7) == NOCLS) continue;
            uint32_t step = (uint32_t)g.way >> 4, dy = step & 15, dx = step >> 4 & 15;
            uint32_t fid = id + (dy - REACH) * c->nx + (dx - REACH);
            const tile_t *far = tile(c, fid);
            if (!far || g.to_node >= far->nnodes) { if (c->err) return c->err; continue; }
            state_t *to = &far->state[g.to_node];
            if (to->from & DONE) continue;
            ov_pt_t end = pos(c, fid, &far->node[g.to_node]);
            /* the file has whole metres: never less than the straight line, or the search would not be exact */
            float ng = it.g + fmaxf(g.len, dist(c, here, end)) * cost[g.way & 7];
            if (ng >= to->g) continue;
            *to = (state_t){ ng, n | (uint32_t)(e - node[n].first) << 16 | dy << 21 | dx << 25 };
            if (!push(c, (item_t){ ng + (plain ? 0 : dist(c, end, d->foot)), ng, (fid << 16) | g.to_node })) return c->err;
        }
        c->pin = UINT32_MAX;
    }
    if (!isfinite(best)) return OV_ROUTER_NO_WAY;
    c->out->cost = best;
    if (!direct) return build(c, from, last);
    if (!add(c, from) || !add(c, s->foot)) return c->err;
    if (da >= sa) { for (int i = s->seg + 1; i <= d->seg; i++) if (!add(c, s->p[i])) return c->err; }
    else for (int i = s->seg; i > d->seg; i--) if (!add(c, s->p[i])) return c->err;
    if (!add(c, d->foot)) return c->err;
    if (c->out->n < 2 && !add(c, (ov_pt_t){ d->foot.lat + 1, d->foot.lon })) return c->err;
    return c->out->n;
}

int ov_routeto(const char *path, ov_pt_t from, ov_pt_t to, int profile, const ov_routeto_opt_t *opt, ov_routeto_t *out)
{
    static const ov_routeto_opt_t usual;
    if (!opt) opt = &usual;
    memset(out, 0, sizeof *out);
    ctx_t *c = BIG_ALLOC(sizeof *c);            /* over 6 KB: not from the internal memory */
    if (!c) return OV_ROUTER_ERROR;
    memset(c, 0, sizeof *c);
    c->out = out;
    c->opt = opt;
    c->budget = opt->budget ? opt->budget : OV_ROUTETO_BUDGET;
    c->pin = UINT32_MAX;
    c->m_lon = M_LAT * cosf(((float)from.lat + (float)to.lat) * 0.5e-6f * 0.01745329f);
    int result = OV_ROUTER_ERROR;
    if (open_file(c, path) && !(result = ends(c, from, to))) {
        raw_free(c);
        result = search(c, from, ov_road_cost[profile >= 0 && profile < 4 ? profile : 0]);
    }
    if (result < 0) { free(out->pt); out->pt = NULL; out->n = 0; out->len_m = out->cost = 0; }
    if (c->f) fclose(c->f);
    for (int i = 0; i < c->ntiles; i++) { free(c->tiles[i].node); free(c->tiles[i].state); }
    free(c->raw.data);
    free(c->tiles);
    free(c->heap);
    free(c->mark);
    free(c->chunk);
    free(c->index);
    free(c->off);
    free(c);
    return result;
}
