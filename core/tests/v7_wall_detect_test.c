// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_wall_detect_test.c
//
// Implementation tests for v7-wall-detect, on hand-made roof outlines and points.
// Frame: metres, y up. Roof outlines are given in plan as (x, z).

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE   700

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Include the impl source directly so the test TU owns the compute symbols.
#include "v7-wall-detect-impl.c"

// ─── harness ────────────────────────────────────────────────────────
static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            g_failed++;                                                                            \
        }                                                                                          \
    } while (0)

#define CHECK_CLOSE(a, b, eps)                                                                     \
    do {                                                                                           \
        double _a = (a), _b = (b);                                                                 \
        g_checks++;                                                                                \
        if (fabs(_a - _b) > (eps)) {                                                               \
            fprintf(stderr, "FAIL %s:%d: %s ~= %s (got %.12g, want %.12g)\n",                       \
                    __FILE__, __LINE__, #a, #b, _a, _b);                                            \
            g_failed++;                                                                            \
        }                                                                                          \
    } while (0)

// ─── helpers ────────────────────────────────────────────────────────

#define MAX_PTS 20000

typedef struct {
    v7_wd_input_plane_t planes[8];
    size_t n_planes;
    v7_wd_input_ring_t rings[8];
    size_t n_rings;
    double ring_pts[8][8 * 3];
    v7_wd_shared_edge_t shared[4];
    size_t n_shared;
    float pos[3 * MAX_PTS];
    int32_t owner[MAX_PTS];
    size_t n_pts;
} fixture_t;

static fixture_t fx;

static void add_point(double x, double y, double z, int32_t owner) {
    fx.pos[3 * fx.n_pts] = (float)x;
    fx.pos[3 * fx.n_pts + 1] = (float)y;
    fx.pos[3 * fx.n_pts + 2] = (float)z;
    fx.owner[fx.n_pts++] = owner;
}

// Points every 0.25 m on y = h + slope * x over a rectangle.
static void add_surface(double x0, double z0, double x1, double z1, double h, double slope, int32_t owner) {
    for (double x = x0 + 0.125; x < x1; x += 0.25)
        for (double z = z0 + 0.125; z < z1; z += 0.25) add_point(x, h + slope * x, z, owner);
}

static v7_wd_input_plane_t* add_plane(uint32_t id, uint8_t type, double nx, double ny, double nz, double d) {
    v7_wd_input_plane_t* p = &fx.planes[fx.n_planes++];
    memset(p, 0, sizeof(*p));
    p->id = id;
    p->plane_type = type;
    p->normal[0] = nx; p->normal[1] = ny; p->normal[2] = nz;
    p->d = d;
    p->tilt_deg = acos(fabs(ny)) * 180.0 / M_PI;
    return p;
}

// Rectangular roof y = h + slope * x, with its outline and its points.
static void add_roof(uint32_t id, double x0, double z0, double x1, double z1, double h, double slope) {
    const double k = 1.0 / sqrt(1.0 + slope * slope);
    add_plane(id, RG_PLANE_TYPE_ROOF, -slope * k, k, 0.0, -h * k);
    const double xz[4][2] = {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
    double* v = fx.ring_pts[fx.n_rings];
    for (int i = 0; i < 4; i++) {
        v[3 * i] = xz[i][0];
        v[3 * i + 1] = h + slope * xz[i][0];
        v[3 * i + 2] = xz[i][1];
    }
    fx.rings[fx.n_rings++] = (v7_wd_input_ring_t){.plane_id = id, .n_points = 4, .points = v};
    add_surface(x0, z0, x1, z1, h, slope, (int32_t)id);
}

// Flat ground at y = 0 around the origin, with a hole where the building is.
static void add_ground(double x0, double z0, double x1, double z1) {
    add_plane(90, RG_PLANE_TYPE_GROUND, 0.0, 1.0, 0.0, 0.0)->rejected = true;
    for (double x = -10; x < 20; x += 0.5)
        for (double z = -10; z < 20; z += 0.5)
            if (x < x0 || x > x1 || z < z0 || z > z1) add_point(x, 0.0, z, 90);
}

static void reset(void) { memset(&fx, 0, sizeof(fx)); }

static v7_wd_outputs_t run(void) {
    v7_wd_params_t params; v7_wd_params_default(&params);
    v7_wd_outputs_t out;
    const int rc = v7_wd_compute(fx.planes, fx.n_planes, fx.rings, fx.n_rings, fx.shared, fx.n_shared, fx.pos, fx.n_pts,
                                 fx.owner, 0.12, 100, 1000, &params, &out);
    CHECK(rc == 0);
    CHECK(out.n_wall_corners == 4 * out.n_wall_planes);
    CHECK(out.n_walls_created + out.n_walls_merged == out.n_wall_planes);
    return out;
}

// The wall facing (nx, nz) at distance `off` from the origin, or -1.
static int find_wall(const v7_wd_outputs_t* o, double nx, double nz, double off) {
    for (size_t i = 0; i < o->n_wall_planes; i++) {
        const v7_wd_wall_plane_t* w = &o->wall_planes[i];
        if (w->normal[0] * nx + w->normal[2] * nz > 0.99 && fabs(-w->d - off) < 0.1) return (int)i;
    }
    return -1;
}

static double total_area(const v7_wd_outputs_t* o) {
    double a = 0.0;
    for (size_t i = 0; i < o->n_wall_planes; i++) a += o->wall_planes[i].area_m2;
    return a;
}

// ─── tests ──────────────────────────────────────────────────────────

static void test_bad_and_empty_inputs(void) {
    fprintf(stderr, "== test_bad_and_empty_inputs\n");
    v7_wd_params_t params; v7_wd_params_default(&params);
    v7_wd_outputs_t out;
    CHECK(v7_wd_compute(NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0.12, 0, 0, &params, &out) == -1);
    reset();
    add_ground(0, 0, 0, 0);
    out = run();                       // no roof at all
    CHECK(out.n_wall_planes == 0);
    v7_wd_outputs_free(&out);
}

// No overhang: four walls right under the edges, from the roof to the ground.
static void test_box_without_overhang(void) {
    fprintf(stderr, "== test_box_without_overhang\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (double y = 0.5; y < 5.0; y += 0.25)
        for (double z = 0.5; z < 6.0; z += 0.5) add_point(8.0, y, z, -1);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK_CLOSE(total_area(&out), 2 * (8 + 6) * 5.0, 0.5);
    const int w = find_wall(&out, 1, 0, 8.0);
    CHECK(w >= 0);
    if (w >= 0) {
        CHECK(out.wall_planes[w].id >= 100);
        CHECK(out.wall_planes[w].overhang_source == V7_WD_OVERHANG_SEEN);
        CHECK(out.wall_planes[w].roof_plane_id == 1);
        CHECK(out.n_points_grabbed > 0);
        for (size_t i = 0; i < fx.n_pts; i++)
            if (fx.pos[3 * i] == 8.0f && fx.pos[3 * i + 1] > 0.0f && fx.pos[3 * i + 1] < 5.0f &&
                fx.owner[i] != 90)
                CHECK(fx.owner[i] == (int32_t)out.wall_planes[w].id);
    }
    v7_wd_outputs_free(&out);
}

// Wall points 0.6 m behind one eave: that wall stands there, the unseen ones
// take the same overhang, and all four close at the corners.
static void test_overhang_from_points(void) {
    fprintf(stderr, "== test_overhang_from_points\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (double y = 0.5; y < 4.0; y += 0.25)
        for (double z = 0.8; z < 5.2; z += 0.5) add_point(7.4, y, z, -1);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 7.4) >= 0);
    CHECK(find_wall(&out, -1, 0, -0.6) >= 0);
    CHECK(find_wall(&out, 0, 1, 5.4) >= 0);
    CHECK(find_wall(&out, 0, -1, -0.6) >= 0);
    CHECK_CLOSE(total_area(&out), 2 * (6.8 + 4.8) * 5.0, 0.5);
    v7_wd_outputs_free(&out);
}

// The same house with a neighbour at x = 0, whose footprint is 0.3 m off. That
// wall gets no overhang. One that is shared along less than half of the eave, or
// lies further away, changes nothing.
static void test_shared_wall_has_no_overhang(void) {
    fprintf(stderr, "== test_shared_wall_has_no_overhang\n");
    const struct { v7_wd_shared_edge_t edge; double wall; } cases[] = {
        {{-0.3, 6, -0.3, 0}, 0.0}, {{-0.3, 0, -0.3, 2}, -0.6}, {{-2, 0, -2, 6}, -0.6}, {{-3, 0, 3, 0}, -0.6}};
    for (size_t i = 0; i < 4; i++) {
        reset();
        add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
        add_ground(0, 0, 8, 6);
        for (double y = 0.5; y < 4.0; y += 0.25)
            for (double z = 0.8; z < 5.2; z += 0.5) add_point(7.4, y, z, -1);
        fx.shared[0] = cases[i].edge;
        fx.n_shared = 1;
        v7_wd_outputs_t out = run();
        CHECK(out.n_wall_planes == 4);
        CHECK(find_wall(&out, -1, 0, cases[i].wall) >= 0);
        CHECK(find_wall(&out, 1, 0, 7.4) >= 0);
        CHECK(find_wall(&out, 0, 1, 5.4) >= 0);
        v7_wd_outputs_free(&out);
    }
}

// A hedge just inside one eave, and the ground deeper under the same eave where
// the hedge ends: the wall stands behind that ground, not in the hedge.
static void test_hedge_is_no_wall(void) {
    fprintf(stderr, "== test_hedge_is_no_wall\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (double y = 0.5; y < 2.0; y += 0.5)
        for (double z = 1.2; z < 2.8; z += 0.5) add_point(7.8, y, z, -1);
    for (double z = 3.4; z < 5.0; z += 0.25) add_point(7.3, 0.0, z, 90);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 7.3) >= 0);
    CHECK(find_wall(&out, 1, 0, 7.8) < 0);
    v7_wd_outputs_free(&out);
}

// Points in the rooms, seen through the windows, do not speak against a wall.
static void test_windows_keep_the_wall(void) {
    fprintf(stderr, "== test_windows_keep_the_wall\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (double y = 0.5; y < 4.0; y += 0.5)
        for (double z = 1.2; z < 5.0; z += 0.5) {
            add_point(7.4, y, z, -1);
            add_point(7.0, y, z + 0.1, -1);
            if (y < 2.0) add_point(6.8, 0.0, z + 0.1, 90);
        }
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 7.4) >= 0);
    v7_wd_outputs_free(&out);
}

