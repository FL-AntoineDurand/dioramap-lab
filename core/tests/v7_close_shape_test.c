// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_close_shape_test.c
//
// Implementation tests for v7-close-shape, on hand-made roof and wall
// polygons. Frame: metres, z up. Whatever the input, the output must be one
// closed shape: every edge is walked once in each direction.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v7-close-shape-impl.h"
#include "v7-plan-cells.h"
#include "v7-roof-graph-format.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

// ─── input ──────────────────────────────────────────────────────────

#define MAX_IN 32

static v7_cs_plane_t planes[MAX_IN];
static v7_cs_polygon_t polygons[MAX_IN];
static double points[MAX_IN][3 * 8];
static size_t n_in;

static void reset(void) { n_in = 0; }

// Roof z = a*x + b*y + c over a plan outline given as x, y pairs.
static void roof(double a, double b, double c, const double* xy, size_t n) {
    const double len = sqrt(a * a + b * b + 1.0);
    planes[n_in] = (v7_cs_plane_t){.id = 10 + (uint32_t)n_in, .type = RG_PLANE_TYPE_ROOF,
                                   .normal = {-a / len, -b / len, 1.0 / len}, .d = -c / len};
    for (size_t i = 0; i < n; i++) {
        points[n_in][3 * i] = xy[2 * i];
        points[n_in][3 * i + 1] = xy[2 * i + 1];
        points[n_in][3 * i + 2] = a * xy[2 * i] + b * xy[2 * i + 1] + c;
    }
    polygons[n_in] = (v7_cs_polygon_t){.plane_id = planes[n_in].id, .points = points[n_in], .n_points = n};
    n_in++;
}

static void flat_roof(double x0, double y0, double x1, double y1, double z) {
    const double xy[] = {x0, y0, x1, y0, x1, y1, x0, y1};
    roof(0, 0, z, xy, 4);
}

// Wall as v7-wall-detect writes it: outside on the left of a→b.
static void wall(double ax, double ay, double az, double bx, double by, double bz, double bottom) {
    const double len = hypot(bx - ax, by - ay), nx = -(by - ay) / len, ny = (bx - ax) / len;
    const double p[] = {ax, ay, az, bx, by, bz, bx, by, bottom, ax, ay, bottom};
    planes[n_in] = (v7_cs_plane_t){.id = 10 + (uint32_t)n_in, .type = RG_PLANE_TYPE_WALL,
                                   .normal = {nx, ny, 0}, .d = -(nx * ax + ny * ay)};
    memcpy(points[n_in], p, sizeof(p));
    polygons[n_in] = (v7_cs_polygon_t){.plane_id = planes[n_in].id, .points = points[n_in], .n_points = 4};
    n_in++;
}

// ─── output ─────────────────────────────────────────────────────────

static const double* laser = NULL;   // laser points, for the tests that need them
static const int* laser_planes = NULL;
static size_t n_laser = 0;

static v7_cs_outputs_t out;

static void run(void) {
    v7_cs_outputs_free(&out);
    CHECK(v7_cs_compute(planes, n_in, polygons, n_in, laser, laser_planes, n_laser, &out) == 0);

    // Threads that help do not change the result.
    thread_pool_t* pool = pool_create(3, 4);
    v7_cs_outputs_t shared;
    CHECK(v7_cs_compute_round(planes, n_in, polygons, n_in, laser, laser_planes, n_laser, NULL, 0, pool, &shared) == 0);
    CHECK(shared.n_points == out.n_points && shared.n_indices == out.n_indices && shared.n_faces == out.n_faces);
    if (shared.n_points == out.n_points && shared.n_indices == out.n_indices && out.n_points) {
        CHECK(memcmp(shared.points, out.points, 3 * out.n_points * sizeof(double)) == 0);
        CHECK(memcmp(shared.indices, out.indices, out.n_indices * sizeof(uint32_t)) == 0);
    }
    v7_cs_outputs_free(&shared);
    pool_shutdown(pool);
    pool_destroy(pool);
}

