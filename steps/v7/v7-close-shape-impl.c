// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-close-shape — algorithm impl. See the header for the method.

#define _POSIX_C_SOURCE 200809L

#include "v7-close-shape-impl.h"
#include "v3/safe_alloc.h"
#include "v7-plan-cells.h"
#include "v7-polygon-primitives.h"
#include "v7-roof-graph-format.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MARGIN_M        2.0    // empty border around the building
#define EAVE_MAX_M      1.7    // a roof edge at most this far outside a wall is its eave
#define GAP_M           0.60   // gaps between outlines up to this width are filled
#define NEAR_M          0.50   // two roofs this close in plan can meet
#define BARE_REACH_M    2.0    // ... or this close, where the laser saw nothing
#define MIN_EDGE_M      0.50   // shorter outline edges do not get a line of their own
#define LONG_EDGE_M     1.5    // shorter edges must be parallel or square to a longer one
#define NARROW_M        0.35   // thinner roof outlines are noise between two real roofs
#define STEP_MIN_M      0.30   // height difference that makes one roof lie over another
#define SAME_HEIGHT_M   0.05   // heights this close at one plan vertex become one corner
#define CLEAR_M         0.5    // height error that counts as fully wrong
#define WALL_COST       0.2    // cost of 1 m² of wall, against 1 m² of roof in the wrong place
#define CORNER_COST     0.22   // cost of one corner in the outline of a roof, on the same scale
#define ASTRAY_COST     0.2    // cost of 1 m of outline where the input has no edge
#define ASTRAY_M        0.30   // this far beside an edge, or ...
#define ASTRAY_PAST_M   1.0    // ... this far past its end, is still on it
#define JOG_MAX_M2      4.0    // largest piece that is moved to straighten an outline
#define WEAR_MAX        0.25   // how much smaller or larger this can make a roof
#define SLIVER_M2       0.005
#define WELD_M          0.05   // corners joined by a shorter edge become one
#define NO_WIDTH_M      1e-6   // a face this narrow is a line
#define TURNED          0.98   // cosine of the angle from which a wall is measured again
#define SLIVER_WIDTH_M  0.06
#define SPECK_ROOF_M2   0.30   // smaller roof pieces go to their neighbour
#define SPECK_EAVE_M2   0.05   // smaller overhangs are dropped
#define SPECK_SHAPE_M2  1.0    // smaller buildings are dropped
#define LOST_MIN_M2     4.0    // a roof piece from this size on is never given away
#define SPECK_HOLE_M2   3.0    // smaller courtyards are filled
#define FLAT_M          0.01   // a corner this close to the line between its neighbours is dropped
#define ON_LINE_M       5e-4
#define SAME_SURFACE_M  0.02   // a round part that dips this little into another roof is not cut there
#define SEEN_BIN_M      0.25   // plan grid used to look up laser points
#define SEEN_REACH_M    0.60   // laser points this close show which roof is here
#define BELOW_ROOF_M    1.0    // a point this far below the roofs around shows that there is no roof
#define ASTRAY_POINTS   0.05   // a roof keeps to one side of a line when fewer of its points are on the other
#define MEETING_POINTS  5      // points a roof needs beside the line to tell
#define ON_CREASE_M     0.15   // points this close to the line where two roofs meet are on neither side
#define MEETING_PAST_M  1.0    // points this far past the ends of the line are asked too
#define MEETING_REACH_M 3.0    // the line goes on while one roof lies on it and the other is this close
#define UNSEEN_REACH_M  4.0    // widest gap between two outlines that can be a roof nobody saw
#define UNSEEN_AXES     3      // of 8 directions across the gap, how many must meet a roof at both ends
#define UNSEEN_WEIGHT   0.1    // vote for "nothing" where the laser saw nothing
#define NOTHING         (-1)
#define NO_POINT        SIZE_MAX

typedef struct roof {
    const v7_cs_plane_t* plane;
    int     source;
    double *u, *v;      // outline in plan
    int*    edge_wall;  // wall under each edge i→i+1, or -1
    int     n;
    double  lo[2], hi[2];
    double  px, py, p0; // height = px*x + py*y + p0
    int     block;      // first roof of the block of touching roofs this one is in
    double  floor[3];   // what that block stands on: height = f0*x + f1*y + f2
} roof_t;

typedef struct wall {
    int    source, roof;            // input plane, and the roof whose edge carries it
    double ax, ay, tx, ty, nx, ny;  // start, direction, outward normal in plan
    double len;
    double bottom[2][3];
} wall_t;

// Two roofs that meet along a line, each on its own side of it: a ridge, a hip or a valley.
typedef struct meeting {
    int    roof[2];
    double a, b, c;         // a*x + b*y > c on the side of roof[0]
    double from, to;        // where along the line, as b*x - a*y
} meeting_t;

typedef struct shape {
    roof_t* roofs;  int n_roofs;
    wall_t* walls;  int n_walls;
    v7_pc_line_t* lines; int n_lines, cap_lines;
    v7_pc_cells_t cells;
    double*  lowest;        // per plan bin: lowest laser point, or NULL without points
    const double* points;   // laser points
    size_t*  top_point;     // per plan bin: its highest laser point, or NO_POINT
    int*     top_roof;      // per plan bin: the roof that point belongs to, or NOTHING
    int      bins[2];
    double   bin0[2];
    meeting_t* meetings; int n_meetings;
    double*  unseen;        // per cell: area in a gap between roofs where the laser saw nothing
    double*  body;          // per cell and roof, then nothing: area in favour (n_roofs + 1 columns)
    double*  eave;          // per cell and roof: area under the overhang of that roof
    int*     label;         // per cell: roof index or NOTHING
    uint8_t* over;          // per cell and roof: covered by the overhang of that roof
} shape_t;

static double roof_z(const roof_t* r, double x, double y) { return r->px * x + r->py * y + r->p0; }
static double floor_z(const roof_t* r, double x, double y) { return r->floor[0] * x + r->floor[1] * y + r->floor[2]; }

static bool covers(const roof_t* r, double x, double y) {
    return x >= r->lo[0] && x <= r->hi[0] && y >= r->lo[1] && y <= r->hi[1] &&
           v7_pt_in_poly(x, y, r->u, r->v, r->n);
}

static double plan_dist(const roof_t* r, double x, double y) {
    return covers(r, x, y) ? 0.0 : v7_pt_edge_dist(x, y, r->u, r->v, r->n);
}

// ── Reading the polygons ──────────────────────────────────────────

static int add_roof(shape_t* s, const v7_cs_plane_t* planes, int source, const v7_cs_polygon_t* poly) {
    const v7_cs_plane_t* p = &planes[source];
    if (fabs(p->normal[2]) < 0.05) return 0;
    roof_t* r = &s->roofs[s->n_roofs];
    r->u = (double*)safe_malloc_array(poly->n_points, sizeof(double));
    r->v = (double*)safe_malloc_array(poly->n_points, sizeof(double));
    r->edge_wall = (int*)safe_malloc_array(poly->n_points, sizeof(int));
    s->n_roofs++;
    if (!r->u || !r->v || !r->edge_wall) return -1;
    r->plane = p;
    r->source = source;
    r->n = (int)poly->n_points;
    r->px = -p->normal[0] / p->normal[2];
    r->py = -p->normal[1] / p->normal[2];
    r->p0 = -p->d / p->normal[2];
    r->lo[0] = r->lo[1] = INFINITY;
    r->hi[0] = r->hi[1] = -INFINITY;
    double area2 = 0.0, rim = 0.0;
    for (int i = 0; i < r->n; i++) {
        const double *a = poly->points + 3 * i, *b = poly->points + 3 * ((i + 1) % r->n);
        r->u[i] = a[0];
        r->v[i] = a[1];
        area2 += a[0] * b[1] - b[0] * a[1];
        rim += hypot(b[0] - a[0], b[1] - a[1]);
        for (int k = 0; k < 2; k++) {
            r->lo[k] = fmin(r->lo[k], a[k]);
            r->hi[k] = fmax(r->hi[k], a[k]);
        }
    }
    if (fabs(area2) < NARROW_M * rim) {
        free(r->u); free(r->v); free(r->edge_wall);
        memset(r, 0, sizeof(*r));
        s->n_roofs--;
        return 0;
    }
    for (int i = 0, j = r->n - 1; area2 < 0.0 && i < j; i++, j--) {
        double t = r->u[i]; r->u[i] = r->u[j]; r->u[j] = t;
        t = r->v[i]; r->v[i] = r->v[j]; r->v[j] = t;
    }
    return 0;
}

// Walls come from v7-wall-detect as top_a, top_b, bottom_b, bottom_a, with the
// outside on the left of a→b in plan.
static void add_wall(shape_t* s, int source, const v7_cs_polygon_t* poly) {
    if (poly->n_points != 4) return;
    const double *a = poly->points, *b = a + 3;
    wall_t w = {.source = source, .roof = -1, .ax = a[0], .ay = a[1]};
    w.len = hypot(b[0] - a[0], b[1] - a[1]);
    if (w.len < 1e-3) return;
    w.tx = (b[0] - a[0]) / w.len;
    w.ty = (b[1] - a[1]) / w.len;
    w.nx = -w.ty;
    w.ny = w.tx;
    memcpy(w.bottom[0], a + 6, sizeof(w.bottom[0]));
    memcpy(w.bottom[1], a + 9, sizeof(w.bottom[1]));
    double best = 0.05;
    for (int i = 0; i < s->n_roofs; i++) {
        const roof_t* r = &s->roofs[i];
        if (plan_dist(r, 0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1])) > NEAR_M) continue;
        const double off = fmax(fabs(roof_z(r, a[0], a[1]) - a[2]), fabs(roof_z(r, b[0], b[1]) - b[2]));
        if (off < best) { best = off; w.roof = i; }
    }
    if (w.roof >= 0) s->walls[s->n_walls++] = w;
}

static int find_root(int* parent, int i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
}

// Roofs that touch or nearly touch in plan belong to one block, which has one floor.
static int find_blocks(shape_t* s) {
    int* parent = (int*)safe_malloc_array((size_t)s->n_roofs, sizeof(int));
    if (!parent) return -1;
    for (int i = 0; i < s->n_roofs; i++) parent[i] = i;
    for (int i = 0; i < s->n_roofs; i++)
        for (int j = 0; j < s->n_roofs; j++) {
            const roof_t *r = &s->roofs[i], *q = &s->roofs[j];
            for (int k = 0; k < r->n && find_root(parent, i) != find_root(parent, j); k++)
                if (plan_dist(q, r->u[k], r->v[k]) < EAVE_MAX_M) parent[find_root(parent, j)] = find_root(parent, i);
        }
    for (int i = 0; i < s->n_roofs; i++) s->roofs[i].block = find_root(parent, i);
    free(parent);
    return 0;
}

// The floor of a block is the ground plane most of its walls stand on, else
// level at its lowest wall.
static void find_floor(shape_t* s, int block, const v7_cs_plane_t* planes, size_t n_planes) {
    double floor[3] = {0, 0, INFINITY};
#define OF_BLOCK(wall) (s->roofs[s->walls[wall].roof].block == block)
    for (int i = 0; i < s->n_roofs; i++)
        for (int k = 0; k < s->roofs[i].n && s->roofs[i].block == block; k++)
            floor[2] = fmin(floor[2], roof_z(&s->roofs[i], s->roofs[i].u[k], s->roofs[i].v[k]) - 1.0);
    for (int i = 0; i < s->n_walls; i++)
        if (OF_BLOCK(i)) floor[2] = fmin(floor[2], fmin(s->walls[i].bottom[0][2], s->walls[i].bottom[1][2]));
    int most = 0;
    for (size_t g = 0; g < n_planes; g++) {
        const v7_cs_plane_t* p = &planes[g];
        if (p->type != RG_PLANE_TYPE_GROUND || fabs(p->normal[2]) < 0.5) continue;
        int n = 0;
        for (int i = 0; i < s->n_walls; i++)
            for (int k = 0; k < 2 && OF_BLOCK(i); k++) {
                const double* q = s->walls[i].bottom[k];
                n += fabs((p->normal[0] * q[0] + p->normal[1] * q[1] + p->d) / p->normal[2] + q[2]) < 0.02;
            }
        if (n > most) {
            most = n;
            for (int k = 0; k < 2; k++) floor[k] = -p->normal[k] / p->normal[2];
            floor[2] = -p->d / p->normal[2];
        }
    }
#undef OF_BLOCK
    for (int i = 0; i < s->n_roofs; i++)
        if (s->roofs[i].block == block) memcpy(s->roofs[i].floor, floor, sizeof(floor));
}

// ── Lines ─────────────────────────────────────────────────────────

// True when a line already runs along the segment, within `tol`.
static bool has_line(const shape_t* s, int from, double x0, double y0, double x1, double y1, double tol) {
    const double len = hypot(x1 - x0, y1 - y0);
    for (int i = from; i < s->n_lines; i++) {
        const v7_pc_line_t* l = &s->lines[i];
        if (fabs(l->a * x0 + l->b * y0 - l->c) > tol || fabs(l->a * x1 + l->b * y1 - l->c) > tol) continue;
        if (fabs(l->a * (x1 - x0) + l->b * (y1 - y0)) < 0.17 * len) return true;
    }
    return false;
}

static int add_line(shape_t* s, double a, double b, double c) {
    if (s->n_lines == s->cap_lines) {
        const int cap = s->cap_lines ? 2 * s->cap_lines : 64;
        v7_pc_line_t* n = (v7_pc_line_t*)safe_realloc_array(s->lines, (size_t)cap, sizeof(*n));
        if (!n) return -1;
        s->lines = n;
        s->cap_lines = cap;
    }
    s->lines[s->n_lines++] = (v7_pc_line_t){a, b, c};
    return 0;
}

// True where the laser saw nothing around a plan spot.
static bool is_bare(const shape_t* s, double x, double y) {
    if (!s->top_point) return false;
    const int bx = (int)((x - s->bin0[0]) / SEEN_BIN_M), by = (int)((y - s->bin0[1]) / SEEN_BIN_M);
    for (int j = by - 1; j <= by + 1; j++)
        for (int i = bx - 1; i <= bx + 1; i++)
            if (i >= 0 && j >= 0 && i < s->bins[0] && j < s->bins[1] &&
                s->top_point[(size_t)j * (size_t)s->bins[0] + (size_t)i] != NO_POINT) return false;
    return true;
}

// Where the planes of two roofs meet, if that is near both outlines. Where the
// laser saw nothing, one of the outlines can end further off.
static bool find_crease(const shape_t* s, const roof_t* r, const roof_t* q, meeting_t* m) {
    for (int k = 0; k < 2; k++)
        if (r->lo[k] > q->hi[k] + BARE_REACH_M || q->lo[k] > r->hi[k] + BARE_REACH_M) return false;
    double a = r->px - q->px, b = r->py - q->py, c = q->p0 - r->p0;
    const double n = hypot(a, b);
    if (n < 0.02) return false;
    a /= n; b /= n; c /= n;
    const double mx = 0.5 * (r->lo[0] + r->hi[0]), my = 0.5 * (r->lo[1] + r->hi[1]);
    const double reach = 0.5 * hypot(r->hi[0] - r->lo[0], r->hi[1] - r->lo[1]) + BARE_REACH_M;
    const double off = a * mx + b * my - c;
    if (fabs(off) > reach) return false;
    int run = 0;
    bool found = false;
    for (double t = -reach; t <= reach; t += 0.1) {
        const double x = mx - off * a + t * b, y = my - off * b - t * a;
        const double dr = plan_dist(r, x, y), dq = plan_dist(q, x, y), far = fmax(dr, dq);
        const bool meet = far < NEAR_M || (far < BARE_REACH_M && fmin(dr, dq) < NEAR_M && is_bare(s, x, y));
        run = meet ? run + 1 : 0;
        if (run < 5) continue;
        const double at = b * x - a * y;
        if (!found) m->from = at - 0.4;
        m->to = at;
        found = true;
    }
    m->a = a; m->b = b; m->c = c;
    return found;
}

// The wall under edge i of roof r, or -1.
static int wall_of_edge(const shape_t* s, int r, int i) {
    const roof_t* f = &s->roofs[r];
    const int j = (i + 1) % f->n;
    const double len = hypot(f->u[j] - f->u[i], f->v[j] - f->v[i]);
    if (len < 1e-6) return -1;
    const double nx = (f->v[j] - f->v[i]) / len, ny = -(f->u[j] - f->u[i]) / len;
    const double mx = 0.5 * (f->u[i] + f->u[j]), my = 0.5 * (f->v[i] + f->v[j]);
    for (int k = 0; k < s->n_walls; k++) {
        const wall_t* w = &s->walls[k];
        if (w->roof != r || w->nx * nx + w->ny * ny < 0.98) continue;
        const double off = (mx - w->ax) * w->nx + (my - w->ay) * w->ny;
        const double t = (mx - w->ax) * w->tx + (my - w->ay) * w->ty;
        if (off > -0.25 && off < EAVE_MAX_M && t > -0.5 * len && t < w->len + 0.5 * len) return k;
    }
    return -1;
}

// Lowest and highest laser point of every plan bin, and the roof of the highest one.
static int bin_points(shape_t* s, const double* pts, const int* planes_of, size_t n_pts,
                      const double lo[2], const double hi[2]) {
    if (!pts || !n_pts) return 0;
    for (int k = 0; k < 2; k++) {
        s->bin0[k] = lo[k];
        s->bins[k] = (int)((hi[k] - lo[k]) / SEEN_BIN_M) + 1;
    }
    const size_t n = (size_t)s->bins[0] * (size_t)s->bins[1];
    s->points = pts;
    s->lowest = (double*)safe_malloc_array(n, sizeof(double));
    s->top_point = (size_t*)safe_malloc_array(n, sizeof(size_t));
    s->top_roof = (int*)safe_malloc_array(n, sizeof(int));
    if (!s->lowest || !s->top_point || !s->top_roof) return -1;
    for (size_t i = 0; i < n; i++) {
        s->lowest[i] = INFINITY;
        s->top_point[i] = NO_POINT;
        s->top_roof[i] = NOTHING;
    }
    for (size_t i = 0; i < n_pts; i++) {
        const double fx = (pts[3 * i] - lo[0]) / SEEN_BIN_M, fy = (pts[3 * i + 1] - lo[1]) / SEEN_BIN_M;
        if (!(fx >= 0.0 && fy >= 0.0 && fx < s->bins[0] && fy < s->bins[1])) continue;
        const size_t bin = (size_t)fy * (size_t)s->bins[0] + (size_t)fx;
        s->lowest[bin] = fmin(s->lowest[bin], pts[3 * i + 2]);
        if (s->top_point[bin] == NO_POINT || pts[3 * i + 2] > pts[3 * s->top_point[bin] + 2]) s->top_point[bin] = i;
    }
    for (size_t i = 0; i < n && planes_of; i++)
        for (int r = 0; r < s->n_roofs && s->top_point[i] != NO_POINT; r++)
            if ((int64_t)s->roofs[r].plane->id == planes_of[s->top_point[i]]) { s->top_roof[i] = r; break; }
    return 0;
}

