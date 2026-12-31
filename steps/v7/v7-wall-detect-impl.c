// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-wall-detect — algorithm impl. See the header for the method.

#define _POSIX_C_SOURCE 200809L

#include "v7-wall-detect-impl.h"
#include "v3/safe_alloc.h"
#include "v7-polygon-primitives.h"
#include "v7-roof-graph-format.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SAMPLE_M         0.10   // spacing of the probes along an edge
#define STEP_MIN_M       0.30   // two roofs closer than this in height are continuous
#define RING_NOISE_M     0.10   // outline vertices closer than this to a straight line are dropped
#define RUN_MIN_M        0.50   // shorter stretches are absorbed by their neighbour
#define WALL_MIN_M2      0.30
#define WALL_MIN_HEIGHT  0.20
#define SEEN_WINDOW_M    0.16   // thickness of a wall as seen by the LiDAR
#define SEEN_MIN_POINTS  5
#define BESIDE_M         0.50   // a point this far along the eave from any point of a line is beside the line
#define BESIDE_MAX       0.33   // points seen behind a line but beside it, per point of the line, at most
#define EAVES_AGREE      0.25   // part of the length of the eaves that has to show ground this far under them
#define SEEN_CLEAR_M     0.40   // height margin to roof and floor for a point to be on a wall
#define EDGE_END_M       1.00   // stretch near an edge end where the next wall's points show up
#define SAME_LINE_COS    0.995  // eaves on one line share one wall line
#define SAME_LINE_M      0.30
#define SHARED_REACH_M   0.8      // from a shared footprint edge to the end of the roof, at most
#define SIDE_M           0.80   // depth of the strips checked on both sides of an eave
#define SIDE_GAP_M       0.25   // the outer strip starts here, past points on the wall itself
#define SIDE_HALF_LEN_M  0.50   // length of a strip along the eave, either way
#define SIDE_MIN_POINTS  3
#define ROOF_GOES_ON     0.70   // share of roof-level points outside that means "no eave here"
#define ROOF_IS_THERE    0.50   // share of a real eave's length with roof-level points inside
#define STEEPEST_SLOPE   2.0    // a missing roof face can fall this fast from the edge
#define CORNER_STRETCH_M 2.0    // stretch of a neighbouring edge that decides if it carries a wall
#define CORNER_REACH_M   3.0    // a wall end never moves further than this from its eave corner

static const double GAP_PROBES_M[]   = {0.10, 0.30, 0.60};  // outside the eave
static const double FLOOR_PROBES_M[] = {0.20, 0.50};        // outside the wall
#define N_PROBES(a) (sizeof(a) / sizeof((a)[0]))

void v7_wd_params_default(v7_wd_params_t* p) {
    if (!p) return;
    p->overhang_cap_m     = 1.5;
    p->default_overhang_m = 0.3;
    p->merge_angle_deg    = 10.0;
    p->wall_tilt_min_deg  = 72.0;
    p->point_match_dist_m = 0.0;
}

void v7_wd_outputs_init(v7_wd_outputs_t* o) {
    if (o) memset(o, 0, sizeof(*o));
}

void v7_wd_outputs_free(v7_wd_outputs_t* o) {
    if (!o) return;
    free(o->wall_planes);
    free(o->wall_corners);
    memset(o, 0, sizeof(*o));
}

// ── Faces: outlines seen from above ───────────────────────────────

typedef struct face {
    const v7_wd_input_plane_t* plane;
    double* u;      // x of each vertex, counter-clockwise in (x, z)
    double* v;      // z of each vertex
    int     n;
    double  lo[2], hi[2];
} face_t;

static double height_at(const v7_wd_input_plane_t* p, double x, double z) {
    return -(p->normal[0] * x + p->normal[2] * z + p->d) / p->normal[1];
}

static bool face_covers(const face_t* f, double x, double z) {
    if (x < f->lo[0] || x > f->hi[0] || z < f->lo[1] || z > f->hi[1]) return false;
    return v7_pt_in_poly(x, z, f->u, f->v, f->n);
}

static double line_dist(double px, double pz, double ax, double az, double bx, double bz) {
    const double dx = bx - ax, dz = bz - az, len = hypot(dx, dz);
    if (len < 1e-9) return hypot(px - ax, pz - az);
    return fabs((px - ax) * dz - (pz - az) * dx) / len;
}

