// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// See v7-rooftop-objects-impl.h.

#include "v7-rooftop-objects-impl.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "v3/safe_alloc.h"

#define PI 3.14159265358979323846

static const double LINK_MIN_M      = 0.6;    // plan distance that links two points of a group, at least
static const double LINK_MAX_M      = 1.2;    // and at most, for sparse scans
static const double LINK_SPACINGS   = 2.2;    // in between: this many point spacings
static const double LINK_UP_M       = 1.2;    // the sides of a chimney get few points, so more upwards
static const double ROOF_NEAR_M     = 0.15;   // a point this close to a roof hit it
static const double EDGE_M          = 0.30;   // border of a box left out: pulses are wide and flight strips do not match exactly
static const double SEEN_SHARE      = 0.50;   // roof hits below a box, as a share of those of a bare roof
static const double SEEN_MIN_HITS   = 2.5;    // fewer hits than this say nothing
static const double FLOATING_M      = 2.5;    // a group that starts higher than this stands on nothing
static const double TURN_COST       = 0.75;   // a box not turned like its roof must be this much smaller
static const double FLAT_ROOF       = 0.05;   // slope below which a roof has no direction of its own
static const double TOP_SHARE       = 0.90;   // the top is this quantile of the heights
static const double SLOPED_AREA_M2  = 2.0;    // from this size on, the top must be level
static const double SLOPED_TOP      = 0.20;   // steepest top of an object
static const double STRAY_M         = 0.25;   // a last point this far out does not widen a box
static const double STRAY_SHARE     = 0.10;   // as long as it is one of few
static const double LEVEL_SHARE     = 0.60;   // from this share on the top is level, whatever the ends look like
static const double THIN_M          = 0.25;   // a few hits in a row can make a box look narrower than this
static const double ENDS_M          = 0.30;   // height difference between the ends of a box that is no accident
static const double TOP_BAND_M      = 0.30;   // seen from above, most points of a solid thing are this close
static const double TOP_BAND_SHARE  = 0.45;   // to its top. Those of a wall are spread over its height
static const double GOES_ON_M       = 0.60;   // points this close to a roof beside them,
static const double GOES_ON_OFF_M   = 0.15;   // and in its plane,
static const double GOES_ON_SHARE   = 0.50;   // are that roof going on, when they are this many
static const double ROUGH_TOP_M     = 0.30;   // spread in height (one sigma) of the points well inside a box when the laser went in
static const double RAISED_AREA_M2  = 8.0;    // largest roof of the model that is taken for an object
static const double AROUND_M        = 0.35;   // where the roof around it is looked up

v7_ro_params_t v7_ro_defaults(void) {
    return (v7_ro_params_t){.min_height_m = 0.30, .min_points = 5, .max_area_m2 = 15.0};
}

void v7_ro_outputs_free(v7_ro_outputs_t* o) {
    if (!o) return;
    free(o->boxes);
    memset(o, 0, sizeof(*o));
}

// Ground, vegetation, noise and water are not on a roof. The rest is kept: many
// chimneys are not classed as building.
static bool class_may_be_object(uint8_t c) {
    return !((c >= 2 && c <= 5) || c == 7 || c == 9 || c == 18 || c == 65 || c == 66);
}

// ── Faces ─────────────────────────────────────────────────────────

typedef struct bounds { double lo[3], hi[3]; } bounds_t;

static size_t face_points(const v7_ro_face_t* f) {
    size_t n = 0;
    for (uint32_t r = 0; r < f->n_rings; r++) n += f->ring_sizes[r];
    return n;
}

static bounds_t face_bounds(const v7_ro_face_t* f) {
    bounds_t b = {{DBL_MAX, DBL_MAX, DBL_MAX}, {-DBL_MAX, -DBL_MAX, -DBL_MAX}};
    const size_t n = face_points(f);
    for (size_t i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) {
            b.lo[k] = fmin(b.lo[k], f->points[3 * i + (size_t)k]);
            b.hi[k] = fmax(b.hi[k], f->points[3 * i + (size_t)k]);
        }
    return b;
}