// True where the laser saw nothing beyond wall k, straight on from a spot at `t`
// along it, up to another roof that does not lie lower at the wall.
static bool roof_goes_on(const shape_t* s, int k, double t) {
    const wall_t* w = &s->walls[k];
    const double x0 = w->ax + t * w->tx, y0 = w->ay + t * w->ty;
    double own = 0.0;      // how far out the points of the roof itself go
    for (double off = 0.0; off <= UNSEEN_REACH_M; off += 0.5 * SEEN_BIN_M) {
        const double x = x0 + off * w->nx, y = y0 + off * w->ny;
        const int bx = (int)((x - s->bin0[0]) / SEEN_BIN_M), by = (int)((y - s->bin0[1]) / SEEN_BIN_M);
        if (x < s->bin0[0] || y < s->bin0[1] || bx >= s->bins[0] || by >= s->bins[1]) return false;
        const size_t bin = (size_t)by * (size_t)s->bins[0] + (size_t)bx;
        const int next = s->top_roof[bin];
        if (next == w->roof) own = off;
        if (s->top_point[bin] == NO_POINT || next == w->roof) continue;
        return off - own > SEEN_REACH_M && next != NOTHING && roof_z(&s->roofs[next], x0, y0) > roof_z(&s->roofs[w->roof], x0, y0) - STEP_MIN_M;
    }
    return false;
}

// Take out the walls that stand at the edge of a bare place in the middle of a
// building: a wall carries the end of a roof, and here another roof goes on.
static void drop_inner_walls(shape_t* s) {
    if (!s->top_roof) return;
    for (int k = s->n_walls - 1; k >= 0; k--) {
        const int n = (int)ceil(s->walls[k].len / SEEN_BIN_M);
        int on = 0;
        for (int i = 0; i < n; i++) on += roof_goes_on(s, k, (i + 0.5) * s->walls[k].len / n);
        if (2 * on <= n) continue;
        memmove(&s->walls[k], &s->walls[k + 1], (size_t)(s->n_walls - k - 1) * sizeof(*s->walls));
        s->n_walls--;
    }
}

// Where a roof ends at a round part, the points of that part are missing, and
// v7-wall-detect takes the edge for an eave. Take those walls out: the ones
// whose roof edges, over the length of the wall, all lie beside a round part.
static void drop_walls_at(shape_t* s, const v7_rp_part_t* parts, size_t n) {
    for (int k = s->n_walls - 1; k >= 0; k--) {
        const int r = s->walls[k].roof;
        const roof_t* f = &s->roofs[r];
        int beside = 0, edges = 0;
        for (int i = 0; i < f->n; i++) {
            if (wall_of_edge(s, r, i) != k) continue;
            const int j = (i + 1) % f->n;
            const double x = 0.5 * (f->u[i] + f->u[j]), y = 0.5 * (f->v[i] + f->v[j]);
            const double t = (x - s->walls[k].ax) * s->walls[k].tx + (y - s->walls[k].ay) * s->walls[k].ty;
            if (t < 0.0 || t > s->walls[k].len) continue;
            edges++;
            for (size_t p = 0; p < n; p++)
                if (hypot(x - parts[p].cx, y - parts[p].cy) < parts[p].radius + NEAR_M) { beside++; break; }
        }
        if (!edges || beside < edges) continue;
        memmove(&s->walls[k], &s->walls[k + 1], (size_t)(s->n_walls - k - 1) * sizeof(*s->walls));
        s->n_walls--;
    }
}

// Laser outlines often cut a corner off. A short edge at an odd angle is taken
// for such a cut, and gets no line.
static bool odd_angle(const shape_t* s, double tx, double ty) {
    for (int i = 0; i < s->n_lines; i++) {
        const double c = fabs(s->lines[i].a * tx + s->lines[i].b * ty);
        if (c < 0.1 || c > 0.995) return false;
    }
    return true;
}

typedef struct segment { double x0, y0, x1, y1, len; } segment_t;

static int cmp_longest(const void* a, const void* b) {
    const double x = ((const segment_t*)a)->len, y = ((const segment_t*)b)->len;
    return (x < y) - (x > y);
}

// Add a line per segment, longest first, unless one is there already.
static int add_segments(shape_t* s, segment_t* g, int n, double tol) {
    qsort(g, (size_t)n, sizeof(*g), cmp_longest);
    for (int i = 0; i < n; i++) {
        if (g[i].len < LONG_EDGE_M && s->n_lines &&
            odd_angle(s, (g[i].x1 - g[i].x0) / g[i].len, (g[i].y1 - g[i].y0) / g[i].len)) continue;
        if (has_line(s, 0, g[i].x0, g[i].y0, g[i].x1, g[i].y1, tol)) continue;
        const double a = (g[i].y1 - g[i].y0) / g[i].len, b = -(g[i].x1 - g[i].x0) / g[i].len;
        if (add_line(s, a, b, a * 0.5 * (g[i].x0 + g[i].x1) + b * 0.5 * (g[i].y0 + g[i].y1)) != 0) return -1;
    }
    return 0;
}

// A steep roof that is run on past its outline can dive under the ground: it ends
// on the line where it comes down to it.
static int add_ground_line(shape_t* s, const roof_t* r) {
    const double a = r->px - r->floor[0], b = r->py - r->floor[1], len = hypot(a, b);
    bool above = false, below = false;
    for (int i = 0; i < r->n; i++) {
        const double h = roof_z(r, r->u[i], r->v[i]) - floor_z(r, r->u[i], r->v[i]);
        above |= h > STEP_MIN_M;
        below |= h - len * EAVE_MAX_M < STEP_MIN_M;
    }
    if (!above || !below) return 0;
    return add_line(s, a / len, b / len, (r->floor[2] + STEP_MIN_M - r->p0) / len);
}

static int find_lines(shape_t* s) {
    int n_edges = 0, rc = -1;
    for (int i = 0; i < s->n_roofs; i++) n_edges += s->roofs[i].n;
    segment_t* seg = (segment_t*)safe_malloc_array((size_t)(n_edges + s->n_walls + 1), sizeof(*seg));
    if (!seg) return -1;
    meeting_t m;
    for (int i = 0; i < s->n_roofs; i++)
        for (int j = i + 1; j < s->n_roofs; j++)
            if (find_crease(s, &s->roofs[i], &s->roofs[j], &m) && add_line(s, m.a, m.b, m.c) != 0) goto done;
    for (int i = 0; i < s->n_roofs; i++)
        if (add_ground_line(s, &s->roofs[i]) != 0) goto done;
    int n = 0;
    for (int i = 0; i < s->n_walls; i++) {
        const wall_t* w = &s->walls[i];
        seg[n++] = (segment_t){w->ax, w->ay, w->ax + w->len * w->tx, w->ay + w->len * w->ty, w->len};
    }
    if (add_segments(s, seg, n, 0.12) != 0) goto done;
    for (int eaves = 1; eaves >= 0; eaves--) {
        n = 0;
        for (int r = 0; r < s->n_roofs; r++) {
            const roof_t* f = &s->roofs[r];
            for (int i = 0; i < f->n; i++) {
                const int j = (i + 1) % f->n;
                const double len = hypot(f->u[j] - f->u[i], f->v[j] - f->v[i]);
                if (len >= MIN_EDGE_M && (f->edge_wall[i] >= 0) == eaves)
                    seg[n++] = (segment_t){f->u[i], f->v[i], f->u[j], f->v[j], len};
            }
        }
        if (add_segments(s, seg, n, eaves ? 0.10 : GAP_M) != 0) goto done;
    }
    rc = 0;
done:
    free(seg);
    return rc;
}

// ── Which roof covers what ────────────────────────────────────────

// True where roof r has run past one of its walls: straight on, away from the
// wall, the roof ends within reach of an eave, and not at a wall further out.
static bool past_wall(const shape_t* s, int roof, double x, double y) {
    const roof_t* f = &s->roofs[roof];
    for (int k = 0; k < s->n_walls; k++) {
        const wall_t* w = &s->walls[k];
        if (w->roof != roof) continue;
        const double off = (x - w->ax) * w->nx + (y - w->ay) * w->ny;
        const double t = (x - w->ax) * w->tx + (y - w->ay) * w->ty;
        if (off <= 0.0 || off >= EAVE_MAX_M || t < -EAVE_MAX_M || t > w->len + EAVE_MAX_M) continue;
        double end = INFINITY;
        int edge = -1;
        for (int i = 0; i < f->n; i++) {
            const int j = (i + 1) % f->n;
            const double si = (f->u[i] - x) * w->tx + (f->v[i] - y) * w->ty;
            const double sj = (f->u[j] - x) * w->tx + (f->v[j] - y) * w->ty;
            if ((si > 0.0) == (sj > 0.0)) continue;
            const double di = (f->u[i] - x) * w->nx + (f->v[i] - y) * w->ny;
            const double dj = (f->u[j] - x) * w->nx + (f->v[j] - y) * w->ny;
            const double d = di + si / (si - sj) * (dj - di);
            if (d > 0.0 && d < end) { end = d; edge = i; }
        }
        if (off + end > EAVE_MAX_M) continue;
        const int other = f->edge_wall[edge];
        if (other >= 0 && other != k && s->walls[other].nx * w->nx + s->walls[other].ny * w->ny > 0.98 &&
            (s->walls[other].ax - w->ax) * w->nx + (s->walls[other].ay - w->ay) * w->ny > 0.15) continue;
        return true;
    }
    return false;
}

// True just outside one of the walls of roof r.
static bool outside_wall(const shape_t* s, int roof, double x, double y) {
    for (int k = 0; k < s->n_walls; k++) {
        const wall_t* w = &s->walls[k];
        const double off = (x - w->ax) * w->nx + (y - w->ay) * w->ny;
        const double t = (x - w->ax) * w->tx + (y - w->ay) * w->ty;
        if (w->roof == roof && off > 0.0 && off < EAVE_MAX_M && t > -EAVE_MAX_M && t < w->len + EAVE_MAX_M) return true;
    }
    return false;
}

// True when some roof other than r starts within `reach` of a point, going (dx, dy).
static bool roof_ahead(const shape_t* s, int r, double x, double y, double dx, double dy, double reach) {
    for (double t = reach; t > 0.0; t -= 0.1)
        for (int q = 0; q < s->n_roofs; q++)
            if (q != r && covers(&s->roofs[q], x + t * dx, y + t * dy)) return true;
    return false;
}

// Distance from an uncovered point back to an edge of the roof that has no
// wall, straight across the edge. INFINITY when there is none. In the open,
// another roof must follow at the far side of the gap.
static double gap_to(const shape_t* s, int r, double x, double y, bool under_eave) {
    const roof_t* f = &s->roofs[r];
    double best = INFINITY;
    for (int i = 0; i < f->n; i++) {
        if (f->edge_wall[i] >= 0) continue;
        const int j = (i + 1) % f->n;
        const double dx = f->u[j] - f->u[i], dy = f->v[j] - f->v[i], len = hypot(dx, dy);
        if (len < 1e-6) continue;
        const double t = ((x - f->u[i]) * dx + (y - f->v[i]) * dy) / len;
        const double off = ((x - f->u[i]) * dy - (y - f->v[i]) * dx) / len;
        if (t < 0.0 || t > len || off < 0.0 || off >= best) continue;
        // An eave cut short is still an eave.
        const double back = off + 0.02;
        if (!under_eave && !roof_ahead(s, r, x, y, dy / len, -dx / len, GAP_M - off)) continue;
        if (!past_wall(s, r, x - back * dy / len, y + back * dx / len)) best = off;
    }
    return best;
}

// The roof that most laser points around a plan spot belong to, the close ones
// counting more. NOTHING when there is no point, or most are on something else.
static int roof_seen(const shape_t* s, double x, double y) {
    if (!s->top_roof) return NOTHING;
    const int bx = (int)((x - s->bin0[0]) / SEEN_BIN_M), by = (int)((y - s->bin0[1]) / SEEN_BIN_M);
    enum { AROUND = 3, MOST = (2 * AROUND + 1) * (2 * AROUND + 1) };   // bins within SEEN_REACH_M
    int roofs[MOST], n = 0;
    double weights[MOST];
    for (int j = by - AROUND; j <= by + AROUND; j++)
        for (int i = bx - AROUND; i <= bx + AROUND; i++) {
            if (i < 0 || j < 0 || i >= s->bins[0] || j >= s->bins[1]) continue;
            const size_t bin = (size_t)j * (size_t)s->bins[0] + (size_t)i;
            if (s->top_point[bin] == NO_POINT) continue;
            const double* p = s->points + 3 * s->top_point[bin];
            const double weight = 1.0 - hypot(p[0] - x, p[1] - y) / SEEN_REACH_M;
            if (weight <= 0.0) continue;
            int k = 0;
            while (k < n && roofs[k] != s->top_roof[bin]) k++;
            if (k == n) { roofs[n] = s->top_roof[bin]; weights[n++] = 0.0; }
            weights[k] += weight;
        }
    int best = -1;
    for (int k = 0; k < n; k++)
        if (best < 0 || weights[k] > weights[best]) best = k;
    return best < 0 ? NOTHING : roofs[best];
}

// True where one of the two roofs lies on the line where they meet, and the
// other one is not far.
static bool on_line(const shape_t* s, const meeting_t* m, double t) {
    const double x = m->a * m->c + m->b * t, y = m->b * m->c - m->a * t;
    const double d0 = plan_dist(&s->roofs[m->roof[0]], x, y), d1 = plan_dist(&s->roofs[m->roof[1]], x, y);
    return fmin(d0, d1) <= 0.0 && fmax(d0, d1) < MEETING_REACH_M;
}

// On which side of the line the points of the first roof are, or -1 when they
// are not all on one side, with those of the second one on the other.
static int sides_apart(const shape_t* s, const meeting_t* m, size_t bins) {
    int on[2][2] = {{0}};      // points of each roof, on each side
    for (size_t k = 0; k < bins; k++) {
        if (s->top_roof[k] != m->roof[0] && s->top_roof[k] != m->roof[1]) continue;
        const double* p = s->points + 3 * s->top_point[k];
        const double off = m->a * p[0] + m->b * p[1] - m->c, t = m->b * p[0] - m->a * p[1];
        if (t < m->from - MEETING_PAST_M || t > m->to + MEETING_PAST_M || fabs(off) < ON_CREASE_M) continue;
        on[s->top_roof[k] == m->roof[1]][off > 0.0]++;
    }
    const int side = on[0][1] > on[0][0];
    for (int r = 0; r < 2; r++) {
        const int own = on[r][r ? !side : side], astray = on[r][r ? side : !side];
        if (own < MEETING_POINTS || astray > ASTRAY_POINTS * own) return -1;
    }
    return side;
}

// Find the lines where two roof planes meet and the laser points of each roof
// keep to their own side. Outlines can run past such a line where the laser saw
// little; the roof cannot, because the other one takes over there.
static int find_meetings(shape_t* s) {
    if (!s->top_roof) return 0;
    const size_t n = (size_t)s->n_roofs, bins = (size_t)s->bins[0] * (size_t)s->bins[1];
    s->meetings = (meeting_t*)safe_malloc_array(n * n / 2 + 1, sizeof(meeting_t));
    if (!s->meetings) return -1;
    for (int i = 0; i < s->n_roofs; i++)
        for (int j = i + 1; j < s->n_roofs; j++) {
            meeting_t m = {.roof = {i, j}};
            if (!find_crease(s, &s->roofs[i], &s->roofs[j], &m)) continue;
            // The line goes on for as long as one of the two roofs lies on it, unless
            // the points say that a roof has both sides further on.
            const meeting_t near = m;
            while (on_line(s, &m, m.from - 0.1)) m.from -= 0.1;
            while (on_line(s, &m, m.to + 0.1)) m.to += 0.1;
            int side = sides_apart(s, &m, bins);
            if (side < 0) { m = near; side = sides_apart(s, &m, bins); }
            if (side < 0) continue;
            if (!side) { m.a = -m.a; m.b = -m.b; m.c = -m.c; const double f = m.from; m.from = -m.to; m.to = -f; }
            s->meetings[s->n_meetings++] = m;
        }
    return 0;
}

// The roof that takes over from `roof` at a spot past the line where they meet.
static int own_side(const shape_t* s, int roof, double x, double y) {
    for (int turns = 0; turns < 3; turns++) {
        int next = roof;
        for (int k = 0; k < s->n_meetings && next == roof; k++) {
            const meeting_t* m = &s->meetings[k];
            if (m->roof[0] != roof && m->roof[1] != roof) continue;
            const double off = m->a * x + m->b * y - m->c, t = m->b * x - m->a * y;
            if (t < m->from || t > m->to) continue;
            const int here = m->roof[off < 0.0];
            if (here != roof && !past_wall(s, here, x, y)) next = here;
        }
        if (next == roof) break;
        roof = next;
    }
    return roof;
}

enum { MAX_NEAR = 64 };