// Copy a ring, drop vertices that lie on a straight line, orient it.
static int face_build(face_t* f, const v7_wd_input_plane_t* plane, const v7_wd_input_ring_t* r) {
    memset(f, 0, sizeof(*f));
    f->plane = plane;
    f->u = (double*)safe_malloc_array(r->n_points, sizeof(double));
    f->v = (double*)safe_malloc_array(r->n_points, sizeof(double));
    if (!f->u || !f->v) return -1;
    int n = (int)r->n_points;
    for (int i = 0; i < n; i++) {
        f->u[i] = r->points[3 * i + 0];
        f->v[i] = r->points[3 * i + 2];
    }
    while (n > 3) {
        int flattest = -1;
        double best = RING_NOISE_M;
        for (int i = 0; i < n; i++) {
            const int a = (i + n - 1) % n, b = (i + 1) % n;
            const double dist = line_dist(f->u[i], f->v[i], f->u[a], f->v[a], f->u[b], f->v[b]);
            if (dist < best) { best = dist; flattest = i; }
        }
        if (flattest < 0) break;
        memmove(f->u + flattest, f->u + flattest + 1, (size_t)(n - flattest - 1) * sizeof(double));
        memmove(f->v + flattest, f->v + flattest + 1, (size_t)(n - flattest - 1) * sizeof(double));
        n--;
    }
    double area2 = 0.0;
    f->lo[0] = f->lo[1] = INFINITY;
    f->hi[0] = f->hi[1] = -INFINITY;
    for (int i = 0; i < n; i++) {
        const int j = (i + 1) % n;
        area2 += f->u[i] * f->v[j] - f->u[j] * f->v[i];
        f->lo[0] = fmin(f->lo[0], f->u[i]); f->hi[0] = fmax(f->hi[0], f->u[i]);
        f->lo[1] = fmin(f->lo[1], f->v[i]); f->hi[1] = fmax(f->hi[1], f->v[i]);
    }
    if (area2 < 0.0) {
        for (int i = 0, j = n - 1; i < j; i++, j--) {
            double t = f->u[i]; f->u[i] = f->u[j]; f->u[j] = t;
            t = f->v[i]; f->v[i] = f->v[j]; f->v[j] = t;
        }
    }
    f->n = n;
    return 0;
}

typedef struct scene {
    face_t* roofs; size_t n_roofs;
    const float* positions; size_t n_points;
    double lowest;   // height of the lowest points, where no ground plane is known
} scene_t;

// What a wall stands on at (x, z): the highest roof below `top`, else `ground`.
// `self` is the roof that carries the wall. NULL means "no plane, use lowest".
static const v7_wd_input_plane_t* floor_at(const scene_t* s, const face_t* self,
                                           const v7_wd_input_plane_t* ground,
                                           double x, double z, double top) {
    const v7_wd_input_plane_t* best = ground;
    double best_y = -INFINITY;
    for (size_t i = 0; i < s->n_roofs; i++) {
        const face_t* f = &s->roofs[i];
        if (f == self || !face_covers(f, x, z)) continue;
        const double y = height_at(f->plane, x, z);
        if (y < top - STEP_MIN_M && y > best_y) { best_y = y; best = f->plane; }
    }
    return best;
}

static double floor_height(const scene_t* s, const v7_wd_input_plane_t* floor, double x, double z) {
    return floor ? height_at(floor, x, z) : s->lowest;
}

// ── Eaves: roof edges that carry a wall ───────────────────────────

typedef struct eave {
    const face_t* roof;
    const v7_wd_input_plane_t* ground;  // ground plane nearest to the eave, or NULL
    int    index;           // edge index in the roof outline
    double ax, az, tx, tz;  // start and unit direction, in plan
    double nx, nz;          // unit outward normal, in plan
    double len;
    int    n_samples;
    bool*  open;            // per sample: nothing continues the roof here
    double overhang;        // eave to wall
    double seen;            // overhang measured on this eave alone
    size_t n_seen;          // wall points behind it
    double at_least;        // the LiDAR saw the ground this far under the eave
    bool   shared;          // the next building starts here
} eave_t;

static int eave_sample(const eave_t* e, double t) {
    const int k = (int)(t / e->len * e->n_samples);
    return k < 0 ? 0 : k >= e->n_samples ? e->n_samples - 1 : k;
}

// True where no other roof outline continues or covers the roof just outside.
static bool outline_is_open(const scene_t* s, const eave_t* e, double t) {
    const double x = e->ax + t * e->tx, z = e->az + t * e->tz;
    const double y = height_at(e->roof->plane, x, z);
    for (size_t g = 0; g < N_PROBES(GAP_PROBES_M); g++) {
        const double px = x + GAP_PROBES_M[g] * e->nx, pz = z + GAP_PROBES_M[g] * e->nz;
        for (size_t i = 0; i < s->n_roofs; i++) {
            const face_t* f = &s->roofs[i];
            if (f != e->roof && face_covers(f, px, pz) && height_at(f->plane, x, z) > y - STEP_MIN_M)
                return false;
        }
    }
    return true;
}

