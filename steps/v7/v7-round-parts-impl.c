// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "v7-round-parts-impl.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

#include "kd_tree.h"
#include "pca.h"
#include "v3/safe_alloc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define NEIGHBOURS      12
#define SLOPE_MIN       0.2      // horizontal part of the normal of a point that votes
#define SLOPE_MAX       0.985
#define ROUGH_M         0.09     // points whose surroundings are rougher do not vote
#define CELL_M          0.25     // plan cells of the votes
#define SECTORS         24       // directions around an axis
#define VOTES_MAX       8        // votes that count per direction
#define PEAK_MIN        5.0      // directions' worth of votes that make a candidate
#define PEAK_CELLS      6        // no second candidate this close
#define MAX_CANDIDATES  10
#define RADIUS_MIN_M    0.9
#define RADIUS_MAX_M    9.0
#define POINTS_MIN      25
#define PROFILE_M       0.35     // distance between the rings of a profile
#define DIRECTIONS_MIN  18       // of SECTORS, where the round part has points: a half-round end has 11 to 17
#define TURN_MAX_DEG    8.5      // mean angle between the slopes and the direction away from the axis
#define RMS_MAX_M       0.075
#define POLYGON_SHARE   0.8      // a regular polygon that fits this much better is a corner tower
#define DROP_MIN_M      0.3
#define FILL_MIN        0.6      // share of the points inside that lie on the round part
#define RING_FILL_MIN   0.5      // the same for its outermost 0.4 m, else it ends further in
#define STRAIGHT_M      0.06     // the profile is made of straight pieces, this close to the points
#define RING_MIN_M      0.05
#define MAX_PROFILE     80

typedef struct profile { double r[MAX_PROFILE], z[MAX_PROFILE], slope[MAX_PROFILE]; int n; } profile_t;

typedef struct cloud {
    const double* p;       // x,y,z triples
    size_t  n;
    double *nz, *t;        // vertical and horizontal length of the normal
    double *hx, *hy;       // unit direction of the slope, downhill
    double *rough;
    bool   *free_, *in;    // not in a round part yet; member of the candidate
    double *r;             // distance to the axis of the candidate
    double *a, *b;         // scratch
} cloud_t;

static double sq(double x) { return x * x; }