// True in a gap between roof outlines where the laser saw nothing below the
// roofs: a roof with too few points there is as likely as no roof.
static bool in_unseen_gap(const shape_t* s, double x, double y) {
    if (!s->lowest) return false;
    int near[MAX_NEAR], n_near = 0;     // the roofs within reach, or all when there are many
    for (int r = 0; r < s->n_roofs && n_near <= MAX_NEAR; r++) {
        const roof_t* f = &s->roofs[r];
        if (x < f->lo[0] - UNSEEN_REACH_M || x > f->hi[0] + UNSEEN_REACH_M ||
            y < f->lo[1] - UNSEEN_REACH_M || y > f->hi[1] + UNSEEN_REACH_M) continue;
        if (n_near < MAX_NEAR) near[n_near] = r;
        n_near++;
    }
    const bool all = n_near > MAX_NEAR;
    if (all) n_near = s->n_roofs;
    int axes = 0;
    double z = INFINITY;    // the lowest of the roofs around, carried on to this point
    for (int a = 0; a < 8 && axes + 8 - a >= UNSEEN_AXES; a++) {
        const double dx = cos(a * M_PI / 8.0), dy = sin(a * M_PI / 8.0);
        double across = 0.0, low = INFINITY;
        for (int side = -1; side <= 1; side += 2) {
            int hit = NOTHING;
            double t = 0.0;
            while (hit == NOTHING && across + t < UNSEEN_REACH_M) {
                t += 0.2;
                for (int k = 0; k < n_near && hit == NOTHING; k++) {
                    const int r = all ? k : near[k];
                    if (covers(&s->roofs[r], x + side * t * dx, y + side * t * dy)) hit = r;
                }
            }
            across += t;
            if (hit == NOTHING) break;
            low = fmin(low, roof_z(&s->roofs[hit], x, y));
        }
        if (across >= UNSEEN_REACH_M) continue;
        axes++;
        z = fmin(z, low);
    }
    if (axes < UNSEEN_AXES) return false;
    const int bx = (int)((x - s->bin0[0]) / SEEN_BIN_M), by = (int)((y - s->bin0[1]) / SEEN_BIN_M);
    for (int j = by - 1; j <= by + 1; j++)
        for (int i = bx - 1; i <= bx + 1; i++)
            if (i >= 0 && j >= 0 && i < s->bins[0] && j < s->bins[1] &&
                s->lowest[(size_t)j * (size_t)s->bins[0] + (size_t)i] < z - BELOW_ROOF_M) return false;
    return true;
}

typedef struct vote { double* body; double* over; double* unseen; } vote_t;   // body has one extra slot for "nothing"

static void vote_at(const shape_t* s, double x, double y, double weight, const vote_t* v) {
    int top = NOTHING, eave = NOTHING;
    double top_z = -INFINITY, eave_z = -INFINITY;
    for (int k = 0; k < s->n_roofs; k++) {
        if (!covers(&s->roofs[k], x, y)) continue;
        const int r = own_side(s, k, x, y);
        const double z = roof_z(&s->roofs[r], x, y);
        if (past_wall(s, r, x, y)) {
            v->over[r] += weight;
            if (z > eave_z) { eave_z = z; eave = r; }
        } else if (z > top_z && z > floor_z(&s->roofs[r], x, y) + STEP_MIN_M) {
            top_z = z;
            top = r;
        }
    }
    // Under an eave the LiDAR sees nothing: a lower roof runs on to the wall.
    // Elsewhere only narrow gaps between outlines are filled.
    if (top == NOTHING) {
        double nearest = eave == NOTHING ? GAP_M : EAVE_MAX_M;
        for (int r = 0; r < s->n_roofs; r++) {
            const roof_t* f = &s->roofs[r];
            if (x < f->lo[0] - nearest || x > f->hi[0] + nearest || y < f->lo[1] - nearest || y > f->hi[1] + nearest)
                continue;
            if (r == eave || (eave != NOTHING && roof_z(f, x, y) > eave_z - STEP_MIN_M)) continue;
            if (roof_z(f, x, y) <= floor_z(f, x, y) + STEP_MIN_M) continue;
            const double gap = gap_to(s, r, x, y, eave != NOTHING);
            if (gap < nearest) { nearest = gap; top = r; }
        }
    }
    if (top == NOTHING && eave == NOTHING && in_unseen_gap(s, x, y)) {
        *v->unseen += weight;
        weight *= UNSEEN_WEIGHT;
    }
    // The laser knows better than the outlines which roof is here. Points of an
    // eave that lie outside its outline say nothing about what is under them.
    const int seen = roof_seen(s, x, y);
    if (seen != NOTHING && !past_wall(s, seen, x, y) &&
        (top != NOTHING || covers(&s->roofs[seen], x, y) || !outside_wall(s, seen, x, y))) top = seen;
    v->body[top == NOTHING ? s->n_roofs : top] += weight;
}

enum { PART_CELLS = 64 };

// Votes and label of the cells of one part. Cells do not depend on each other.
static void label_part(void* arg, size_t part) {
    shape_t* s = (shape_t*)arg;
    const int nr = s->n_roofs, from = (int)part * PART_CELLS, end = from + PART_CELLS;
    const double *X = s->cells.x, *Y = s->cells.y;
    for (int ci = from; ci < end && ci < s->cells.n_cells; ci++) {
        const v7_pc_cell_t* c = &s->cells.cells[ci];
        const vote_t vote = {s->body + (size_t)ci * ((size_t)nr + 1), s->eave + (size_t)ci * (size_t)nr, &s->unseen[ci]};
        // Fan of triangles, each split into m² equal ones with a sample in the middle.
        for (int k = 1; k + 1 < c->n; k++) {
            const int a = c->v[0], b = c->v[k], d = c->v[k + 1];
            const double ux = X[b] - X[a], uy = Y[b] - Y[a], wx = X[d] - X[a], wy = Y[d] - Y[a];
            const double area = 0.5 * (ux * wy - wx * uy);
            int m = (int)ceil(sqrt(area / 0.05));
            m = m < 2 ? 2 : m > 12 ? 12 : m;
            for (int i = 0; i < m; i++)
                for (int j = 0; j < 2 * (m - i) - 1; j++) {
                    const double t = j % 2 ? 2.0 / 3.0 : 1.0 / 3.0;
                    const double p = (i + t) / m, q = (j / 2 + t) / m;
                    vote_at(s, X[a] + p * ux + q * wx, Y[a] + p * uy + q * wy, area / (m * m), &vote);
                }
        }
        int best = nr;
        for (int r = 0; r < nr; r++)
            if (vote.body[r] > vote.body[best]) best = r;
        s->label[ci] = best == nr ? NOTHING : best;
    }
}

static int label_cells(shape_t* s, thread_pool_t* pool) {
    const size_t nr = (size_t)s->n_roofs, n = (size_t)s->cells.n_cells;
    s->label = (int*)safe_malloc_array(n, sizeof(int));
    s->over = (uint8_t*)safe_calloc_array(n * nr + 1, 1);
    s->body = (double*)safe_calloc_array(n * (nr + 1), sizeof(double));
    s->eave = (double*)safe_calloc_array(n * nr + 1, sizeof(double));
    s->unseen = (double*)safe_calloc_array(n, sizeof(double));
    if (!s->label || !s->over || !s->body || !s->eave || !s->unseen) return -1;
    pool_parallel_for(pool, (n + PART_CELLS - 1) / PART_CELLS, label_part, s);
    return 0;
}

// How far the top of a cell labelled a would be above that of one labelled b.
static double rise(const shape_t* s, int a, int b, int v) {
    const double x = s->cells.x[v], y = s->cells.y[v];
    if (a == b) return 0.0;
    const double za = a == NOTHING ? floor_z(&s->roofs[b], x, y) : roof_z(&s->roofs[a], x, y);
    return za - (b == NOTHING ? floor_z(&s->roofs[a], x, y) : roof_z(&s->roofs[b], x, y));
}

// Least height of `label` above `other` over a cell.
static double clearance(const shape_t* s, const v7_pc_cell_t* c, int label, int other) {
    double least = INFINITY;
    for (int k = 0; k < c->n; k++) least = fmin(least, rise(s, label, other, c->v[k]));
    return least;
}

// An overhang is kept where it is clear above the closed shape, and does not
// cut through the overhang of another roof with more votes.
static void mark_overhangs(shape_t* s) {
    const int nr = s->n_roofs;
    for (int i = 0; i < s->cells.n_cells; i++) {
        const v7_pc_cell_t* c = &s->cells.cells[i];
        const double* votes = s->eave + (size_t)i * (size_t)nr;
        uint8_t* over = s->over + (size_t)i * (size_t)nr;
        const double most = 0.5 * v7_pc_cell_area(&s->cells, i);
        for (int r = 0; r < nr; r++)
            over[r] = r != s->label[i] && votes[r] > most && clearance(s, c, r, s->label[i]) > -SAME_HEIGHT_M;
        for (int r = 0; r < nr; r++)
            for (int q = 0; q < nr && over[r]; q++)
                if (q != r && over[q] && (votes[q] > votes[r] || (votes[q] >= votes[r] && q < r)) &&
                    clearance(s, c, r, q) < -SAME_HEIGHT_M && clearance(s, c, q, r) < -SAME_HEIGHT_M) over[r] = 0;
    }
}

static double edge_len(const shape_t* s, const v7_pc_edge_t* e) {
    return hypot(s->cells.x[e->v1] - s->cells.x[e->v0], s->cells.y[e->v1] - s->cells.y[e->v0]);
}

// Cost of the wall that an edge needs between two labels.
static double wall_cost(const shape_t* s, const v7_pc_edge_t* e, int a, int b) {
    if (a == b) return 0.0;
    return WALL_COST * edge_len(s, e) * 0.5 * (fabs(rise(s, a, b, e->v0)) + fabs(rise(s, a, b, e->v1)));
}

// Cost in m² of giving a cell this label: the area where the laser saw
// something else, plus a share of the walls it needs towards its neighbours.
static double label_cost(const shape_t* s, const v7_pc_edge_t* edges, const int* mine, int n_mine, int cell, int label) {
    const int nr = s->n_roofs;
    const v7_pc_cell_t* c = &s->cells.cells[cell];
    const double* votes = s->body + (size_t)cell * ((size_t)nr + 1);
    double cost = 0.0;
    for (int r = 0; r <= nr; r++) {
        const int seen = r == nr ? NOTHING : r;
        if (votes[r] <= 0.0 || seen == label) continue;
        double off = 1.0;    // how wrong: fully from CLEAR_M height difference on
        if (seen != NOTHING && label != NOTHING) {
            off = 0.0;
            for (int k = 0; k < c->n; k++) off += fabs(rise(s, seen, label, c->v[k])) / c->n;
            off = fmin(1.0, off / CLEAR_M);
        }
        cost += votes[r] * off;
    }
    for (int k = 0; k < n_mine; k++) {
        const v7_pc_edge_t* e = &edges[mine[k]];
        const int next = e->left == cell ? e->right : e->left;
        cost += wall_cost(s, e, next < 0 ? NOTHING : s->label[next], label);
    }
    return cost;
}

// Edges of every cell: list[first[i]..first[i+1]). The caller frees both.
static int edges_by_cell(const shape_t* s, const v7_pc_edge_t* edges, int n_edges, int** first_out, int** list_out) {
    const int n = s->cells.n_cells;
    int* first = *first_out = (int*)safe_calloc_array((size_t)n + 2, sizeof(int));
    int* list = *list_out = (int*)safe_malloc_array(2 * (size_t)n_edges + 1, sizeof(int));
    if (!first || !list) return -1;
    for (int k = 0; k < n_edges; k++) {
        if (edges[k].left >= 0) first[edges[k].left + 2]++;
        if (edges[k].right >= 0) first[edges[k].right + 2]++;
    }
    for (int i = 2; i <= n + 1; i++) first[i] += first[i - 1];
    for (int k = 0; k < n_edges; k++) {
        if (edges[k].left >= 0) list[first[edges[k].left + 1]++] = k;
        if (edges[k].right >= 0) list[first[edges[k].right + 1]++] = k;
    }
    return 0;
}

// Relabel cells one by one while that makes the shape simpler at little cost.
static int smooth_labels(shape_t* s, const v7_pc_edge_t* edges, int n_edges) {
    const int n = s->cells.n_cells;
    int rc = -1;
    int *first = NULL, *list = NULL;
    if (edges_by_cell(s, edges, n_edges, &first, &list) != 0) goto done;
    for (int pass = 0, moved = 1; moved && pass < 20; pass++) {
        moved = 0;
        for (int i = 0; i < n; i++) {
            const int* mine = list + first[i];
            const int n_mine = first[i + 1] - first[i];
            int best = s->label[i];
            double cost = label_cost(s, edges, mine, n_mine, i, best) - 1e-6;
            for (int k = 0; k < n_mine; k++) {
                const v7_pc_edge_t* e = &edges[mine[k]];
                const int next = e->left == i ? e->right : e->left;
                const int l = next < 0 ? NOTHING : s->label[next];
                if (l == best || l == s->label[i]) continue;
                const double c = label_cost(s, edges, mine, n_mine, i, l);
                if (c < cost) { cost = c; best = l; }
            }
            if (best != s->label[i]) { s->label[i] = best; moved++; }
        }
    }
    rc = 0;
done:
    free(first);
    free(list);
    return rc;
}

// Votes and walls of the cells in `group` (`in` marks them), as they are labelled now.
static double group_cost(const shape_t* s, const v7_pc_edge_t* edges, const int* first, const int* list,
                         const int* group, int n_group, const bool* in) {
    double cost = 0.0;
    for (int g = 0; g < n_group; g++) {
        const int i = group[g];
        cost += label_cost(s, edges, NULL, 0, i, s->label[i]);
        for (int k = first[i]; k < first[i + 1]; k++) {
            const v7_pc_edge_t* e = &edges[list[k]];
            const int next = e->left == i ? e->right : e->left;
            const double wall = wall_cost(s, e, s->label[i], next < 0 ? NOTHING : s->label[next]);
            cost += next >= 0 && in[next] ? 0.5 * wall : wall;   // inner edges come up twice
        }
    }
    return cost;
}

// Carry the roofs around on into the gaps where the laser saw nothing, when
// that saves more wall than it costs. A gap is filled as a whole: its cells one
// by one would each need new walls.
static int fill_unseen(shape_t* s, const v7_pc_edge_t* edges, int n_edges) {
    const int n = s->cells.n_cells, nr = s->n_roofs;
    if (!s->lowest) return 0;
    int rc = -1;
    int *first = NULL, *list = NULL;
    bool* in = (bool*)safe_calloc_array((size_t)n, sizeof(bool));
    bool* done_cell = (bool*)safe_calloc_array((size_t)n, sizeof(bool));
    bool* near = (bool*)safe_malloc_array((size_t)nr, sizeof(bool));
    int* group = (int*)safe_malloc_array((size_t)n, sizeof(int));
    int* best = (int*)safe_malloc_array((size_t)n, sizeof(int));
    if (!in || !done_cell || !near || !group || !best) goto done;
    if (edges_by_cell(s, edges, n_edges, &first, &list) != 0) goto done;
    for (int i0 = 0; i0 < n; i0++) {
#define IS_GAP(i) (s->label[i] == NOTHING && !done_cell[i] && s->unseen[i] > 0.5 * v7_pc_cell_area(&s->cells, i))
        if (!IS_GAP(i0)) continue;
        int n_group = 0;
        memset(near, 0, (size_t)nr * sizeof(bool));
        group[n_group++] = i0;
        in[i0] = done_cell[i0] = true;
        for (int g = 0; g < n_group; g++)
            for (int k = first[group[g]]; k < first[group[g] + 1]; k++) {
                const v7_pc_edge_t* e = &edges[list[k]];
                const int next = e->left == group[g] ? e->right : e->left;
                if (next < 0) continue;
                if (s->label[next] != NOTHING) near[s->label[next]] = true;
                else if (IS_GAP(next)) { group[n_group++] = next; in[next] = done_cell[next] = true; }
            }
#undef IS_GAP
        double least = group_cost(s, edges, first, list, group, n_group, in) - 1e-6;
        for (int g = 0; g < n_group; g++) best[g] = NOTHING;
        for (int start = 0; start < nr; start++) {
            if (!near[start]) continue;
            for (int g = 0; g < n_group; g++) s->label[group[g]] = start;
            for (int pass = 0, moved = 1; moved && pass < 20; pass++) {
                moved = 0;
                for (int g = 0; g < n_group; g++) {
                    const int i = group[g], *mine = list + first[i], n_mine = first[i + 1] - first[i];
                    int take = NOTHING;
                    double cost = label_cost(s, edges, mine, n_mine, i, NOTHING);
                    for (int l = 0; l < nr; l++) {
                        if (!near[l] || clearance(s, &s->cells.cells[i], l, NOTHING) < STEP_MIN_M) continue;
                        const double c = label_cost(s, edges, mine, n_mine, i, l);
                        if (c < cost - 1e-6) { cost = c; take = l; }
                    }
                    if (take != s->label[i]) { s->label[i] = take; moved++; }
                }
            }
            const double cost = group_cost(s, edges, first, list, group, n_group, in);
            if (cost >= least) continue;
            least = cost;
            for (int g = 0; g < n_group; g++) best[g] = s->label[group[g]];
        }
        for (int g = 0; g < n_group; g++) { s->label[group[g]] = best[g]; in[group[g]] = false; }
    }
    rc = 0;
done:
    free(in); free(done_cell); free(near); free(group); free(best); free(first); free(list);
    return rc;
}

// ── Clean-up of the cells ─────────────────────────────────────────

static int cmp_index(const void* pa, const void* pb) {
    const int a = *(const int*)pa, b = *(const int*)pb;
    return (a > b) - (a < b);
}

