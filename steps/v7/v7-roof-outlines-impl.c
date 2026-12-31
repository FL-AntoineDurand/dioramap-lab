// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-roof-outlines — algorithm impl. See the header for the method.

#include "v7-roof-outlines-impl.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "v3/safe_alloc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define WHEEL_M        0.75    // radius of the wheel that rolls around the points
#define MIN_POINTS     12      // on a roof
#define MIN_AREA_M2    0.3     // of an outline
#define STRAY_SIDES    6       // eighths of a turn in which a stray point has something else nearer than its own roof
#define STRAY_GAP_M    0.5     // and how far it is from its own roof at least
#define SAMPLE_M       0.15    // along the contour
#define MAX_SAMPLES    1200    // a longer contour gets wider steps
#define DOUBT_M        0.05    // the edge counts less the further the first thing beyond it is
#define BEYOND_M       0.35    // how far beyond the edge something must be seen
#define TOWER_GAP_M    0.6     // the edge this close to a tower is hidden by it
#define LAID_M         0.45    // between points laid on a bare place
#define CARRY_M        4.0     // furthest that a roof goes on over a bare place beside it
#define CARRY_LAID_M   0.3     // between points laid there
#define EDGE_M         0.3     // from there to the first thing seen, at least
#define EDGE_SURE      0.1     // how much the edge of such a place counts
#define LIMIT_M        1.0     // a side seen over this length is not crossed
#define LIMIT_SLACK_M  0.2     // by more than this
#define MAX_LAID       40000.0 // points at most, further apart on a very large roof
#define NEAR_M         0.4     // the contour counts this close to a point of the roof
#define BESIDE_M       15.0    // points this far from a roof are looked at: beams slant under it
#define UNDER_M        0.02    // a point this far under the plane of a roof: its beam went through it
#define TREE_M         0.3     // plants this far above it hang over the roof
#define TOWER_EDGE_M   0.1     // points this far outside a tower are still on it
#define MIN_SEEN_M     0.5     // shortest piece of edge that counts, and shortest seen part of a side over a gap
#define SIGMA_M        0.10    // expected distance between a side and the contour
#define SIDE_COST      3.0     // of one more side
#define FREE_COST      3.0     // extra when it runs neither along nor across the slope
#define MIN_SIDE_M     0.35    // shortest side
#define REACH_M        1.2     // furthest corner from the contour, plus what is hidden there
#define OUTER_PART     0.95    // a side lies further out than this part of its contour
#define APART_M        0.75    // points of a plane this far outside a roof are not on that roof
#define MIN_NEXT_M2    4.0     // a further roof on the same plane

typedef struct vec { double x, y; } vec_t;

static double dot(vec_t a, vec_t b) { return a.x * b.x + a.y * b.y; }
static vec_t  sub(vec_t a, vec_t b) { return (vec_t){a.x - b.x, a.y - b.y}; }
static double dist(vec_t a, vec_t b) { return hypot(a.x - b.x, a.y - b.y); }

// ── Points by place ───────────────────────────────────────────────

int v7_ro_scan_init(v7_ro_scan_t* s, const double* xy, const int* owner, size_t n) {
    memset(s, 0, sizeof(*s));
    s->xy = xy;
    s->owner = owner;
    s->n = n;
    if (n == 0) return 0;
    double x1 = -INFINITY, y1 = -INFINITY;
    s->x0 = s->y0 = INFINITY;
    for (size_t i = 0; i < n; i++) {
        s->x0 = fmin(s->x0, xy[2 * i]); x1 = fmax(x1, xy[2 * i]);
        s->y0 = fmin(s->y0, xy[2 * i + 1]); y1 = fmax(y1, xy[2 * i + 1]);
    }
    s->cell = fmax(WHEEL_M, fmax(x1 - s->x0, y1 - s->y0) / 2000.0);
    s->nx = (int)((x1 - s->x0) / s->cell) + 1;
    s->ny = (int)((y1 - s->y0) / s->cell) + 1;
    const size_t cells = (size_t)s->nx * (size_t)s->ny;
    s->start = (uint32_t*)safe_calloc_array(cells + 2, sizeof(uint32_t));
    s->idx = (uint32_t*)safe_malloc_array(n, sizeof(uint32_t));
    if (!s->start || !s->idx) { v7_ro_scan_free(s); return -1; }
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < n; i++) {
            const size_t c = (size_t)((xy[2 * i + 1] - s->y0) / s->cell) * (size_t)s->nx + (size_t)((xy[2 * i] - s->x0) / s->cell);
            if (pass) s->idx[s->start[c + 1]++] = (uint32_t)i;
            else      s->start[c + 2]++;
        }
        if (!pass) for (size_t c = 2; c < cells + 2; c++) s->start[c] += s->start[c - 1];
    }
    return 0;
}

void v7_ro_scan_free(v7_ro_scan_t* s) {
    free(s->start);
    free(s->idx);
    free(s->held_xy);
    free(s->held_owner);
    memset(s, 0, sizeof(*s));
}

// Cells that a square of half size r around p touches.
typedef struct span { int x0, x1, y0, y1; } span_t;
static span_t cells_near(const v7_ro_scan_t* s, vec_t p, double r) {
    const double k = 1.0 / s->cell;
    span_t c = {(int)floor((p.x - r - s->x0) * k), (int)floor((p.x + r - s->x0) * k),
                (int)floor((p.y - r - s->y0) * k), (int)floor((p.y + r - s->y0) * k)};
    if (c.x0 < 0) c.x0 = 0;
    if (c.y0 < 0) c.y0 = 0;
    if (c.x1 >= s->nx) c.x1 = s->nx - 1;
    if (c.y1 >= s->ny) c.y1 = s->ny - 1;
    return c;
}

