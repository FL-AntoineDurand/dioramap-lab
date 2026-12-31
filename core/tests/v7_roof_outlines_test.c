// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_roof_outlines_test.c
//
// Implementation tests for v7-roof-outlines, on exact roofs with ground around
// them, sampled on a grid that is a little uneven. Frame: metres, plan.

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "v7-roof-outlines-impl.h"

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

#define MOST 40000
#define ROOF 1
static double all[2 * MOST], roof[2 * MOST], house[2 * MOST];
static int    owner[MOST];
static size_t n_all, n_roof;
static double* out = NULL;
static size_t  n_out = 0;

// What is at x, y: ROOF, another number, or NOTHING where the laser saw nothing.
#define NOTHING (-2)
typedef int (*plan_fn)(double x, double y);

// Same uneven grid on every run.
static double wobble(double size) {
    static uint32_t state = 1;
    state = state * 1664525u + 1013904223u;
    return size * ((double)(state >> 8) / (double)(1u << 24) - 0.5);
}

static void add(double x, double y, int who) {
    if (who == NOTHING || n_all >= MOST) return;
    all[2 * n_all] = x;
    all[2 * n_all + 1] = y;
    owner[n_all++] = who;
    if (who != ROOF) return;
    roof[2 * n_roof] = x;
    roof[2 * n_roof + 1] = y;
    n_roof++;
}

static void sample(plan_fn plan) {
    n_all = n_roof = 0;
    for (double y = -4.0; y < 12.0; y += 0.3)
        for (double x = -4.0; x < 16.0; x += 0.3) {
            const double px = x + wobble(0.2), py = y + wobble(0.2);
            add(px, py, plan(px, py));
        }
}

// The roof lies level at height 0. What is around it lies lower, higher or is a tree, and
// is seen along beams that all lean the same way.
#define TREE (-3)
static double         low = 0.0;                    // height of what is numbered -1
static float          lean_y = 0.0f;                // how far a beam moves along y per metre down
static double         xyz[3 * MOST];
static float          dir[3 * MOST];
static uint8_t        cls[MOST];

static int draw(double angle, const v7_ro_disc_t* towers, size_t n_towers) {
    v7_ro_scan_t scan, at;
    free(out);
    out = NULL;
    if (v7_ro_scan_init(&scan, all, owner, n_all) != 0) return -1;
    scan.house = house;                       // all roofs, numbered from 1
    for (size_t i = 0; i < n_all; i++) {
        if (owner[i] < 1) continue;
        house[2 * scan.n_house] = all[2 * i];
        house[2 * scan.n_house++ + 1] = all[2 * i + 1];
    }
    for (size_t i = 0; i < n_all; i++) {
        xyz[3 * i] = all[2 * i];
        xyz[3 * i + 1] = all[2 * i + 1];
        xyz[3 * i + 2] = owner[i] == ROOF ? 0.0 : owner[i] == -1 ? low : 3.0;
        dir[3 * i + 1] = lean_y / hypotf(1.0f, lean_y);
        dir[3 * i + 2] = -1.0f / hypotf(1.0f, lean_y);
        cls[i] = owner[i] == TREE ? 5 : 1;
    }
    const v7_ro_beams_t beams = {.xyz = xyz, .dir = dir, .cls = cls, .n = n_all};
    const double plane[4] = {0.0, 0.0, 1.0, 0.0};
    int rc = v7_ro_scan_at_roof(&at, &scan, &beams, plane, roof, n_roof, ROOF);
    if (rc == 0) rc = v7_ro_outline(roof, n_roof, angle, ROOF, &at, towers, n_towers, &out, &n_out);
    v7_ro_scan_free(&at);
    v7_ro_scan_free(&scan);
    return rc;
}

static double area(void) {
    double a = 0.0;
    for (size_t i = 0; i < n_out; i++) {
        const size_t j = (i + 1) % n_out;
        a += out[2 * i] * out[2 * j + 1] - out[2 * j] * out[2 * i + 1];
    }
    return 0.5 * a;
}

static bool has_corner(double x, double y, double within) {
    for (size_t i = 0; i < n_out; i++)
        if (hypot(out[2 * i] - x, out[2 * i + 1] - y) < within) return true;
    return false;
}

// ── Roofs ─────────────────────────────────────────────────────────

