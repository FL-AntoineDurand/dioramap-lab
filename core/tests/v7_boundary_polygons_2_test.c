// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_boundary_polygons_2_test.c
//
// Implementation tests for v7-boundary-polygons-2: a roof side with corners
// around it must always get an outline, and one that does not cross itself.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// Include the impl source directly so the test TU owns the compute symbols.
#include "v7-boundary-polygons-2-impl.c"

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

static uint32_t seed = 1;

static double rnd(double lo, double hi) {
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (double)(seed >> 8) / 16777216.0;
}

static void test_uncross(void) {
    // A square walked in the wrong order crosses itself.
    const double u[] = {0, 1, 1, 0}, v[] = {0, 0, 1, 1};
    uint32_t cycle[] = {0, 2, 1, 3};
    uncross(cycle, 4, u, v);
    double cu[4], cv[4];
    for (int i = 0; i < 4; i++) { cu[i] = u[cycle[i]]; cv[i] = v[cycle[i]]; }
    CHECK(!v7_bp2_polygon_self_intersects_uv(cu, cv, 4));
}

// Corners scattered up to 0.5 m around the corners of a 10 × 6 m contour. The
// ones outside all project to the same place on it, so their order can cross.
static void test_scattered_corners_keep_an_outline(void) {
    double contour_u[] = {0, 10, 10, 0}, contour_v[] = {0, 0, 6, 6};
    const v7_bp2_contour_t contour = {.polyU = contour_u, .polyV = contour_v, .n_pts = 4, .is_hole = false};
    for (int k = 0; k < 300; k++) {
        v7_bp2_anchor_t anchors[24];
        const size_t n = 8 + (size_t)k % 16;
        for (size_t i = 0; i < n; i++) {
            const size_t c = i % 4;
            anchors[i] = (v7_bp2_anchor_t){.id = (uint32_t)i,
                .point = {contour_u[c] + rnd(-0.5, 0.5), contour_v[c] + rnd(-0.5, 0.5), 0}};
        }
        v7_bp2_inputs_t in = {.anchors = anchors, .n_anchors = n, .contours = &contour, .n_contours = 1};
        in.basis.e1[0] = in.basis.e2[1] = in.basis.normal[2] = 1.0;
        v7_bp2_output_t out;
        v7_bp2_output_init(&out);
        CHECK(v7_bp2_compute(&in, &out) == 0);
        CHECK(out.n_polygons == 1);
        if (out.n_polygons == 1) {
            const v7_bp2_polygon_t* p = &out.polygons[0];
            double u[24], v[24];
            for (size_t i = 0; i < p->n_corners; i++) {
                u[i] = anchors[p->corner_ids[i]].point[0];
                v[i] = anchors[p->corner_ids[i]].point[1];
            }
            CHECK(p->n_corners >= 3 && !v7_bp2_polygon_self_intersects_uv(u, v, (int)p->n_corners));
        }
        v7_bp2_output_free(&out);
    }
}

int main(void) {
    test_uncross();
    test_scattered_corners_keep_an_outline();
    printf("v7_boundary_polygons_2_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