// Number of edges not walked as often one way as the other. 0 for a closed shape.
static int open_edges(void) {
    int open = 0;
    for (size_t f = 0; f < out.n_faces; f++) {
        if (out.faces[f].kind == V7_CS_OVERHANG) continue;
        for (uint32_t r = 0; r < out.faces[f].n_rings; r++) {
            const v7_cs_ring_t g = out.rings[out.faces[f].first_ring + r];
            for (uint32_t i = 0; i < g.n; i++) {
                const uint32_t a = out.indices[g.first + i], b = out.indices[g.first + (i + 1) % g.n];
                int balance = 0;
                for (size_t e = 0; e < out.n_faces; e++) {
                    if (out.faces[e].kind == V7_CS_OVERHANG) continue;
                    for (uint32_t s = 0; s < out.faces[e].n_rings; s++) {
                        const v7_cs_ring_t h = out.rings[out.faces[e].first_ring + s];
                        for (uint32_t k = 0; k < h.n; k++) {
                            const uint32_t c = out.indices[h.first + k], d = out.indices[h.first + (k + 1) % h.n];
                            balance += (c == a && d == b) - (c == b && d == a);
                        }
                    }
                }
                open += balance != 0;
            }
        }
    }
    return open;
}

static double volume(void) {
    double v = 0.0;
    for (size_t f = 0; f < out.n_faces; f++)
        if (out.faces[f].kind != V7_CS_OVERHANG) v -= out.faces[f].area_m2 * out.faces[f].d / 3.0;
    return v;
}

static double area(v7_cs_kind_t kind) {
    double a = 0.0;
    for (size_t f = 0; f < out.n_faces; f++) a += out.faces[f].kind == kind ? out.faces[f].area_m2 : 0.0;
    return a;
}

static int count(v7_cs_kind_t kind) {
    int n = 0;
    for (size_t f = 0; f < out.n_faces; f++) n += out.faces[f].kind == kind;
    return n;
}

// ─── tests ──────────────────────────────────────────────────────────

static void test_nothing(void) {
    reset();
    run();
    CHECK(out.n_faces == 0 && out.n_points == 0);
}

// Walls missing altogether are added.
static void test_box_without_walls(void) {
    reset();
    flat_roof(0, 0, 6, 10, 3);
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_ROOF) == 1 && count(V7_CS_WALL) == 4 && count(V7_CS_FLOOR) == 1 && count(V7_CS_OVERHANG) == 0);
    CHECK(out.n_points == 8);
    CHECK_CLOSE(area(V7_CS_ROOF), 60, 1e-6);
}