// Outlines can be wrong: a roof face can be missing outside the edge, or the
// roof itself can span empty space. The LiDAR points on both sides tell.
// `count` has room for 4 values per sample.
static void check_open_against_points(const scene_t* s, eave_t* e, double* count) {
    const int n = e->n_samples;
    double *in = count, *in_roof = count + n, *out = count + 2 * n, *out_roof = count + 3 * n;
    memset(count, 0, 4 * (size_t)n * sizeof(double));
    for (size_t i = 0; i < s->n_points; i++) {
        const double x = s->positions[3 * i], y = s->positions[3 * i + 1], z = s->positions[3 * i + 2];
        const double t = (x - e->ax) * e->tx + (z - e->az) * e->tz;
        if (t < 0.0 || t > e->len) continue;
        const double off = (x - e->ax) * e->nx + (z - e->az) * e->nz;
        if (off < -SIDE_M || off > SIDE_M || (off > 0.0 && off < SIDE_GAP_M)) continue;
        const int k = eave_sample(e, t);
        if (off <= 0.0) {
            in[k]++;
            in_roof[k] += y > height_at(e->roof->plane, x, z) - STEP_MIN_M;
        } else {
            const double edge_y = height_at(e->roof->plane, x - off * e->nx, z - off * e->nz);
            out[k]++;
            out_roof[k] += fabs(y - edge_y) < STEP_MIN_M + STEEPEST_SLOPE * off;
        }
    }
    const int half = (int)(SIDE_HALF_LEN_M / SAMPLE_M);
    int n_checked = 0, n_roof = 0;
    for (int k = 0; k < n; k++) {
        double sum[4] = {0};
        for (int j = k - half; j <= k + half; j++)
            for (int c = 0; j >= 0 && j < n && c < 4; c++) sum[c] += count[c * n + j];
        n_checked += sum[0] >= SIDE_MIN_POINTS;
        n_roof += sum[0] >= SIDE_MIN_POINTS && sum[1] >= 2;
        if (sum[2] < SIDE_MIN_POINTS || sum[3] < ROOF_GOES_ON * sum[2]) continue;
        // Roof-level points outside are expected when a lower roof is known there.
        const double t = (k + 0.5) * e->len / n;
        const double x = e->ax + t * e->tx + SIDE_GAP_M * e->nx, z = e->az + t * e->tz + SIDE_GAP_M * e->nz;
        if (!floor_at(s, e->roof, NULL, x, z, height_at(e->roof->plane, x, z))) e->open[k] = false;
    }
    if (n_roof < ROOF_IS_THERE * n_checked) memset(e->open, 0, (size_t)n * sizeof(bool));
}

// Ground plane owning the ground point nearest to the middle of the eave.
static const v7_wd_input_plane_t* nearest_ground(const scene_t* s, const eave_t* e, const int32_t* owner,
                                                 const v7_wd_input_plane_t* planes, size_t n_planes) {
    const double x = e->ax + 0.5 * e->len * e->tx, z = e->az + 0.5 * e->len * e->tz;
    const v7_wd_input_plane_t* best = NULL;
    double nearest = INFINITY;
    for (size_t g = 0; g < n_planes; g++) {
        const v7_wd_input_plane_t* p = &planes[g];
        if (p->plane_type != RG_PLANE_TYPE_GROUND || fabs(p->normal[1]) < 0.5) continue;
        for (size_t i = 0; i < s->n_points; i++) {
            if (owner[i] != (int32_t)p->id) continue;
            const double dist = hypot(s->positions[3 * i] - x, s->positions[3 * i + 2] - z);
            if (dist < nearest) { nearest = dist; best = p; }
        }
    }
    return best;
}