static int cmp_double(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

// Changes the order of v.
static double median(double* v, size_t n) {
    const size_t mid = n / 2;
    for (size_t lo = 0, hi = n - 1; lo < hi;) {     // v[mid] to its place, nothing larger before it
        const double at = v[lo + (hi - lo) / 2];
        size_t i = lo, j = hi;
        for (;;) {
            while (v[i] < at) i++;
            while (v[j] > at) j--;
            if (i >= j) break;
            const double t = v[i];
            v[i++] = v[j];
            v[j--] = t;
        }
        if (i == j) { lo = mid > i ? i + 1 : lo; hi = mid < i ? i - 1 : hi; if (mid == i) break; }
        else if (mid <= j) hi = j;
        else lo = i;
    }
    if (n % 2) return v[mid];
    double below = v[0];
    for (size_t i = 1; i < mid; i++) below = fmax(below, v[i]);
    return 0.5 * (below + v[mid]);
}

// Root mean square of the smallest `share` of the squares in v.
static double rms_of(double* v, size_t n, double share) {
    const size_t m = (size_t)(share * (double)n);
    if (m == 0) return INFINITY;
    qsort(v, n, sizeof(double), cmp_double);
    double sum = 0.0;
    for (size_t i = 0; i < m; i++) sum += v[i];
    return sqrt(sum / (double)m);
}

static int sector(double dx, double dy) {
    double a = atan2(dy, dx);
    if (a < 0.0) a += 2.0 * M_PI;
    const int s = (int)(a / (2.0 * M_PI) * SECTORS);
    return s < SECTORS ? s : 0;
}

static int count_bits(uint32_t m) {
    int n = 0;
    for (; m; m &= m - 1) n++;
    return n;
}

// ── Profiles: height by distance ──────────────────────────────────

// Straight-line fit z = *k * x + *m.
static void fit_line(const double* x, const double* z, size_t n, double* k, double* m) {
    double sx = 0, sz = 0, sxx = 0, sxz = 0;
    for (size_t i = 0; i < n; i++) { sx += x[i]; sz += z[i]; }
    sx /= (double)n;
    sz /= (double)n;
    for (size_t i = 0; i < n; i++) { sxx += sq(x[i] - sx); sxz += (x[i] - sx) * (z[i] - sz); }
    *k = sxx > 1e-12 ? sxz / sxx : 0.0;
    *m = sz - *k * sx;
}

// Rings `step` apart, each at the median height of the points around it once
// their common slope is taken out. x, z are the points; u, v are scratch.
static void make_profile(profile_t* p, const double* x, const double* z, size_t n, double step, double* u, double* v) {
    double far = 0.0;
    for (size_t i = 0; i < n; i++) far = fmax(far, x[i]);
    p->n = 0;
    const int rings = (int)ceil((far + step) / step);
    for (int k = 0; k < rings && p->n < MAX_PROFILE; k++) {
        const double at = k * step;
        size_t m = 0;
        double lo = INFINITY, hi = -INFINITY;
        for (size_t i = 0; i < n; i++) {
            if (fabs(x[i] - at) >= 0.75 * step) continue;
            u[m] = x[i] - at;
            v[m++] = z[i];
            lo = fmin(lo, x[i]);
            hi = fmax(hi, x[i]);
        }
        if (m < 4) continue;
        double slope = 0.0, level = 0.0;
        if (hi - lo > 0.2 && m >= 6) fit_line(u, v, m, &slope, &level);
        for (size_t i = 0; i < m; i++) v[i] -= slope * u[i];
        p->r[p->n] = at;
        p->z[p->n++] = median(v, m);
    }
    for (int i = 0; i < p->n; i++) {
        const int a = i > 0 ? i - 1 : i, b = i + 1 < p->n ? i + 1 : i;
        if (a == b) { p->slope[i] = 0.0; continue; }
        if (a == i || b == i) { p->slope[i] = (p->z[b] - p->z[a]) / (p->r[b] - p->r[a]); continue; }
        const double hs = p->r[i] - p->r[a], hd = p->r[b] - p->r[i];
        p->slope[i] = (hs * hs * p->z[b] + (hd * hd - hs * hs) * p->z[i] - hd * hd * p->z[a]) / (hs * hd * (hd + hs));
    }
}

static double interpolate(const double* x, const double* y, int n, double at) {
    if (at <= x[0]) return y[0];
    if (at >= x[n - 1]) return y[n - 1];
    int i = 1;
    while (x[i] < at) i++;
    return y[i - 1] + (at - x[i - 1]) / (x[i] - x[i - 1]) * (y[i] - y[i - 1]);
}

// Distance of a point to the profile, straight across the roof.
static double off_profile(const profile_t* p, double r, double z) {
    const double s = interpolate(p->r, p->slope, p->n, r);
    return (z - interpolate(p->r, p->z, p->n, r)) / sqrt(1.0 + s * s);
}

// ── Points and votes ──────────────────────────────────────────────

static int find_normals(cloud_t* c) {
    kd_tree_t tree;
    if (kd_build(&tree, c->p, c->n) != 0) return -1;
    int rc = 0;
    for (size_t i = 0; i < c->n && rc == 0; i++) {
        kd_neighbor_t near[NEIGHBOURS];
        int m = 0;
        c->nz[i] = 1.0;
        c->t[i] = c->hx[i] = c->hy[i] = 0.0;
        c->rough[i] = INFINITY;
        if (kd_knn(&tree, c->p + 3 * i, NEIGHBOURS, near, &m) != 0) { rc = -1; break; }
        if (m < 3) continue;
        double mid[3] = {0}, cov[9] = {0}, val[3], normal[3];
        for (int k = 0; k < m; k++)
            for (int a = 0; a < 3; a++) mid[a] += c->p[3 * (size_t)near[k].idx + (size_t)a] / m;
        for (int k = 0; k < m; k++) {
            const double* q = c->p + 3 * (size_t)near[k].idx;
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++) cov[3 * a + b] += (q[a] - mid[a]) * (q[b] - mid[b]) / m;
        }
        if (pca_smallest_eigenvector(cov, normal) != 0) continue;
        pca_cardano_eigenvalues(cov, val);
        const double up = normal[2] < 0.0 ? -1.0 : 1.0;
        c->nz[i] = fabs(normal[2]);
        c->t[i] = hypot(normal[0], normal[1]);
        if (c->t[i] > 1e-9) {
            c->hx[i] = up * normal[0] / c->t[i];
            c->hy[i] = up * normal[1] / c->t[i];
        }
        c->rough[i] = sqrt(fmax(val[2], 0.0));
    }
    kd_free(&tree);
    return rc;
}