// One stray point beside a wall that the laser hardly hit does not make it a hedge.
static void test_stray_point_keeps_the_wall(void) {
    fprintf(stderr, "== test_stray_point_keeps_the_wall\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (int i = 0; i < 6; i++) add_point(7.4, 1.0 + 0.4 * i, 1.2 + 0.3 * i, -1);
    add_point(7.0, 1.5, 4.5, -1);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 7.4) >= 0);
    v7_wd_outputs_free(&out);
}

// Nothing seen under the eaves: the default overhang applies.
static void test_default_overhang(void) {
    fprintf(stderr, "== test_default_overhang\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 7.7) >= 0);
    if (out.n_wall_planes) CHECK(out.wall_planes[0].overhang_source == V7_WD_OVERHANG_GUESSED);
    v7_wd_outputs_free(&out);
}

// No wall seen, but the ground 0.4 m far under three eaves, and 1.2 m under one
// whose outline lies too far out. Only that one takes its wall so far in.
static void test_one_wrong_eave_moves_one_wall(void) {
    fprintf(stderr, "== test_one_wrong_eave_moves_one_wall\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    for (double t = 1.5; t < 4.5; t += 0.25) {
        add_point(6.8, 0.0, t, 90);
        add_point(0.4, 0.0, t, 90);
        add_point(t, 0.0, 0.4, 90);
        add_point(t, 0.0, 5.6, 90);
    }
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 4);
    CHECK(find_wall(&out, 1, 0, 6.8) >= 0);
    CHECK(find_wall(&out, -1, 0, -0.4) >= 0);
    CHECK(find_wall(&out, 0, 1, 5.6) >= 0);
    CHECK(find_wall(&out, 0, -1, -0.4) >= 0);
    v7_wd_outputs_free(&out);
}