// Give every group of cells picked by `area` and `label` rules to the
// neighbour it shares the longest border with. Groups are connected cells
// with the same label (mode 0: single cells that are slivers; 1: small roof
// pieces; 2: small shapes and small empty spots, whatever the roof).
static int merge_small(shape_t* s, const v7_pc_edge_t* edges, int n_edges, int mode) {
    const int n = s->cells.n_cells, nr = s->n_roofs;
    int rc = -1;
    int* parent = (int*)safe_malloc_array((size_t)n, sizeof(int));
    double* area = (double*)safe_calloc_array((size_t)n, sizeof(double));
    double* rim = (double*)safe_calloc_array((size_t)n, sizeof(double));
    bool* border = (bool*)safe_calloc_array((size_t)n, sizeof(bool));    // touches the plan border
    double* shared = (double*)safe_malloc_array((size_t)nr + 1, sizeof(double));
    int* cell_of = (int*)safe_malloc_array((size_t)n, sizeof(int));      // per group: its first cell,
    int* next_of = (int*)safe_malloc_array((size_t)n, sizeof(int));      // and per cell the next one
    int* around = (int*)safe_malloc_array(2 * (size_t)n_edges + 1, sizeof(int));
    int *first = NULL, *list = NULL;
    if (!parent || !area || !rim || !border || !shared || !cell_of || !next_of || !around) goto done;
    if (edges_by_cell(s, edges, n_edges, &first, &list) != 0) goto done;
    for (int i = 0; i < n; i++) parent[i] = i;
    for (int k = 0; k < n_edges && mode; k++) {
        const v7_pc_edge_t* e = &edges[k];
        if (e->left < 0 || e->right < 0) continue;
        const int a = s->label[e->left], b = s->label[e->right];
        if (a == b || (mode == 2 && a != NOTHING && b != NOTHING))
            parent[find_root(parent, e->left)] = find_root(parent, e->right);
    }
    for (int i = 0; i < n; i++) area[find_root(parent, i)] += v7_pc_cell_area(&s->cells, i);
    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        const int a = e->left < 0 ? -1 : find_root(parent, e->left), b = e->right < 0 ? -1 : find_root(parent, e->right);
        if (a < 0) border[b] = true;
        if (b < 0) border[a] = true;
        if (a >= 0 && a != b) rim[a] += edge_len(s, e);
        if (b >= 0 && a != b) rim[b] += edge_len(s, e);
    }
    for (int i = 0; i < n; i++) cell_of[i] = -1;
    for (int i = n - 1; i >= 0; i--) {
        const int g = find_root(parent, i);
        next_of[i] = cell_of[g];
        cell_of[g] = i;
    }
    for (int g = 0; g < n; g++) {
        if (parent[g] != g || border[g]) continue;
        const int label = s->label[g];
        const bool small = mode == 0 ? area[g] < SLIVER_M2 || 2.0 * area[g] < SLIVER_WIDTH_M * rim[g]
                         : mode == 1 ? label != NOTHING && area[g] < SPECK_ROOF_M2
                                     : area[g] < (label == NOTHING ? SPECK_HOLE_M2 : SPECK_SHAPE_M2);
        if (!small) continue;
        int take = NOTHING;
        double longest = 0.0;
        if (!(mode == 2 && label != NOTHING)) {   // a tiny building just disappears
            memset(shared, 0, ((size_t)nr + 1) * sizeof(double));
            int n_around = 0;
            for (int i = cell_of[g]; i >= 0; i = next_of[i])
                for (int k = first[i]; k < first[i + 1]; k++) {
                    const v7_pc_edge_t* e = &edges[list[k]];
                    const int other = e->left == i ? e->right : e->left;
                    if (other >= 0 && find_root(parent, other) != g) around[n_around++] = list[k];
                }
            // In the order of the edges, which settles ties and the rounding of the sums.
            qsort(around, (size_t)n_around, sizeof(int), cmp_index);
            for (int k = 0; k < n_around; k++) {
                const v7_pc_edge_t* e = &edges[around[k]];
                const int other = find_root(parent, e->left) == g ? e->right : e->left;
                const int l = s->label[other];
                double* w = &shared[l == NOTHING ? nr : l];
                *w += edge_len(s, e);
                if (*w > longest) { longest = *w; take = l; }
            }
        }
        for (int i = cell_of[g]; i >= 0; i = next_of[i]) {
            s->label[i] = take;
            // Filled holes were not seen, so any neighbour may continue into them.
            if (mode == 2) memset(s->body + (size_t)i * ((size_t)nr + 1), 0, ((size_t)nr + 1) * sizeof(double));
        }
    }
    rc = 0;
done:
    free(parent); free(area); free(rim); free(border); free(shared);
    free(cell_of); free(next_of); free(around); free(first); free(list);
    return rc;
}

// Tall walls can cost more than the roof on them is worth, and the clean-up then
// gives the roof away. Where a large connected piece of a roof changed hands,
// it gets back the labels it had in `before`.
static int restore_lost(shape_t* s, const v7_pc_edge_t* edges, int n_edges, const int* before) {
    const int n = s->cells.n_cells;
    int* parent = (int*)safe_malloc_array((size_t)n, sizeof(int));
    double* area = (double*)safe_calloc_array((size_t)n, sizeof(double));
    const int rc = parent && area ? 0 : -1;
#define LOST(i) (before[i] != NOTHING && s->label[i] != before[i])
    for (int i = 0; i < n && rc == 0; i++) parent[i] = i;
    for (int k = 0; k < n_edges && rc == 0; k++) {
        const int a = edges[k].left, b = edges[k].right;
        if (a >= 0 && b >= 0 && before[a] == before[b] && LOST(a) && LOST(b)) parent[find_root(parent, a)] = find_root(parent, b);
    }
    for (int i = 0; i < n && rc == 0; i++)
        if (LOST(i)) area[find_root(parent, i)] += v7_pc_cell_area(&s->cells, i);
    for (int i = 0; i < n && rc == 0; i++)
        if (LOST(i) && area[find_root(parent, i)] >= LOST_MIN_M2) s->label[i] = before[i];
#undef LOST
    free(parent); free(area);
    return rc;
}

// ── Straight outlines ─────────────────────────────────────────────

typedef struct box { float at[4]; } box_t;   // lowest x, y, highest x, y

// From a cell over one of its edges: the cell there or -1, the line under the
// edge, and 2 * edge, plus 1 for the cell on its right.
typedef struct way { int cell, line, side; } way_t;

typedef struct plot { box_t around; double area; } plot_t;

// The state of a cell, as state_of() gives it, and the last group it was in.
typedef struct mark { int state, group; } mark_t;

// The cells with their edges looked up by cell and by vertex, and the line
// under each edge.
typedef struct mesh {
    const v7_pc_edge_t* edges;
    int  n_edges;
    int *first, *list;      // edges of cell i: list[first[i]..first[i+1])
    way_t *way;             // the same, as ways out of the cell
    plot_t *plot;           // of cell i
    int *at_first, *at;     // edges of vertex v
    int *line;
    bool *astray;           // no edge of an input outline and no wall runs here
    size_t n_tests;         // tests in one pass of straighten(): two for each two edges at a vertex
    box_t *wedge;           // per test: around the cells it looks at where nothing differs
    box_t *wedges;          // per vertex: around those of its tests
} mesh_t;

// A move under test: give the cells of `group` another label, or, for an
// overhang, add them to roof `over` or take them away from it.
typedef struct move {
    int   over;             // NOTHING when labels are moved
    mark_t *marks;          // of every cell
    int  *group, n;
    int   stamp;            // of this group
    int  *verts, n_verts;   // vertices of the group
    int  *vert_in;
    int  *roof_of;          // per cell: connected roof it was in at first, as its first cell
    double *lose, *gain;    // per such roof: area it can still give away, and take
    uint8_t *hangs;         // per cell, for an overhang: 1 when it can hang there, 2 when not, 0 not known yet
    bool  worn;             // the roof of the first cell has less left to lose than the group, which has
                            // cells of other roofs too: the answer can differ from another cell
    box_t box;              // around the cells that collect() looked at last
} move_t;

static int line_under(const shape_t* s, int v0, int v1);

static void mesh_free(mesh_t* m) {
    free(m->first); free(m->list); free(m->at_first); free(m->at); free(m->line); free(m->astray);
    free(m->wedge); free(m->wedges); free(m->way); free(m->plot);
}

// True when the cell edge e, of length `long_e`, follows the segment of length `len`.
static bool follows(const shape_t* s, const v7_pc_edge_t* e, double long_e, double x0, double y0, double x1, double y1, double len) {
    const double ex = s->cells.x[e->v1] - s->cells.x[e->v0], ey = s->cells.y[e->v1] - s->cells.y[e->v0];
    const double dx = x1 - x0, dy = y1 - y0;
    if (len < MIN_EDGE_M || fabs(ex * dy - ey * dx) > 0.17 * len * long_e) return false;
    const double mx = 0.5 * (s->cells.x[e->v0] + s->cells.x[e->v1]) - x0, my = 0.5 * (s->cells.y[e->v0] + s->cells.y[e->v1]) - y0;
    const double t = (mx * dx + my * dy) / len;
    return fabs(mx * dy - my * dx) < ASTRAY_M * len && t > -ASTRAY_PAST_M && t < len + ASTRAY_PAST_M;
}

// The edges of the input outlines, then the walls. NULL when out of memory.
static segment_t* input_edges(const shape_t* s, int* n_out) {
    size_t most = (size_t)s->n_walls + 1;
    for (int r = 0; r < s->n_roofs; r++) most += (size_t)s->roofs[r].n;
    segment_t* g = (segment_t*)safe_malloc_array(most, sizeof(*g));
    int n = 0;
    for (int r = 0; r < s->n_roofs && g; r++) {
        const roof_t* f = &s->roofs[r];
        for (int i = 0; i < f->n; i++) {
            const int j = (i + 1) % f->n;
            g[n++] = (segment_t){f->u[i], f->v[i], f->u[j], f->v[j], 0.0};
        }
    }
    for (int i = 0; i < s->n_walls && g; i++) {
        const wall_t* w = &s->walls[i];
        g[n++] = (segment_t){w->ax, w->ay, w->ax + w->len * w->tx, w->ay + w->len * w->ty, 0.0};
    }
    for (int i = 0; i < n; i++) g[i].len = hypot(g[i].x1 - g[i].x0, g[i].y1 - g[i].y0);
    *n_out = n;
    return g;
}

static bool is_astray(const shape_t* s, const segment_t* g, int n, const v7_pc_edge_t* e) {
    const double len = hypot(s->cells.x[e->v1] - s->cells.x[e->v0], s->cells.y[e->v1] - s->cells.y[e->v0]);
    for (int i = 0; i < n; i++)
        if (follows(s, e, len, g[i].x0, g[i].y0, g[i].x1, g[i].y1, g[i].len)) return false;
    return true;
}

static const box_t NO_BOX = {{INFINITY, INFINITY, -INFINITY, -INFINITY}};

// Rounded outwards by a millimetre: a float is that good up to 8 km from the origin.
static box_t box_of(const shape_t* s, int cell) {
    const v7_pc_cell_t* c = &s->cells.cells[cell];
    box_t b = NO_BOX;
    for (int q = 0; q < c->n; q++) {
        const double x = s->cells.x[c->v[q]], y = s->cells.y[c->v[q]];
        b.at[0] = fminf(b.at[0], (float)(x - 1e-3));
        b.at[1] = fminf(b.at[1], (float)(y - 1e-3));
        b.at[2] = fmaxf(b.at[2], (float)(x + 1e-3));
        b.at[3] = fmaxf(b.at[3], (float)(y + 1e-3));
    }
    return b;
}

static void box_add(box_t* b, const box_t* a) {
    for (int k = 0; k < 2; k++) b->at[k] = a->at[k] < b->at[k] ? a->at[k] : b->at[k];
    for (int k = 2; k < 4; k++) b->at[k] = a->at[k] > b->at[k] ? a->at[k] : b->at[k];
}

static int mesh_init(const shape_t* s, const v7_pc_edge_t* edges, int n_edges, mesh_t* m) {
    const int nv = s->cells.n_verts;
    *m = (mesh_t){.edges = edges, .n_edges = n_edges};
    if (edges_by_cell(s, edges, n_edges, &m->first, &m->list) != 0) return -1;
    m->at_first = (int*)safe_calloc_array((size_t)nv + 2, sizeof(int));
    m->at = (int*)safe_malloc_array(2 * (size_t)n_edges + 1, sizeof(int));
    m->line = (int*)safe_malloc_array((size_t)n_edges + 1, sizeof(int));
    m->astray = (bool*)safe_malloc_array((size_t)n_edges + 1, sizeof(bool));
    m->way = (way_t*)safe_malloc_array(2 * (size_t)n_edges + 1, sizeof(way_t));
    m->plot = (plot_t*)safe_malloc_array((size_t)s->cells.n_cells + 1, sizeof(plot_t));
    if (!m->at_first || !m->at || !m->line || !m->astray || !m->way || !m->plot) return -1;
    for (int i = 0; i < s->cells.n_cells; i++) m->plot[i] = (plot_t){box_of(s, i), v7_pc_cell_area(&s->cells, i)};
    int n_input = 0;
    segment_t* input = input_edges(s, &n_input);
    if (!input) return -1;
    for (int k = 0; k < n_edges; k++) {
        m->line[k] = line_under(s, edges[k].v0, edges[k].v1);
        m->astray[k] = is_astray(s, input, n_input, &edges[k]);
        m->at_first[edges[k].v0 + 2]++;
        m->at_first[edges[k].v1 + 2]++;
    }
    free(input);
    for (int v = 2; v <= nv + 1; v++) m->at_first[v] += m->at_first[v - 1];
    for (int k = 0; k < n_edges; k++) {
        m->at[m->at_first[edges[k].v0 + 1]++] = k;
        m->at[m->at_first[edges[k].v1 + 1]++] = k;
    }
    for (int v = 0; v < nv; v++) {
        const size_t d = (size_t)(m->at_first[v + 1] - m->at_first[v]);
        m->n_tests += d * (d + 1);
    }
    for (int i = 0; i < s->cells.n_cells; i++)
        for (int k = m->first[i]; k < m->first[i + 1]; k++) {
            const v7_pc_edge_t* e = &edges[m->list[k]];
            const int side = e->left != i;
            m->way[k] = (way_t){side ? e->left : e->right, m->line[m->list[k]], 2 * m->list[k] + side};
        }
    return 0;
}

// What a cell counts as in a move: its label, or whether roof `over` hangs over
// it (0 no, 1 yes, 2 the roof itself is there). ANYTHING: all cells count the same.
#define ANYTHING (-2)
static int state_of(const shape_t* s, int over, int cell) {
    if (over == ANYTHING) return 0;
    if (over == NOTHING) return cell < 0 ? NOTHING : s->label[cell];
    if (cell < 0) return 0;
    return s->label[cell] == over ? 2 : s->over[(size_t)cell * (size_t)s->n_roofs + (size_t)over];
}

// Corners that the outline of one roof has at a vertex. With `over`, the
// outline goes around the overhang of the roof too.
static int corners_of(const shape_t* s, const mesh_t* m, int over, int v, int roof) {
    int n = 0, lines[2] = {-1, -1};
    for (int k = m->at_first[v]; k < m->at_first[v + 1]; k++) {
        const v7_pc_edge_t* e = &m->edges[m->at[k]];
        const int a = state_of(s, over, e->left), b = state_of(s, over, e->right);
        const bool in_a = over == NOTHING ? a == roof : a > 0, in_b = over == NOTHING ? b == roof : b > 0;
        if (in_a == in_b) continue;
        if (n < 2) lines[n] = m->line[m->at[k]];
        n++;
    }
    return n == 2 && lines[0] == lines[1] && lines[0] >= 0 ? 0 : n / 2;
}

static double corner_cost(const shape_t* s, const mesh_t* m, int over, int v) {
    if (over != NOTHING) return CORNER_COST * corners_of(s, m, over, v, over);
    double cost = 0.0;
    for (int k = m->at_first[v]; k < m->at_first[v + 1]; k++) {
        const v7_pc_edge_t* e = &m->edges[m->at[k]];
        for (int side = 0; side < 2; side++) {
            const int l = state_of(s, over, side ? e->right : e->left);
            bool seen = l == NOTHING;
            for (int q = m->at_first[v]; q <= k && !seen; q++) {
                const v7_pc_edge_t* f = &m->edges[m->at[q]];
                seen = (q < k || side) && state_of(s, over, f->left) == l;
                if (q < k) seen |= state_of(s, over, f->right) == l;
            }
            if (!seen) cost += CORNER_COST * corners_of(s, m, over, v, l);
        }
    }
    return cost;
}

static double move_cost(const shape_t* s, const mesh_t* m, const move_t* g) {
    double cost = 0.0;
    for (int k = 0; k < g->n_verts; k++) cost += corner_cost(s, m, g->over, g->verts[k]);
    for (int k = 0; k < g->n; k++) {
        const int i = g->group[k];
        if (g->over != NOTHING) {
            const double seen = s->eave[(size_t)i * (size_t)s->n_roofs + (size_t)g->over];
            cost += state_of(s, g->over, i) ? m->plot[i].area - seen : seen;
            continue;
        }
        cost += label_cost(s, m->edges, NULL, 0, i, s->label[i]);
        for (int q = m->first[i]; q < m->first[i + 1]; q++) {
            const v7_pc_edge_t* e = &m->edges[m->list[q]];
            const int next = e->left == i ? e->right : e->left;
            const int beside = next < 0 ? NOTHING : s->label[next];
            double wall = wall_cost(s, e, s->label[i], beside);
            // Where two roofs meet at one height, the crease needs no edge.
            if (s->label[i] != beside && m->astray[m->list[q]] &&
                fmax(fabs(rise(s, s->label[i], beside, e->v0)), fabs(rise(s, s->label[i], beside, e->v1))) > STEP_MIN_M)
                wall += ASTRAY_COST * edge_len(s, e);
            cost += next >= 0 && g->marks[next].group == g->stamp ? 0.5 * wall : wall;
        }
    }
    return cost;
}


// Whether roof r can hang over a cell: above the closed shape, and not through
// the overhang of another roof.
static bool can_hang(const shape_t* s, int cell, int r) {
    const v7_pc_cell_t* c = &s->cells.cells[cell];
    if (clearance(s, c, r, s->label[cell]) < -1e-3) return false;
    for (int q = 0; q < s->n_roofs; q++)
        if (q != r && s->over[(size_t)cell * (size_t)s->n_roofs + (size_t)q] &&
            clearance(s, c, r, q) < -SAME_HEIGHT_M && clearance(s, c, q, r) < -SAME_HEIGHT_M) return false;
    return true;
}

// The same for the roof whose overhang is moved, looked up only once per cell.
static bool may_hang(const shape_t* s, const move_t* g, int cell) {
    if (!g->hangs[cell]) g->hangs[cell] = can_hang(s, cell, g->over) ? 1 : 2;
    return g->hangs[cell] == 1;
}

// Where a test was done before: the test, and when.
typedef struct done { size_t test; int64_t when; } done_t;

// Collect the cells around `start` that are in the same state, without crossing
// the lines l0 and l1. False when that is a large piece or touches the border,
// and as soon as it is clear that it cannot move.
// With one line only, the answer is the same from every edge where that line
// stops the search: those get `mark` in `sides`.
static bool collect(const shape_t* s, const mesh_t* m, move_t* g, int start, int l0, int l1, done_t mark, done_t* sides) {
    mark_t* marks = g->marks;
    const int same = marks[start].state, stamp = ++g->stamp;
    const bool joins = g->over >= 0 && !same, leaves = g->over == NOTHING && same != NOTHING;
    const double most = leaves ? fmin(JOG_MAX_M2, g->lose[g->roof_of[start]]) : JOG_MAX_M2;
    double area = m->plot[start].area;
    g->worn = false;
    g->n = g->n_verts = 0;
    g->group[g->n++] = start;
    marks[start].group = stamp;
    g->box = m->plot[start].around;
    if (area > most || (joins && !may_hang(s, g, start))) return false;
    bool mixed = false;
    for (int k = 0; k < g->n; k++)
        for (int q = m->first[g->group[k]]; q < m->first[g->group[k] + 1]; q++) {
            const way_t w = m->way[q];
            if (w.cell < 0) return false;
            if (w.line >= 0 && (w.line == l0 || w.line == l1)) {
                if (l0 == l1) sides[w.side] = mark;
                continue;
            }
            if (marks[w.cell].group == stamp || marks[w.cell].state != same) continue;
            marks[w.cell].group = stamp;
            g->group[g->n++] = w.cell;
            box_add(&g->box, &m->plot[w.cell].around);
            area += m->plot[w.cell].area;
            mixed = mixed || (leaves && g->roof_of[w.cell] != g->roof_of[start]);
            if (area > most) { g->worn = mixed && area <= JOG_MAX_M2; return false; }
            if (joins && !may_hang(s, g, w.cell)) return false;
        }
    for (int k = 0; k < g->n; k++) {
        const v7_pc_cell_t* c = &s->cells.cells[g->group[k]];
        for (int q = 0; q < c->n; q++) {
            if (g->vert_in[c->v[q]] == stamp) continue;
            g->vert_in[c->v[q]] = stamp;
            g->verts[g->n_verts++] = c->v[q];
        }
    }
    return true;
}