// Candidate axes, best first.
static int find_axes(const cloud_t* c, double axes[MAX_CANDIDATES][2], int* n_axes) {
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (size_t i = 0; i < c->n; i++)
        for (int k = 0; k < 2; k++) {
            lo[k] = fmin(lo[k], c->p[3 * i + (size_t)k]);
            hi[k] = fmax(hi[k], c->p[3 * i + (size_t)k]);
        }
    *n_axes = 0;
    if (hi[0] - lo[0] > 2000.0 || hi[1] - lo[1] > 2000.0) return 0;
    const int nx = (int)ceil((hi[0] - lo[0] + 6.0) / CELL_M), ny = (int)ceil((hi[1] - lo[1] + 6.0) / CELL_M);
    lo[0] -= 3.0;
    lo[1] -= 3.0;
    const size_t cells = (size_t)nx * (size_t)ny;
    uint8_t* votes = (uint8_t*)safe_calloc_array(cells, SECTORS);
    float* score = (float*)safe_calloc_array(cells, sizeof(float));
    int rc = votes && score ? 0 : -1;
    for (size_t i = 0; i < c->n && rc == 0; i++) {
        if (!(c->t[i] > SLOPE_MIN && c->t[i] < SLOPE_MAX && c->rough[i] < ROUGH_M)) continue;
        const int s = sector(c->hx[i], c->hy[i]);
        for (double r = 0.4; r < RADIUS_MAX_M; r += 0.8 * CELL_M) {
            const double x = (c->p[3 * i] - r * c->hx[i] - lo[0]) / CELL_M, y = (c->p[3 * i + 1] - r * c->hy[i] - lo[1]) / CELL_M;
            if (x < 0.0 || y < 0.0 || x >= nx || y >= ny) continue;
            uint8_t* v = &votes[((size_t)y * (size_t)nx + (size_t)x) * SECTORS + (size_t)s];
            if (*v < VOTES_MAX) (*v)++;
        }
    }
    for (int y = 0; y < ny && rc == 0; y++)
        for (int x = 0; x < nx; x++) {
            int sum = 0;
            for (int s = 0; s < SECTORS; s++) {
                int here = 0;
                for (int j = y > 0 ? y - 1 : y; j <= y + 1 && j < ny; j++)
                    for (int i = x > 0 ? x - 1 : x; i <= x + 1 && i < nx; i++)
                        here += votes[((size_t)j * (size_t)nx + (size_t)i) * SECTORS + (size_t)s];
                sum += here < VOTES_MAX ? here : VOTES_MAX;
            }
            score[(size_t)y * (size_t)nx + (size_t)x] = (float)sum / VOTES_MAX;
        }
    while (rc == 0 && *n_axes < MAX_CANDIDATES) {
        size_t best = 0;
        for (size_t i = 1; i < cells; i++)
            if (score[i] > score[best]) best = i;
        if (score[best] < PEAK_MIN) break;
        const int x = (int)(best % (size_t)nx), y = (int)(best / (size_t)nx);
        axes[*n_axes][0] = lo[0] + (x + 0.5) * CELL_M;
        axes[(*n_axes)++][1] = lo[1] + (y + 0.5) * CELL_M;
        for (int j = y - PEAK_CELLS; j <= y + PEAK_CELLS; j++)
            for (int i = x - PEAK_CELLS; i <= x + PEAK_CELLS; i++)
                if (i >= 0 && j >= 0 && i < nx && j < ny) score[(size_t)j * (size_t)nx + (size_t)i] = 0.0f;
    }
    free(votes);
    free(score);
    return rc;
}

// ── One candidate ─────────────────────────────────────────────────

// Mark the free roof points within `reach` whose slope points away from the axis.
static void pick_members(cloud_t* c, const double at[2], double reach) {
    for (size_t i = 0; i < c->n; i++) {
        const double dx = c->p[3 * i] - at[0], dy = c->p[3 * i + 1] - at[1], r = hypot(dx, dy);
        c->r[i] = r;
        c->in[i] = c->free_[i] && r < reach && c->nz[i] > 0.17 &&
                   (c->t[i] < 0.15 || r < 0.5 || dx * c->hx[i] + dy * c->hy[i] > 0.9 * r);
    }
}