int v7_ro_scan_at_roof(v7_ro_scan_t* s, const v7_ro_scan_t* scan, const v7_ro_beams_t* beams, const double plane[4],
                       const double* xy, size_t n, int own) {
    memset(s, 0, sizeof(*s));
    if (n == 0 || scan->n == 0) return 0;
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (size_t i = 0; i < n; i++) {
        x0 = fmin(x0, xy[2 * i]); x1 = fmax(x1, xy[2 * i]);
        y0 = fmin(y0, xy[2 * i + 1]); y1 = fmax(y1, xy[2 * i + 1]);
    }
    const vec_t mid = {0.5 * (x0 + x1), 0.5 * (y0 + y1)};
    const span_t c = cells_near(scan, mid, 0.5 * fmax(x1 - x0, y1 - y0) + BESIDE_M);
    size_t room = 0, m = 0;
    for (int y = c.y0; y <= c.y1; y++)
        if (c.x0 <= c.x1) room += scan->start[(size_t)y * (size_t)scan->nx + (size_t)c.x1 + 1] - scan->start[(size_t)y * (size_t)scan->nx + (size_t)c.x0];
    double* at = (double*)safe_malloc_array(room + 1, 2 * sizeof(double));
    int* owner = (int*)safe_malloc_array(room + 1, sizeof(int));
    if (!at || !owner) { free(at); free(owner); return -1; }
    const double up = plane[2] < 0.0 ? -1.0 : 1.0;
    for (int y = c.y0; y <= c.y1 && c.x0 <= c.x1; y++)
        for (uint32_t i = scan->start[(size_t)y * (size_t)scan->nx + (size_t)c.x0]; i < scan->start[(size_t)y * (size_t)scan->nx + (size_t)c.x1 + 1]; i++) {
            const uint32_t j = scan->idx[i];
            double px = scan->xy[2 * j], py = scan->xy[2 * j + 1];
            if (px < x0 - BESIDE_M || px > x1 + BESIDE_M || py < y0 - BESIDE_M || py > y1 + BESIDE_M) continue;
            if (j < beams->n && scan->owner[j] != own) {
                const double above = up * (plane[0] * px + plane[1] * py + plane[2] * beams->xyz[3 * (size_t)j + 2] + plane[3]);
                if (above > TREE_M && beams->cls && beams->cls[j] >= 3 && beams->cls[j] <= 5) continue;
                const float* b = beams->dir ? beams->dir + 3 * (size_t)j : NULL;
                const double fall = b ? up * (plane[0] * b[0] + plane[1] * b[1] + plane[2] * b[2]) : 0.0;
                if (above < -UNDER_M && fabs(fall) > 0.1) {
                    px -= above / fall * b[0];
                    py -= above / fall * b[1];
                }
            }
            at[2 * m] = px;
            at[2 * m + 1] = py;
            owner[m++] = scan->owner[j];
        }
    const int rc = v7_ro_scan_init(s, at, owner, m);
    if (rc != 0) { free(at); free(owner); return rc; }
    s->held_xy = at;
    s->held_owner = owner;
    s->house = scan->house;
    s->n_house = scan->n_house;
    return 0;
}

// What a roof is drawn against: the scan, and the towers that hide parts of it.
typedef struct around {
    const v7_ro_scan_t* scan;       // may be NULL
    int                 own;
    const v7_ro_disc_t* hidden;
    size_t              n_hidden;
} around_t;

// Is p on a tower, or within `gap` of one?
static bool in_tower(const around_t* w, vec_t p, double gap) {
    for (size_t k = 0; k < w->n_hidden; k++)
        if (hypot(p.x - w->hidden[k].x, p.y - w->hidden[k].y) < w->hidden[k].r + gap) return true;
    return false;
}

// Is there a point of something else within r of p? What is on a tower does not
// count: it hides the roof.
static bool seen_near(const around_t* w, vec_t p, double r) {
    const v7_ro_scan_t* s = w->scan;
    const span_t c = cells_near(s, p, r);
    for (int y = c.y0; y <= c.y1; y++)
        for (int x = c.x0; x <= c.x1; x++) {
            const size_t k = (size_t)y * (size_t)s->nx + (size_t)x;
            for (uint32_t i = s->start[k]; i < s->start[k + 1]; i++) {
                const uint32_t j = s->idx[i];
                const vec_t q = {s->xy[2 * j], s->xy[2 * j + 1]};
                if (s->owner[j] != w->own && dist(q, p) < r && !in_tower(w, q, TOWER_EDGE_M)) return true;
            }
        }
    return false;
}

// Distance from p to the nearest point of something else on the side of `out`
// (unit), or r when there is none within r.
static double seen_beyond(const v7_ro_scan_t* s, vec_t p, vec_t out, double r, int own) {
    if (s->n == 0) return r;
    double least = r;
    const span_t c = cells_near(s, p, r);
    for (int y = c.y0; y <= c.y1; y++)
        for (int x = c.x0; x <= c.x1; x++) {
            const size_t k = (size_t)y * (size_t)s->nx + (size_t)x;
            for (uint32_t i = s->start[k]; i < s->start[k + 1]; i++) {
                const uint32_t j = s->idx[i];
                const vec_t v = {s->xy[2 * j] - p.x, s->xy[2 * j + 1] - p.y};
                const double d = hypot(v.x, v.y);
                if (s->owner[j] != own && d < least && dot(v, out) > 0.5 * d) least = d;
            }
        }
    return least;
}

// Does the point p of the roof `own` stand among points of something else: are
// they all around it, nearer than any other point of its roof? One such point
// would pull the contour out to it.
static bool is_stray(const v7_ro_scan_t* s, vec_t p, int own) {
    const span_t c = cells_near(s, p, WHEEL_M);
    double mine = WHEEL_M, near[8];     // nearest point of something else in each eighth of a turn
    for (int k = 0; k < 8; k++) near[k] = INFINITY;
    for (int y = c.y0; y <= c.y1; y++)
        for (int x = c.x0; x <= c.x1; x++) {
            const size_t k = (size_t)y * (size_t)s->nx + (size_t)x;
            for (uint32_t i = s->start[k]; i < s->start[k + 1]; i++) {
                const uint32_t j = s->idx[i];
                const vec_t v = {s->xy[2 * j] - p.x, s->xy[2 * j + 1] - p.y};
                const double d = hypot(v.x, v.y);
                if (d < 1e-6) continue;
                if (s->owner[j] == own) { mine = fmin(mine, d); continue; }
                const int q = (int)floor((atan2(v.y, v.x) + M_PI) / (0.25 * M_PI)) & 7;
                near[q] = fmin(near[q], d);
            }
        }
    int seen = 0;
    for (int k = 0; k < 8; k++) seen += near[k] < mine;
    return mine > STRAY_GAP_M && seen >= STRAY_SIDES;
}

// ── Contour ───────────────────────────────────────────────────────