// Is the point inside the rings, seen along axis `drop`?
static bool inside_rings(const v7_ro_face_t* f, const double p[3], int drop) {
    const int u = drop == 0 ? 1 : 0, v = drop == 2 ? 1 : 2;
    const double* q = f->points;
    bool in = false;
    for (uint32_t r = 0; r < f->n_rings; r++) {
        const uint32_t n = f->ring_sizes[r];
        for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
            const double *a = q + 3 * (size_t)i, *b = q + 3 * (size_t)j;
            if ((a[v] > p[v]) != (b[v] > p[v]) &&
                p[u] < (b[u] - a[u]) * (p[v] - a[v]) / (b[v] - a[v]) + a[u]) in = !in;
        }
        q += 3 * (size_t)n;
    }
    return in;
}

static double segment_distance2(const double p[3], const double a[3], const double b[3]) {
    double ab[3], ap[3], len2 = 0.0, t = 0.0, out = 0.0;
    for (int k = 0; k < 3; k++) {
        ab[k] = b[k] - a[k];
        ap[k] = p[k] - a[k];
        len2 += ab[k] * ab[k];
        t += ab[k] * ap[k];
    }
    t = len2 > 0.0 ? fmin(1.0, fmax(0.0, t / len2)) : 0.0;
    for (int k = 0; k < 3; k++) out += (ap[k] - t * ab[k]) * (ap[k] - t * ab[k]);
    return out;
}

// Is the point closer to the face than `reach`?
static bool near_face(const v7_ro_face_t* f, const bounds_t* b, const double p[3], double reach) {
    for (int k = 0; k < 3; k++)
        if (p[k] < b->lo[k] - reach || p[k] > b->hi[k] + reach) return false;
    const double off = f->normal[0] * p[0] + f->normal[1] * p[1] + f->normal[2] * p[2] + f->d;
    if (fabs(off) > reach) return false;
    int drop = 0;
    for (int k = 1; k < 3; k++)
        if (fabs(f->normal[k]) > fabs(f->normal[drop])) drop = k;
    const double on[3] = {p[0] - off * f->normal[0], p[1] - off * f->normal[1], p[2] - off * f->normal[2]};
    if (inside_rings(f, on, drop)) return true;
    const double* q = f->points;
    for (uint32_t r = 0; r < f->n_rings; r++) {
        const uint32_t n = f->ring_sizes[r];
        for (uint32_t i = 0, j = n - 1; i < n; j = i++)
            if (segment_distance2(p, q + 3 * (size_t)j, q + 3 * (size_t)i) < reach * reach) return true;
        q += 3 * (size_t)n;
    }
    return false;
}

typedef struct model {
    const v7_ro_face_t* faces;
    size_t              n;
    bounds_t*           box;
} model_t;

static double face_height(const v7_ro_face_t* f, double x, double y) {
    return -(f->d + f->normal[0] * x + f->normal[1] * y) / f->normal[2];
}

static bool is_roof(const v7_ro_face_t* f) {
    return f->kind == V7_RO_ROOF && f->n_rings > 0 && fabs(f->normal[2]) > 0.05;
}

// Highest roof over a plan position. False where there is none.
static bool roof_at(const model_t* m, double x, double y, double* z, size_t* face) {
    bool found = false;
    const double p[3] = {x, y, 0.0};
    for (size_t i = 0; i < m->n; i++) {
        const v7_ro_face_t* f = &m->faces[i];
        const bounds_t* b = &m->box[i];
        if (!is_roof(f) || x < b->lo[0] || x > b->hi[0] || y < b->lo[1] || y > b->hi[1]) continue;
        const double h = face_height(f, x, y);
        if ((found && h <= *z) || !inside_rings(f, p, 2)) continue;
        found = true;
        *z = h;
        *face = i;
    }
    return found;
}