static bool in_box(double x, double y) { return x > 0 && x < 10 && y > 0 && y < 6; }
static int box(double x, double y) { return in_box(x, y) ? ROOF : -1; }
static int ell(double x, double y) { return in_box(x, y) && !(x > 6 && y > 3) ? ROOF : -1; }
static int hip(double x, double y) { return y > 0 && y < 5 && x > y && x < 12 - y ? ROOF : y > 5 || y < 0 ? -1 : 2; }
// Nothing comes back from a corner of the roof, nor from the ground beside it.
static int bare_corner(double x, double y) { return hypot(x - 10, y - 6) < 2.2 ? NOTHING : box(x, y); }
// Nothing comes back from the middle: the points are in two groups.
static int bare_middle(double x, double y) { return in_box(x, y) && x > 3 && x < 7 ? NOTHING : box(x, y); }
// The same, but the ground is seen there: this is not one roof.
static int two_parts(double x, double y) { return in_box(x, y) && x > 3 && x < 7.5 ? -1 : box(x, y); }
// A house with a ridge at y = 3 and another roof from x = 10 on. One slope is bare up to there.
static int bare_end(double x, double y) {
    if (in_box(x, y) && y < 3 && x > 5 + 0.7 * y) return NOTHING;
    if (x > 10 && x < 13 && y > 0 && y < 6) return 3;
    return in_box(x, y) && y > 3 ? 2 : box(x, y);
}
// A higher house beside it, and nothing seen from the ground in the shadow of the wall.
static int shadow(double x, double y) {
    if (x > 10 && x < 14 && y > 0 && y < 11) return 2;
    return x > 0 && x < 10 && y > 6 && y < 8 ? NOTHING : box(x, y);
}
// A tree hangs over a corner and hides it.
static int tree_corner(double x, double y) { return hypot(x - 10, y - 6) < 2.0 ? TREE : box(x, y); }
// Nothing seen beyond the slanting end of the points, and no other roof to go on to.
static int bare_slant(double x, double y) { return y > 0 && y < 6 && x > 4 + y ? NOTHING : box(x, y); }
static const v7_ro_disc_t TOWER = {10.0, 6.0, 1.8};
static int tower_corner(double x, double y) { return hypot(x - TOWER.x, y - TOWER.y) < TOWER.r ? 3 : box(x, y); }

static void test_shapes(void) {
    // The last points of a roof lie a little inside its real edge.
    sample(box);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 4);
    CHECK(fabs(area() - 60.0) < 3.5);
    CHECK(has_corner(0, 0, 0.3) && has_corner(10, 0, 0.3) && has_corner(10, 6, 0.3) && has_corner(0, 6, 0.3));

    CHECK(draw(NAN, NULL, 0) == 0);           // finds its own direction
    CHECK(n_out == 4);

    sample(ell);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 6);
    CHECK(has_corner(6, 3, 0.35) && has_corner(6, 6, 0.35) && has_corner(10, 3, 0.35));

    sample(hip);                              // sides at an angle to the slope
    CHECK(draw(1.5707963, NULL, 0) == 0);
    CHECK(n_out == 4);
    CHECK(has_corner(0, 0, 0.5) && has_corner(12, 0, 0.5) && has_corner(5, 5, 0.5) && has_corner(7, 5, 0.5));
}

static void test_unseen(void) {
    sample(bare_corner);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 4 && has_corner(10, 6, 0.4));

    sample(tower_corner);
    CHECK(draw(0.0, &TOWER, 1) == 0);
    CHECK(n_out == 4 && has_corner(10, 6, 0.4));
    CHECK(draw(0.0, NULL, 0) == 0);           // no tower known: the roof ends there
    CHECK(!has_corner(10, 6, 0.4));

    sample(bare_middle);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(fabs(area() - 60.0) < 3.5);
    sample(two_parts);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(area() < 20.0);                     // the larger part only
}

// Are all corners below this y?
static bool stays_below(double y) {
    for (size_t i = 0; i < n_out; i++) if (out[2 * i + 1] > y) return false;
    return n_out > 0;
}

static void test_bare_places_beside(void) {
    sample(bare_end);                         // on to the end of the house, not past its other sides
    CHECK(draw(1.5707963, NULL, 0) == 0);
    CHECK(n_out == 4 && has_corner(10, 0, 0.8) && has_corner(10, 3, 0.8));
    sample(shadow);                           // the beams to the ground beyond came down at the eave
    low = -8.0;
    lean_y = 0.25f;
    CHECK(draw(1.5707963, NULL, 0) == 0);
    CHECK(n_out == 4 && stays_below(6.3));
    low = 0.0;
    lean_y = 0.0f;
}