// Next point that the wheel touches when it turns counter-clockwise around p.
// Its hub is at *hub, and moves along. -1 when p stands alone.
static int roll(const v7_ro_scan_t* s, int p, vec_t* hub) {
    const vec_t at = {s->xy[2 * p], s->xy[2 * p + 1]};
    const double from = atan2(hub->y - at.y, hub->x - at.x);
    const span_t c = cells_near(s, at, 2.0 * WHEEL_M);
    int best = -1;
    double least = INFINITY;
    vec_t to = *hub;
    for (int y = c.y0; y <= c.y1; y++)
        for (int x = c.x0; x <= c.x1; x++) {
            const size_t k = (size_t)y * (size_t)s->nx + (size_t)x;
            for (uint32_t i = s->start[k]; i < s->start[k + 1]; i++) {
                const int q = (int)s->idx[i];
                const vec_t d = {s->xy[2 * q] - at.x, s->xy[2 * q + 1] - at.y};
                const double len = hypot(d.x, d.y);
                // Two points exactly a wheel apart: it slips through. If it stopped, it
                // would touch both from both sides, and roll to and fro for ever.
                if (len < 1e-6 || len > 2.0 * WHEEL_M - 1e-6) continue;
                const double h = sqrt(fmax(0.0, WHEEL_M * WHEEL_M - 0.25 * len * len)) / len;
                const vec_t e = {0.5 * d.x + h * d.y, 0.5 * d.y - h * d.x};   // hub from p, touching both
                double turn = atan2(e.y, e.x) - from;
                while (turn < -1e-9) turn += 2.0 * M_PI;
                if (turn < least) { least = turn; best = q; to = (vec_t){at.x + e.x, at.y + e.y}; }
            }
        }
    if (best >= 0) *hub = to;
    return best;
}

static double ring_area(const vec_t* p, int n) {
    double a = 0.0;
    for (int i = 0; i < n; i++) {
        const vec_t u = sub(p[i], p[0]), v = sub(p[(i + 1) % n], p[0]);
        a += u.x * v.y - v.x * u.y;
    }
    return 0.5 * a;
}

// The largest ring that the wheel makes, counter-clockwise. *out has room for
// 4 n + 4 points, and room to work in as much again. id says which point each
// one is. Returns its length, 0 for none, -1 when out of memory.
static int contour(const v7_ro_scan_t* s, vec_t* out, int* id) {
    const int n = (int)s->n, most = 4 * n + 4;
    int* path = (int*)safe_malloc_array((size_t)most, sizeof(int));
    int* place = (int*)safe_malloc_array((size_t)n + 1, sizeof(int));    // of a point in the path, or -1
    bool* done = (bool*)safe_calloc_array((size_t)n + 1, sizeof(bool));
    int found = 0;
    if (!path || !place || !done) { found = -1; goto end; }
    vec_t* ring = out + most;
    double best = 0.0;
    for (int i = 0; i < n; i++) place[i] = -1;
    for (;;) {
        // From the lowest point that no wheel has touched or gone around.
        int first = -1;
        for (int i = 0; i < n; i++)
            if (!done[i] && (first < 0 || s->xy[2 * i + 1] < s->xy[2 * first + 1])) first = i;
        if (first < 0) break;
        vec_t hub = {s->xy[2 * first], s->xy[2 * first + 1] - WHEEL_M};
        int len = 0, p = first, second = -1;
        double x0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
        for (int step = 0; step < most; step++) {
            done[p] = true;
            x0 = fmin(x0, s->xy[2 * p]); x1 = fmax(x1, s->xy[2 * p]); y1 = fmax(y1, s->xy[2 * p + 1]);
            // Been here before: what lies between is a ring of its own.
            if (place[p] >= 0) {
                const int a = place[p], m = len - a;
                for (int k = 0; k < m; k++) ring[k] = (vec_t){s->xy[2 * path[a + k]], s->xy[2 * path[a + k] + 1]};
                const double area = ring_area(ring, m);
                if (m >= 3 && area > best) {
                    best = area;
                    found = m;
                    memcpy(out, ring, (size_t)m * sizeof(*out));
                    memcpy(id, path + a, (size_t)m * sizeof(*id));
                }
                for (int k = a + 1; k < len; k++) place[path[k]] = -1;
                len = a;
            }
            place[p] = len;
            path[len++] = p;
            const int q = roll(s, p, &hub);
            if (q < 0) break;
            if (p == first && second >= 0 && q == second) break;
            if (second < 0) second = q;
            p = q;
        }
        for (int k = 0; k < len; k++) place[path[k]] = -1;
        // The rest of this group: anything in its box is inside it, or too small to matter.
        for (int i = 0; i < n; i++)
            if (s->xy[2 * i] >= x0 && s->xy[2 * i] <= x1 && s->xy[2 * i + 1] <= y1) done[i] = true;
    }
end:
    free(path);
    free(place);
    free(done);
    return found;
}

// ── Sides ─────────────────────────────────────────────────────────

typedef struct side {
    vec_t  dir, out;            // unit, out points away from the roof
    double off;                 // the line: out . p = off
    vec_t  a, b;                // first and last point of its contour
    double hid0, hid1;          // hidden length before and after it
    int    from, to;            // samples from .. to
} side_t;

typedef struct sums { double n, x, y, xx, yy, xy; } sums_t;