// Distances and heights of the members, into c->a and c->b.
static size_t list_members(cloud_t* c) {
    size_t m = 0;
    for (size_t i = 0; i < c->n; i++)
        if (c->in[i]) { c->a[m] = c->r[i]; c->b[m++] = c->p[3 * i + 2]; }
    return m;
}

static int directions(const cloud_t* c, const double at[2], double from, double to) {
    uint32_t seen = 0;
    for (size_t i = 0; i < c->n; i++)
        if (c->in[i] && c->r[i] >= from && c->r[i] < to) seen |= 1u << sector(c->p[3 * i] - at[0], c->p[3 * i + 1] - at[1]);
    return count_bits(seen);
}

// Share of the free roof points in a ring that are members.
static double filled(const cloud_t* c, double from, double to) {
    size_t in = 0, all = 0;
    for (size_t i = 0; i < c->n; i++) {
        if (!c->free_[i] || c->nz[i] <= 0.17 || c->r[i] < from || c->r[i] >= to) continue;
        all++;
        in += c->in[i];
    }
    return all ? (double)in / (double)all : 0.0;
}

// xy: the members in plan, with their heights in c->b. u, v and c->a are scratch.
static double axis_cost(cloud_t* c, const double* xy, size_t m, const double at[2], double* u, double* v) {
    profile_t p;
    for (size_t i = 0; i < m; i++) c->a[i] = hypot(xy[2 * i] - at[0], xy[2 * i + 1] - at[1]);
    make_profile(&p, c->a, c->b, m, PROFILE_M, u, v);
    if (p.n < 3) return 9.0;
    double sum = 0.0;
    for (size_t i = 0; i < m; i++) sum += fmin(fabs(off_profile(&p, c->a[i], c->b[i])), 0.15);
    return sum / (double)m;
}

// Move the axis to where one profile explains the members best (Nelder-Mead).
static void refine_axis(cloud_t* c, const double* xy, size_t m, double at[2], double* u, double* v) {
    double x[3][2] = {{at[0], at[1]}, {at[0] + 0.2, at[1]}, {at[0], at[1] + 0.2}}, f[3];
    for (int k = 0; k < 3; k++) f[k] = axis_cost(c, xy, m, x[k], u, v);
    for (int turn = 0; turn < 60; turn++) {
        for (int i = 0; i < 2; i++)      // best first
            for (int k = 0; k < 2 - i; k++)
                if (f[k + 1] < f[k]) {
                    const double t[3] = {f[k], x[k][0], x[k][1]};
                    f[k] = f[k + 1]; x[k][0] = x[k + 1][0]; x[k][1] = x[k + 1][1];
                    f[k + 1] = t[0]; x[k + 1][0] = t[1]; x[k + 1][1] = t[2];
                }
        double size = 0.0;
        for (int k = 1; k < 3; k++) size = fmax(size, fmax(fabs(x[k][0] - x[0][0]), fabs(x[k][1] - x[0][1])));
        if (size <= 0.01 && f[2] - f[0] <= 1e-4) break;
        const double mid[2] = {0.5 * (x[0][0] + x[1][0]), 0.5 * (x[0][1] + x[1][1])};
#define ALONG(k) {mid[0] + (k) * (x[2][0] - mid[0]), mid[1] + (k) * (x[2][1] - mid[1])}
        const double turned[2] = ALONG(-1.0);
        const double f_turned = axis_cost(c, xy, m, turned, u, v);
        double to[2] = {turned[0], turned[1]}, f_to = f_turned;
        bool shrink = false;
        if (f_turned < f[0]) {
            const double further[2] = ALONG(-2.0);
            const double f_further = axis_cost(c, xy, m, further, u, v);
            if (f_further < f_turned) { to[0] = further[0]; to[1] = further[1]; f_to = f_further; }
        } else if (f_turned >= f[1]) {
            const double k = f_turned < f[2] ? -0.5 : 0.5;
            const double nearer[2] = ALONG(k);
            const double f_nearer = axis_cost(c, xy, m, nearer, u, v);
            shrink = f_nearer > fmin(f_turned, f[2]);
            to[0] = nearer[0]; to[1] = nearer[1]; f_to = f_nearer;
        }
#undef ALONG
        if (!shrink) { x[2][0] = to[0]; x[2][1] = to[1]; f[2] = f_to; continue; }
        for (int k = 1; k < 3; k++) {
            for (int j = 0; j < 2; j++) x[k][j] = 0.5 * (x[k][j] + x[0][j]);
            f[k] = axis_cost(c, xy, m, x[k], u, v);
        }
    }
    const int best = f[0] <= f[1] ? (f[0] <= f[2] ? 0 : 2) : (f[1] <= f[2] ? 1 : 2);
    at[0] = x[best][0];
    at[1] = x[best][1];
}