static int cmp_double(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

// A point under an eave: how far behind the eave, and where along it.
typedef struct under { double inward, along; } under_t;

static int cmp_under(const void* a, const void* b) {
    const under_t *p = (const under_t*)a, *q = (const under_t*)b;
    return p->inward != q->inward ? (p->inward > q->inward) - (p->inward < q->inward)
                                  : (p->along > q->along) - (p->along < q->along);
}

// Points clearly deeper than the line that are seen beside it, not through it.
static size_t seen_beside(const under_t* line, size_t n_line, const under_t* pts, size_t n) {
    const double middle = 0.5 * (line[0].inward + line[n_line - 1].inward);
    size_t beside = 0;
    for (size_t i = n; i-- > 0 && pts[i].inward > middle + SEEN_WINDOW_M;) {
        bool near = false;
        for (size_t k = 0; k < n_line && !near; k++) near = fabs(line[k].along - pts[i].along) < BESIDE_M;
        beside += !near;
    }
    return beside;
}

// Look for wall points and ground points behind the eave. `buf` has room for
// 2 * n_points values.
//
// A wall runs along the whole eave. A hedge or a car in front of it gives a
// line of points too, but it ends, and beside it the view goes on to the ground
// and the wall behind. Points straight behind the line say nothing: the LiDAR
// sees into the rooms through the windows.
static void measure_overhang(const scene_t* s, eave_t* e, double cap, under_t* buf) {
    under_t* on_wall = buf;
    under_t* on_floor = buf + s->n_points;
    size_t n_wall = 0, n_floor = 0;
    const double trim = e->len > 3.0 * EDGE_END_M ? EDGE_END_M : e->len / 3.0;
    for (size_t i = 0; i < s->n_points; i++) {
        const double x = s->positions[3 * i], y = s->positions[3 * i + 1], z = s->positions[3 * i + 2];
        const double t = (x - e->ax) * e->tx + (z - e->az) * e->tz;
        if (t < trim || t > e->len - trim || !e->open[eave_sample(e, t)]) continue;
        const double inward = -((x - e->ax) * e->nx + (z - e->az) * e->nz);
        if (inward < -SEEN_WINDOW_M || inward > cap) continue;
        const double roof = height_at(e->roof->plane, x, z);
        if (y > roof - SEEN_CLEAR_M) continue;
        const v7_wd_input_plane_t* below = floor_at(s, e->roof, e->ground, x, z, roof);
        const under_t p = {inward, t};
        if (y > floor_height(s, below, x, z) + SEEN_CLEAR_M) on_wall[n_wall++] = p;
        else if (inward > 0.0 && below == e->ground) on_floor[n_floor++] = p;   // not the next side of a hip roof
    }
    qsort(on_floor, n_floor, sizeof(*on_floor), cmp_under);
    e->at_least = n_floor > 3 ? on_floor[n_floor - 3].inward : 0.0;  // two strays are allowed
    qsort(on_wall, n_wall, sizeof(*on_wall), cmp_under);
    size_t first = 0;
    for (size_t lo = 0, hi = 0; lo < n_wall; lo++) {
        while (hi < n_wall && on_wall[hi].inward - on_wall[lo].inward <= SEEN_WINDOW_M) hi++;
        if (hi - lo > e->n_seen) { e->n_seen = hi - lo; first = lo; }
    }
    if (e->n_seen >= SEEN_MIN_POINTS) {
        const under_t* line = on_wall + first;
        const size_t beside = seen_beside(line, e->n_seen, on_wall, n_wall) + seen_beside(line, e->n_seen, on_floor, n_floor);
        if ((double)beside <= BESIDE_MAX * (double)e->n_seen) {
            e->seen = 0.5 * (line[0].inward + line[e->n_seen - 1].inward);
            return;
        }
    }
    e->n_seen = 0;
}

static bool same_line(const eave_t* a, const eave_t* b) {
    return a->nx * b->nx + a->nz * b->nz > SAME_LINE_COS &&
           fabs((b->ax + 0.5 * b->len * b->tx - a->ax) * a->nx +
                (b->az + 0.5 * b->len * b->tz - a->az) * a->nz) < SAME_LINE_M;
}

// No laser point ever hits a wall between two buildings, but its place is
// known: where the roof stops at the next footprint.
static bool is_shared(const eave_t* e, const v7_wd_shared_edge_t* shared, size_t n) {
    double along = 0.0;
    for (size_t i = 0; i < n; i++) {
        const v7_wd_shared_edge_t* g = &shared[i];
        const double dx = g->bx - g->ax, dz = g->bz - g->az, len = hypot(dx, dz);
        if (len < SAMPLE_M || fabs(dx * e->tx + dz * e->tz) < SAME_LINE_COS * len) continue;
        const double off = (0.5 * (g->ax + g->bx) - e->ax) * e->nx + (0.5 * (g->az + g->bz) - e->az) * e->nz;
        if (fabs(off) > SHARED_REACH_M) continue;
        const double t0 = (g->ax - e->ax) * e->tx + (g->az - e->az) * e->tz;
        const double t1 = (g->bx - e->ax) * e->tx + (g->bz - e->az) * e->tz;
        along += fmax(0.0, fmin(e->len, fmax(t0, t1)) - fmax(0.0, fmin(t0, t1)));
    }
    return along > 0.5 * e->len;
}

static int cmp_deepest(const void* a, const void* b) {
    const double x = (*(const eave_t* const*)a)->at_least, y = (*(const eave_t* const*)b)->at_least;
    return (x < y) - (x > y);
}

// How far under the eaves of the house the ground was seen. The true overhang is
// at least that much, but an outline that lies too far out also shows ground
// under it: a part of the eaves has to agree, not a single one.
static double ground_seen_under(const eave_t* eaves, size_t n, const eave_t** order) {
    size_t m = 0;
    double all = 0.0, deeper = 0.0;
    for (size_t i = 0; i < n; i++)
        if (eaves[i].at_least > 0.0) { order[m++] = &eaves[i]; all += eaves[i].len; }
    qsort(order, m, sizeof(*order), cmp_deepest);
    for (size_t i = 0; i < m; i++) {
        deeper += order[i]->len;
        if (deeper >= EAVES_AGREE * all) return order[i]->at_least;
    }
    return 0.0;
}

static void settle_overhangs(eave_t* eaves, size_t n, const v7_wd_params_t* params, double* buf, const eave_t** order) {
    size_t n_seen = 0;
    for (size_t i = 0; i < n; i++)
        if (eaves[i].n_seen) buf[n_seen++] = eaves[i].seen;
    qsort(buf, n_seen, sizeof(double), cmp_double);
    const double usual = n_seen ? buf[n_seen / 2] : fmax(params->default_overhang_m, ground_seen_under(eaves, n, order));
    for (size_t i = 0; i < n; i++) {
        double sum = 0.0, weight = 0.0, at_least = 0.0;
        for (size_t j = 0; j < n; j++) {
            if (i != j && !same_line(&eaves[i], &eaves[j])) continue;
            sum += eaves[j].seen * (double)eaves[j].n_seen;
            weight += (double)eaves[j].n_seen;
            at_least = fmax(at_least, eaves[j].at_least);
        }
        if (eaves[i].shared && !eaves[i].n_seen) continue;      // 0
        eaves[i].overhang = weight > 0.0 ? sum / weight : fmax(usual, at_least);
    }
}

// How far the wall line of a neighbouring edge is moved in near the shared
// corner. The very tip does not count: next to an eave, a hip or a ridge has
// nothing outside it either.
static double inset_at(const eave_t* e, bool at_end) {
    if (!e) return 0.0;
    int n = (int)(CORNER_STRETCH_M / SAMPLE_M), open = 0;
    if (n > e->n_samples) n = e->n_samples;
    for (int k = 0; k < n; k++) open += e->open[at_end ? e->n_samples - 1 - k : k];
    return 2 * open > n ? e->overhang : 0.0;
}

// Where the wall line of `e` meets edge `other` of the same outline (moved in
// by `inset`), as a distance along `e`. `corner_t` is the shared eave corner.
static double wall_end(const eave_t* e, int other, double inset, double corner_t) {
    const face_t* f = e->roof;
    const int k = (other + 1) % f->n;
    const double bx = f->u[other], bz = f->v[other];
    const double len = hypot(f->u[k] - bx, f->v[k] - bz);
    if (len < 1e-9) return corner_t;
    const double nx = (f->v[k] - bz) / len, nz = -(f->u[k] - bx) / len;   // outward
    const double slope = e->tx * nx + e->tz * nz;
    if (fabs(slope) < 0.15) return corner_t;
    // Point at t on the wall line, on the other line: ((p(t) - b) · n) = -inset.
    const double wx = e->ax - e->overhang * e->nx - bx, wz = e->az - e->overhang * e->nz - bz;
    const double t = (-inset - (wx * nx + wz * nz)) / slope;
    return fabs(t - corner_t) > CORNER_REACH_M ? corner_t : t;
}

// ── Output helpers ────────────────────────────────────────────────

typedef struct builder {
    v7_wd_outputs_t* out;
    size_t   cap;
    uint32_t next_plane_id, next_corner_id;
} builder_t;

static int push_wall(builder_t* b, const v7_wd_wall_plane_t* wall, double pts[4][3]) {
    static const char* const NAMES[4] = {"topA", "topB", "botB", "botA"};
    v7_wd_outputs_t* o = b->out;
    if (o->n_wall_planes == b->cap) {
        const size_t cap = b->cap ? 2 * b->cap : 16;
        v7_wd_wall_plane_t* p = (v7_wd_wall_plane_t*)safe_realloc_array(o->wall_planes, cap, sizeof(*p));
        if (!p) return -1;
        o->wall_planes = p;
        v7_wd_wall_corner_t* c = (v7_wd_wall_corner_t*)safe_realloc_array(o->wall_corners, 4 * cap, sizeof(*c));
        if (!c) return -1;
        o->wall_corners = c;
        b->cap = cap;
    }
    v7_wd_wall_plane_t* w = &o->wall_planes[o->n_wall_planes++];
    *w = *wall;
    for (int i = 0; i < 4; i++) {
        v7_wd_wall_corner_t* c = &o->wall_corners[o->n_wall_corners++];
        c->id = b->next_corner_id++;
        c->plane_id = w->id;
        memcpy(c->point, pts[i], sizeof(c->point));
        snprintf(c->name, sizeof(c->name), "W%u_%s", w->id, NAMES[i]);
        w->polygon_corner_ids[i] = c->id;
    }
    return 0;
}

static bool is_wall_plane(const v7_wd_input_plane_t* p, const v7_wd_params_t* params) {
    if (p->plane_type == RG_PLANE_TYPE_UNCLASSIFIED) return p->tilt_deg >= params->wall_tilt_min_deg;
    return p->plane_type == RG_PLANE_TYPE_WALL;
}

// The raw wall plane standing where this wall is, if it is still free.
static size_t matching_raw_wall(const v7_wd_input_plane_t* planes, size_t n_planes, const bool* taken,
                                const v7_wd_wall_plane_t* w, const v7_wd_params_t* params) {
    const double min_cos = cos(params->merge_angle_deg * M_PI / 180.0);
    size_t best = SIZE_MAX;
    double best_dist = SAME_LINE_M;
    for (size_t i = 0; i < n_planes; i++) {
        const v7_wd_input_plane_t* p = &planes[i];
        if (p->rejected || taken[i] || !is_wall_plane(p, params)) continue;
        if (fabs(p->normal[0] * w->normal[0] + p->normal[2] * w->normal[2]) < min_cos) continue;
        const double dist = fabs(p->normal[0] * w->centroid[0] + p->normal[1] * w->centroid[1] +
                                 p->normal[2] * w->centroid[2] + p->d);
        if (dist < best_dist) { best_dist = dist; best = i; }
    }
    return best;
}

// Build the wall under e between t0 and t1, standing on `floor`.
static int build_wall(builder_t* b, const scene_t* s, const eave_t* e, double t0, double t1,
                      const v7_wd_input_plane_t* floor, const v7_wd_input_plane_t* planes, size_t n_planes,
                      bool* taken, const v7_wd_params_t* params) {
    const double wx = e->ax - e->overhang * e->nx, wz = e->az - e->overhang * e->nz;
    double t[2] = {t0, t1}, top[2], bot[2];
    for (int i = 0; i < 2; i++) {
        const double x = wx + t[i] * e->tx, z = wz + t[i] * e->tz;
        top[i] = height_at(e->roof->plane, x, z);
        bot[i] = floor_height(s, floor, x, z);
    }
    const double h0 = top[0] - bot[0], h1 = top[1] - bot[1];
    if (fmax(h0, h1) < WALL_MIN_HEIGHT) return 0;
    if (fmin(h0, h1) < 0.0) {        // roof and floor cross: stop at the crossing
        const int end = h0 < 0.0 ? 0 : 1;
        const double k = h0 / (h0 - h1);
        t[end] = t0 + k * (t1 - t0);
        top[end] = bot[end] = top[0] + k * (top[1] - top[0]);
    }
    const double area = (t[1] - t[0]) * 0.5 * ((top[0] - bot[0]) + (top[1] - bot[1]));
    if (area < WALL_MIN_M2) return 0;

    const double xa = wx + t[0] * e->tx, za = wz + t[0] * e->tz;
    const double xb = wx + t[1] * e->tx, zb = wz + t[1] * e->tz;
    double pts[4][3] = {{xa, top[0], za}, {xb, top[1], zb}, {xb, bot[1], zb}, {xa, bot[0], za}};
    v7_wd_wall_plane_t w = {0};
    w.normal[0] = e->nx;
    w.normal[2] = e->nz;
    w.d = -(e->nx * wx + e->nz * wz);
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) w.centroid[k] += 0.25 * pts[i][k];
    w.area_m2 = area;
    w.overhang_m = e->overhang;
    w.overhang_source = e->n_seen ? V7_WD_OVERHANG_SEEN : V7_WD_OVERHANG_GUESSED;
    w.roof_plane_id = e->roof->plane->id;
    const size_t raw = matching_raw_wall(planes, n_planes, taken, &w, params);
    w.is_merged = raw != SIZE_MAX;
    if (w.is_merged) {
        taken[raw] = true;
        w.id = planes[raw].id;
        b->out->n_walls_merged++;
    } else {
        w.id = b->next_plane_id++;
        b->out->n_walls_created++;
    }
    return push_wall(b, &w, pts);
}