// Best sides for the samples p[0..n], where p[n] = p[0]. gap[i] is the hidden
// length after sample i, sure[i] how much it counts. Returns the number of sides, or -1. Their directions
// are in ang[], their samples in from[] and to[].
static int divide(const vec_t* p, const double* gap, const double* sure, int n, double h, double slope,
                  int* from, int* to, double* ang, double* total) {
    int made = -1;
    sums_t* s = (sums_t*)safe_calloc_array((size_t)n + 2, sizeof(*s));
    double* seen = (double*)safe_calloc_array((size_t)n + 1, 3 * sizeof(double));
    int* back = (int*)safe_malloc_array((size_t)n + 1, sizeof(int));
    if (!s || !seen || !back) goto done;
    double *cost = seen + n + 1, *dir = cost + n + 1;
    int* gaps = to;             // gaps before sample i, until the sides are known
    gaps[0] = 0;
    for (int i = 0; i <= n; i++) {
        const vec_t q = sub(p[i], p[0]);
        const double w = sure[i % n];
        s[i + 1] = (sums_t){s[i].n + w, s[i].x + w * q.x, s[i].y + w * q.y, s[i].xx + w * q.x * q.x, s[i].yy + w * q.y * q.y, s[i].xy + w * q.x * q.y};
        if (i < n) {
            seen[i + 1] = seen[i] + (gap[i] > 0.0 ? 0.0 : h);
            gaps[i + 1] = gaps[i] + (gap[i] > 0.0);
        }
        cost[i] = INFINITY;
    }
    cost[0] = 0.0;
    const double weight = h / (SIGMA_M * SIGMA_M), cs = cos(slope), sn = sin(slope);
    for (int j = 1; j <= n; j++) {
        for (int i = 0; i < j; i++) {
            if (!(cost[i] + SIDE_COST < cost[j])) continue;
            const vec_t c = sub(p[j], p[i]);
            const double len = hypot(c.x, c.y);
            if (len < MIN_SIDE_M || (gaps[j] > gaps[i] && seen[j] - seen[i] < MIN_SEEN_M)) continue;
            const double m = s[j + 1].n - s[i].n, mx = (s[j + 1].x - s[i].x) / m, my = (s[j + 1].y - s[i].y) / m;
            const double xx = s[j + 1].xx - s[i].xx - m * mx * mx, yy = s[j + 1].yy - s[i].yy - m * my * my;
            const double xy = s[j + 1].xy - s[i].xy - m * mx * my;
            // Squared distances to the best line, and to the ones along and across the slope.
            const double line[3] = {
                0.5 * (xx + yy) - hypot(0.5 * (xx - yy), xy),
                sn * sn * xx + cs * cs * yy - 2.0 * sn * cs * xy,
                cs * cs * xx + sn * sn * yy + 2.0 * sn * cs * xy};
            const double angle[3] = {0.5 * atan2(2.0 * xy, xx - yy), slope, slope + 0.5 * M_PI};
            int k = 0;
            double least = INFINITY;
            for (int a = 0; a < 3; a++) {
                const double v = weight * fmax(0.0, line[a]) + (a ? 0.0 : FREE_COST);
                if (v < least) { least = v; k = a; }
            }
            if (fabs(cos(angle[k]) * c.x + sin(angle[k]) * c.y) < 0.6 * len) continue;   // a side runs the way of its contour
            if (cost[i] + least + SIDE_COST < cost[j]) { cost[j] = cost[i] + least + SIDE_COST; back[j] = i; dir[j] = angle[k]; }
        }
        if (gap[j - 1] > 0.0 && cost[j - 1] < cost[j]) { cost[j] = cost[j - 1]; back[j] = -1; }   // no side over a gap
    }
    *total = cost[n];
    if (cost[n] < INFINITY) {
        made = 0;
        for (int j = n; j > 0;) {
            if (back[j] < 0) { j--; continue; }
            from[made] = back[j]; to[made] = j; ang[made++] = dir[j];
            j = back[j];
        }
        for (int a = 0, b = made - 1; a < b; a++, b--) {
            int t = from[a]; from[a] = from[b]; from[b] = t;
            t = to[a]; to[a] = to[b]; to[b] = t;
            const double d = ang[a]; ang[a] = ang[b]; ang[b] = d;
        }
    } else made = 0;
done:
    free(s);
    free(seen);
    free(back);
    return made;
}