// How well a tower with a regular polygon as plan fits the members instead.
static double polygon_rms(cloud_t* c, const double* xy, size_t m, const double at[2], int sides, double* u, double* v) {
    const double wide = 2.0 * M_PI / sides;
    double best = INFINITY;
    for (int turn = 0; turn < 16; turn++) {
        for (size_t i = 0; i < m; i++) {
            const double dx = xy[2 * i] - at[0], dy = xy[2 * i + 1] - at[1];
            double a = fmod(atan2(dy, dx) - turn * wide / 16.0 + 0.5 * wide, wide);
            if (a < 0.0) a += wide;
            c->a[i] = hypot(dx, dy) * cos(a - 0.5 * wide);
        }
        profile_t p;
        make_profile(&p, c->a, c->b, m, PROFILE_M, u, v);
        if (p.n < 3) continue;
        for (size_t i = 0; i < m; i++) u[i] = sq(off_profile(&p, c->a[i], c->b[i]));
        best = fmin(best, rms_of(u, m, 0.9));
    }
    return best;
}

// The profile as few straight pieces, from the axis to the eave.
static void straight_pieces(const profile_t* p, double radius, v7_rp_part_t* out) {
    double r[MAX_PROFILE + 2], z[MAX_PROFILE + 2], k, m;
    bool keep[MAX_PROFILE + 2] = {false};
    int n = 0;
    if (p->r[0] > 0.0) {            // hardly a point at the tip: carry the slope on
        fit_line(p->r, p->z, 3, &k, &m);
        r[n] = 0.0;
        z[n++] = m;
    }
    for (int i = 0; i < p->n && p->r[i] < radius; i++, n++) { r[n] = p->r[i]; z[n] = p->z[i]; }
    fit_line(r + (n > 3 ? n - 3 : 0), z + (n > 3 ? n - 3 : 0), (size_t)(n > 3 ? 3 : n), &k, &m);
    r[n] = radius;
    z[n++] = k * radius + m;
    if (p->r[0] <= 0.0 && n > 3) {     // the few points at a tip are below it
        fit_line(r + 1, z + 1, 3, &k, &m);
        z[0] = fmax(z[0], fmin(m, z[0] + 0.6));
    }
    keep[0] = keep[n - 1] = true;
    for (int kept = 2; kept < V7_RP_MAX_RINGS; kept++) {
        double most = STRAIGHT_M;
        int at = -1;
        for (int a = 0, b; a < n - 1; a = b) {
            b = a + 1;
            while (!keep[b]) b++;
            for (int i = a + 1; i < b; i++) {
                const double off = fabs(z[i] - z[a] - (r[i] - r[a]) / (r[b] - r[a]) * (z[b] - z[a]));
                if (off > most) { most = off; at = i; }
            }
        }
        if (at < 0) break;
        keep[at] = true;
    }
    out->n_rings = 0;
    for (int i = 0; i < n; i++) {
        if (!keep[i]) continue;
        if (out->n_rings > 1 && r[i] - out->rings[out->n_rings - 1].r < RING_MIN_M) out->n_rings--;
        out->rings[out->n_rings++] = (v7_rp_ring_t){r[i], z[i]};
    }
}