// Cut the wall line of `e` where the floor changes and build each piece.
static int build_walls(builder_t* b, const scene_t* s, const eave_t* e, const eave_t* const* edge_eaves,
                       const v7_wd_input_plane_t* planes, size_t n_planes, bool* taken,
                       const v7_wd_params_t* params) {
    const int n = e->roof->n, prev = (e->index + n - 1) % n, next = (e->index + 1) % n;
    const eave_t* ep = edge_eaves[prev];
    const eave_t* en = edge_eaves[next];
    const double ta = wall_end(e, prev, inset_at(ep, true), 0.0);
    const double tb = wall_end(e, next, inset_at(en, false), e->len);
    if (tb - ta < RUN_MIN_M) return 0;

    const int m = (int)ceil((tb - ta) / SAMPLE_M);
    const double step = (tb - ta) / m;
    double run_start = ta;
    bool run_open = false;
    const v7_wd_input_plane_t* run_floor = NULL;
    for (int k = 0; k <= m; k++) {
        bool open = false;
        const v7_wd_input_plane_t* floor = NULL;
        if (k < m) {
            const double t = ta + (k + 0.5) * step;
            open = e->open[eave_sample(e, t)];
            for (size_t g = 0; open && g < N_PROBES(FLOOR_PROBES_M); g++) {
                const double off = FLOOR_PROBES_M[g] - e->overhang;
                const double x = e->ax + t * e->tx + off * e->nx, z = e->az + t * e->tz + off * e->nz;
                floor = floor_at(s, e->roof, e->ground, x, z, height_at(e->roof->plane, x, z));
                if (floor != e->ground) break;
            }
        }
        const double here = ta + k * step;
        if (k == 0) { run_open = open; run_floor = floor; continue; }
        if (k < m && open == run_open && floor == run_floor) continue;
        if (here - run_start >= RUN_MIN_M) {
            if (run_open && build_wall(b, s, e, run_start, here, run_floor, planes, n_planes, taken, params) != 0)
                return -1;
            run_start = here;
        }
        run_open = open;
        run_floor = floor;
    }
    return 0;
}