static int cmp_double(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

// Put the line of a side near the outer end of its samples.
static void place_side(side_t* a, const vec_t* p, int n, double* buf) {
    int m = 0;
    for (int i = a->from; i <= a->to; i++) buf[m++] = dot(p[i % n], a->out);
    qsort(buf, (size_t)m, sizeof(double), cmp_double);
    a->off = buf[(int)(OUTER_PART * (m - 1))];
}

static bool cross(vec_t a, vec_t b, vec_t c, vec_t d) {
    const vec_t u = sub(b, a), v = sub(d, c);
    const double k = u.x * v.y - u.y * v.x;
    if (fabs(k) < 1e-12) return false;
    const vec_t w = sub(c, a);
    const double s = (w.x * v.y - w.y * v.x) / k, t = (w.x * u.y - w.y * u.x) / k;
    return s > 0.0 && s < 1.0 && t > 0.0 && t < 1.0;
}

// Where an outline crosses itself, keep the larger loop.
static int untangle(vec_t* p, int n, vec_t* buf) {
    for (int i = 0; i + 2 < n; i++)
        for (int j = i + 2; j < n; j++) {
            if (i == 0 && j == n - 1) continue;
            const vec_t a = p[i], b = p[i + 1], c = p[j], d = p[(j + 1) % n];
            if (!cross(a, b, c, d)) continue;
            const vec_t u = sub(b, a), v = sub(d, c), w = sub(c, a);
            const double s = (w.x * v.y - w.y * v.x) / (u.x * v.y - u.y * v.x);
            const vec_t x = {a.x + s * u.x, a.y + s * u.y};
            int m = 0, k = 0;
            buf[m++] = x;
            for (int q = i + 1; q <= j; q++) buf[m++] = p[q];
            const double inner = ring_area(buf, m);
            vec_t* rest = buf + m;
            for (int q = 0; q <= i; q++) rest[k++] = p[q];
            rest[k++] = x;
            for (int q = j + 1; q < n; q++) rest[k++] = p[q];
            const bool in = inner > ring_area(rest, k);
            n = in ? m : k;
            memmove(p, in ? buf : rest, (size_t)n * sizeof(*p));
            i = -1;
            break;
        }
    return n;
}

// Two sides run opposite ways and nothing shows the end between them. The roof
// has a point there at least as far as its own go: the end is a side across,
// just beyond them. own holds the n_own points of the roof.
static void close_end(const side_t* a, const side_t* b, const vec_t* own, size_t n_own, vec_t out[2]) {
    const vec_t d = sub(a->dir, b->dir);
    const double len = hypot(d.x, d.y);
    const vec_t u = {d.x / len, d.y / len};
    double far[3] = {-INFINITY, -INFINITY, -INFINITY};      // the furthest two may be strays
    for (size_t i = 0; i < n_own; i++) {
        if (dot(own[i], a->out) > a->off + SIGMA_M || dot(own[i], b->out) > b->off + SIGMA_M) continue;
        double t = dot(own[i], u);
        for (int k = 0; k < 3; k++)
            if (t > far[k]) { const double v = far[k]; far[k] = t; t = v; }
    }
    const double end = fmax(far[2], fmax(dot(a->b, u), dot(b->a, u)));
    const side_t* s[2] = {a, b};
    for (int k = 0; k < 2; k++) {
        const double t = (end - s[k]->off * dot(s[k]->out, u)) / dot(s[k]->dir, u);
        out[k] = (vec_t){s[k]->off * s[k]->out.x + t * s[k]->dir.x, s[k]->off * s[k]->out.y + t * s[k]->dir.y};
    }
}

// Corners from the sides. p has n samples, own the n_own points of the roof.
// Returns how many; out has room for 2 per side.
static int meet(side_t* g, int n_sides, const vec_t* p, int n, const vec_t* own, size_t n_own, double* buf, vec_t* out) {
    // Two sides in one line are one side.
    for (int k = 0; n_sides > 3 && k < n_sides;) {
        const int l = (k + n_sides - 1) % n_sides;
        side_t *a = &g[l], *b = &g[k];
        if (dot(a->dir, b->dir) < 0.995 || fabs(a->off - b->off) > 1.5 * SIGMA_M) { k++; continue; }
        side_t s = a->to - a->from >= b->to - b->from ? *a : *b;
        s.from = a->from;
        s.to = b->to < a->from ? b->to + n : b->to;
        s.a = a->a; s.hid0 = a->hid0;
        s.b = b->b; s.hid1 = b->hid1;
        place_side(&s, p, n, buf);
        *a = s;
        memmove(&g[k], &g[k + 1], (size_t)(n_sides - k - 1) * sizeof(*g));
        n_sides--;
    }
    int m = 0;
    for (int k = 0; k < n_sides; k++) {
        const side_t *a = &g[(k + n_sides - 1) % n_sides], *b = &g[k];
        const double c = a->out.x * b->out.y - a->out.y * b->out.x;
        if (fabs(c) > 0.25) {
            const vec_t x = {(a->off * b->out.y - b->off * a->out.y) / c, (a->out.x * b->off - b->out.x * a->off) / c};
            if (dist(x, a->b) < REACH_M + fmax(a->hid1, b->hid0)) { out[m++] = x; continue; }
        }
        if (dot(a->dir, b->dir) < -0.5 && fmax(a->hid1, b->hid0) > 0.0) {
            close_end(a, b, own, n_own, &out[m]);
            m += 2;
            continue;
        }
        const double da = a->off - dot(a->b, a->out), db = b->off - dot(a->b, b->out);
        out[m++] = (vec_t){a->b.x + da * a->out.x, a->b.y + da * a->out.y};
        out[m++] = (vec_t){a->b.x + db * b->out.x, a->b.y + db * b->out.y};
    }
    return m;
}

// Direction of the smallest rectangle around the points.
static double box_angle(const vec_t* p, int n) {
    double best = 0.0, least = INFINITY;
    for (int pass = 0; pass < 2; pass++) {
        const double mid = best, step = (pass ? 0.05 : 1.0) * M_PI / 180.0;
        for (int k = pass ? -20 : 0; k <= (pass ? 20 : 89); k++) {
            const double a = mid + k * step, c = cos(a), s = sin(a);
            double u0 = INFINITY, u1 = -INFINITY, v0 = INFINITY, v1 = -INFINITY;
            for (int i = 0; i < n; i++) {
                const double u = c * p[i].x + s * p[i].y, v = c * p[i].y - s * p[i].x;
                u0 = fmin(u0, u); u1 = fmax(u1, u); v0 = fmin(v0, v); v1 = fmax(v1, v);
            }
            if ((u1 - u0) * (v1 - v0) < least) { least = (u1 - u0) * (v1 - v0); best = a; }
        }
    }
    return best;
}

// Forget seen pieces of fewer than `shortest` samples.
static void drop_short(bool* see, int n, int shortest) {
    int first = -1;
    for (int i = 0; i < n && first < 0; i++) if (!see[i]) first = i;
    if (first < 0) return;
    for (int i = 1, run = 0; i <= n; i++) {
        const int k = (first + i) % n;
        if (see[k]) { run++; continue; }
        for (int j = 1; run < shortest && j <= run; j++) see[(k - j + n) % n] = false;
        run = 0;
    }
}

// Leave out the samples that show no edge. Returns how many are left; gap[i]
// is the hidden length after the i-th of them. see[] is false where the contour
// is known to be no edge, laid[] true along a place that the roof was carried over.
static int keep_seen(vec_t* p, double* gap, double* sure, int n, double h, const around_t* w, bool* see, const bool* laid) {
    int first = -1, m = 0;
    for (int i = 0; i < n; i++) {
        const vec_t d = sub(p[(i + 1) % n], p[(i + n - 1) % n]);
        const double len = fmax(hypot(d.x, d.y), 1e-9);
const double far = 2.0 * BEYOND_M, d_seen = w->scan ? seen_beyond(w->scan, p[i], (vec_t){d.y / len, -d.x / len}, far, w->own) : 0.0;
        if (d_seen >= far) see[i] = false;
        const double more = fmax(0.0, d_seen - BEYOND_M) / DOUBT_M;
        sure[i] = (laid[i] ? EDGE_SURE : 1.0) / (1.0 + more * more);
        if (in_tower(w, p[i], TOWER_GAP_M)) see[i] = false;
        if (!see[i]) first = i;
    }
    // A stray point in a bare patch makes a very short piece.
    drop_short(see, n, (int)lround(MIN_SEEN_M / h));
    first = -1;
    for (int i = 0; i < n; i++) if (!see[i]) first = i;
    for (int i = 0; i < n; i++) m += see[i];
    if (m * h < 2.0) { m = n; first = -1; }
    for (int i = 0, k = -1; i < n; i++) {
        if (first < 0) { gap[i] = 0.0; continue; }
        if (!see[i]) { if (k >= 0) gap[k] += h; continue; }
        p[++k] = p[i];
        sure[k] = sure[i];
        gap[k] = 0.0;
        if (k == m - 1) {      // up to the first one
            int lead = 0;
            while (!see[lead]) lead++;
            gap[k] = (n - 1 - i + lead) * h;
            break;
        }
    }
    return m;
}

// ── One roof ──────────────────────────────────────────────────────

static int cmp_vec(const void* a, const void* b) {
    const vec_t *p = (const vec_t*)a, *q = (const vec_t*)b;
    return p->x != q->x ? (p->x > q->x) - (p->x < q->x) : (p->y > q->y) - (p->y < q->y);
}

// Convex hull of n points, counter-clockwise. The caller frees it. Returns its
// length, or -1 when out of memory.
static int hull_of(const vec_t* p, size_t n, vec_t** out) {
    vec_t* q = (vec_t*)safe_malloc_array(n + 1, sizeof(*q));
    vec_t* hull = *out = (vec_t*)safe_malloc_array(2 * n + 2, sizeof(*hull));
    if (!q || !hull) { free(q); return -1; }
    memcpy(q, p, n * sizeof(*q));
    qsort(q, n, sizeof(*q), cmp_vec);
    size_t h = 0;
    for (int half = 0; half < 2; half++) {
        const size_t base = h;
        for (size_t i = 0; i < n; i++) {
            const vec_t v = q[half ? n - 1 - i : i];
            while (h >= base + 2) {
                const vec_t a = sub(hull[h - 1], hull[h - 2]), b = sub(v, hull[h - 2]);
                if (a.x * b.y - a.y * b.x > 0.0) break;
                h--;
            }
            hull[h++] = v;
        }
        h--;                    // the last one starts the other half
    }
    free(q);
    return (int)h;
}

// Where a line at height y runs through a convex ring.
static bool across(const vec_t* hull, int h, double y, double* x0, double* x1) {
    *x0 = INFINITY; *x1 = -INFINITY;
    for (int i = 0; i < h; i++) {
        const vec_t a = hull[i], b = hull[(i + 1) % h];
        if ((a.y > y) == (b.y > y)) continue;
        const double x = a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x);
        *x0 = fmin(*x0, x); *x1 = fmax(*x1, x);
    }
    return *x0 < *x1;
}