static double plan_area(const v7_ro_face_t* f) {
    double sum = 0.0;
    const double* q = f->points;
    for (uint32_t r = 0; r < f->n_rings; r++) {
        const uint32_t n = f->ring_sizes[r];
        double a = 0.0;
        for (uint32_t i = 0, j = n - 1; i < n; j = i++)
            a += q[3 * (size_t)j] * q[3 * (size_t)i + 1] - q[3 * (size_t)i] * q[3 * (size_t)j + 1];
        sum += (r == 0 ? 0.5 : -0.5) * fabs(a);
        q += 3 * (size_t)n;
    }
    return sum;
}

// ── Groups ────────────────────────────────────────────────────────

static uint32_t find_root(uint32_t* parent, uint32_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

typedef struct loose { double p[3]; double above; uint32_t group; } loose_t;   // a point the model does not explain

static int cmp_x(const void* a, const void* b) {
    const loose_t *u = (const loose_t*)a, *v = (const loose_t*)b;
    for (int k = 0; k < 3; k++)
        if (u->p[k] != v->p[k]) return u->p[k] < v->p[k] ? -1 : 1;
    return 0;
}

static int cmp_group(const void* a, const void* b) {
    const loose_t *u = (const loose_t*)a, *v = (const loose_t*)b;
    if (u->group != v->group) return u->group < v->group ? -1 : 1;
    return cmp_x(a, b);
}

// Links points closer than `link` in plan and LINK_UP_M upwards, then sorts them by group.
static int group_points(loose_t* q, size_t n, double link) {
    uint32_t* parent = (uint32_t*)safe_malloc_array(n + 1, sizeof(*parent));
    if (!parent) return -1;
    for (size_t i = 0; i < n; i++) parent[i] = (uint32_t)i;
    qsort(q, n, sizeof(*q), cmp_x);
    for (size_t i = 0; i < n; i++)
        for (size_t j = i + 1; j < n && q[j].p[0] - q[i].p[0] <= link; j++) {
            const double dx = q[j].p[0] - q[i].p[0], dy = q[j].p[1] - q[i].p[1];
            if (dx * dx + dy * dy > link * link || fabs(q[j].p[2] - q[i].p[2]) > LINK_UP_M) continue;
            const uint32_t a = find_root(parent, (uint32_t)i), b = find_root(parent, (uint32_t)j);
            if (a != b) parent[a > b ? a : b] = a > b ? b : a;
        }
    for (size_t i = 0; i < n; i++) q[i].group = find_root(parent, (uint32_t)i);
    free(parent);
    qsort(q, n, sizeof(*q), cmp_group);
    return 0;
}

// ── Boxes ─────────────────────────────────────────────────────────

typedef struct span { double lo[2], hi[2]; } span_t;

static int cmp_double(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

// Moves one end of a range past a few stray values. `u` is sorted.
static void trim(const double* u, size_t n, double* lo, double* hi) {
    size_t left = (size_t)(STRAY_SHARE * (double)n), i = 0, j = n - 1;
    if (n >= 6 && left == 0) left = 1;
    for (size_t k = 1; k <= left; k++)
        if (u[k] - u[k - 1] > STRAY_M) i = k;
    for (size_t k = 1; k <= left && n - 1 - k > i; k++)
        if (u[n - k] - u[n - 1 - k] > STRAY_M) j = n - 1 - k;
    *lo = u[i];
    *hi = u[j];
}

// `work` is room for n numbers.
static span_t span_at(const loose_t* q, size_t n, double angle, double* work) {
    span_t s;
    const double c = cos(angle), k = sin(angle);
    for (int a = 0; a < 2; a++) {
        for (size_t i = 0; i < n; i++)
            work[i] = a == 0 ? c * q[i].p[0] + k * q[i].p[1] : -k * q[i].p[0] + c * q[i].p[1];
        qsort(work, n, sizeof(*work), cmp_double);
        trim(work, n, &s.lo[a], &s.hi[a]);
    }
    return s;
}

static double span_area(span_t s) {
    return fmax(0.1, s.hi[0] - s.lo[0]) * fmax(0.1, s.hi[1] - s.lo[1]);
}

// Direction of the roof: along its gutter, or along its longest side when it is level.
static double roof_angle(const v7_ro_face_t* f) {
    if (hypot(f->normal[0], f->normal[1]) > FLAT_ROOF * fabs(f->normal[2]))
        return atan2(f->normal[0], -f->normal[1]);
    double best = 0.0, angle = 0.0;
    for (uint32_t i = 0, n = f->ring_sizes[0], j = n - 1; i < n; j = i++) {
        const double dx = f->points[3 * (size_t)i] - f->points[3 * (size_t)j];
        const double dy = f->points[3 * (size_t)i + 1] - f->points[3 * (size_t)j + 1];
        if (hypot(dx, dy) <= best) continue;
        best = hypot(dx, dy);
        angle = atan2(dy, dx);
    }
    return angle;
}

typedef struct top { double slope, spread; } top_t;

// The plane through the points well inside a box: a solid thing stops the laser at its top,
// so they lie on it. Points below `from_z` do not count. Both numbers are 0 when there are too few points to tell.
static top_t fit_top(const loose_t* q, size_t n, const v7_ro_box_t* b, double from_z) {
    const double c = cos(b->angle), s = sin(b->angle);
    double m[3] = {0}, xx = 0, xy = 0, yy = 0, xz = 0, yz = 0, zz = 0;
    size_t k = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < n; i++) {
            if (q[i].p[2] < from_z) continue;
            const double dx = q[i].p[0] - b->centre[0], dy = q[i].p[1] - b->centre[1];
            if (fabs(c * dx + s * dy) > b->size[0] / 2 - EDGE_M || fabs(-s * dx + c * dy) > b->size[1] / 2 - EDGE_M) continue;
            if (pass == 0) {
                for (int a = 0; a < 3; a++) m[a] += q[i].p[a];
                k++;
                continue;
            }
            const double x = q[i].p[0] - m[0], y = q[i].p[1] - m[1], z = q[i].p[2] - m[2];
            xx += x * x; xy += x * y; yy += y * y; xz += x * z; yz += y * z; zz += z * z;
        }
        if (k < 6) return (top_t){0.0, 0.0};
        if (pass == 0)
            for (int a = 0; a < 3; a++) m[a] /= (double)k;
    }
    const double det = xx * yy - xy * xy;
    if (det < 1e-3 * (xx + yy) * (xx + yy)) return (top_t){0.0, sqrt(zz / (double)k)};
    const double gx = (yy * xz - xy * yz) / det, gy = (xx * yz - xy * xz) / det;
    return (top_t){hypot(gx, gy), sqrt(fmax(0.0, zz - gx * xz - gy * yz) / (double)k)};
}

