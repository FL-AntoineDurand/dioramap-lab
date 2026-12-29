// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_rooftop_objects_test.c
//
// Implementation tests for v7-rooftop-objects, on a hand-made roof with a
// regular grid of laser points. Frame: metres, z up.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "v7-rooftop-objects-impl.h"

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
#define CHECK_CLOSE(a, b, eps) CHECK(fabs((a) - (b)) <= (eps))

#define STEP 0.2
#define MOST 20000

static double pts[3 * MOST];
static uint8_t cls[MOST];
static size_t n_pts;
static v7_ro_outputs_t out;

static void point(double x, double y, double z, uint8_t c) {
    pts[3 * n_pts] = x;
    pts[3 * n_pts + 1] = y;
    pts[3 * n_pts + 2] = z;
    cls[n_pts++] = c;
}

// A 10 x 10 m roof, z = slope * x, plus an optional level roof of 1.6 x 1.6 m at z = 1.
static double roof_xyz[12], small_xyz[12];
static const uint32_t four = 4;
static v7_ro_face_t faces[2];

static void set_roof(double slope) {
    const double xy[4][2] = {{-5, -5}, {5, -5}, {5, 5}, {-5, 5}}, len = hypot(slope, 1.0);
    for (int i = 0; i < 4; i++) {
        roof_xyz[3 * i] = xy[i][0];
        roof_xyz[3 * i + 1] = xy[i][1];
        roof_xyz[3 * i + 2] = slope * xy[i][0];
        small_xyz[3 * i] = 0.16 * xy[i][0];
        small_xyz[3 * i + 1] = 0.16 * xy[i][1];
        small_xyz[3 * i + 2] = 1.0;
    }
    faces[0] = (v7_ro_face_t){.plane_id = 7, .kind = V7_RO_ROOF, .normal = {-slope / len, 0, 1 / len},
                              .points = roof_xyz, .ring_sizes = &four, .n_rings = 1};
    faces[1] = (v7_ro_face_t){.plane_id = 8, .kind = V7_RO_ROOF, .normal = {0, 0, 1}, .d = -1.0,
                              .points = small_xyz, .ring_sizes = &four, .n_rings = 1};
}

typedef struct block { double x0, y0, x1, y1, z; } block_t;

// Points of a laser that looks straight down: the highest block wins, else the roof.
static void scan(double slope, const block_t* b, size_t n, uint8_t c) {
    n_pts = 0;
    for (double x = -4.9; x < 5; x += STEP)
        for (double y = -4.9; y < 5; y += STEP) {
            double z = slope * x;
            uint8_t k = 6;
            for (size_t i = 0; i < n; i++)
                if (x > b[i].x0 && x < b[i].x1 && y > b[i].y0 && y < b[i].y1 && b[i].z > z) { z = b[i].z; k = c; }
            point(x, y, z, k);
        }
}

static size_t run(size_t n_faces) {
    const v7_ro_params_t params = v7_ro_defaults();
    v7_ro_outputs_free(&out);
    CHECK(v7_ro_compute(faces, n_faces, pts, cls, n_pts, &params, &out) == 0);
    return out.n_boxes;
}

static void test_nothing(void) {
    set_roof(0.5);
    scan(0.5, NULL, 0, 6);
    CHECK(run(1) == 0);
    CHECK(run(0) == 0);
    n_pts = 0;
    CHECK(run(1) == 0);
}