static void set_state(shape_t* s, const move_t* g, int state) {
    for (int k = 0; k < g->n; k++) {
        g->marks[g->group[k]].state = state;
        if (g->over == NOTHING) s->label[g->group[k]] = state;
        else s->over[(size_t)g->group[k] * (size_t)s->n_roofs + (size_t)g->over] = (uint8_t)state;
    }
}

// Move the group to the state that costs least. True when it moved.
static bool try_move(shape_t* s, const mesh_t* m, move_t* g) {
    const int was = state_of(s, g->over, g->group[0]);
    int best = was, tried[8], n_tried = 0;
    double least = move_cost(s, m, g) - 1e-6;
    if (g->over != NOTHING) {
        set_state(s, g, !was);
        if (move_cost(s, m, g) < least) return true;
        set_state(s, g, was);
        return false;
    }
    // A small roof has many corners for its size: it must not wear away (see collect()) or swell.
    double area = 0.0;
    for (int k = 0; k < g->n; k++) area += m->plot[g->group[k]].area;
    int to = 0;
    for (int k = 0; k < g->n; k++)
        for (int q = m->first[g->group[k]]; q < m->first[g->group[k] + 1]; q++) {
            const v7_pc_edge_t* e = &m->edges[m->list[q]];
            const int next = e->left == g->group[k] ? e->right : e->left;
            const int l = g->marks[next].group == g->stamp ? was : s->label[next];
            bool known = l == was || n_tried == 8;
            for (int t = 0; t < n_tried && !known; t++) known = tried[t] == l;
            if (known) continue;
            if (l != NOTHING && g->gain[g->roof_of[next]] < area) continue;
            tried[n_tried++] = l;
            set_state(s, g, l);
            const double cost = move_cost(s, m, g);
            if (cost < least) { least = cost; best = l; to = g->roof_of[next]; }
            set_state(s, g, was);
        }
    set_state(s, g, best);
    if (best != was && was != NOTHING) g->lose[g->roof_of[g->group[0]]] -= area;
    if (best != was && best != NOTHING) {
        g->gain[to] -= area;
        for (int k = 0; k < g->n; k++) g->roof_of[g->group[k]] = to;
    }
    return best != was;
}

// When something last changed, per square of the plan. A test of straighten()
// depends on the cells collect() went through and on those that touch them, so
// it gives what it gave before while nothing has changed in the box around them.
typedef struct news {
    int64_t* at;            // per square, or never
    int64_t  last;          // of all squares
    box_t    all;           // around everything that ever changed
    double   lo[2], size;
    int      n[2];
} news_t;

#define NEWS_NEVER   INT64_MIN
#define NEWS_SQUARE  0.5        // m

static bool news_init(const shape_t* s, news_t* w) {
    double hi[2] = {-INFINITY, -INFINITY};
    w->lo[0] = w->lo[1] = INFINITY;
    for (int v = 0; v < s->cells.n_verts; v++) {
        w->lo[0] = fmin(w->lo[0], s->cells.x[v]);
        w->lo[1] = fmin(w->lo[1], s->cells.y[v]);
        hi[0] = fmax(hi[0], s->cells.x[v]);
        hi[1] = fmax(hi[1], s->cells.y[v]);
    }
    w->size = fmax(NEWS_SQUARE, fmax(hi[0] - w->lo[0], hi[1] - w->lo[1]) / 2000.0);
    for (int k = 0; k < 2; k++) w->n[k] = (int)((hi[k] - w->lo[k]) / w->size) + 1;
    const size_t n = (size_t)w->n[0] * (size_t)w->n[1];
    w->last = NEWS_NEVER;
    w->all = NO_BOX;
    w->at = (int64_t*)safe_malloc_array(n, sizeof(int64_t));
    for (size_t i = 0; i < n && w->at; i++) w->at[i] = NEWS_NEVER;
    return w->at != NULL;
}

static int news_square(const news_t* w, int k, double at) {
    const int i = (int)((at - w->lo[k]) / w->size);
    return i < 0 ? 0 : i >= w->n[k] ? w->n[k] - 1 : i;
}

static void news_tell(news_t* w, const box_t* where, int64_t now) {
    const float* box = where->at;
    const int x1 = news_square(w, 0, box[2]), y1 = news_square(w, 1, box[3]);
    for (int y = news_square(w, 1, box[1]); y <= y1; y++)
        for (int x = news_square(w, 0, box[0]); x <= x1; x++) w->at[(size_t)y * (size_t)w->n[0] + (size_t)x] = now;
    w->last = now;
    box_add(&w->all, where);
}

static bool news_since(const news_t* w, const box_t* where, int64_t since) {
    const float *box = where->at, *all = w->all.at;
    if (w->last < since || box[0] > all[2] || box[2] < all[0] || box[1] > all[3] || box[3] < all[1]) return false;
    const int x1 = news_square(w, 0, box[2]), y1 = news_square(w, 1, box[3]);
    for (int y = news_square(w, 1, box[1]); y <= y1; y++)
        for (int x = news_square(w, 0, box[0]); x <= x1; x++)
            if (w->at[(size_t)y * (size_t)w->n[0] + (size_t)x] >= since) return true;
    return false;
}

// Tests of straighten() that go through the same cells, and so have the same
// answer. At a vertex, that is two tests from one cell with the same two lines.
typedef struct twins { struct { size_t test; int cell, lo, hi; } *seen; int n; } twins_t;

static bool find_twin(twins_t* t, size_t test, int cell, int l0, int l1, size_t* twin) {
    const int lo = l0 < l1 ? l0 : l1, hi = l0 < l1 ? l1 : l0;
    for (int i = 0; i < t->n; i++)
        if (t->seen[i].cell == cell && t->seen[i].lo == lo && t->seen[i].hi == hi) { *twin = t->seen[i].test; return true; }
    t->seen[t->n].test = test;
    t->seen[t->n].cell = cell;
    t->seen[t->n].lo = lo;
    t->seen[t->n++].hi = hi;
    return false;
}

static size_t most_tests_at_a_vertex(const shape_t* s, const mesh_t* m) {
    size_t most = 0;
    for (int v = 0; v < s->cells.n_verts; v++) {
        const size_t n = (size_t)(m->at_first[v + 1] - m->at_first[v]);
        if (n * (n + 1) > most) most = n * (n + 1);
    }
    return most;
}

// Fill m->wedge. Around a vertex far from a roof, the overhang tests of all
// roofs go through the same cells: those between two lines, whatever is there.
static int find_wedges(const shape_t* s, mesh_t* m) {
    int rc = -1;
    move_t g = {.over = ANYTHING};
    twins_t twins = {0};
    g.marks = (mark_t*)safe_calloc_array((size_t)s->cells.n_cells, sizeof(mark_t));
    g.group = (int*)safe_malloc_array((size_t)s->cells.n_cells, sizeof(int));
    g.verts = (int*)safe_malloc_array((size_t)s->cells.n_verts, sizeof(int));
    g.vert_in = (int*)safe_calloc_array((size_t)s->cells.n_verts, sizeof(int));
    done_t* sides = (done_t*)safe_calloc_array(2 * (size_t)m->n_edges + 1, sizeof(done_t));
    twins.seen = safe_malloc_array(most_tests_at_a_vertex(s, m) + 1, sizeof(*twins.seen));
    m->wedge = (box_t*)safe_malloc_array(m->n_tests + 1, sizeof(box_t));
    m->wedges = (box_t*)safe_malloc_array((size_t)s->cells.n_verts + 1, sizeof(box_t));
    if (!g.marks || !g.group || !g.verts || !g.vert_in || !sides || !twins.seen || !m->wedge || !m->wedges) goto done;
    size_t test = 0, twin;
    for (int v = 0; v < s->cells.n_verts; v++) {
        twins.n = 0;
        m->wedges[v] = NO_BOX;
        for (int k = m->at_first[v]; k < m->at_first[v + 1]; k++)
            for (int q = k; q < m->at_first[v + 1]; q++, test += 2)
                for (int side = 0; side < 2; side++) {
                    const v7_pc_edge_t* e = &m->edges[m->at[k]];
                    const int cell = side ? e->right : e->left, l0 = m->line[m->at[k]], l1 = m->line[m->at[q]];
                    const size_t at = test + (size_t)side;
                    m->wedge[at] = NO_BOX;
                    if (cell < 0 || (q > k && l0 == l1)) continue;
                    const done_t* same = &sides[2 * m->at[k] + side];
                    if (k == q && same->when) {
                        m->wedge[at] = m->wedge[same->test];
                    } else if (k != q && find_twin(&twins, at, cell, l0, l1, &twin)) {
                        m->wedge[at] = m->wedge[twin];
                    } else {
                        collect(s, m, &g, cell, l0, l1, (done_t){at, 1}, sides);
                        m->wedge[at] = g.box;
                    }
                    box_add(&m->wedges[v], &m->wedge[at]);
                }
    }
    rc = 0;
done:
    free(g.marks); free(g.group); free(g.verts); free(g.vert_in); free(sides); free(twins.seen);
    return rc;
}

// Remove the jogs of the outlines. The clean outlines of the input come apart
// in the cells: where two of them disagree, each cell goes its own way. A jog is
// a small piece of a roof, or of the space beside it, cut off by one line or by
// two that cross. It goes to the other side when the corners it saves outweigh
// what the laser saw.
static int straighten(shape_t* s, const mesh_t* m, int over) {
    int rc = -1;
    const size_t n = (size_t)s->cells.n_cells, nv = (size_t)s->cells.n_verts;
    move_t g = {.over = over};
    box_t *box = NULL;      // per test, in the order of the tests
    box_t *boxes = NULL;    // per vertex: around those of its tests
    bool *fresh = NULL;     // per vertex: its tests have no boxes of their own yet, only the wedges
    news_t news = {0};
    twins_t twins = {0};
    done_t* sides = (done_t*)safe_malloc_array(2 * (size_t)m->n_edges + 1, sizeof(done_t));
    twins.seen = safe_malloc_array(most_tests_at_a_vertex(s, m) + 1, sizeof(*twins.seen));
    g.marks = (mark_t*)safe_calloc_array(n, sizeof(mark_t));
    if (!sides || !twins.seen || !g.marks) goto done;
    for (int k = 0; k < 2 * m->n_edges; k++) sides[k].when = -1;
    for (size_t i = 0; i < n; i++) g.marks[i].state = state_of(s, over, (int)i);
    g.hangs = (uint8_t*)safe_calloc_array(n, 1);
    g.group = (int*)safe_malloc_array(n, sizeof(int));
    g.verts = (int*)safe_malloc_array(nv, sizeof(int));
    g.vert_in = (int*)safe_calloc_array(nv, sizeof(int));
    g.roof_of = (int*)safe_malloc_array(n, sizeof(int));
    g.lose = (double*)safe_calloc_array(n, sizeof(double));
    g.gain = (double*)safe_calloc_array(n, sizeof(double));
    if (!g.hangs || !g.group || !g.verts || !g.vert_in || !g.roof_of || !g.lose || !g.gain) goto done;
    box = (box_t*)safe_malloc_array(m->n_tests + 1, sizeof(box_t));
    boxes = (box_t*)safe_malloc_array(nv + 1, sizeof(box_t));
    fresh = (bool*)safe_malloc_array(nv + 1, sizeof(bool));
    if (!box || !boxes || !fresh || !news_init(s, &news)) goto done;
    for (size_t v = 0; v < nv; v++) {
        fresh[v] = over != NOTHING;
        boxes[v] = over != NOTHING ? m->wedges[v] : NO_BOX;
    }
    for (size_t i = 0; i < n; i++) g.roof_of[i] = (int)i;
    for (int k = 0; k < m->n_edges; k++) {
        const v7_pc_edge_t* e = &m->edges[k];
        if (e->left >= 0 && e->right >= 0 && s->label[e->left] == s->label[e->right])
            g.roof_of[find_root(g.roof_of, e->left)] = find_root(g.roof_of, e->right);
    }
    for (size_t i = 0; i < n; i++) g.roof_of[i] = find_root(g.roof_of, (int)i);
    for (size_t i = 0; i < n; i++) g.lose[g.roof_of[i]] += WEAR_MAX * m->plot[i].area;
    for (size_t i = 0; i < n; i++) g.gain[i] = g.lose[i];
    if (over != NOTHING) {
        // Elsewhere no corner and no votes speak for an overhang, so that a test changes nothing.
        for (size_t i = 0; i < n; i++)
            if (g.marks[i].state || s->eave[i * (size_t)s->n_roofs + (size_t)over] > 0.0) news_tell(&news, &m->plot[i].around, 0);
    }
    for (int pass = 0, moved = 1; moved && pass < 20; pass++) {
        moved = 0;
        size_t test = 0, twin;
        const int64_t start = (int64_t)pass * (int64_t)nv;
        for (int v = 0; v < s->cells.n_verts; v++) {
            const int64_t now = start + v, last = now - (int64_t)nv;
            const int a = m->at_first[v], b = m->at_first[v + 1];
            const size_t n_here = (size_t)(b - a) * (size_t)(b - a + 1);
            if ((pass > 0 || over != NOTHING) && !news_since(&news, &boxes[v], last)) { test += n_here; continue; }
            if (fresh[v]) memcpy(box + test, m->wedge + test, n_here * sizeof(box_t));
            fresh[v] = false;
            twins.n = 0;
            for (int k = a; k < b; k++)
                for (int q = k; q < b; q++, test += 2) {
                    const int l0 = m->line[m->at[k]], l1 = m->line[m->at[q]];
                    if (q > k && l0 == l1) continue;
                    for (int side = 0; side < 2; side++) {
                        const v7_pc_edge_t* e = &m->edges[m->at[k]];
                        const int cell = side ? e->right : e->left;
                        const size_t at = test + (size_t)side;
                        if (cell < 0 || (over != NOTHING && g.marks[cell].state == 2)) continue;
                        if ((pass > 0 || over != NOTHING) && !news_since(&news, &box[at], last)) continue;
                        // The same cells were tested in this pass, and nothing has changed there since.
                        const done_t* same = &sides[2 * m->at[k] + side];
                        if (k == q && same->when >= start && !news_since(&news, &box[same->test], same->when)) {
                            box[at] = box[same->test];
                            box_add(&boxes[v], &box[at]);
                            continue;
                        }
                        if (k != q && find_twin(&twins, at, cell, l0, l1, &twin) && !news_since(&news, &box[twin], now)) {
                            box[at] = box[twin];
                            box_add(&boxes[v], &box[at]);
                            continue;
                        }
                        const bool small = collect(s, m, &g, cell, l0, l1, (done_t){at, now}, sides);
                        box[at] = g.box;
                        box_add(&boxes[v], &box[at]);
                        if (!small || !try_move(s, m, &g)) {
                            // From another cell, that can be another roof.
                            for (int i = 0; i < g.n && g.worn && l0 == l1; i++)
                                for (int w = m->first[g.group[i]]; w < m->first[g.group[i] + 1]; w++) sides[m->way[w].side].when = -1;
                            continue;
                        }
                        moved++;
                        for (int i = 0; i < g.n; i++) news_tell(&news, &m->plot[g.group[i]].around, now);
                    }
                }
        }
    }
    rc = 0;
done:
    free(g.marks); free(g.group); free(g.verts); free(g.vert_in); free(g.roof_of); free(g.lose); free(g.gain);
    free(g.hangs); free(box); free(boxes); free(fresh); free(news.at); free(sides); free(twins.seen);
    return rc;
}

// Take away the overhangs that are only a speck or a thread.
static int drop_small_overhangs(shape_t* s, const mesh_t* m) {
    const size_t n = (size_t)s->cells.n_cells, nr = (size_t)s->n_roofs;
    int* parent = (int*)safe_malloc_array(n, sizeof(int));
    double* area = (double*)safe_malloc_array(n, sizeof(double));
    double* rim = (double*)safe_malloc_array(n, sizeof(double));
    const int rc = parent && area && rim ? 0 : -1;
    for (int r = 0; r < s->n_roofs && rc == 0; r++) {
        for (size_t i = 0; i < n; i++) { parent[i] = (int)i; area[i] = rim[i] = 0.0; }
        for (int pass = 0; pass < 2; pass++)
            for (int k = 0; k < m->n_edges; k++) {
                const v7_pc_edge_t* e = &m->edges[k];
                const bool a = state_of(s, r, e->left) == 1, b = state_of(s, r, e->right) == 1;
                if (a && b && !pass) parent[find_root(parent, e->left)] = find_root(parent, e->right);
                if (a != b && pass) rim[find_root(parent, a ? e->left : e->right)] += edge_len(s, e);
            }
        for (size_t i = 0; i < n; i++)
            if (state_of(s, r, (int)i) == 1) area[find_root(parent, (int)i)] += v7_pc_cell_area(&s->cells, (int)i);
        for (size_t i = 0; i < n; i++) {
            const int g = find_root(parent, (int)i);
            if (area[g] < SPECK_EAVE_M2 || 2.0 * area[g] < SLIVER_WIDTH_M * rim[g]) s->over[i * nr + (size_t)r] = 0;
        }
    }
    free(parent); free(area); free(rim);
    return rc;
}

// Blocks that ended up side by side need one floor: the one of the first.
static void join_blocks(shape_t* s, const v7_pc_edge_t* edges, int n_edges) {
    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        if (e->left < 0 || e->right < 0 || s->label[e->left] == NOTHING || s->label[e->right] == NOTHING) continue;
        const int a = s->roofs[s->label[e->left]].block, b = s->roofs[s->label[e->right]].block;
        for (int i = 0; i < s->n_roofs && a != b; i++)
            if (s->roofs[i].block == b) {
                s->roofs[i].block = a;
                memcpy(s->roofs[i].floor, s->roofs[a].floor, sizeof(s->roofs[i].floor));
            }
    }
}