// Where the laser saw nothing at all between points of one roof, or a tower
// hides it, the roof may go on. Lay points there, at most `room`, so that the contour takes the bare
// place in. Returns how many.
static int lay_bare(const vec_t* hull, int h, const around_t* w, double step, vec_t* out, size_t room) {
    int made = 0;
    double y0 = INFINITY, y1 = -INFINITY, x0, x1;
    for (int i = 0; i < h; i++) { y0 = fmin(y0, hull[i].y); y1 = fmax(y1, hull[i].y); }
    for (double y = y0 + 0.5 * step; y < y1; y += step) {
        across(hull, h, y, &x0, &x1);
        for (double x = x0 + 0.5 * step; x < x1 && (size_t)made < room; x += step)
            if (!seen_near(w, (vec_t){x, y}, 2.0 * BEYOND_M)) out[made++] = (vec_t){x, y};
    }
    return made;
}

// A line that a roof does not cross: out . p <= off.
typedef struct limit { vec_t out; double off; } limit_t;

static bool within(const limit_t* l, int n, vec_t p) {
    for (int k = 0; k < n; k++)
        if (dot(p, l[k].out) > l[k].off + LIMIT_SLACK_M) return false;
    return true;
}

// The laser sees something everywhere: the roof, or what is next to it. So a
// roof does not end where its points stop, but where something else was seen.
// Beside a roof, between the roofs of its building, lay points on the bare
// places that it can reach without crossing one of its own sides. *out is
// allocated. Returns how many, 0 when there is no such place, -1 when out of memory.
static int carry_on(const vec_t* own, int h, const around_t* w, const limit_t* limit, int n_limits, vec_t** out) {
    *out = NULL;
    if (!w->scan || !w->scan->n_house) return 0;
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (int i = 0; i < h; i++) {
        x0 = fmin(x0, own[i].x - CARRY_M); x1 = fmax(x1, own[i].x + CARRY_M);
        y0 = fmin(y0, own[i].y - CARRY_M); y1 = fmax(y1, own[i].y + CARRY_M);
    }
    const double step = fmax(CARRY_LAID_M, sqrt((x1 - x0) * (y1 - y0) / MAX_LAID));
    if (step > WHEEL_M) return 0;
    const int nx = (int)((x1 - x0) / step) + 1, ny = (int)((y1 - y0) / step) + 1;
    const size_t cells = (size_t)nx * (size_t)ny;
    enum { BARE = 1, REACHED = 2, INSIDE = 4 };
    int made = -1, n_todo = 0, beyond = 0;
    vec_t* all = NULL;
    uint8_t* at = (uint8_t*)safe_calloc_array(cells, 1);
    int* todo = (int*)safe_malloc_array(cells, sizeof(int));
    double* way = (double*)safe_calloc_array(cells, sizeof(double));     // from the roof
    if (!at || !todo || !way) goto done;
    const int g = hull_of((const vec_t*)(const void*)w->scan->house, w->scan->n_house, &all);
    if (g < 0) goto done;
    for (int j = 0; j < ny; j++) {
        double a0, a1, b0, b1;
        const double y = y0 + (j + 0.5) * step;
        const bool mine = across(own, h, y, &a0, &a1), any = across(all, g, y, &b0, &b1);
        for (int i = 0; i < nx && any; i++) {
            const vec_t p = {x0 + (i + 0.5) * step, y};
            const bool in = mine && p.x > a0 && p.x < a1;
            if ((!in && (p.x < b0 || p.x > b1 || !within(limit, n_limits, p))) || seen_near(w, p, 2.0 * BEYOND_M)) continue;
            at[j * nx + i] = in ? BARE | REACHED | INSIDE : BARE;
            if (in) todo[n_todo++] = j * nx + i;
        }
    }
    for (int t = 0; t < n_todo; t++) {
        const int i = todo[t] % nx, j = todo[t] / nx;
        for (int b = -1; b <= 1; b++)
            for (int a = -1; a <= 1; a++) {
                const int q = (j + b) * nx + i + a;
                if (i + a < 0 || i + a >= nx || j + b < 0 || j + b >= ny || at[q] != BARE) continue;
                way[q] = way[todo[t]] + step * hypot(a, b);
                if (way[q] > CARRY_M) continue;
                at[q] |= REACHED;
                todo[n_todo++] = q;
                beyond++;
            }
    }
    made = 0;
    if (!beyond) goto done;
    *out = (vec_t*)safe_malloc_array(cells, sizeof(**out));
    if (!*out) { made = -1; goto done; }
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            const vec_t p = {x0 + (i + 0.5) * step, y0 + (j + 0.5) * step};
            bool lay = at[j * nx + i] & REACHED, edge = false;
            for (int b = -1; b <= 1 && !lay && !edge; b++)
                for (int a = -1; a <= 1 && !edge; a++)
                    edge = i + a >= 0 && i + a < nx && j + b >= 0 && j + b < ny && (at[(j + b) * nx + i + a] & (REACHED | INSIDE)) == REACHED;
            if (lay || (edge && within(limit, n_limits, p) && !seen_near(w, p, EDGE_M))) (*out)[made++] = p;
        }
done:
    free(all);
    free(at);
    free(todo);
    free(way);
    return made;
}