static void test_trees(void) {
    sample(tree_corner);                      // a tree over the roof does not end it
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 4 && has_corner(10, 6, 0.4));
}

static void test_hidden_end(void) {
    sample(bare_slant);                       // the end is beyond the last points, straight across
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 4 && has_corner(0, 0, 0.3) && has_corner(0, 6, 0.3));
    double x0 = INFINITY, x1 = -INFINITY;
    for (size_t i = 0; i < n_out; i++) if (out[2 * i] > 2.0) { x0 = fmin(x0, out[2 * i]); x1 = fmax(x1, out[2 * i]); }
    CHECK(x0 > 9.0 && x1 - x0 < 0.05);
}

static void test_stray_point(void) {
    sample(box);
    CHECK(draw(0.0, NULL, 0) == 0);
    const double before = area();
    add(10.9, 3.0, ROOF);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(n_out == 4 && fabs(area() - before) < 0.3);
}

// Two groups of points exactly as far apart as the wheel is wide. It must not
// roll to and fro between them.
static void test_a_wheel_apart(void) {
    n_all = n_roof = 0;
    for (int y = 0; y <= 6; y++)
        for (int x = 0; x <= 12; x++) add(0.5 * x, 0.5 * y, ROOF);
    for (int y = 0; y <= 2; y++) add(7.5, 0.5 * y, ROOF);
    free(out);
    CHECK(v7_ro_outline(roof, n_roof, 0.0, ROOF, NULL, NULL, 0, &out, &n_out) == 0);
    CHECK(n_out == 4 && fabs(area() - 18.0) < 1.0);
}

// Something else lies between two parts of one plane: the second part is
// another roof, unless it is a scrap or mostly shows something else.
static void test_next_roof(void) {
    sample(two_parts);
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(fabs(area() - 18.0) < 1.5);                           // x from 0 to 3
    const size_t left = v7_ro_points_left(out, n_out, roof, n_roof);
    CHECK(left > 80 && left < n_roof);
    for (size_t i = 0; i < left; i++) CHECK(roof[2 * i] > 7.0);
    n_roof = left;
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(fabs(area() - 15.0) < 2.0);                           // from 7.5 to 10
    v7_ro_scan_t scan;
    if (v7_ro_scan_init(&scan, all, owner, n_all) != 0) { CHECK(false); return; }
    CHECK(v7_ro_is_next_roof(out, n_out, roof, n_roof, &scan));
    CHECK(!v7_ro_is_next_roof(out, n_out, roof, n_roof / 3, &scan));
    const double scrap[8] = {8, 1, 9.5, 1, 9.5, 3, 8, 3};
    CHECK(!v7_ro_is_next_roof(scrap, 4, roof, n_roof, &scan));
    v7_ro_scan_free(&scan);
    CHECK(v7_ro_points_left(out, n_out, roof, n_roof) == 0);
}

static void test_too_little(void) {
    n_all = n_roof = 0;
    CHECK(draw(0.0, NULL, 0) == 0 && n_out == 0);
    for (int i = 0; i < 11; i++) add(0.1 * i, 0.1 * (i % 3), ROOF);
    CHECK(draw(0.0, NULL, 0) == 0 && n_out == 0);
    for (int i = 11; i < 60; i++) add(0.1 * i, 0.0, ROOF);       // points on one line
    CHECK(draw(0.0, NULL, 0) == 0);
    CHECK(area() < 2.0);
    n_all = n_roof = 0;
    for (int i = 0; i < 20; i++) add(1.0, 1.0, ROOF);            // all in one place
    CHECK(draw(0.0, NULL, 0) == 0 && n_out == 0);
    CHECK(v7_ro_outline(NULL, 0, 0.0, ROOF, NULL, NULL, 0, &out, &n_out) == 0 && n_out == 0);
}

int main(void) {
    test_shapes();
    test_unseen();
    test_bare_places_beside();
    test_trees();
    test_hidden_end();
    test_stray_point();
    test_a_wheel_apart();
    test_next_roof();
    test_too_little();
    free(out);
    printf("v7_roof_outlines_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