// The floor stays clear below every roof of its block.
static void lower_floors(shape_t* s) {
    for (int b = 0; b < s->n_roofs; b++) {
        double least = INFINITY;
        for (int i = 0; i < s->cells.n_cells; i++) {
            const int l = s->label[i];
            if (l != NOTHING && s->roofs[l].block == b)
                least = fmin(least, clearance(s, &s->cells.cells[i], l, NOTHING));
        }
        for (int i = 0; i < s->n_roofs && least < STEP_MIN_M; i++)
            if (s->roofs[i].block == b) s->roofs[i].floor[2] -= STEP_MIN_M - least;
    }
}

// ── Round parts ───────────────────────────────────────────────────

// Corners of the flat sides lie a little outside the circle, so that the plan
// has the area of the circle.
static double corner_scale(const v7_rp_part_t* p) {
    const double n = p->n_sides;
    return sqrt(2.0 * M_PI / (n * sin(2.0 * M_PI / n)));
}

static bool has_cap(const v7_rp_part_t* p) {     // level around the axis
    return fabs(p->rings[1].z - p->rings[0].z) < 0.02 * p->rings[1].r;
}

static int sides_of(const v7_rp_part_t* p) { return (int)(p->n_sides * (p->n_rings - 1)); }

// The flat side at a plan spot, as ring * n_sides + sector, or -1 outside.
static int side_at(const v7_rp_part_t* p, double x, double y) {
    const double wide = 2.0 * M_PI / p->n_sides;
    double a = atan2(y - p->cy, x - p->cx);
    if (a < 0.0) a += 2.0 * M_PI;
    int k = (int)(a / wide);
    if (k >= (int)p->n_sides) k = 0;
    const double mid = (k + 0.5) * wide;
    const double r = ((x - p->cx) * cos(mid) + (y - p->cy) * sin(mid)) / (cos(0.5 * wide) * corner_scale(p));
    for (uint32_t i = 1; i < p->n_rings; i++)
        if (r < p->rings[i].r) return i == 1 && has_cap(p) ? 0 : (int)((i - 1) * p->n_sides) + k;
    return -1;
}

// One roof per flat side, at the end of the list.
static void add_sides(shape_t* s, const v7_rp_part_t* p) {
    const int first = s->n_roofs;
    const double wide = 2.0 * M_PI / p->n_sides, scale = corner_scale(p);
    for (uint32_t i = 1; i < p->n_rings; i++) {
        const v7_rp_ring_t a = p->rings[i - 1], b = p->rings[i];
        const double fall = i == 1 && has_cap(p) ? 0.0 : (b.z - a.z) / (b.r - a.r);
        for (uint32_t k = 0; k < p->n_sides; k++) {
            const double mid = (k + 0.5) * wide, slope = fall / (cos(0.5 * wide) * scale);
            roof_t* r = &s->roofs[s->n_roofs++];
            r->source = -1;
            r->px = slope * cos(mid);
            r->py = slope * sin(mid);
            r->p0 = a.z - fall * a.r - r->px * p->cx - r->py * p->cy;
            r->block = first;
            r->floor[2] = p->floor_z;
        }
    }
}

static void centre_of(const v7_pc_cells_t* p, int cell, double* x, double* y) {
    const v7_pc_cell_t* c = &p->cells[cell];
    *x = *y = 0.0;
    for (int k = 0; k < c->n; k++) { *x += p->x[c->v[k]] / c->n; *y += p->y[c->v[k]] / c->n; }
}

static int cut_segment(shape_t* s, double x0, double y0, double x1, double y1) {
    const double dx = x1 - x0, dy = y1 - y0, len = hypot(dx, dy);
    if (add_line(s, dy / len, -dx / len, (dy * x0 - dx * y0) / len) != 0) return -1;
    return v7_pc_cut_along(&s->cells, x0, y0, x1, y1);
}

// Labels and overhangs of the cells after cuts: from the cell each one was in
// (its tag). `nr` is the number of roofs that the overhangs were stored for.
static int follow_cuts(shape_t* s, int nr) {
    const size_t n = (size_t)s->cells.n_cells, wide = (size_t)s->n_roofs;
    int* label = (int*)safe_malloc_array(n, sizeof(int));
    uint8_t* over = (uint8_t*)safe_calloc_array(n, wide);
    if (!label || !over) { free(label); free(over); return -1; }
    for (size_t i = 0; i < n; i++) {
        const size_t was = (size_t)s->cells.cells[i].tag;
        label[i] = s->label[was];
        if (nr) memcpy(over + i * wide, s->over + was * (size_t)nr, (size_t)nr);
        s->cells.cells[i].tag = (int)i;
    }
    free(s->label);
    free(s->over);
    s->label = label;
    s->over = over;
    return 0;
}

// Cut the outline and the sides of a round part into the cells, and give it the
// cells where it is above the roof that is there.
static int add_round_part(shape_t* s, const v7_rp_part_t* p) {
    const int nr = s->n_roofs, n_sides = (int)p->n_sides;
    const double wide = 2.0 * M_PI / p->n_sides, scale = corner_scale(p);
#define CORNER_X(r, k) (p->cx + scale * (r) * cos((k) * wide))
#define CORNER_Y(r, k) (p->cy + scale * (r) * sin((k) * wide))
    for (int i = 0; i < s->cells.n_cells; i++) s->cells.cells[i].tag = i;
    add_sides(s, p);
    for (int k = 0; k < n_sides; k++)
        if (cut_segment(s, CORNER_X(p->radius, k), CORNER_Y(p->radius, k), CORNER_X(p->radius, k + 1), CORNER_Y(p->radius, k + 1)) != 0) return -1;
    for (int k = 0; k < n_sides / 2; k++)
        if (cut_segment(s, CORNER_X(p->radius, k), CORNER_Y(p->radius, k), CORNER_X(-p->radius, k), CORNER_Y(-p->radius, k)) != 0) return -1;
    for (uint32_t i = 1; i + 1 < p->n_rings; i++)
        for (int k = 0; k < n_sides; k++) {
            const double r = p->rings[i].r;
            if (cut_segment(s, CORNER_X(r, k), CORNER_Y(r, k), CORNER_X(r, k + 1), CORNER_Y(r, k + 1)) != 0) return -1;
        }
#undef CORNER_X
#undef CORNER_Y
    if (follow_cuts(s, nr) != 0) return -1;
    // Where the other roof comes through this one.
    const int n_cells = s->cells.n_cells;
    double x, y;
    for (int i = 0; i < n_cells; i++) {
        centre_of(&s->cells, i, &x, &y);
        const int side = side_at(p, x, y);
        if (side < 0 || s->label[i] == NOTHING) continue;
        const roof_t *a = &s->roofs[nr + side], *b = &s->roofs[s->label[i]];
        const v7_pc_cell_t* c = &s->cells.cells[i];
        double lo = INFINITY, hi = -INFINITY;
        for (int k = 0; k < c->n; k++) {
            const double d = roof_z(a, s->cells.x[c->v[k]], s->cells.y[c->v[k]]) - roof_z(b, s->cells.x[c->v[k]], s->cells.y[c->v[k]]);
            lo = fmin(lo, d);
            hi = fmax(hi, d);
        }
        if (lo > -SAME_SURFACE_M || hi < SAME_SURFACE_M) continue;
        const double la = a->px - b->px, lb = a->py - b->py, len = hypot(la, lb);
        const v7_pc_line_t line = {la / len, lb / len, (b->p0 - a->p0) / len};
        if (add_line(s, line.a, line.b, line.c) != 0 || v7_pc_cut_cell(&s->cells, i, line) != 0) return -1;
    }
    if (follow_cuts(s, s->n_roofs) != 0) return -1;
    for (int i = 0; i < s->cells.n_cells; i++) {
        centre_of(&s->cells, i, &x, &y);
        const int side = side_at(p, x, y);
        if (side < 0) continue;
        if (s->label[i] != NOTHING && roof_z(&s->roofs[s->label[i]], x, y) > roof_z(&s->roofs[nr + side], x, y)) continue;
        s->label[i] = nr + side;
        for (int r = 0; r < nr; r++) {
            uint8_t* over = &s->over[(size_t)i * (size_t)s->n_roofs + (size_t)r];
            if (*over && clearance(s, &s->cells.cells[i], r, nr + side) < -SAME_HEIGHT_M) *over = 0;
        }
    }
    return 0;
}

// A round part takes the floor of the building it touches.
static int add_round_parts(shape_t* s, const v7_rp_part_t* parts, size_t n) {
    const int nr = s->n_roofs;
    for (size_t k = 0; k < n; k++)
        if (add_round_part(s, &parts[k]) != 0) return -1;
    v7_pc_edge_t* edges = NULL;
    int n_edges = 0;
    if (v7_pc_edges(&s->cells, &edges, &n_edges) != 0) return -1;
    for (int k = 0; k < n_edges; k++) {
        const int a = edges[k].left < 0 ? NOTHING : s->label[edges[k].left], b = edges[k].right < 0 ? NOTHING : s->label[edges[k].right];
        if (a == NOTHING || b == NOTHING || (a < nr) == (b < nr)) continue;
        const int from = s->roofs[a < nr ? a : b].block, to = s->roofs[a < nr ? b : a].block;
        for (int i = nr; i < s->n_roofs && to >= nr; i++)
            if (s->roofs[i].block == to) {
                s->roofs[i].block = from;
                memcpy(s->roofs[i].floor, s->roofs[from].floor, sizeof(s->roofs[i].floor));
            }
    }
    join_blocks(s, edges, n_edges);
    lower_floors(s);
    free(edges);
    return 0;
}

// Two roofs that cross along one plan edge get a corner at the crossing.
static int split_crossings(shape_t* s, const v7_pc_edge_t* edges, int n_edges) {
    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        const int a = e->left < 0 ? NOTHING : s->label[e->left], b = e->right < 0 ? NOTHING : s->label[e->right];
        if (a == b || a == NOTHING || b == NOTHING) continue;
        const double x0 = s->cells.x[e->v0], y0 = s->cells.y[e->v0], x1 = s->cells.x[e->v1], y1 = s->cells.y[e->v1];
        const double d0 = roof_z(&s->roofs[a], x0, y0) - roof_z(&s->roofs[b], x0, y0);
        const double d1 = roof_z(&s->roofs[a], x1, y1) - roof_z(&s->roofs[b], x1, y1);
        if (d0 * d1 >= 0.0 || fmin(fabs(d0), fabs(d1)) <= SAME_HEIGHT_M) continue;
        const double t = d0 / (d0 - d1);
        if (v7_pc_split_edge(&s->cells, e, x0 + t * (x1 - x0), y0 + t * (y1 - y0)) < 0) return -1;
    }
    return 0;
}

// ── Corners: plan vertices at the heights in use ──────────────────

typedef struct level {
    int    v, who;      // plan vertex, and roof index, or n_roofs + block for its floor
    bool   solid;       // used by the closed shape, not only by an overhang
    double z;
    int    corner;
} level_t;

typedef struct corners {
    level_t* levels; int n_levels;
    double*  xyz;    bool* solid; int n;   // corners of one plan vertex are consecutive, lowest first
} corners_t;

static int cmp_level(const void* pa, const void* pb) {
    const level_t *a = (const level_t*)pa, *b = (const level_t*)pb;
    if (a->v != b->v) return a->v < b->v ? -1 : 1;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;
    return (a->who > b->who) - (a->who < b->who);
}

static int cmp_who(const void* pa, const void* pb) {
    const level_t *a = (const level_t*)pa, *b = (const level_t*)pb;
    if (a->v != b->v) return a->v < b->v ? -1 : 1;
    return (a->who > b->who) - (a->who < b->who);
}

static int corner_of(const corners_t* c, int v, int who) {
    level_t key = {.v = v, .who = who};
    const level_t* l = (const level_t*)bsearch(&key, c->levels, (size_t)c->n_levels, sizeof(key), cmp_who);
    return l ? l->corner : -1;
}

static int build_corners(const shape_t* s, const v7_pc_edge_t* edges, int n_edges, corners_t* out) {
    const int nr = s->n_roofs;
    size_t n = (size_t)n_edges * 2;
    for (int i = 0; i < s->cells.n_cells; i++) {
        size_t uses = s->label[i] != NOTHING;
        for (int r = 0; r < nr; r++) uses += s->over[(size_t)i * (size_t)nr + (size_t)r];
        n += uses * (size_t)s->cells.cells[i].n;
    }
    level_t* l = (level_t*)safe_malloc_array(n + 1, sizeof(*l));
    if (!l) return -1;
    out->levels = l;
    size_t m = 0;
    for (int i = 0; i < s->cells.n_cells; i++) {
        const v7_pc_cell_t* c = &s->cells.cells[i];
        for (int r = 0; r < nr; r++) {
            const bool solid = s->label[i] == r;
            if (!solid && !s->over[(size_t)i * (size_t)nr + (size_t)r]) continue;
            for (int k = 0; k < c->n; k++)
                l[m++] = (level_t){c->v[k], r, solid, roof_z(&s->roofs[r], s->cells.x[c->v[k]], s->cells.y[c->v[k]]), -1};
        }
    }
    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        const int a = e->left < 0 ? NOTHING : s->label[e->left], b = e->right < 0 ? NOTHING : s->label[e->right];
        if ((a == NOTHING) == (b == NOTHING)) continue;
        for (int j = 0; j < 2; j++) {
            const int v = j ? e->v1 : e->v0;
            const roof_t* r = &s->roofs[a == NOTHING ? b : a];
            l[m++] = (level_t){v, nr + r->block, true, floor_z(r, s->cells.x[v], s->cells.y[v]), -1};
        }
    }
    // One entry per vertex and roof.
    qsort(l, m, sizeof(*l), cmp_who);
    size_t u = 0;
    for (size_t i = 0; i < m; i++) {
        if (u && cmp_who(&l[u - 1], &l[i]) == 0) l[u - 1].solid |= l[i].solid;
        else l[u++] = l[i];
    }
    out->n_levels = (int)u;
    qsort(l, u, sizeof(*l), cmp_level);
    out->xyz = (double*)safe_malloc_array(3 * u + 3, sizeof(double));
    out->solid = (bool*)safe_calloc_array(u + 1, sizeof(bool));
    if (!out->xyz || !out->solid) return -1;
    for (size_t i = 0; i < u;) {
        size_t j = i;
        double sum = 0.0;
        while (j < u && l[j].v == l[i].v && l[j].z - l[i].z <= SAME_HEIGHT_M) {
            sum += l[j].z;
            out->solid[out->n] |= l[j].solid;
            l[j++].corner = out->n;
        }
        out->xyz[3 * out->n] = s->cells.x[l[i].v];
        out->xyz[3 * out->n + 1] = s->cells.y[l[i].v];
        out->xyz[3 * out->n + 2] = sum / (double)(j - i);
        out->n++;
        i = j;
    }
    qsort(l, u, sizeof(*l), cmp_who);
    return 0;
}

// ── Faces from directed edges ─────────────────────────────────────

typedef struct arrow { int group, from, to; bool used; } arrow_t;

typedef struct arrows { arrow_t* a; size_t n, cap; } arrows_t;

static int push_arrow(arrows_t* s, int group, int from, int to) {
    if (from == to) return 0;
    if (s->n == s->cap) {
        const size_t cap = s->cap ? 2 * s->cap : 256;
        arrow_t* a = (arrow_t*)safe_realloc_array(s->a, cap, sizeof(*a));
        if (!a) return -1;
        s->a = a;
        s->cap = cap;
    }
    s->a[s->n++] = (arrow_t){group, from, to, false};
    return 0;
}

static int cmp_pair(const void* pa, const void* pb) {
    const arrow_t *a = (const arrow_t*)pa, *b = (const arrow_t*)pb;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    const int alo = a->from < a->to ? a->from : a->to, blo = b->from < b->to ? b->from : b->to;
    if (alo != blo) return alo < blo ? -1 : 1;
    const int ahi = a->from + a->to - alo, bhi = b->from + b->to - blo;
    if (ahi != bhi) return ahi < bhi ? -1 : 1;
    return (a->from > b->from) - (a->from < b->from);
}

static int cmp_from(const void* pa, const void* pb) {
    const arrow_t *a = (const arrow_t*)pa, *b = (const arrow_t*)pb;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    if (a->from != b->from) return a->from < b->from ? -1 : 1;
    return (a->to > b->to) - (a->to < b->to);
}

// Edges walked both ways lie inside a face: remove them in pairs.
static void cancel_inner(arrows_t* s) {
    if (s->n == 0) return;
    qsort(s->a, s->n, sizeof(*s->a), cmp_pair);
    size_t m = 0;
    for (size_t i = 0; i < s->n;) {
        size_t j = i;
        int fwd = 0, back = 0;
        const int lo = s->a[i].from < s->a[i].to ? s->a[i].from : s->a[i].to, hi = s->a[i].from + s->a[i].to - lo;
        const int group = s->a[i].group;
        for (; j < s->n && s->a[j].group == group; j++) {
            const int l = s->a[j].from < s->a[j].to ? s->a[j].from : s->a[j].to;
            if (l != lo || s->a[j].from + s->a[j].to - l != hi) break;
            if (s->a[j].from == lo) fwd++; else back++;
        }
        for (int k = back; k < fwd; k++) s->a[m++] = (arrow_t){group, lo, hi, false};
        for (int k = fwd; k < back; k++) s->a[m++] = (arrow_t){group, hi, lo, false};
        i = j;
    }
    s->n = m;
    qsort(s->a, s->n, sizeof(*s->a), cmp_from);
}

typedef struct builder {
    v7_cs_outputs_t* out;
    size_t cap_indices, cap_rings, cap_faces;
} builder_t;

static int push_index(builder_t* b, uint32_t v) {
    v7_cs_outputs_t* o = b->out;
    if (o->n_indices == b->cap_indices) {
        const size_t cap = b->cap_indices ? 2 * b->cap_indices : 256;
        uint32_t* p = (uint32_t*)safe_realloc_array(o->indices, cap, sizeof(*p));
        if (!p) return -1;
        o->indices = p;
        b->cap_indices = cap;
    }
    o->indices[o->n_indices++] = v;
    return 0;
}