// The next side of a hip roof passes just under this one near their hip. Its
// points are not ground seen under the eave, so they must not move the wall in.
static void test_next_roof_side_is_not_ground(void) {
    fprintf(stderr, "== test_next_roof_side_is_not_ground\n");
    reset();
    add_roof(1, 0, 0, 3, 8, 3.0, 2.0);
    add_roof(2, 1, 1, 1.5, 2.5, 2.5, 2.0);
    add_ground(0, 0, 3, 8);
    v7_wd_outputs_t out = run();
    CHECK(find_wall(&out, -1, 0, -0.3) >= 0);
    v7_wd_outputs_free(&out);
}

// Two slopes meeting at a ridge: walls all around, none under the ridge.
static void test_no_wall_under_ridge(void) {
    fprintf(stderr, "== test_no_wall_under_ridge\n");
    reset();
    add_roof(1, 0, 0, 4, 10, 3.0, 0.5);
    add_roof(2, 4, 0, 8, 10, 7.0, -0.5);
    add_ground(0, 0, 8, 10);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 6);     // two eaves, two halves per gable end
    CHECK(find_wall(&out, 1, 0, 4.0) < 0);
    CHECK(find_wall(&out, -1, 0, -4.0) < 0);
    v7_wd_outputs_free(&out);
}