typedef struct hits { const double* xy; size_t n; double per_m2; } hits_t;   // laser points on the roof

// Did the laser reach the roof below the box? Under something solid it cannot.
static bool seen_through(const v7_ro_box_t* b, const hits_t* roof) {
    const double w = b->size[0] / 2 - EDGE_M, l = b->size[1] / 2 - EDGE_M;
    if (w <= 0.0 || l <= 0.0) return false;
    const double c = cos(b->angle), s = sin(b->angle);
    size_t n = 0;
    for (size_t i = 0; i < roof->n; i++) {
        const double x = roof->xy[2 * i] - b->centre[0], y = roof->xy[2 * i + 1] - b->centre[1];
        n += fabs(c * x + s * y) < w && fabs(-s * x + c * y) < l;
    }
    return (double)n > fmax(SEEN_MIN_HITS, SEEN_SHARE * roof->per_m2 * 4.0 * w * l);
}

// Do the points lie in the planes of roofs beside them? Then the outlines of those roofs are too short.
static bool roof_goes_on(const model_t* m, const loose_t* q, size_t n) {
    size_t k = 0;
    for (size_t j = 0; j < n; j++) {
        const double* p = q[j].p;
        for (size_t i = 0; i < m->n; i++) {
            const v7_ro_face_t* f = &m->faces[i];
            if (!is_roof(f) || !near_face(f, &m->box[i], p, GOES_ON_M) ||
                fabs(f->normal[0] * p[0] + f->normal[1] * p[1] + f->normal[2] * p[2] + f->d) > GOES_ON_OFF_M) continue;
            k++;
            break;
        }
    }
    return (double)k >= GOES_ON_SHARE * (double)n;
}