static int push_ring(builder_t* b, v7_cs_ring_t r) {
    v7_cs_outputs_t* o = b->out;
    if (o->n_rings == b->cap_rings) {
        const size_t cap = b->cap_rings ? 2 * b->cap_rings : 64;
        v7_cs_ring_t* p = (v7_cs_ring_t*)safe_realloc_array(o->rings, cap, sizeof(*p));
        if (!p) return -1;
        o->rings = p;
        b->cap_rings = cap;
    }
    o->rings[o->n_rings++] = r;
    return 0;
}

static int push_face(builder_t* b, v7_cs_face_t f) {
    v7_cs_outputs_t* o = b->out;
    if (o->n_faces == b->cap_faces) {
        const size_t cap = b->cap_faces ? 2 * b->cap_faces : 32;
        v7_cs_face_t* p = (v7_cs_face_t*)safe_realloc_array(o->faces, cap, sizeof(*p));
        if (!p) return -1;
        o->faces = p;
        b->cap_faces = cap;
    }
    o->faces[o->n_faces++] = f;
    return 0;
}

// Coordinates in the plane of a face, seen from outside.
typedef struct frame { double u[3], v[3]; } frame_t;

static double dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static double ring_area(const v7_cs_outputs_t* o, v7_cs_ring_t r, const double* xyz, const frame_t* f) {
    double a = 0.0;
    for (uint32_t i = 0; i < r.n; i++) {
        const double* p = xyz + 3 * o->indices[r.first + i];
        const double* q = xyz + 3 * o->indices[r.first + (i + 1) % r.n];
        a += dot3(p, f->u) * dot3(q, f->v) - dot3(q, f->u) * dot3(p, f->v);
    }
    return 0.5 * a;
}

static bool ring_has(const v7_cs_outputs_t* o, v7_cs_ring_t r, const double* xyz, const frame_t* f, const double* pt) {
    const double pu = dot3(pt, f->u), pv = dot3(pt, f->v);
    bool in = false;
    for (uint32_t i = 0; i < r.n; i++) {
        const double* p = xyz + 3 * o->indices[r.first + i];
        const double* q = xyz + 3 * o->indices[r.first + (i + 1) % r.n];
        const double p_v = dot3(p, f->v), q_v = dot3(q, f->v);
        if ((p_v > pv) == (q_v > pv)) continue;
        if (pu < dot3(p, f->u) + (pv - p_v) / (q_v - p_v) * (dot3(q, f->u) - dot3(p, f->u))) in = !in;
    }
    return in;
}

// Chain the arrows of one group into rings and turn them into faces like `like`.
static int emit_group(builder_t* b, arrow_t* a, size_t n, const double* xyz, const frame_t* f, v7_cs_face_t like) {
    v7_cs_outputs_t* o = b->out;
    const size_t first_ring = o->n_rings;
    for (size_t start = 0; start < n; start++) {
        if (a[start].used) continue;
        v7_cs_ring_t ring = {(uint32_t)o->n_indices, 0};
        size_t at = start;
        for (;;) {
            a[at].used = true;
            if (push_index(b, (uint32_t)a[at].from) != 0) return -1;
            ring.n++;
            if (a[at].to == a[start].from) break;
            // Sharpest left turn, so that rings touching at a corner stay apart.
            const double *p = xyz + 3 * a[at].from, *q = xyz + 3 * a[at].to;
            const double du = dot3(q, f->u) - dot3(p, f->u), dv = dot3(q, f->v) - dot3(p, f->v);
            size_t lo = 0, hi = n;
            while (lo < hi) {
                const size_t mid = (lo + hi) / 2;
                if (a[mid].from < a[at].to) lo = mid + 1; else hi = mid;
            }
            size_t next = SIZE_MAX;
            double best = -INFINITY;
            for (size_t k = lo; k < n && a[k].from == a[at].to; k++) {
                if (a[k].used) continue;
                const double* w = xyz + 3 * a[k].to;
                const double eu = dot3(w, f->u) - dot3(q, f->u), ev = dot3(w, f->v) - dot3(q, f->v);
                const double turn = atan2(du * ev - dv * eu, du * eu + dv * ev);
                if (turn > best) { best = turn; next = k; }
            }
            if (next == SIZE_MAX) { o->n_indices = ring.first; ring.n = 0; break; }
            at = next;
        }
        if (ring.n >= 3 && push_ring(b, ring) != 0) return -1;
    }
    // Rings are appended in any order: rebuild the list as outline + its holes.
    const size_t n_rings = o->n_rings - first_ring;
    if (n_rings == 0) return 0;
    v7_cs_ring_t* rings = (v7_cs_ring_t*)safe_malloc_array(n_rings, sizeof(*rings));
    int* owner = (int*)safe_malloc_array(n_rings, sizeof(int));
    int rc = rings && owner ? 0 : -1;
    if (rc == 0) {
        memcpy(rings, o->rings + first_ring, n_rings * sizeof(*rings));
        o->n_rings = first_ring;
        for (size_t i = 0; i < n_rings; i++) {
            owner[i] = -1;
            if (ring_area(o, rings[i], xyz, f) > 0.0) continue;
            double smallest = INFINITY;
            for (size_t j = 0; j < n_rings; j++) {
                const double area = ring_area(o, rings[j], xyz, f);
                if (area <= 0.0 || area >= smallest) continue;
                bool in = false;
                for (uint32_t k = 0; k < rings[i].n && !in; k++) {
                    const double* p = xyz + 3 * o->indices[rings[i].first + k];
                    const double* q = xyz + 3 * o->indices[rings[i].first + (k + 1) % rings[i].n];
                    const double mid[3] = {0.5 * (p[0] + q[0]), 0.5 * (p[1] + q[1]), 0.5 * (p[2] + q[2])};
                    in = ring_has(o, rings[j], xyz, f, mid);
                }
                if (in) { smallest = area; owner[i] = (int)j; }
            }
        }
        for (size_t i = 0; i < n_rings && rc == 0; i++) {
            if (ring_area(o, rings[i], xyz, f) <= 0.0) continue;
            like.first_ring = (uint32_t)o->n_rings;
            rc = push_ring(b, rings[i]);
            for (size_t j = 0; j < n_rings && rc == 0; j++)
                if (owner[j] == (int)i) rc = push_ring(b, rings[j]);
            like.n_rings = (uint32_t)o->n_rings - like.first_ring;
            if (rc == 0) rc = push_face(b, like);
        }
    }
    free(rings);
    free(owner);
    return rc;
}

static int emit_groups(builder_t* b, arrows_t* s, const double* xyz,
                       void (*describe)(const shape_t*, int group, v7_cs_face_t*, frame_t*), const shape_t* shape) {
    cancel_inner(s);
    for (size_t i = 0; i < s->n;) {
        size_t j = i;
        while (j < s->n && s->a[j].group == s->a[i].group) j++;
        v7_cs_face_t like = {.source = -1};
        frame_t f;
        describe(shape, s->a[i].group, &like, &f);
        if (emit_group(b, s->a + i, j - i, xyz, &f, like) != 0) return -1;
        i = j;
    }
    s->n = 0;
    return 0;
}

static void unit3(double* v) {
    const double n = sqrt(dot3(v, v));
    for (int k = 0; k < 3; k++) v[k] /= n;
}

// Groups of roof cells are numbered roof + n_roofs * component, so the roof is
// the remainder. The same goes for overhangs.
static void describe_roof(const shape_t* s, int group, v7_cs_face_t* f, frame_t* fr) {
    const roof_t* r = &s->roofs[group % s->n_roofs];
    *fr = (frame_t){{1, 0, 0}, {0, 1, 0}};
    f->kind = V7_CS_ROOF;
    f->source = r->source;
    f->normal[0] = -r->px; f->normal[1] = -r->py; f->normal[2] = 1.0;
    unit3(f->normal);
    f->d = -r->p0 * f->normal[2];
}

static void describe_overhang(const shape_t* s, int group, v7_cs_face_t* f, frame_t* fr) {
    describe_roof(s, group, f, fr);
    f->kind = V7_CS_OVERHANG;
}

static void describe_floor(const shape_t* s, int group, v7_cs_face_t* f, frame_t* fr) {
    const double* floor = s->roofs[group].floor;
    *fr = (frame_t){{0, 1, 0}, {1, 0, 0}};   // seen from below
    f->kind = V7_CS_FLOOR;
    f->normal[0] = floor[0]; f->normal[1] = floor[1]; f->normal[2] = -1.0;
    unit3(f->normal);
    f->d = -floor[2] * f->normal[2];
}

// Wall groups are 2 * line, plus 1 when the outside is on the negative side.
static void describe_wall(const shape_t* s, int group, v7_cs_face_t* f, frame_t* fr) {
    const v7_pc_line_t* l = &s->lines[group / 2];
    const double k = group % 2 ? -1.0 : 1.0;
    f->kind = V7_CS_WALL;
    f->normal[0] = k * l->a; f->normal[1] = k * l->b;
    f->d = -k * l->c;
    *fr = (frame_t){{-f->normal[1], f->normal[0], 0}, {0, 0, 1}};
}

static int line_under(const shape_t* s, int v0, int v1) {
    int best = -1;
    double dist = INFINITY;
    for (int i = 0; i < s->n_lines; i++) {
        const v7_pc_line_t* l = &s->lines[i];
        const double d = fmax(fabs(l->a * s->cells.x[v0] + l->b * s->cells.y[v0] - l->c),
                              fabs(l->a * s->cells.x[v1] + l->b * s->cells.y[v1] - l->c));
        if (d < dist) { dist = d; best = i; }
    }
    return dist < ON_LINE_M ? best : -1;
}

// One vertical side of a wall piece, passing by every corner on the way.
static int push_side(arrows_t* s, const corners_t* c, int group, int from, int to) {
    const int step = from < to ? 1 : -1;
    int prev = from;
    for (int k = from; k != to;) {
        k += step;
        if (k != to && !c->solid[k]) continue;
        if (push_arrow(s, group, prev, k) != 0) return -1;
        prev = k;
    }
    return 0;
}

static int build_faces(const shape_t* s, const v7_pc_edge_t* edges, int n_edges, const corners_t* c, builder_t* b) {
    const int nr = s->n_roofs, n_cells = s->cells.n_cells;
    arrows_t ar = {0};
    int rc = -1;
    int* parent = (int*)safe_malloc_array((size_t)n_cells, sizeof(int));
    if (!parent) return -1;

    // Roofs, then the overhangs of each roof. Layer -1 is the roof cover itself.
    for (int layer = -1; layer < nr; layer++) {
#define IN_LAYER(cell) ((cell) >= 0 && (layer < 0 ? s->label[cell] != NOTHING : s->over[(size_t)(cell) * (size_t)nr + (size_t)layer] != 0))
#define ROOF_IN(cell) (layer < 0 ? s->label[cell] : layer)
        for (int i = 0; i < n_cells; i++) parent[i] = i;
        for (int k = 0; k < n_edges; k++) {
            const int l = edges[k].left, r = edges[k].right;
            if (IN_LAYER(l) && IN_LAYER(r) && ROOF_IN(l) == ROOF_IN(r))
                parent[find_root(parent, l)] = find_root(parent, r);
        }
        for (int i = 0; i < n_cells; i++) {
            if (!IN_LAYER(i)) continue;
            const v7_pc_cell_t* cell = &s->cells.cells[i];
            const int roof = ROOF_IN(i), group = roof + nr * find_root(parent, i);
            for (int k = 0; k < cell->n; k++)
                if (push_arrow(&ar, group, corner_of(c, cell->v[k], roof),
                               corner_of(c, cell->v[(k + 1) % cell->n], roof)) != 0) goto done;
        }
        if (emit_groups(b, &ar, c->xyz, layer < 0 ? describe_roof : describe_overhang, s) != 0) goto done;
#undef IN_LAYER
#undef ROOF_IN
    }

    // Walls: wherever two neighbouring cells are not at the same height.
    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        int a = e->left < 0 ? NOTHING : s->label[e->left], d = e->right < 0 ? NOTHING : s->label[e->right];
        if (a == d) continue;
        int v0 = e->v0, v1 = e->v1;
        const int a_who = a == NOTHING ? nr + s->roofs[d].block : a, d_who = d == NOTHING ? nr + s->roofs[a].block : d;
        const int a0 = corner_of(c, v0, a_who), a1 = corner_of(c, v1, a_who);
        const int d0 = corner_of(c, v0, d_who), d1 = corner_of(c, v1, d_who);
        const bool left_high = d == NOTHING || (a != NOTHING && a0 + a1 >= d0 + d1);
        const int line = line_under(s, v0, v1);
        if (line < 0) continue;
        // Walk with the high side on the left, so the outside is on the right.
        const int lo0 = left_high ? d0 : a1, lo1 = left_high ? d1 : a0;
        const int hi0 = left_high ? a0 : d1, hi1 = left_high ? a1 : d0;
        if (!left_high) { const int t = v0; v0 = v1; v1 = t; }
        const double ox = s->cells.y[v1] - s->cells.y[v0], oy = -(s->cells.x[v1] - s->cells.x[v0]);
        const int group = 2 * line + (ox * s->lines[line].a + oy * s->lines[line].b < 0.0);
        if (lo0 == hi0 && lo1 == hi1) continue;
        if (push_arrow(&ar, group, lo0, lo1) != 0 || push_side(&ar, c, group, lo1, hi1) != 0 ||
            push_arrow(&ar, group, hi1, hi0) != 0 || push_side(&ar, c, group, hi0, lo0) != 0) goto done;
    }
    if (emit_groups(b, &ar, c->xyz, describe_wall, s) != 0) goto done;

    for (int k = 0; k < n_edges; k++) {
        const v7_pc_edge_t* e = &edges[k];
        const bool in_l = e->left >= 0 && s->label[e->left] != NOTHING;
        const bool in_r = e->right >= 0 && s->label[e->right] != NOTHING;
        if (in_l == in_r) continue;
        const int block = s->roofs[s->label[in_l ? e->left : e->right]].block;
        const int f0 = corner_of(c, e->v0, nr + block), f1 = corner_of(c, e->v1, nr + block);
        if (push_arrow(&ar, block, in_l ? f1 : f0, in_l ? f0 : f1) != 0) goto done;
    }
    if (emit_groups(b, &ar, c->xyz, describe_floor, s) != 0) goto done;
    rc = 0;
done:
    free(ar.a);
    free(parent);
    return rc;
}

// ── Finish ────────────────────────────────────────────────────────

// Drop corners in the middle of a straight edge, from all faces at once.
static int drop_flat_corners(v7_cs_outputs_t* o) {
    int rc = -1;
    int64_t* ends = (int64_t*)safe_malloc_array(2 * o->n_points + 1, sizeof(int64_t));
    bool* drop = (bool*)safe_malloc_array(o->n_points + 1, sizeof(bool));
    if (!ends || !drop) goto done;
    for (int pass = 0; pass < 100; pass++) {
        for (size_t v = 0; v < 2 * o->n_points; v++) ends[v] = -1;
        memset(drop, 1, o->n_points);
        for (size_t r = 0; r < o->n_rings; r++) {
            const v7_cs_ring_t g = o->rings[r];
            for (uint32_t i = 0; i < g.n; i++) {
                const uint32_t v = o->indices[g.first + i];
                const int64_t p = o->indices[g.first + (i + g.n - 1) % g.n], q = o->indices[g.first + (i + 1) % g.n];
                const int64_t lo = p < q ? p : q, hi = p < q ? q : p;
                if (g.n == 3) { drop[v] = false; continue; }
                if (ends[2 * v] < 0) { ends[2 * v] = lo; ends[2 * v + 1] = hi; }
                if (ends[2 * v] != lo || ends[2 * v + 1] != hi) drop[v] = false;
            }
        }
        size_t n_drop = 0;
        for (size_t v = 0; v < o->n_points; v++) {
            if (ends[2 * v] < 0 || !drop[v]) { drop[v] = false; continue; }
            const double *p = o->points + 3 * ends[2 * v], *q = o->points + 3 * ends[2 * v + 1], *m = o->points + 3 * v;
            double d[3], w[3];
            for (int k = 0; k < 3; k++) { d[k] = q[k] - p[k]; w[k] = m[k] - p[k]; }
            const double len2 = dot3(d, d), t = len2 > 0.0 ? dot3(w, d) / len2 : -1.0;
            for (int k = 0; k < 3; k++) w[k] -= t * d[k];
            // One of two neighbours at a time.
            if (t <= 0.0 || t >= 1.0 || dot3(w, w) > FLAT_M * FLAT_M ||
                ((size_t)ends[2 * v] < v && drop[ends[2 * v]]) || ((size_t)ends[2 * v + 1] < v && drop[ends[2 * v + 1]]))
                drop[v] = false;
            n_drop += drop[v];
        }
        // A ring must keep three corners.
        for (size_t r = 0; r < o->n_rings; r++) {
            const v7_cs_ring_t g = o->rings[r];
            uint32_t kept = 0;
            for (uint32_t i = 0; i < g.n; i++) kept += !drop[o->indices[g.first + i]];
            for (uint32_t i = 0; i < g.n && kept < 3; i++) {
                const uint32_t v = o->indices[g.first + i];
                if (drop[v]) { drop[v] = false; kept++; n_drop--; }
            }
        }
        if (n_drop == 0) break;
        for (size_t r = 0; r < o->n_rings; r++) {
            v7_cs_ring_t* g = &o->rings[r];
            uint32_t n = 0;
            for (uint32_t i = 0; i < g->n; i++) {
                const uint32_t v = o->indices[g->first + i];
                if (!drop[v]) o->indices[g->first + n++] = v;
            }
            g->n = n;
        }
    }
    rc = 0;
done:
    free(ends);
    free(drop);
    return rc;
}

// Remove repeats and there-and-back spikes from a ring.
static void tidy_ring(uint32_t* v, uint32_t* n) {
    for (bool again = true; again && *n > 0;) {
        again = false;
        for (uint32_t i = 0; i < *n && !again; i++) {
            const uint32_t prev = v[(i + *n - 1) % *n], next = v[(i + 1) % *n];
            // Dropping v[i] turns a spike a-b-a into a repeat a-a, dropped next.
            if (*n < 3 || v[i] == next || prev == next) {
                memmove(v + i, v + i + 1, (*n - i - 1) * sizeof(*v));
                (*n)--;
                again = true;
            }
        }
    }
}