// A gable roof 0.5 m past its side walls; the walls overshoot and cross at the corners.
static void test_gable_with_eaves(void) {
    const double left[] = {-3.5, 0, 0, 0, 0, 10, -3.5, 10}, right[] = {0, 0, 3.5, 0, 3.5, 10, 0, 10};
    reset();
    roof(1, 0, 6, left, 4);
    roof(-1, 0, 6, right, 4);
    wall(-3, -0.4, 3, -3, 10.4, 3, 0);
    wall(3, 10.4, 3, 3, -0.4, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(volume(), 6 * 10 * 4.5, 0.1);
    CHECK_CLOSE(area(V7_CS_ROOF), 60 * sqrt(2.0), 0.05);
    CHECK_CLOSE(area(V7_CS_WALL), 2 * 10 * 3 + 2 * 6 * 4.5, 0.05);
    CHECK_CLOSE(area(V7_CS_OVERHANG), 10 * sqrt(2.0), 0.05);
    CHECK(count(V7_CS_ROOF) == 2 && count(V7_CS_WALL) == 4 && count(V7_CS_OVERHANG) == 2);
    // The detected walls and the roofs keep their ids.
    for (uint32_t id = 10; id < 14; id++) {
        int found = 0;
        for (size_t f = 0; f < out.n_faces; f++) found += out.faces[f].plane_id == id;
        CHECK(found == 1);
    }
}

// Outlines 0.4 m apart and overlapping by 0.4 m both meet in one ridge.
static void test_gap_and_overlap(void) {
    for (int k = 0; k < 2; k++) {
        const double g = k ? -0.2 : 0.2;
        const double left[] = {-3, 0, -g, 0, -g, 10, -3, 10}, right[] = {g, 0, 3, 0, 3, 10, g, 10};
        reset();
        roof(1, 0, 6, left, 4);
        roof(-1, 0, 6, right, 4);
        wall(-3, 0, 3, -3, 10, 3, 0);
        run();
        CHECK(open_edges() == 0);
        CHECK_CLOSE(volume(), 6 * 10 * 4.5, 0.1);
        CHECK(count(V7_CS_ROOF) == 2 && count(V7_CS_WALL) == 4);
    }
}

// A 1.5 m gap between two outlines is roof where the laser saw nothing in it,
// and stays open where it saw the ground, or without laser points to tell.
static void test_unseen_gap(void) {
    static double seen[3 * 4000];
    for (int k = 0; k < 3; k++) {
        reset();
        flat_roof(0, 0, 4, 8, 3);
        flat_roof(5.5, 0, 10, 8, 3);
        wall(0, 0, 3, 0, 8, 3, 0);
        n_laser = 0;
        for (double x = -1.9; x < 12; x += 0.3)
            for (double y = -1.9; y < 10; y += 0.3) {
                const bool roofs = y > 0 && y < 8 && ((x > 0 && x < 4) || (x > 5.5 && x < 10));
                const bool gap = y > 0 && y < 8 && x >= 4 && x <= 5.5;
                if (gap && k == 0) continue;
                seen[3 * n_laser] = x;
                seen[3 * n_laser + 1] = y;
                seen[3 * n_laser++ + 2] = roofs ? 3 : 0;
            }
        laser = k == 2 ? NULL : seen;
        run();
        CHECK(open_edges() == 0);
        CHECK_CLOSE(volume(), k == 0 ? 10 * 8 * 3 : 8.5 * 8 * 3, 0.1);
    }
    laser = NULL;
    n_laser = 0;
}

// Where the outlines of two roofs are wrong, the laser points decide: the high
// roof goes on to x = 4 only, though its outline goes to 6. Nothing is added
// where the points of an eave lie outside its outline.
static void test_points_choose_the_roof(void) {
    static double seen[3 * 4000];
    static int of[4000];
    n_laser = 0;
    for (double x = -1.9; x < 12; x += 0.3)
        for (double y = -1.9; y < 10; y += 0.3) {
            const bool roofs = y > 0 && y < 8 && x > -0.5 && x < 10;
            seen[3 * n_laser] = x;
            seen[3 * n_laser + 1] = y;
            seen[3 * n_laser + 2] = !roofs ? 0 : x < 4 ? 6 : 3;
            of[n_laser++] = !roofs ? -1 : x < 4 ? 10 : 11;
        }
    laser = seen;
    for (int k = 0; k < 2; k++) {
        reset();
        flat_roof(0, 0, 6, 8, 6);
        flat_roof(4, 0, 10, 8, 3);
        wall(0, 0, 6, 0, 8, 6, 0);
        laser_planes = k ? of : NULL;
        run();
        CHECK(open_edges() == 0);
        CHECK_CLOSE(volume(), k ? (4 * 6 + 6 * 3) * 8 : (6 * 6 + 4 * 3) * 8, 0.1);
    }
    laser = NULL;
    laser_planes = NULL;
    n_laser = 0;
}

// Laser points of a gable 10 m wide with its ridge at x = 5, except between two
// values of x and two of y. It is 8 m long.
static void gable_points(double from, double to, double y0, double y1) {
    static double seen[3 * 4000];
    static int of[4000];
    n_laser = 0;
    for (double x = 0.1; x < 10; x += 0.3)
        for (double y = 0.1; y < 8; y += 0.3) {
            if (x > from && x < to && y > y0 && y < y1) continue;
            seen[3 * n_laser] = x;
            seen[3 * n_laser + 1] = y;
            seen[3 * n_laser + 2] = x < 5 ? 3 + 0.8 * x : 11 - 0.8 * x;
            of[n_laser++] = x < 5 ? 10 : 11;
        }
    laser = seen;
    laser_planes = of;
}

// A bare place on the ridge of a gable. The outline of one slope runs 2 m past
// the ridge there, and that of the other one starts only then. Or both end at
// the bare place, with walls under them. Each slope still ends at the ridge.
static void test_bare_ridge(void) {
    const double left[] = {0, 0, 5, 0, 5, 1.5, 7, 1.5, 7, 6.5, 5, 6.5, 5, 8, 0, 8};
    const double right[] = {5, 0, 10, 0, 10, 8, 5, 8, 5, 6.5, 7, 6.5, 7, 1.5, 5, 1.5};
    gable_points(3.5, 7.5, 1.5, 6.5);
    reset();
    roof(0.8, 0, 3, left, 8);
    roof(-0.8, 0, 11, right, 8);
    wall(0, 0, 3, 0, 8, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_ROOF) == 2);
    CHECK_CLOSE(volume(), 5.0 * 10 * 8, 0.5);

    const double ends[] = {0, 0, 5, 0, 5, 5, 4, 5, 4, 8, 0, 8};
    const double starts[] = {5, 0, 10, 0, 10, 8, 6, 8, 6, 5, 5, 5};
    gable_points(3.6, 6.2, 5, 8);
    reset();
    roof(0.8, 0, 3, ends, 6);
    roof(-0.8, 0, 11, starts, 6);
    wall(0, 0, 3, 0, 8, 3, 0);
    wall(3.7, 8, 5.96, 3.7, 5, 5.96, 0);
    wall(6.3, 5, 5.96, 6.3, 8, 5.96, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_ROOF) == 2);
    CHECK_CLOSE(volume(), 5.0 * 10 * 8, 0.5);
    laser = NULL;
    laser_planes = NULL;
    n_laser = 0;
}