// Points of the roof without the stray ones, with room for points on the bare
// places in it, which follow them. *n_own and *n_laid become their numbers,
// *hull the hull around the first, of *h points.
static vec_t* gather(const double* xy, size_t* n_own, const around_t* w, size_t* n_laid, vec_t** hull, int* h) {
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (size_t i = 0; i < *n_own; i++) {
        x0 = fmin(x0, xy[2 * i]); x1 = fmax(x1, xy[2 * i]);
        y0 = fmin(y0, xy[2 * i + 1]); y1 = fmax(y1, xy[2 * i + 1]);
    }
    const double wide = (x1 - x0 + 1.0) * (y1 - y0 + 1.0), step = fmax(LAID_M, sqrt(wide / MAX_LAID));
    const size_t room = w->scan && step < WHEEL_M ? (size_t)(wide / (step * step)) + 16 : 0;
    vec_t* p = (vec_t*)safe_malloc_array(*n_own + room + 1, sizeof(*p));
    if (!p) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < *n_own; i++) {
        const vec_t q = {xy[2 * i], xy[2 * i + 1]};
        if (!w->scan || !is_stray(w->scan, q, w->own)) p[n++] = q;
    }
    *n_own = n;
    *n_laid = 0;
    if (n < MIN_POINTS) return p;
    *h = hull_of(p, n, hull);
    if (*h < 0) { free(p); return NULL; }
    if (room) *n_laid = (size_t)lay_bare(*hull, *h, w, step, p + n, room);
    return p;
}

// Outline around all[0 .. n_all), of which the first n are on the roof and the
// others laid. `carried` when those also lie beside it. *limits are the sides that
// were seen well, or without a scan the straight ones, *n_limits of them, or NULL.
static int draw(const vec_t* all, size_t n, size_t n_all, bool carried, double angle, const around_t* w,
                double** out, size_t* n_out, limit_t** limits, int* n_limits) {
    int rc = -1;
    v7_ro_scan_t at = {0};
    vec_t *ring = NULL, *p = NULL, *corner = NULL;
    double *gap = NULL, *ang = NULL;
    int *from = NULL, *id = NULL;
    side_t* side = NULL;
    if (v7_ro_scan_init(&at, &all[0].x, NULL, n_all) != 0) goto done;
    ring = (vec_t*)safe_malloc_array(2 * (4 * n_all + 4), sizeof(*ring));
    id = (int*)safe_malloc_array(4 * n_all + 4, sizeof(int));
    if (!ring || !id) goto done;
    const int n_ring = contour(&at, ring, id);
    if (n_ring < 0) goto done;
    if (n_ring < 3) { rc = 0; goto done; }

    // Even steps along the contour, starting at the point furthest from the middle.
    double length = 0.0;
    vec_t mid = {0, 0};
    for (int i = 0; i < n_ring; i++) {
        length += dist(ring[i], ring[(i + 1) % n_ring]);
        mid.x += ring[i].x / n_ring;
        mid.y += ring[i].y / n_ring;
    }
    const int n_even = (int)fmax(12.0, fmin(MAX_SAMPLES, length / SAMPLE_M));
    const double h = length / n_even;
    const size_t room = (size_t)n_even + 2;
    p = (vec_t*)safe_malloc_array(room, 3 * sizeof(*p));
    gap = (double*)safe_malloc_array(room, 7 * sizeof(double));
    ang = (double*)safe_malloc_array(room, 2 * sizeof(double));
    from = (int*)safe_malloc_array(room, 5 * sizeof(int));
    side = (side_t*)safe_malloc_array(room, sizeof(*side));
    corner = (vec_t*)safe_malloc_array(room, 8 * sizeof(*corner));
    if (!p || !gap || !ang || !from || !side || !corner) goto done;
    bool *see = (bool*)(void*)from, *laid = (bool*)(void*)(from + room);
    {
        double done_len = 0.0;
        for (int i = 0, k = 0; i < n_even; i++) {
            const double want = i * h;
            double len = dist(ring[k], ring[(k + 1) % n_ring]);
            while (k < n_ring - 1 && done_len + len < want) { done_len += len; k++; len = dist(ring[k], ring[(k + 1) % n_ring]); }
            const double t = len > 0.0 ? fmin(1.0, (want - done_len) / len) : 0.0;
            const vec_t a = ring[k], b = ring[(k + 1) % n_ring];
            p[i] = (vec_t){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
            // Only what is close to a point of the roof counts: the wheel cuts
            // across inner corners and over bare places.
            see[i] = ((size_t)id[k] < n && t * len < NEAR_M) || ((size_t)id[(k + 1) % n_ring] < n && (1.0 - t) * len < NEAR_M);
            laid[i] = carried && !see[i] && ((size_t)id[k] >= n || (size_t)id[(k + 1) % n_ring] >= n);
            see[i] = see[i] || laid[i];
        }
    }
    if (isnan(angle)) angle = box_angle(p, n_even);
    double* sure = gap + 5 * room;
    const int m = keep_seen(p, gap, sure, n_even, h, w, see, laid);

    // The first corner is not known: try three places to start.
    vec_t *turned = p + room, *best_p = p + 2 * room;
    double *turned_gap = gap + room, *best_gap = gap + 2 * room, *buf = gap + 3 * room, *turned_sure = gap + 4 * room, *best_sure = gap + 6 * room;
    int *to = from + room, *best_from = from + 2 * room, *best_to = from + 3 * room;
    double least = INFINITY;
    int n_sides = 0, far = 0;
    for (int i = 1; i < m; i++) if (dist(p[i], mid) > dist(p[far], mid)) far = i;
    for (int turn = 0; turn < 3; turn++) {
        const int by = (far + turn * (m / 3)) % m;
        for (int i = 0; i < m; i++) { turned[i] = p[(i + by) % m]; turned_gap[i] = gap[(i + by) % m]; turned_sure[i] = sure[(i + by) % m]; }
        turned[m] = turned[0];
        double total = INFINITY;
        const int k = divide(turned, turned_gap, turned_sure, m, h, angle, from, to, ang, &total);
        if (k < 0) goto done;
        if (!(total < least)) continue;
        least = total;
        n_sides = k;
        memcpy(best_p, turned, (size_t)(m + 1) * sizeof(*p));
        memcpy(best_gap, turned_gap, (size_t)m * sizeof(double));
        memcpy(best_sure, turned_sure, (size_t)m * sizeof(double));
        memcpy(best_from, from, (size_t)k * sizeof(int));
        memcpy(best_to, to, (size_t)k * sizeof(int));
        memcpy(ang + room, ang, (size_t)k * sizeof(double));
    }
    for (int k = 0; k < n_sides; k++) {
        side_t* s = &side[k];
        *s = (side_t){.from = best_from[k], .to = best_to[k], .dir = {cos(ang[room + (size_t)k]), sin(ang[room + (size_t)k])}};
        s->a = best_p[s->from];
        s->b = best_p[s->to];
        if (dot(s->dir, sub(s->b, s->a)) < 0.0) s->dir = (vec_t){-s->dir.x, -s->dir.y};
        s->out = (vec_t){s->dir.y, -s->dir.x};
        // What is hidden at its ends, also just inside them.
        for (int i = s->from - 1; i < s->from + 3 && i < s->to; i++) s->hid0 = fmax(s->hid0, best_gap[(i + m) % m]);
        for (int i = s->to - 3 < s->from ? s->from : s->to - 3; i <= s->to; i++) s->hid1 = fmax(s->hid1, best_gap[i % m]);
        place_side(s, best_p, m, buf);
    }
    if (limits) {
        *limits = (limit_t*)safe_malloc_array((size_t)n_sides + 1, sizeof(**limits));
        if (!*limits) goto done;
        *n_limits = 0;
        for (int k = 0; k < n_sides; k++) {
            double seen = 0.0;
            for (int i = side[k].from; i < side[k].to; i++) seen += h * best_sure[i];
            if (seen >= LIMIT_M) (*limits)[(*n_limits)++] = (limit_t){side[k].out, side[k].off};
        }
    }
    int n_corners = n_sides >= 2 ? meet(side, n_sides, best_p, m, all, n, buf, corner) : 0;
    n_corners = untangle(corner, n_corners, corner + 2 * room);
    if (n_corners < 3 || ring_area(corner, n_corners) < MIN_AREA_M2) {    // no straight sides: the contour itself
        n_corners = n_ring < n_even ? n_ring : n_even;
        for (int i = 0; i < n_corners; i++) corner[i] = ring[(size_t)i * (size_t)n_ring / (size_t)n_corners];
        n_corners = untangle(corner, n_corners, corner + 2 * room);
    }
    if (n_corners >= 3 && ring_area(corner, n_corners) >= MIN_AREA_M2) {
        *out = (double*)safe_malloc_array((size_t)n_corners, 2 * sizeof(double));
        if (!*out) goto done;
        for (int i = 0; i < n_corners; i++) { (*out)[2 * i] = corner[i].x; (*out)[2 * i + 1] = corner[i].y; }
        *n_out = (size_t)n_corners;
    }
    rc = 0;
done:
    v7_ro_scan_free(&at);
    free(ring);
    free(id);
    free(p);
    free(gap);
    free(ang);
    free(from);
    free(side);
    free(corner);
    return rc;
}

int v7_ro_outline(const double* xy, size_t n, double angle, int own, const v7_ro_scan_t* scan,
                  const v7_ro_disc_t* hidden, size_t n_hidden, double** out, size_t* n_out) {
    *out = NULL;
    *n_out = 0;
    if (n < MIN_POINTS) return 0;
    const around_t w = {scan, own, hidden, n_hidden};
    int rc = -1, h = 0, n_limits = 0;
    size_t n_laid = 0;
    vec_t *hull = NULL, *more = NULL, *both = NULL;
    limit_t* limits = NULL;
    vec_t* all = gather(xy, &n, &w, &n_laid, &hull, &h);
    if (!all) goto done;
    if (n < MIN_POINTS) { rc = 0; goto done; }
    if (draw(all, n, n + n_laid, false, angle, &w, out, n_out, &limits, &n_limits) != 0) goto done;
    int n_more = *n_out ? carry_on(hull, h, &w, limits, n_limits, &more) : 0;
    if (n_more < 0) goto done;
    if (n_more) {               // again, with the bare places beside it
        both = (vec_t*)safe_malloc_array(n + (size_t)n_more, sizeof(*both));
        if (!both) goto done;
        memcpy(both, all, n * sizeof(*both));
        memcpy(both + n, more, (size_t)n_more * sizeof(*both));
        free(*out);
        *out = NULL;
        *n_out = 0;
        if (draw(both, n, n + (size_t)n_more, true, angle, &w, out, n_out, NULL, NULL) != 0) goto done;
    }
    rc = 0;
done:
    free(all);
    free(hull);
    free(more);
    free(both);
    free(limits);
    if (rc != 0) { free(*out); *out = NULL; *n_out = 0; }
    return rc;
}

// ── More roofs on one plane ───────────────────────────────────────

static bool ring_covers(const vec_t* ring, size_t n, vec_t p) {
    bool in = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const vec_t a = ring[j], b = ring[i];
        if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (p.y - a.y) / (b.y - a.y) * (b.x - a.x)) in = !in;
    }
    return in;
}