// Is one end of the box higher than the other? The strip of a roof that sticks out of the model is
// too narrow for fit_top, but it still goes up or down along its length.
static bool ends_differ(const loose_t* q, size_t n, const v7_ro_box_t* b) {
    const int along = b->size[0] >= b->size[1] ? 0 : 1;
    const double len = b->size[along], c = cos(b->angle), s = sin(b->angle);
    if (len < 1.0) return false;
    // The second highest point of each end, so that one stray point does not count.
    double first[2] = {-DBL_MAX, -DBL_MAX}, top[2] = {-DBL_MAX, -DBL_MAX};
    for (size_t i = 0; i < n; i++) {
        const double dx = q[i].p[0] - b->centre[0], dy = q[i].p[1] - b->centre[1];
        const double u = along == 0 ? c * dx + s * dy : -s * dx + c * dy;
        if (fabs(u) <= len / 6.0) continue;
        const int e = u > 0.0;
        top[e] = fmax(top[e], fmin(first[e], q[i].p[2]));
        first[e] = fmax(first[e], q[i].p[2]);
    }
    if (top[0] == -DBL_MAX || top[1] == -DBL_MAX) return false;
    return fabs(top[1] - top[0]) > fmax(ENDS_M, SLOPED_TOP * len * 2.0 / 3.0);
}

// `z` is room for n heights. False when no box can be placed.
static bool make_box(const model_t* m, const loose_t* q, size_t n, const hits_t* roof,
                     const v7_ro_params_t* params, double* z, v7_ro_box_t* b) {
    double mid[2] = {0}, h = 0.0, lowest = DBL_MAX;
    size_t face = 0;
    for (size_t i = 0; i < n; i++) {
        mid[0] += q[i].p[0] / (double)n;
        mid[1] += q[i].p[1] / (double)n;
        lowest = fmin(lowest, q[i].above);
    }
    if (!roof_at(m, mid[0], mid[1], &h, &face) && !roof_at(m, q[0].p[0], q[0].p[1], &h, &face)) return false;
    const v7_ro_face_t* f = &m->faces[face];

    double angle = roof_angle(f);
    span_t s = span_at(q, n, angle, z);
    double best = TURN_COST * span_area(s);
    for (int deg = 0; deg < 90; deg += 3) {
        const span_t t = span_at(q, n, deg * PI / 180.0, z);
        if (span_area(t) >= best) continue;
        best = span_area(t);
        angle = deg * PI / 180.0;
        s = t;
    }
    memset(b, 0, sizeof(*b));
    b->plane_id = f->plane_id;
    b->n_points = (uint32_t)n;
    b->angle = fmod(angle + 2.0 * PI, PI);
    const double c = cos(angle), k = sin(angle), u = (s.lo[0] + s.hi[0]) / 2, v = (s.lo[1] + s.hi[1]) / 2;
    b->centre[0] = c * u - k * v;
    b->centre[1] = k * u + c * v;
    for (int a = 0; a < 2; a++) b->size[a] = fmax(THIN_M, s.hi[a] - s.lo[a]);

    for (size_t i = 0; i < n; i++) z[i] = q[i].p[2];
    qsort(z, n, sizeof(*z), cmp_double);
    b->z_top = z[(size_t)(TOP_SHARE * (double)(n - 1) + 0.5)];
    // The box reaches down to the roof everywhere, so that it does not hover on a slope.
    b->z_base = roof_at(m, b->centre[0], b->centre[1], &h, &face) ? h : face_height(f, b->centre[0], b->centre[1]);
    b->height = b->z_top - b->z_base;
    for (int i = 0; i < 4; i++) {
        const double du = (i & 1 ? 0.5 : -0.5) * b->size[0], dv = (i & 2 ? 0.5 : -0.5) * b->size[1];
        const double x = b->centre[0] + c * du - k * dv, y = b->centre[1] + k * du + c * dv;
        if (roof_at(m, x, y, &h, &face)) b->z_base = fmin(b->z_base, h);
    }

    size_t at_top = 0;
    for (size_t i = 0; i < n; i++) at_top += z[i] > b->z_top - TOP_BAND_M;
    const double area = b->size[0] * b->size[1];
    const double share = (double)at_top / (double)n;
    // A few hits on the sides must not tilt the top.
    const bool sloped = area > SLOPED_AREA_M2 && fit_top(q, n, b, b->z_top - 2.0 * TOP_BAND_M).slope > SLOPED_TOP;
    if (lowest > FLOATING_M || fit_top(q, n, b, -DBL_MAX).spread > ROUGH_TOP_M || seen_through(b, roof))
        b->kind = V7_RO_SEE_THROUGH;
    else if (area > params->max_area_m2 || sloped || share < TOP_BAND_SHARE ||
             (share < LEVEL_SHARE && ends_differ(q, n, b)) || roof_goes_on(m, q, n))
        b->kind = V7_RO_ROOF_PART;
    return true;
}