// Walls that cost more than the roof on them never take the roof away: a small
// tall block alone, on a larger roof, and beside one of the same height.
// A car beside the house is outlined, but no part of the shape.
static void test_other_is_no_roof(void) {
    reset();
    flat_roof(0, 0, 8, 10, 3);
    flat_roof(8.2, 2, 10, 6, 1.4);
    planes[1].type = RG_PLANE_TYPE_OTHER;
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_ROOF) == 1);
    CHECK_CLOSE(area(V7_CS_ROOF), 80.0, 0.01);
}

// A house on level ground, with a small steep roof under its eave that leans
// away from it. Run on under the eave, that roof would come out far below the
// ground, and the floor of the whole house would be lowered to pass under it.
static void test_steep_roof_ends_at_the_ground(void) {
    const double low[] = {5.0, 3, 5.5, 3, 5.5, 5, 5.0, 5};
    reset();
    flat_roof(-1, 0, 6.5, 10, 6);
    wall(5, 10, 6, 5, 0, 6, 0);
    roof(-3, 0, 17.0, low, 4);
    planes[n_in] = (v7_cs_plane_t){.id = 10 + (uint32_t)n_in, .type = RG_PLANE_TYPE_GROUND, .normal = {0, 0, 1}, .d = 0};
    polygons[n_in] = (v7_cs_polygon_t){.plane_id = planes[n_in].id, .points = points[n_in], .n_points = 0};
    n_in++;
    run();
    CHECK(open_edges() == 0);
    double lowest = INFINITY;
    for (size_t i = 0; i < out.n_points; i++) lowest = fmin(lowest, out.points[3 * i + 2]);
    CHECK(lowest > -0.01);
}

static void test_tall_and_small(void) {
    reset();
    flat_roof(0, 0, 5, 5, 12);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(area(V7_CS_ROOF), 25, 0.1);

    reset();
    flat_roof(0, 0, 12, 10, 5);
    flat_roof(4, 3, 8, 7, 12);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(area(V7_CS_ROOF), 120, 0.1);
    CHECK_CLOSE(out.n_points, 16, 0.1);

    reset();
    const double annex[] = {0, 0, 10, 0, 10, 3, 14, 3, 14, 6, 10, 6, 10, 10, 0, 10};
    roof(0, 0, 9, annex, 8);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(area(V7_CS_ROOF), 112, 0.1);
}

// Short jogs along an eave go, a wing that is really there stays.
static void test_jogs(void) {
    const double notch[] = {0, 0, 4, 0, 4, 0.65, 4.65, 0.65, 4.65, 0, 12, 0, 12, 8, 0, 8};
    const double bump[] = {0, 0, 4, 0, 4, -0.65, 4.65, -0.65, 4.65, 0, 12, 0, 12, 8, 0, 8};
    const double wing[] = {0, 0, 4, 0, 4, -2, 7, -2, 7, 0, 12, 0, 12, 8, 0, 8};
    const double* outlines[] = {notch, bump, wing};
    for (int k = 0; k < 3; k++) {
        reset();
        roof(0, 0, 3, outlines[k], 8);
        run();
        CHECK(open_edges() == 0);
        CHECK(count(V7_CS_WALL) == (k == 2 ? 8 : 4));
        CHECK_CLOSE(area(V7_CS_ROOF), k == 2 ? 102 : 96, 1e-6);
    }
}