// True when there is a cone or dome around `at`. xy, u and v are scratch.
static bool try_axis(cloud_t* c, double at[2], double* xy, double* u, double* v, v7_rp_part_t* out) {
    // Grow outwards while there are slopes all around.
    pick_members(c, at, RADIUS_MAX_M);
    double radius = 0.0;
    for (int k = 0; 0.5 * k < RADIUS_MAX_M; k++) {
        const int need = k == 0 ? 3 : 6;
        if (directions(c, at, 0.5 * k, 0.5 * k + 0.5) < need) break;
        radius = 0.5 * k + 0.5;
    }
    if (radius < RADIUS_MIN_M) return false;

    profile_t p;
    size_t m;
    for (int turn = 0; turn < 4; turn++) {
        pick_members(c, at, radius);
        if ((m = list_members(c)) < POINTS_MIN) return false;
        make_profile(&p, c->a, c->b, m, PROFILE_M, u, v);
        if (p.n < 3) return false;
        m = 0;
        for (size_t i = 0; i < c->n; i++) {
            c->in[i] = c->in[i] && fabs(off_profile(&p, c->r[i], c->p[3 * i + 2])) < 0.25;
            if (!c->in[i]) continue;
            xy[2 * m] = c->p[3 * i];
            xy[2 * m + 1] = c->p[3 * i + 1];
            c->b[m++] = c->p[3 * i + 2];
        }
        if (m < POINTS_MIN) return false;
        refine_axis(c, xy, m, at, u, v);
    }

    // Where it ends: the last point before a gap, still all around.
    m = 0;
    for (size_t i = 0; i < c->n; i++)      // the profile of the last members, at their old distances
        if (c->in[i]) { c->a[m] = c->r[i]; c->b[m++] = c->p[3 * i + 2]; }
    make_profile(&p, c->a, c->b, m, PROFILE_M, u, v);
    if (p.n < 3) return false;
    pick_members(c, at, RADIUS_MAX_M);
    m = 0;
    for (size_t i = 0; i < c->n; i++) {
        c->in[i] = c->in[i] && c->r[i] < radius + 1.0 && fabs(off_profile(&p, c->r[i], c->p[3 * i + 2])) < 0.15;
        if (c->in[i]) u[m++] = c->r[i];
    }
    if (m < POINTS_MIN) return false;
    qsort(u, m, sizeof(double), cmp_double);
    double end = u[m - 1];
    for (size_t i = 1; i < m; i++)
        if (u[i] - u[i - 1] > 0.5) { end = u[i - 1]; break; }
    while (end > 0.8 && (directions(c, at, end - 0.4, end + 1e-9) < 6 || filled(c, end - 0.4, end + 1e-9) < RING_FILL_MIN)) end -= 0.1;
    // A flat deck around a dome is not part of it.
    m = 0;
    for (size_t i = 0; i < c->n; i++)
        if (c->in[i] && c->t[i] > 0.15 && c->r[i] <= end) u[m++] = c->r[i];
    if (m > 10) {
        qsort(u, m, sizeof(double), cmp_double);
        end = fmin(end, u[(size_t)(0.97 * (double)m)] / 0.985 + 0.02);
    }
    // Stop at the first step or flat ring.
    m = list_members(c);
    make_profile(&p, c->a, c->b, m, 0.3, u, v);
    double steepest = 0.0;
    for (int i = 0; i + 1 < p.n; i++) {
        const double step = fabs(p.z[i + 1] - p.z[i]);
        if (i >= 2) {
            size_t ring = 0, sloped = 0;
            for (size_t k = 0; k < c->n; k++)
                if (c->in[k] && fabs(c->r[k] - p.r[i + 1]) < 0.2) { ring++; sloped += c->t[k] > 0.15; }
            if (step > 0.35 + 1.8 * steepest ||
                (ring > 5 && (double)sloped < 0.35 * (double)ring && p.r[i + 1] > 0.5 * end)) {
                end = fmin(end, p.r[i] + 0.1);
                break;
            }
        }
        steepest = fmax(steepest, step);
    }
    if (end < RADIUS_MIN_M) return false;
    m = 0;
    for (size_t i = 0; i < c->n; i++) {
        c->in[i] = c->in[i] && c->r[i] <= end;
        if (!c->in[i]) continue;
        xy[2 * m] = c->p[3 * i];
        xy[2 * m + 1] = c->p[3 * i + 1];
        c->a[m] = c->r[i];
        c->b[m++] = c->p[3 * i + 2];
    }
    if (m < POINTS_MIN) return false;

    // Is it round?
    make_profile(&p, c->a, c->b, m, PROFILE_M, u, v);
    if (p.n < 3) return false;
    double low = INFINITY, high = -INFINITY;
    for (int i = 0; i < p.n; i++) { low = fmin(low, p.z[i]); high = fmax(high, p.z[i]); }
    if (high - low <= DROP_MIN_M) return false;
    uint32_t seen = 0;
    double turn = 0.0;
    size_t turned = 0;
    for (size_t i = 0; i < c->n; i++) {
        if (!c->in[i]) continue;
        const double dx = c->p[3 * i] - at[0], dy = c->p[3 * i + 1] - at[1];
        if (c->r[i] > 0.4 * end) seen |= 1u << sector(dx, dy);
        if (c->t[i] <= SLOPE_MIN || c->r[i] <= 0.5) continue;
        turn += acos(fmax(-1.0, fmin(1.0, (dx * c->hx[i] + dy * c->hy[i]) / c->r[i])));
        turned++;
    }
    if (count_bits(seen) < DIRECTIONS_MIN || !turned || turn / (double)turned * 180.0 / M_PI >= TURN_MAX_DEG) return false;
    size_t inside = 0, on = 0;
    for (size_t i = 0; i < c->n; i++) {
        if (!c->free_[i] || c->r[i] >= 0.9 * end || c->nz[i] <= 0.17) continue;
        if (!(seen >> sector(c->p[3 * i] - at[0], c->p[3 * i + 1] - at[1]) & 1u)) continue;
        inside++;
        on += c->in[i];
    }
    if ((double)on <= FILL_MIN * (double)inside) return false;
    for (size_t i = 0; i < m; i++) u[i] = sq(off_profile(&p, c->a[i], c->b[i]));
    const double rms = rms_of(u, m, 0.95);
    if (rms >= RMS_MAX_M) return false;
    static const int SIDES[] = {4, 5, 6, 8};
    for (size_t k = 0; k < sizeof(SIDES) / sizeof(SIDES[0]); k++)
        if (polygon_rms(c, xy, m, at, SIDES[k], u, v) <= POLYGON_SHARE * rms) return false;

    memset(out, 0, sizeof(*out));
    out->cx = at[0];
    out->cy = at[1];
    out->radius = end;
    out->n_sides = end < 1.8 ? 12 : end < 3.0 ? 16 : 24;
    straight_pieces(&p, end, out);
    return out->n_rings >= 2;
}