// How far the edges at corner `gone` turn aside when it moves to corner `keep`.
static double weld_error(const v7_cs_outputs_t* o, uint32_t gone, uint32_t keep) {
    double worst = 0.0;
    const double *p = o->points + 3 * gone, *q = o->points + 3 * keep;
    for (size_t r = 0; r < o->n_rings; r++) {
        const v7_cs_ring_t g = o->rings[r];
        for (uint32_t i = 0; i < g.n; i++) {
            if (o->indices[g.first + i] != gone) continue;
            for (int side = 0; side < 2; side++) {
                const uint32_t next = o->indices[g.first + (i + (side ? 1 : g.n - 1)) % g.n];
                if (next == keep || next == gone) continue;
                double d[3], w[3];
                for (int k = 0; k < 3; k++) { d[k] = o->points[3 * next + (uint32_t)k] - p[k]; w[k] = q[k] - p[k]; }
                const double len2 = dot3(d, d), t = len2 > 0.0 ? dot3(w, d) / len2 : 0.0;
                for (int k = 0; k < 3; k++) w[k] -= t * d[k];
                worst = fmax(worst, dot3(w, w));
            }
        }
    }
    return worst;
}

// Join corners that are a few centimetres apart along an edge. Every face that
// uses the edge loses it, so the shape stays closed.
static void weld_corners(v7_cs_outputs_t* o) {
    for (size_t r = 0; r < o->n_rings; r++) {
        for (uint32_t i = 0; i < o->rings[r].n; i++) {
            const v7_cs_ring_t g = o->rings[r];
            const uint32_t a = o->indices[g.first + i], b = o->indices[g.first + (i + 1) % g.n];
            const double *p = o->points + 3 * a, *q = o->points + 3 * b;
            const double dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
            if (a == b || dx * dx + dy * dy + dz * dz >= WELD_M * WELD_M) continue;
            const double move_a = weld_error(o, a, b), move_b = weld_error(o, b, a);
            const bool keep_a = fabs(move_a - move_b) > 1e-9 ? move_b < move_a : a < b;
            const uint32_t keep = keep_a ? a : b, gone = keep_a ? b : a;
            for (size_t s = 0; s < o->n_rings; s++) {
                v7_cs_ring_t* h = &o->rings[s];
                bool hit = false;
                for (uint32_t k = 0; k < h->n; k++)
                    if (o->indices[h->first + k] == gone) { o->indices[h->first + k] = keep; hit = true; }
                if (hit) tidy_ring(o->indices + h->first, &h->n);
            }
            i = UINT32_MAX;   // start this ring again
        }
    }
}

// Corner m lies on edge a-b, strictly between its ends.
static bool on_edge(const double* a, const double* b, const double* m) {
    double d[3], w[3];
    for (int k = 0; k < 3; k++) { d[k] = b[k] - a[k]; w[k] = m[k] - a[k]; }
    const double len2 = dot3(d, d), t = len2 > 0.0 ? dot3(w, d) / len2 : 0.0;
    for (int k = 0; k < 3; k++) w[k] -= t * d[k];
    return t > 0.0 && t < 1.0 && dot3(w, w) < NO_WIDTH_M * NO_WIDTH_M;
}

// Put corner m on edge a-b of every ring that uses it.
static int split_edge(v7_cs_outputs_t* o, uint32_t a, uint32_t b, uint32_t m) {
    for (size_t r = 0; r < o->n_rings; r++) {
        for (uint32_t i = 0; i < o->rings[r].n; i++) {
            v7_cs_ring_t* g = &o->rings[r];
            const uint32_t *v = o->indices + g->first, p = v[i], q = v[(i + 1) % g->n];
            if (!((p == a && q == b) || (p == b && q == a))) continue;
            // The longer ring goes to the end of the list; finish() packs it.
            uint32_t* grown = (uint32_t*)safe_realloc_array(o->indices, o->n_indices + g->n + 1, sizeof(uint32_t));
            if (!grown) return -1;
            o->indices = grown;
            uint32_t* to = grown + o->n_indices;
            memcpy(to, grown + g->first, (i + 1) * sizeof(*to));
            to[i + 1] = m;
            memcpy(to + i + 2, grown + g->first + i + 1, (g->n - i - 1) * sizeof(*to));
            g->first = (uint32_t)o->n_indices;
            g->n++;
            o->n_indices += g->n;
            i++;
        }
    }
    return 0;
}

// A narrow wall can end up as a line: its corners are above each other. The
// faces beside it then get its corners, and it goes away.
static int drop_line_faces(v7_cs_outputs_t* o) {
    for (size_t f = 0; f < o->n_faces; f++) {
        v7_cs_ring_t* g = &o->rings[o->faces[f].first_ring];
        for (bool again = true; again && g->n >= 3;) {
            again = false;
            const uint32_t* v = o->indices + g->first;
            // Its longest edge holds all the other corners.
            uint32_t at = 0;
            double most = -1.0;
            for (uint32_t i = 0; i < g->n; i++) {
                const double *p = o->points + 3 * v[i], *q = o->points + 3 * v[(i + 1) % g->n];
                const double d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                if (dot3(d, d) > most) { most = dot3(d, d); at = i; }
            }
            const uint32_t a = v[at], b = v[(at + 1) % g->n];
            const uint32_t before = v[(at + g->n - 1) % g->n];
            bool line = before != b;
            for (uint32_t i = 0; i < g->n && line; i++)
                line = v[i] == a || v[i] == b || on_edge(o->points + 3 * a, o->points + 3 * b, o->points + 3 * v[i]);
            if (!line) break;
            // This makes a the tip of a spike, which goes away.
            if (split_edge(o, a, b, before) != 0) return -1;
            tidy_ring(o->indices + g->first, &g->n);
            again = true;
        }
    }
    return 0;
}

// Faces left with fewer than three corners had no width and go away.
static void drop_empty_faces(v7_cs_outputs_t* o) {
    size_t faces = 0;
    for (size_t f = 0; f < o->n_faces; f++) {
        v7_cs_face_t face = o->faces[f];
        if (o->rings[face.first_ring].n < 3) continue;
        uint32_t n = 1;
        for (uint32_t r = 1; r < face.n_rings; r++)
            if (o->rings[face.first_ring + r].n >= 3) o->rings[face.first_ring + n++] = o->rings[face.first_ring + r];
        for (uint32_t r = n; r < face.n_rings; r++) o->rings[face.first_ring + r].n = 0;
        face.n_rings = n;
        o->faces[faces++] = face;
    }
    o->n_faces = faces;
}

// Renumber the points in use, and measure and name the faces.
static int finish(const shape_t* s, const v7_cs_plane_t* planes, size_t n_planes, v7_cs_outputs_t* o) {
    weld_corners(o);
    if (drop_line_faces(o) != 0) return -1;
    drop_empty_faces(o);
    if (drop_flat_corners(o) != 0) return -1;
    int64_t* map = (int64_t*)safe_malloc_array(o->n_points + 1, sizeof(int64_t));
    bool* taken = (bool*)safe_calloc_array(n_planes + 1, sizeof(bool));
    uint32_t* packed = (uint32_t*)safe_malloc_array(o->n_indices + 1, sizeof(uint32_t));
    if (!map || !taken || !packed) { free(map); free(taken); free(packed); return -1; }
    for (size_t v = 0; v < o->n_points; v++) map[v] = -1;
    size_t n = 0;
    for (size_t r = 0; r < o->n_rings; r++)
        for (uint32_t i = 0; i < o->rings[r].n; i++) map[o->indices[o->rings[r].first + i]] = 0;
    for (size_t v = 0; v < o->n_points; v++) {
        if (map[v] < 0) continue;
        memmove(o->points + 3 * n, o->points + 3 * v, 3 * sizeof(double));
        map[v] = (int64_t)n++;
    }
    o->n_points = n;
    size_t m = 0;
    for (size_t r = 0; r < o->n_rings; r++) {
        const uint32_t first = o->rings[r].first;
        o->rings[r].first = (uint32_t)m;
        for (uint32_t i = 0; i < o->rings[r].n; i++) packed[m + i] = (uint32_t)map[o->indices[first + i]];
        m += o->rings[r].n;
    }
    free(o->indices);
    o->indices = packed;
    o->n_indices = m;

    uint32_t next_id = 0;
    for (size_t i = 0; i < n_planes; i++)
        if (planes[i].id >= next_id) next_id = planes[i].id + 1;
    for (size_t i = 0; i < o->n_faces; i++) {
        v7_cs_face_t* f = &o->faces[i];
        double area[3] = {0};
        const v7_cs_ring_t g = o->rings[f->first_ring];
        for (uint32_t r = 0; r < f->n_rings; r++) {
            const v7_cs_ring_t h = o->rings[f->first_ring + r];
            for (uint32_t k = 0; k < h.n; k++) {
                const double *p = o->points + 3 * o->indices[h.first + k], *q = o->points + 3 * o->indices[h.first + (k + 1) % h.n];
                area[0] += 0.5 * (p[1] * q[2] - p[2] * q[1]);
                area[1] += 0.5 * (p[2] * q[0] - p[0] * q[2]);
                area[2] += 0.5 * (p[0] * q[1] - p[1] * q[0]);
            }
        }
        // Joining corners can turn a very narrow wall.
        const double size = sqrt(dot3(area, area));
        if (f->kind == V7_CS_WALL && dot3(area, f->normal) < TURNED * size) {
            for (int k = 0; k < 3; k++) f->normal[k] = area[k] / size;
            f->d = -dot3(f->normal, o->points + 3 * o->indices[g.first]);
        }
        f->area_m2 = dot3(area, f->normal);
        for (uint32_t k = 0; k < g.n; k++)
            for (int c = 0; c < 3; c++) f->centroid[c] += o->points[3 * o->indices[g.first + k] + (size_t)c] / g.n;
        if (f->kind != V7_CS_WALL) continue;
        // A wall keeps the id of the detected wall it stands on.
        for (int k = 0; k < s->n_walls && f->source < 0; k++) {
            const wall_t* w = &s->walls[k];
            const double x = w->ax + 0.5 * w->len * w->tx, y = w->ay + 0.5 * w->len * w->ty;
            if (taken[w->source] || w->nx * f->normal[0] + w->ny * f->normal[1] < 0.98) continue;
            if (fabs(x * f->normal[0] + y * f->normal[1] + f->d) > 0.15) continue;
            const double at[3] = {x, y, 0.5 * (w->bottom[0][2] + w->bottom[1][2]) + 0.1};
            const frame_t fr = {{-f->normal[1], f->normal[0], 0}, {0, 0, 1}};
            if (ring_has(o, g, o->points, &fr, at)) { f->source = w->source; taken[w->source] = true; }
        }
        if (f->source >= 0) f->plane_id = planes[f->source].id;
    }
    // The largest face on a roof plane keeps the id, the others get new ones.
    for (int r = 0; r < s->n_roofs; r++) {
        if (s->roofs[r].source < 0) continue;     // a side of a round part
        size_t best = SIZE_MAX;
        for (size_t i = 0; i < o->n_faces; i++)
            if (o->faces[i].kind == V7_CS_ROOF && o->faces[i].source == s->roofs[r].source &&
                (best == SIZE_MAX || o->faces[i].area_m2 > o->faces[best].area_m2)) best = i;
        for (size_t i = 0; i < o->n_faces; i++) {
            if (o->faces[i].source != s->roofs[r].source) continue;
            if (i == best) o->faces[i].plane_id = s->roofs[r].plane->id;
            else o->faces[i].source = -1;
        }
    }
    for (size_t i = 0; i < o->n_faces; i++)
        if (o->faces[i].source < 0) o->faces[i].plane_id = next_id++;
    free(map);
    free(taken);
    return 0;
}

void v7_cs_outputs_free(v7_cs_outputs_t* o) {
    if (!o) return;
    free(o->points);
    free(o->indices);
    free(o->rings);
    free(o->faces);
    memset(o, 0, sizeof(*o));
}

int v7_cs_compute(const v7_cs_plane_t* planes, size_t n_planes,
                  const v7_cs_polygon_t* polygons, size_t n_polygons,
                  const double* points, const int* planes_of, size_t n_points, v7_cs_outputs_t* out) {
    return v7_cs_compute_round(planes, n_planes, polygons, n_polygons, points, planes_of, n_points, NULL, 0, NULL, out);
}

int v7_cs_compute_round(const v7_cs_plane_t* planes, size_t n_planes,
                        const v7_cs_polygon_t* polygons, size_t n_polygons,
                        const double* points, const int* planes_of, size_t n_points,
                        const v7_rp_part_t* parts, size_t n_parts,
                        thread_pool_t* pool, v7_cs_outputs_t* out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!planes || !n_planes || !polygons) n_polygons = 0;
    if (!n_polygons && !n_parts) return 0;
    size_t n_sides = 0;
    for (size_t k = 0; k < n_parts; k++) n_sides += (size_t)sides_of(&parts[k]);
    int rc = -1;
    shape_t s = {0};
    corners_t c = {0};
    mesh_t mesh = {0};
    v7_pc_edge_t* edges = NULL;
    int n_edges = 0;
    int* before = NULL;    // labels before the clean-up
    builder_t b = {.out = out};
    s.roofs = (roof_t*)safe_calloc_array(n_polygons + n_sides, sizeof(roof_t));
    s.walls = (wall_t*)safe_calloc_array(n_polygons + 1, sizeof(wall_t));
    if (!s.roofs || !s.walls) goto done;
    for (int walls = 0; walls < 2; walls++)
        for (size_t i = 0; i < n_polygons; i++) {
            size_t k = 0;
            while (k < n_planes && planes[k].id != polygons[i].plane_id) k++;
            if (k == n_planes || planes[k].rejected || planes[k].type == RG_PLANE_TYPE_GROUND ||
                planes[k].type == RG_PLANE_TYPE_OTHER || polygons[i].n_points < 3 || (planes[k].type == RG_PLANE_TYPE_WALL) != walls) continue;
            if (walls) add_wall(&s, (int)k, &polygons[i]);
            else if (add_roof(&s, planes, (int)k, &polygons[i]) != 0) goto done;
        }
    if (s.n_roofs == 0 && !n_parts) { rc = 0; goto done; }
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (int i = 0; i < s.n_roofs; i++)
        for (int k = 0; k < 2; k++) {
            lo[k] = fmin(lo[k], s.roofs[i].lo[k] - MARGIN_M);
            hi[k] = fmax(hi[k], s.roofs[i].hi[k] + MARGIN_M);
        }
    for (size_t i = 0; i < n_parts; i++)
        for (int k = 0; k < 2; k++) {
            const double at = k ? parts[i].cy : parts[i].cx, reach = parts[i].radius * corner_scale(&parts[i]) + MARGIN_M;
            lo[k] = fmin(lo[k], at - reach);
            hi[k] = fmax(hi[k], at + reach);
        }
    if (bin_points(&s, points, planes_of, n_points, lo, hi) != 0) goto done;
    drop_inner_walls(&s);
    drop_walls_at(&s, parts, n_parts);
    for (int r = 0; r < s.n_roofs; r++)
        for (int i = 0; i < s.roofs[r].n; i++) s.roofs[r].edge_wall[i] = wall_of_edge(&s, r, i);
    if (s.n_roofs && find_blocks(&s) != 0) goto done;
    for (int i = 0; i < s.n_roofs; i++)
        if (s.roofs[i].block == i) find_floor(&s, i, planes, n_planes);

    if (find_lines(&s) != 0 || v7_pc_init(&s.cells, lo[0], lo[1], hi[0], hi[1]) != 0) goto done;
    for (int i = 0; i < s.n_lines; i++)
        if (v7_pc_cut(&s.cells, s.lines[i]) != 0) goto done;
    // The border of the plan is made of lines too, for a roof that reaches it.
    for (int k = 0; k < 2; k++)
        if (add_line(&s, k == 0, k == 1, lo[k]) != 0 || add_line(&s, k == 0, k == 1, hi[k]) != 0) goto done;
    if (find_meetings(&s) != 0) goto done;
    if (label_cells(&s, pool) != 0 || v7_pc_edges(&s.cells, &edges, &n_edges) != 0) goto done;
    before = (int*)safe_malloc_array((size_t)s.cells.n_cells, sizeof(int));
    if (!before) goto done;
    memcpy(before, s.label, (size_t)s.cells.n_cells * sizeof(int));
    if (smooth_labels(&s, edges, n_edges) != 0) goto done;
    if (fill_unseen(&s, edges, n_edges) != 0 || smooth_labels(&s, edges, n_edges) != 0) goto done;
    if (merge_small(&s, edges, n_edges, 2) != 0 || smooth_labels(&s, edges, n_edges) != 0) goto done;
    for (int mode = 0; mode < 3; mode++)
        if (merge_small(&s, edges, n_edges, mode) != 0) goto done;
    if (restore_lost(&s, edges, n_edges, before) != 0) goto done;
    if (mesh_init(&s, edges, n_edges, &mesh) != 0 || straighten(&s, &mesh, NOTHING) != 0) goto done;
    for (int mode = 0; mode < 3; mode++)
        if (merge_small(&s, edges, n_edges, mode) != 0) goto done;
    join_blocks(&s, edges, n_edges);
    lower_floors(&s);
    mark_overhangs(&s);
    if (find_wedges(&s, &mesh) != 0) goto done;
    for (int r = 0; r < s.n_roofs; r++)
        if (straighten(&s, &mesh, r) != 0) goto done;
    if (drop_small_overhangs(&s, &mesh) != 0) goto done;
    if (n_parts) {
        if (add_round_parts(&s, parts, n_parts) != 0) goto done;
        free(edges);
        edges = NULL;
        if (v7_pc_edges(&s.cells, &edges, &n_edges) != 0) goto done;
    }
    if (split_crossings(&s, edges, n_edges) != 0) goto done;
    free(edges);
    edges = NULL;
    if (v7_pc_edges(&s.cells, &edges, &n_edges) != 0) goto done;
    if (build_corners(&s, edges, n_edges, &c) != 0) goto done;
    if (build_faces(&s, edges, n_edges, &c, &b) != 0) goto done;
    out->points = c.xyz;
    out->n_points = (size_t)c.n;
    c.xyz = NULL;
    rc = finish(&s, planes, n_planes, out);
done:
    for (int i = 0; s.roofs && i < s.n_roofs; i++) { free(s.roofs[i].u); free(s.roofs[i].v); free(s.roofs[i].edge_wall); }
    free(s.roofs);
    free(s.walls);
    free(s.lines);
    free(before);
    free(s.lowest);
    free(s.top_point);
    free(s.top_roof);
    free(s.meetings);
    free(s.unseen);
    free(s.body);
    free(s.eave);
    free(s.label);
    free(s.over);
    v7_pc_free(&s.cells);
    mesh_free(&mesh);
    free(edges);
    free(c.levels);
    free(c.xyz);
    free(c.solid);
    if (rc != 0) v7_cs_outputs_free(out);
    return rc;
}