// An eave that stops short of one corner goes on to it.
static void test_overhang_corner(void) {
    const double xy[] = {-0.5, -0.5, 9.4, -0.5, 9.4, 0, 10, 0, 10, 8, -0.5, 8};
    reset();
    roof(0, 0, 3, xy, 6);
    wall(0, 0, 3, 0, 8, 3, 0);
    wall(9.5, 0, 3, 0, 0, 3, 0);
    wall(9.5, 8, 3, 9.5, 0, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(area(V7_CS_ROOF) + area(V7_CS_OVERHANG), 10.5 * 8.5, 1e-6);
}

// A dormer has many corners for its size, and stays all the same.
static void test_small_dormer(void) {
    const double side[] = {0, 0, 12, 0, 12, 5, 0, 5};
    reset();
    roof(0, 0.8, 3, side, 4);
    flat_roof(5, 0, 6.2, 1.5, 4.2);   // back to where the roof side is as high
    wall(12, 0, 3, 0, 0, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_ROOF) == 2);
    CHECK_CLOSE(volume(), 12 * 5 * 5 + 1.8 * 0.6, 1e-6);
}

// Two flat roofs side by side: one wall between them, no wall inside.
static void test_two_heights(void) {
    reset();
    flat_roof(0, 0, 6, 10, 5);
    flat_roof(6, 2, 12, 8, 3);
    wall(0, 0, 5, 0, 10, 5, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(volume(), 6 * 10 * 5 + 6 * 6 * 3, 1e-6);
    CHECK_CLOSE(area(V7_CS_WALL), 2 * 6 * 5 + 10 * 5 + (10 * 5 - 6 * 3) + 2 * 6 * 3 + 6 * 3, 1e-6);
}

// Two roof planes that cross half-way along the wall between them.
static void test_crossing_heights(void) {
    const double a[] = {0, 0, 5, 0, 5, 10, 0, 10}, b[] = {5, 0, 10, 0, 10, 10, 5, 10};
    reset();
    roof(0, 0.2, 3, a, 4);
    roof(0, -0.2, 5, b, 4);
    wall(0, 0, 3, 0, 10, 5, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(volume(), 2 * 5 * 10 * 4, 1e-6);
}

// Four flat roofs around a courtyard: the roof, floor and shape have a hole.
static void test_courtyard(void) {
    reset();
    flat_roof(0, 0, 12, 3, 3);
    flat_roof(0, 9, 12, 12, 3);
    flat_roof(0, 3, 3, 9, 3);
    flat_roof(9, 3, 12, 9, 3);
    wall(0, 0, 3, 0, 12, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(volume(), (144 - 36) * 3, 1e-6);
    CHECK(count(V7_CS_FLOOR) == 1);
    for (size_t f = 0; f < out.n_faces; f++)
        if (out.faces[f].kind == V7_CS_FLOOR) CHECK(out.faces[f].n_rings == 2);
}

// A chimney-like roof standing on another roof does not reach the floor.
static void test_roof_on_roof(void) {
    reset();
    flat_roof(0, 0, 10, 10, 3);
    flat_roof(4, 4, 6, 6, 5);
    wall(0, 0, 3, 0, 10, 3, 0);
    run();
    CHECK(open_edges() == 0);
    CHECK_CLOSE(volume(), 300 + 8, 1e-6);
    CHECK_CLOSE(area(V7_CS_WALL), 120 + 16, 1e-6);
}

// Two buildings, each on its own ground.
static void test_two_buildings(void) {
    reset();
    flat_roof(0, 0, 6, 6, 3);
    flat_roof(20, 0, 26, 6, -1);
    wall(0, 0, 3, 0, 6, 3, 0);
    wall(20, 0, -1, 20, 6, -1, -4);
    run();
    CHECK(open_edges() == 0);
    CHECK(count(V7_CS_FLOOR) == 2);
    CHECK_CLOSE(volume(), 2 * 36 * 3, 1e-6);
}

// Random piles of tilted roofs with random walls: always closed.
static void test_random_input_is_closed(void) {
    uint32_t seed = 1;
#define RND(lo, hi) ((seed = seed * 1664525u + 1013904223u), (lo) + ((hi) - (lo)) * (double)(seed >> 8) / 16777216.0)
    for (int k = 0; k < 600; k++) {
        reset();
        const int n = 1 + k % 6;
        for (int i = 0; i < n; i++) {
            const double cx = RND(-6, 6), cy = RND(-6, 6), turn = RND(0, 3), w = RND(0.5, 5), l = RND(0.5, 5);
            const double ux = cos(turn), uy = sin(turn);
            const double xy[] = {cx - w * ux + l * uy, cy - w * uy - l * ux, cx + w * ux + l * uy, cy + w * uy - l * ux,
                                 cx + w * ux - l * uy, cy + w * uy + l * ux, cx - w * ux - l * uy, cy - w * uy + l * ux};
            const double a = RND(-1, 1), b = RND(-1, 1), c = RND(3, 8);
            roof(a, b, c, xy, 4);
            const double back = RND(0, 1);
            const double ax = xy[2] - back * ux, ay = xy[3] - back * uy, bx = xy[4] - back * ux, by = xy[5] - back * uy;
            wall(bx, by, a * bx + b * by + c, ax, ay, a * ax + b * ay + c, 0);
        }
        run();
        const int open = open_edges();
        if (open) fprintf(stderr, "random case %d\n", k);
        CHECK(open == 0);
        // No face is a line, and each one has the normal of its outline.
        for (size_t f = 0; f < out.n_faces; f++) CHECK(out.faces[f].area_m2 > 1e-9);
    }
}

static void test_plan_cells(void) {
    v7_pc_cells_t p;
    CHECK(v7_pc_init(&p, 0, 0, 4, 4) == 0);
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){1, 0, 1}) == 0);
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){0, 1, 1}) == 0);
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){sqrt(0.5), -sqrt(0.5), 0}) == 0);   // through three crossings
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){1, 0, 9}) == 0);                    // misses the rectangle
    CHECK(p.n_cells == 6 && p.n_verts == 9);
    double total = 0.0;
    for (int i = 0; i < p.n_cells; i++) total += v7_pc_cell_area(&p, i);
    CHECK_CLOSE(total, 16, 1e-9);
    v7_pc_edge_t* e = NULL;
    int n = 0, rim = 0;
    CHECK(v7_pc_edges(&p, &e, &n) == 0);
    for (int i = 0; i < n; i++) rim += e[i].left < 0 || e[i].right < 0;
    CHECK(n == 14 && rim == 8);   // Euler: 9 - 14 + (6 + 1) = 2
    free(e);
    v7_pc_free(&p);
}