static void grab_points(const scene_t* s, v7_wd_outputs_t* o, int32_t* owner, double dist) {
    for (size_t w = 0; w < o->n_wall_planes; w++) {
        const v7_wd_wall_plane_t* p = &o->wall_planes[w];
        const v7_wd_wall_corner_t* c = &o->wall_corners[4 * w];
        const double ax = c[0].point[0], az = c[0].point[2];
        const double len = hypot(c[1].point[0] - ax, c[1].point[2] - az);
        const double tx = (c[1].point[0] - ax) / len, tz = (c[1].point[2] - az) / len;
        for (size_t i = 0; i < s->n_points; i++) {
            if (owner[i] != -1) continue;
            const double x = s->positions[3 * i], y = s->positions[3 * i + 1], z = s->positions[3 * i + 2];
            if (fabs(p->normal[0] * x + p->normal[2] * z + p->d) > dist) continue;
            const double k = ((x - ax) * tx + (z - az) * tz) / len;
            if (k < 0.0 || k > 1.0) continue;
            if (y > c[0].point[1] + k * (c[1].point[1] - c[0].point[1]) + dist) continue;
            if (y < c[3].point[1] + k * (c[2].point[1] - c[3].point[1]) - dist) continue;
            owner[i] = (int32_t)p->id;
            o->n_points_grabbed++;
        }
    }
}