// A low roof against a high one: the high wall stops at the low roof, and
// the low roof has no wall on the shared side.
static void test_wall_stands_on_lower_roof(void) {
    fprintf(stderr, "== test_wall_stands_on_lower_roof\n");
    reset();
    add_roof(1, 0, 0, 6, 6, 8.0, 0.0);
    add_roof(2, 6, 0, 10, 6, 3.0, 0.0);
    add_ground(0, 0, 10, 6);
    for (double y = 3.5; y < 8.0; y += 0.25)
        for (double z = 0.5; z < 6.0; z += 0.5) add_point(6.0, y, z, -1);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 7);
    CHECK(find_wall(&out, -1, 0, -6.0) < 0);
    const int w = find_wall(&out, 1, 0, 6.0);
    CHECK(w >= 0);
    if (w >= 0) {
        CHECK_CLOSE(out.wall_corners[4 * w].point[1], 8.0, 1e-6);
        CHECK_CLOSE(out.wall_corners[4 * w + 2].point[1], 3.0, 1e-6);
    }
    v7_wd_outputs_free(&out);
}

// The model misses a roof face, but the LiDAR shows the roof goes on.
static void test_no_wall_where_points_continue_the_roof(void) {
    fprintf(stderr, "== test_no_wall_where_points_continue_the_roof\n");
    reset();
    add_roof(1, 0, 0, 6, 6, 5.0, 0.0);
    add_surface(6, 0, 9, 6, 8.0, -0.5, -1);
    add_ground(0, 0, 9, 6);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes == 3);
    for (size_t i = 0; i < out.n_wall_planes; i++) CHECK(out.wall_planes[i].normal[0] < 0.5);
    v7_wd_outputs_free(&out);
}

// A raw wall plane lends its id to the wall built in the same place, once.
static void test_raw_wall_keeps_its_id(void) {
    fprintf(stderr, "== test_raw_wall_keeps_its_id\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_ground(0, 0, 8, 6);
    add_plane(7, RG_PLANE_TYPE_WALL, -1.0, 0.0, 0.0, 8.0);   // x = 8, facing in
    for (double y = 0.5; y < 4.0; y += 0.25)
        for (double z = 0.5; z < 6.0; z += 0.5) add_point(8.0, y, z, 7);
    v7_wd_outputs_t out = run();
    CHECK(out.n_walls_merged == 1);
    CHECK(out.n_walls_created == 3);
    const int w = find_wall(&out, 1, 0, 8.0);
    CHECK(w >= 0);
    if (w >= 0) CHECK(out.wall_planes[w].id == 7 && out.wall_planes[w].is_merged);
    v7_wd_outputs_free(&out);
}

// A car under the eave: the wall does not move to it, and it gets no walls.
static void test_other_carries_no_wall(void) {
    fprintf(stderr, "== test_other_carries_no_wall\n");
    reset();
    add_roof(1, 0, 0, 8, 6, 5.0, 0.0);
    add_roof(2, 7.6, 1, 9.4, 5, 1.4, 0.0);
    fx.planes[1].plane_type = RG_PLANE_TYPE_OTHER;
    add_ground(0, 0, 9.4, 6);
    for (double y = 2.0; y < 4.0; y += 0.5)
        for (double z = 0.8; z < 5.2; z += 0.5) add_point(7.4, y, z, -1);
    v7_wd_outputs_t out = run();
    CHECK(out.n_wall_planes > 0);
    CHECK(find_wall(&out, 1, 0, 7.4) >= 0);
    for (size_t i = 0; i < out.n_wall_planes; i++) CHECK(out.wall_planes[i].roof_plane_id == 1);
    v7_wd_outputs_free(&out);
}

int main(void) {
    test_bad_and_empty_inputs();
    test_box_without_overhang();
    test_overhang_from_points();
    test_shared_wall_has_no_overhang();
    test_hedge_is_no_wall();
    test_windows_keep_the_wall();
    test_stray_point_keeps_the_wall();
    test_default_overhang();
    test_one_wrong_eave_moves_one_wall();
    test_next_roof_side_is_not_ground();
    test_no_wall_under_ridge();
    test_wall_stands_on_lower_roof();
    test_no_wall_where_points_continue_the_roof();
    test_raw_wall_keeps_its_id();
    test_other_carries_no_wall();
    fprintf(stderr, "\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