// A small level roof with a lower roof all around it.
static bool raised_roof(const model_t* m, size_t index, double min_height, v7_ro_box_t* b) {
    const v7_ro_face_t* f = &m->faces[index];
    if (!is_roof(f) || f->n_rings != 1 || plan_area(f) > RAISED_AREA_M2 ||
        hypot(f->normal[0], f->normal[1]) > SLOPED_TOP * fabs(f->normal[2])) return false;
    const uint32_t n = f->ring_sizes[0];
    double turn = 0.0, lowest = DBL_MAX, h = 0.0;
    size_t below = 0;
    for (uint32_t i = 0, j = n - 1; i < n; j = i++)
        turn += f->points[3 * (size_t)j] * f->points[3 * (size_t)i + 1] - f->points[3 * (size_t)i] * f->points[3 * (size_t)j + 1];
    for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
        const double *p = f->points + 3 * (size_t)j, *q = f->points + 3 * (size_t)i;
        const double len = hypot(q[0] - p[0], q[1] - p[1]);
        if (len < 1e-6) continue;
        const double out = (turn > 0.0 ? AROUND_M : -AROUND_M) / len;
        const int steps = 1 + (int)(len / AROUND_M);
        for (int k = 0; k < steps; k++) {
            const double t = (k + 0.5) / steps;
            const double x = p[0] + t * (q[0] - p[0]) + out * (q[1] - p[1]);
            const double y = p[1] + t * (q[1] - p[1]) - out * (q[0] - p[0]);
            size_t face = 0;
            if (!roof_at(m, x, y, &h, &face)) return false;
            if (face == index) continue;      // a notch in the outline
            if (h > face_height(f, x, y) - min_height) return false;
            if (h < lowest) { lowest = h; below = face; }
        }
    }
    if (lowest == DBL_MAX) return false;
    memset(b, 0, sizeof(*b));
    double best = DBL_MAX;
    for (uint32_t e = 0, d = n - 1; e < n; d = e++) {
        const double angle = atan2(f->points[3 * (size_t)e + 1] - f->points[3 * (size_t)d + 1],
                                   f->points[3 * (size_t)e] - f->points[3 * (size_t)d]);
        const double c = cos(angle), s = sin(angle);
        span_t r = {{DBL_MAX, DBL_MAX}, {-DBL_MAX, -DBL_MAX}};
        for (uint32_t i = 0; i < n; i++) {
            const double x = f->points[3 * (size_t)i], y = f->points[3 * (size_t)i + 1];
            const double u[2] = {c * x + s * y, -s * x + c * y};
            for (int a = 0; a < 2; a++) { r.lo[a] = fmin(r.lo[a], u[a]); r.hi[a] = fmax(r.hi[a], u[a]); }
        }
        if (span_area(r) >= best) continue;
        best = span_area(r);
        const double u = (r.lo[0] + r.hi[0]) / 2, v = (r.lo[1] + r.hi[1]) / 2;
        b->centre[0] = c * u - s * v;
        b->centre[1] = s * u + c * v;
        b->size[0] = r.hi[0] - r.lo[0];
        b->size[1] = r.hi[1] - r.lo[1];
        b->angle = fmod(angle + 2.0 * PI, PI);
    }
    if (fmin(b->size[0], b->size[1]) < THIN_M) return false;
    b->kind = V7_RO_IN_MODEL;
    b->plane_id = m->faces[below].plane_id;
    b->z_base = lowest;
    b->z_top = face_height(f, b->centre[0], b->centre[1]);
    b->height = b->z_top - face_height(&m->faces[below], b->centre[0], b->centre[1]);
    return true;
}