// ── Main compute ──────────────────────────────────────────────────

int v7_wd_compute(
    const v7_wd_input_plane_t* planes, size_t n_planes,
    const v7_wd_input_ring_t* rings, size_t n_rings,
    const v7_wd_shared_edge_t* shared, size_t n_shared,
    const float* positions, size_t n_points,
    int32_t* owner_inout,
    double point_plane_dist_threshold,
    uint32_t next_plane_id, uint32_t next_corner_id,
    const v7_wd_params_t* params,
    v7_wd_outputs_t* out
) {
    if (!planes || !rings || !positions || !owner_inout || !params || !out) return -1;
    v7_wd_outputs_init(out);
    if (n_points == 0 || n_rings == 0 || n_planes == 0) return 0;

    int rc = -1;
    scene_t s = {.positions = positions, .n_points = n_points};
    eave_t* eaves = NULL;
    size_t n_eaves = 0, n_edges = 0;
    const eave_t** edge_eaves = NULL;   // per roof edge, its eave or NULL
    const eave_t** order = NULL;
    s.roofs = (face_t*)safe_calloc_array(n_rings, sizeof(face_t));
    bool*   taken = (bool*)safe_calloc_array(n_planes, sizeof(bool));
    size_t n_ring_points = 0;
    for (size_t r = 0; r < n_rings; r++) n_ring_points += rings[r].n_points;
    double* buf   = (double*)safe_malloc_array(n_points + n_ring_points, sizeof(double));
    under_t* under = (under_t*)safe_malloc_array(2 * n_points, sizeof(under_t));
    if (!s.roofs || !taken || !buf || !under) goto cleanup;

    for (size_t i = 0; i < n_points; i++) buf[i] = positions[3 * i + 1];
    qsort(buf, n_points, sizeof(double), cmp_double);
    s.lowest = buf[n_points / 50];

    for (size_t r = 0; r < n_rings; r++) {
        const v7_wd_input_plane_t* p = NULL;
        for (size_t i = 0; i < n_planes && !p; i++)
            if (planes[i].id == rings[r].plane_id) p = &planes[i];
        if (!p || p->rejected || rings[r].n_points < 3 || is_wall_plane(p, params) ||
            p->plane_type == RG_PLANE_TYPE_GROUND || fabs(p->normal[1]) < 0.05) continue;
        face_t* f = &s.roofs[s.n_roofs++];
        if (face_build(f, p, &rings[r]) != 0) goto cleanup;
        n_edges += (size_t)f->n;
    }
    if (n_edges == 0) { rc = 0; goto cleanup; }

    eaves = (eave_t*)safe_calloc_array(n_edges, sizeof(eave_t));
    edge_eaves = (const eave_t**)safe_calloc_array(n_edges, sizeof(*edge_eaves));
    order = (const eave_t**)safe_calloc_array(n_edges, sizeof(*order));
    if (!eaves || !edge_eaves || !order) goto cleanup;
    size_t edge = 0;
    for (size_t r = 0; r < s.n_roofs; r++) {
        const face_t* f = &s.roofs[r];
        if (f->plane->plane_type == RG_PLANE_TYPE_OTHER) { edge += (size_t)f->n; continue; }   // walls stand on it, none carry it
        for (int i = 0; i < f->n; i++, edge++) {
            const int j = (i + 1) % f->n;
            eave_t* e = &eaves[n_eaves];
            const double dx = f->u[j] - f->u[i], dz = f->v[j] - f->v[i];
            e->len = hypot(dx, dz);
            if (e->len < SAMPLE_M) continue;
            e->roof = f; e->index = i;
            e->ax = f->u[i]; e->az = f->v[i];
            e->tx = dx / e->len; e->tz = dz / e->len;
            e->nx = e->tz; e->nz = -e->tx;
            e->n_samples = (int)ceil(e->len / SAMPLE_M);
            e->open = (bool*)safe_calloc_array((size_t)e->n_samples, sizeof(bool));
            if (!e->open) goto cleanup;
            for (int k = 0; k < e->n_samples; k++)
                e->open[k] = outline_is_open(&s, e, (k + 0.5) * e->len / e->n_samples);
            double* count = (double*)safe_malloc_array(4 * (size_t)e->n_samples, sizeof(double));
            if (!count) goto cleanup;
            check_open_against_points(&s, e, count);
            free(count);
            bool any = false;
            for (int k = 0; k < e->n_samples; k++) any |= e->open[k];
            if (!any) { free(e->open); memset(e, 0, sizeof(*e)); continue; }
            e->ground = nearest_ground(&s, e, owner_inout, planes, n_planes);
            measure_overhang(&s, e, params->overhang_cap_m, under);
            e->shared = is_shared(e, shared, n_shared);
            edge_eaves[edge] = e;
            n_eaves++;
        }
    }
    settle_overhangs(eaves, n_eaves, params, buf, order);

    builder_t b = {.out = out, .next_plane_id = next_plane_id, .next_corner_id = next_corner_id};
    size_t first_edge = 0, done = 0;
    for (size_t r = 0; r < s.n_roofs; r++) {
        for (; done < n_eaves && eaves[done].roof == &s.roofs[r]; done++)
            if (build_walls(&b, &s, &eaves[done], edge_eaves + first_edge, planes, n_planes, taken, params) != 0)
                goto cleanup;
        first_edge += (size_t)s.roofs[r].n;
    }
    grab_points(&s, out, owner_inout,
                params->point_match_dist_m > 0.0 ? params->point_match_dist_m : point_plane_dist_threshold);
    rc = 0;

cleanup:
    if (eaves) for (size_t i = 0; i < n_edges; i++) free(eaves[i].open);
    free(eaves);
    free(order);
    free((void*)edge_eaves);
    if (s.roofs) for (size_t i = 0; i < n_rings; i++) { free(s.roofs[i].u); free(s.roofs[i].v); }
    free(s.roofs);
    free(taken);
    free(buf);
    free(under);
    if (rc != 0) v7_wd_outputs_free(out);
    return rc;
}