static void test_chimney_on_slope(void) {
    const block_t chimney = {1.0, -1.0, 1.8, 0.4, 2.2};
    set_roof(0.5);
    for (int c = 0; c < 2; c++) {               // classed as building, or not classed
        scan(0.5, &chimney, 1, c ? 1 : 6);
        CHECK(run(1) == 1);
        if (out.n_boxes != 1) return;
        const v7_ro_box_t* b = &out.boxes[0];
        CHECK(b->kind == V7_RO_OBJECT);
        CHECK(b->plane_id == 7);
        CHECK(b->n_points == 28);               // 4 x 7 laser points
        CHECK_CLOSE(b->centre[0], 1.4, STEP / 2);
        CHECK_CLOSE(b->centre[1], -0.3, STEP / 2);
        CHECK_CLOSE(fmin(b->size[0], b->size[1]), 0.7, STEP);
        CHECK_CLOSE(fmax(b->size[0], b->size[1]), 1.3, STEP);
        CHECK_CLOSE(b->z_top, 2.2, 1e-9);
        CHECK_CLOSE(b->height, 1.5, 0.1);
        CHECK(b->z_base <= 0.5 * (b->centre[0] - 0.3) + 1e-9);    // reaches the roof on the low side
    }
    scan(0.5, &chimney, 1, 5);                  // vegetation
    CHECK(run(1) == 0);
}

static void test_stray_point(void) {
    const block_t chimney = {1.0, -1.0, 1.8, 0.4, 2.2};
    set_roof(0.5);
    scan(0.5, &chimney, 1, 6);
    point(2.3, 0.0, 2.0, 6);                    // linked to the chimney, but not part of it
    CHECK(run(1) == 1);
    CHECK(out.n_boxes == 1 && fmax(out.boxes[0].size[0], out.boxes[0].size[1]) < 1.5);
}

static void test_two_objects(void) {
    const block_t two[2] = {{-3, -3, -2.2, -2.2, 1.2}, {2, 2, 3.4, 3.4, 1.0}};
    set_roof(0.0);
    scan(0.0, two, 2, 1);
    CHECK(run(1) == 2);
}

static void test_low_things(void) {
    const block_t panels = {-3, -3, 1, 0, 0.2};
    set_roof(0.0);
    scan(0.0, &panels, 1, 6);
    CHECK(run(1) == 0);
}

static void test_branches(void) {
    // Points at mixed heights in a canopy, with every other one on the roof below.
    set_roof(0.0);
    scan(0.0, NULL, 0, 6);
    for (int i = 0; i < 200; i++) point(-2 + 0.21 * (i % 14), -2 + 0.21 * (i / 14), 1.0 + 0.13 * ((i * 7) % 11), 1);
    CHECK(run(1) == 1);
    CHECK(out.n_boxes == 1 && out.boxes[0].kind == V7_RO_SEE_THROUGH);
}

static void test_missed_roof(void) {
    const block_t wing = {-4, -4, 1, 1, 2.0};
    set_roof(0.0);
    scan(0.0, &wing, 1, 6);
    CHECK(run(1) == 1);
    CHECK(out.n_boxes == 1 && out.boxes[0].kind == V7_RO_ROOF_PART);
}

static void test_wall(void) {
    set_roof(0.0);
    scan(0.0, NULL, 0, 6);
    for (int i = 0; i < 40; i++) point(0.02 * (i % 3), -1 + 0.2 * (i % 10), 0.5 + 0.4 * (i / 10), 6);
    CHECK(run(1) == 1);
    CHECK(out.n_boxes == 1 && out.boxes[0].kind != V7_RO_OBJECT);
}

static void test_already_in_model(void) {
    const block_t unit = {-0.8, -0.8, 0.8, 0.8, 1.0};
    set_roof(0.0);
    scan(0.0, &unit, 1, 6);
    CHECK(run(2) == 1);
    if (out.n_boxes != 1) return;
    const v7_ro_box_t* b = &out.boxes[0];
    CHECK(b->kind == V7_RO_IN_MODEL);
    CHECK(b->plane_id == 7);
    CHECK(b->n_points == 64);
    CHECK_CLOSE(b->size[0], 1.6, 1e-9);
    CHECK_CLOSE(b->size[1], 1.6, 1e-9);
    CHECK_CLOSE(b->height, 1.0, 1e-9);
}

int main(void) {
    test_nothing();
    test_chimney_on_slope();
    test_stray_point();
    test_two_objects();
    test_low_things();
    test_branches();
    test_missed_roof();
    test_wall();
    test_already_in_model();
    v7_ro_outputs_free(&out);
    printf("v7_rooftop_objects_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