// A cut that ends inside the plan: the cells beside it share the new corners.
static void test_cut_along(void) {
    v7_pc_cells_t p;
    CHECK(v7_pc_init(&p, 0, 0, 4, 4) == 0);
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){1, 0, 1}) == 0);
    CHECK(v7_pc_cut(&p, (v7_pc_line_t){1, 0, 2}) == 0);
    p.cells[0].tag = p.cells[1].tag = p.cells[2].tag = 5;
    CHECK(v7_pc_cut_along(&p, 1.2, 3, 1.8, 3) == 0);     // the middle cell only
    CHECK(p.n_cells == 4 && p.n_verts == 10);
    double total = 0.0;
    for (int i = 0; i < p.n_cells; i++) { total += v7_pc_cell_area(&p, i); CHECK(p.cells[i].tag == 5); }
    CHECK_CLOSE(total, 16, 1e-9);
    v7_pc_edge_t* e = NULL;
    int n = 0, rim = 0;
    CHECK(v7_pc_edges(&p, &e, &n) == 0);
    for (int i = 0; i < n; i++) rim += e[i].left < 0 || e[i].right < 0;
    CHECK(n == 13 && rim == 8);   // Euler: 10 - 13 + (4 + 1) = 2
    free(e);
    v7_pc_free(&p);
}

// Cone or dome: rings of (distance, height).
static v7_rp_part_t round_part(double x, double y, double floor, uint32_t sides, uint32_t n, const v7_rp_ring_t* rings) {
    v7_rp_part_t p = {.cx = x, .cy = y, .radius = rings[n - 1].r, .floor_z = floor, .n_sides = sides, .n_rings = n};
    memcpy(p.rings, rings, n * sizeof(*rings));
    return p;
}

static void run_round(const v7_rp_part_t* p, size_t n) {
    v7_cs_outputs_free(&out);
    CHECK(v7_cs_compute_round(planes, n_in, polygons, n_in, NULL, NULL, 0, p, n, NULL, &out) == 0);
    CHECK(out.n_faces > 0);
    CHECK(open_edges() == 0);
}