// ── Entry points ──────────────────────────────────────────────────

double v7_rp_height(const v7_rp_part_t* p, double r) {
    for (uint32_t i = 1; i < p->n_rings; i++) {
        const v7_rp_ring_t a = p->rings[i - 1], b = p->rings[i];
        if (r <= b.r || i + 1 == p->n_rings) return a.z + (fmin(r, b.r) - a.r) / (b.r - a.r) * (b.z - a.z);
    }
    return p->rings[0].z;
}

int v7_rp_find(const double* points, size_t n, v7_rp_part_t** parts, size_t* n_parts) {
    *parts = NULL;
    *n_parts = 0;
    if (!points || n < POINTS_MIN) return 0;
    int rc = -1;
    enum { COLUMNS = 12 };
    double* all = (double*)safe_malloc_array(n, COLUMNS * sizeof(double));
    bool* flags = (bool*)safe_malloc_array(n, 2 * sizeof(bool));
    v7_rp_part_t* found = (v7_rp_part_t*)safe_calloc_array(MAX_CANDIDATES, sizeof(*found));
    if (!all || !flags || !found) goto done;
    cloud_t c = {.p = points, .n = n, .nz = all, .t = all + n, .hx = all + 2 * n, .hy = all + 3 * n, .rough = all + 4 * n,
                 .free_ = flags, .in = flags + n, .r = all + 5 * n, .a = all + 6 * n, .b = all + 7 * n};
    double *u = all + 8 * n, *v = all + 9 * n, *xy = all + 10 * n;
    for (size_t i = 0; i < n; i++) c.free_[i] = true;
    double axes[MAX_CANDIDATES][2];
    int n_axes = 0;
    if (find_normals(&c) != 0 || find_axes(&c, axes, &n_axes) != 0) goto done;
    for (int k = 0; k < n_axes; k++) {
        if (!try_axis(&c, axes[k], xy, u, v, &found[*n_parts])) continue;
        (*n_parts)++;
        for (size_t i = 0; i < n; i++) c.free_[i] = c.free_[i] && !c.in[i];
    }
    rc = 0;
done:
    free(all);
    free(flags);
    if (rc != 0 || *n_parts == 0) { free(found); found = NULL; *n_parts = 0; }
    *parts = found;
    return rc;
}