int v7_ro_compute(const v7_ro_face_t* faces, size_t n_faces,
                  const double* points, const uint8_t* classes, size_t n_points,
                  const v7_ro_params_t* params, v7_ro_outputs_t* out) {
    memset(out, 0, sizeof(*out));
    if (n_faces == 0 || n_points == 0) return 0;
    int rc = -1;
    model_t m = {faces, n_faces, (bounds_t*)safe_malloc_array(n_faces, sizeof(bounds_t))};
    loose_t* q = (loose_t*)safe_malloc_array(n_points, sizeof(*q));
    double* xy = (double*)safe_malloc_array(n_points, 2 * sizeof(double));
    double* z = (double*)safe_malloc_array(n_points, sizeof(double));
    if (!m.box || !q || !xy || !z) goto done;
    double area = 0.0;
    for (size_t i = 0; i < n_faces; i++) {
        m.box[i] = face_bounds(&faces[i]);
        if (is_roof(&faces[i])) area += plan_area(&faces[i]);
    }

    size_t n = 0, n_roof = 0;
    for (size_t i = 0; i < n_points; i++) {
        const double* p = points + 3 * i;
        double h = 0.0;
        size_t face = 0;
        if (!roof_at(&m, p[0], p[1], &h, &face)) continue;
        if (near_face(&faces[face], &m.box[face], p, ROOF_NEAR_M)) {
            xy[2 * n_roof] = p[0];
            xy[2 * n_roof++ + 1] = p[1];
            continue;
        }
        if (p[2] <= h || (classes && !class_may_be_object(classes[i]))) continue;
        bool explained = false;
        for (size_t f = 0; f < n_faces && !explained; f++)
            explained = near_face(&faces[f], &m.box[f], p, params->min_height_m);
        if (explained) continue;
        q[n] = (loose_t){.p = {p[0], p[1], p[2]}, .above = p[2] - h};
        n++;
    }
    const hits_t roof = {xy, n_roof, area > 0.0 ? (double)n_roof / area : 0.0};
    if (n_roof == 0) { rc = 0; goto done; }
    if (group_points(q, n, fmin(LINK_MAX_M, fmax(LINK_MIN_M, LINK_SPACINGS / sqrt(roof.per_m2)))) != 0) goto done;

    out->boxes = (v7_ro_box_t*)safe_malloc_array(n + n_faces, sizeof(*out->boxes));
    if (!out->boxes) goto done;
    for (size_t i = 0, j; i < n; i = j) {
        for (j = i + 1; j < n && q[j].group == q[i].group; j++) {}
        if (j - i < (size_t)(params->min_points > 0 ? params->min_points : 1)) continue;
        if (make_box(&m, q + i, j - i, &roof, params, z, &out->boxes[out->n_boxes])) out->n_boxes++;
    }
    for (size_t i = 0; i < n_faces; i++) {
        v7_ro_box_t* b = &out->boxes[out->n_boxes];
        if (!raised_roof(&m, i, params->min_height_m, b)) continue;
        for (size_t k = 0; k < n_points; k++)
            b->n_points += near_face(&faces[i], &m.box[i], points + 3 * k, ROOF_NEAR_M);
        out->n_boxes++;
    }
    rc = 0;
done:
    free(m.box);
    free(q);
    free(xy);
    free(z);
    return rc;
}