static void test_round_parts(void) {
    const v7_rp_ring_t slope[] = {{0, 9}, {3, 5}}, bowl[] = {{0, 9}, {1, 8.8}, {2, 8}, {3, 5}}, capped[] = {{0, 9}, {1.5, 9}, {3, 5}};
    const double base = M_PI * 9;

    // Alone, with nothing else on the building.
    reset();
    v7_rp_part_t p = round_part(1, 2, -1, 24, 2, slope);
    run_round(&p, 1);
    CHECK_CLOSE(volume(), base * 6 + base * 4 / 3, 0.02 * base * 6);
    CHECK_CLOSE(area(V7_CS_WALL), 2 * M_PI * 3 * 6, 1.5);
    CHECK_CLOSE(area(V7_CS_FLOOR), base, 0.1);
    p = round_part(1, 2, -1, 16, 4, bowl);
    run_round(&p, 1);
    p = round_part(1, 2, -1, 12, 3, capped);
    run_round(&p, 1);
    size_t roofs = 0;
    for (size_t f = 0; f < out.n_faces; f++) roofs += out.faces[f].kind == V7_CS_ROOF;
    CHECK(roofs == 13);      // twelve sides and one flat top

    // On the middle of a larger roof, over its edge, below it, and cut through by it.
    static const double AT[][4] = {{6, 5, 4, 0}, {12, 5, 4, 0}, {12, 10, 4, 0}, {6, 5, 20, 0}, {6, 5, 7, 0}, {12, 4, 3, 0.4}, {6.2, 5.1, 3, 0.7}};
    for (size_t k = 0; k < sizeof(AT) / sizeof(AT[0]); k++) {
        const double box[] = {0, 0, 12, 0, 12, 10, 0, 10};
        reset();
        roof(AT[k][3], 0, AT[k][2], box, 4);
        p = round_part(AT[k][0], AT[k][1], 0, 24, 4, bowl);
        run_round(&p, 1);
        if (k == 3) CHECK_CLOSE(area(V7_CS_ROOF), 120, 0.1);
        if (k == 0) CHECK_CLOSE(area(V7_CS_FLOOR), 120, 0.1);
        size_t floors = 0;
        for (size_t f = 0; f < out.n_faces; f++) floors += out.faces[f].kind == V7_CS_FLOOR;
        CHECK(floors == 1);
    }

    // Two that overlap, on the ridge of a gable.
    const double west[] = {0, 0, 5, 0, 5, 12, 0, 12}, east[] = {5, 0, 10, 0, 10, 12, 5, 12};
    reset();
    roof(0.8, 0, 3, west, 4);
    roof(-0.8, 0, 11, east, 4);
    const v7_rp_part_t two[] = {round_part(5, 1, 0, 16, 2, slope), round_part(8.1, 2.2, 0, 24, 4, bowl)};
    run_round(two, 2);

    // Anywhere at all.
    srand(5);
#define RANDOM(lo, hi) ((lo) + ((hi) - (lo)) * (double)rand() / RAND_MAX)
    for (int k = 0; k < 16; k++) {
        const double dx = RANDOM(-2, 12), dy = RANDOM(-2, 14), high = RANDOM(5, 12), r = RANDOM(0.9, 5);
        const v7_rp_ring_t any[] = {{0, high}, {0.4 * r, high - RANDOM(0, 1)}, {r, high - RANDOM(1.2, 4)}};
        p = round_part(dx, dy, 0, k % 2 ? 24 : 12, 3, any);
        run_round(&p, 1);
    }
#undef RANDOM
}

int main(void) {
    test_plan_cells();
    test_cut_along();
    test_round_parts();
    test_nothing();
    test_box_without_walls();
    test_gable_with_eaves();
    test_gap_and_overlap();
    test_unseen_gap();
    test_points_choose_the_roof();
    test_bare_ridge();
    test_other_is_no_roof();
    test_steep_roof_ends_at_the_ground();
    test_tall_and_small();
    test_jogs();
    test_overhang_corner();
    test_small_dormer();
    test_two_heights();
    test_crossing_heights();
    test_courtyard();
    test_roof_on_roof();
    test_two_buildings();
    test_random_input_is_closed();
    v7_cs_outputs_free(&out);
    printf("v7_close_shape_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