static double ring_dist(const vec_t* ring, size_t n, vec_t p) {
    double least = INFINITY;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const vec_t d = sub(ring[i], ring[j]), v = sub(p, ring[j]);
        const double len2 = dot(d, d), t = len2 > 0.0 ? fmax(0.0, fmin(1.0, dot(v, d) / len2)) : 0.0;
        least = fmin(least, hypot(v.x - t * d.x, v.y - t * d.y));
    }
    return least;
}

size_t v7_ro_points_left(const double* ring, size_t n_ring, double* xy, size_t n) {
    const vec_t* r = (const vec_t*)(const void*)ring;
    size_t left = 0;
    for (size_t i = 0; i < n; i++) {
        const vec_t p = {xy[2 * i], xy[2 * i + 1]};
        if (ring_covers(r, n_ring, p) || ring_dist(r, n_ring, p) < APART_M) continue;
        xy[2 * left] = p.x;
        xy[2 * left++ + 1] = p.y;
    }
    return left;
}

bool v7_ro_is_next_roof(const double* ring, size_t n_ring, const double* xy, size_t n, const v7_ro_scan_t* scan) {
    const vec_t* r = (const vec_t*)(const void*)ring;
    if (ring_area(r, (int)n_ring) < MIN_NEXT_M2) return false;
    size_t mine = 0, seen = 0;
    for (size_t i = 0; i < n; i++) mine += ring_covers(r, n_ring, (vec_t){xy[2 * i], xy[2 * i + 1]});
    for (size_t i = 0; i < scan->n; i++) seen += ring_covers(r, n_ring, (vec_t){scan->xy[2 * i], scan->xy[2 * i + 1]});
    return mine >= MIN_POINTS && 2 * mine >= seen;
}
