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

// An outline taken from the contour, for a roof whose known corners are too
// few. The contour is a 0.5 m staircase, as v7-boundary-signals makes them.
#define MAX 256
static double cu[MAX], cv[MAX], ou[MAX], ov[MAX];
static int cn, at[MAX];
static const v7_bp2_basis_t flat = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

// Walks from the last contour point to (u, v) in 0.5 m steps. Every other
// point lies `bump` to the left of the line, like cells on and off an edge.
static void walk(double u, double v, double bump) {
    double u0 = cu[cn - 1], v0 = cv[cn - 1], len = hypot(u - u0, v - v0);
    int n = (int)lround(len / 0.5);
    for (int i = 1; i <= n; i++) {
        double t = (double)i / n, b = (i % 2) && i < n ? bump : 0.0;
        cu[cn] = u0 + t * (u - u0) - b * (v - v0) / len;
        cv[cn++] = v0 + t * (v - v0) + b * (u - u0) / len;
    }
}

// An L: 12 x 10 with the 6 x 4 upper right part missing. 96 m2.
static v7_bp2_contour_t l_shape(void) {
    cu[0] = 0; cv[0] = 0; cn = 1;
    walk(12, 0, 0.2); walk(12, 6, 0.2); walk(6, 6, 0.2); walk(6, 10, 0.2); walk(0, 10, 0.2);
    walk(0, 0, 0.2);
    cn--;   // the first point again
    v7_bp2_contour_t c = {cu, cv, cn, false};
    return c;
}

static bool has_corner(int m, double u, double v) {
    for (int i = 0; i < m; i++) if (hypot(ou[i] - u, ov[i] - v) < 1e-9) return true;
    return false;
}

static void test_outline_from_contour(void) {
    v7_bp2_contour_t c = l_shape();

    // No known corner at all: the corners of the L, all new. The staircase may
    // cut the inward corner by one grid step, which gives a seventh.
    int m = v7_bp2_outline_from_contour(&c, NULL, 0, &flat, ou, ov, at);
    CHECK(m == 6 || m == 7);
    CHECK(has_corner(m, 0, 0) && has_corner(m, 12, 0) && has_corner(m, 12, 6));
    CHECK(has_corner(m, 6, 10) && has_corner(m, 0, 10));
    for (int i = 0; i < m; i++) CHECK(at[i] == -1);
    CHECK(fabs(fabs(v7_bp2_polygon_area_uv(ou, ov, m)) - 96.0) < 1.5);

    // A known corner takes the place of the contour's own, once, and the
    // nearest one wins. One that is too far away is not used.
    const v7_bp2_anchor_t known[] = {
        {.id = 40, .point = {12.6, 0.0, 3.0}, .source = 5},
        {.id = 41, .point = {12.3, -0.2, 3.0}, .source = 5},
        {.id = 42, .point = {0.0, 11.0, 3.0}, .source = 5},
    };
    m = v7_bp2_outline_from_contour(&c, known, 3, &flat, ou, ov, at);
    CHECK(m == 6 || m == 7);
    int used[3] = {0, 0, 0};
    for (int i = 0; i < m; i++) if (at[i] >= 0) used[at[i]]++;
    CHECK(used[0] == 0 && used[1] == 1 && used[2] == 0);
    CHECK(has_corner(m, 12.3, -0.2) && has_corner(m, 0, 10));

    // When to use it: a large roof with a sliver for an outline, or none. Not
    // when the corners cover part of it, and not for a small patch.
    CHECK(v7_bp2_outline_too_small(3.4, 214.0));
    CHECK(v7_bp2_outline_too_small(0.0, 60.0));
    CHECK(!v7_bp2_outline_too_small(31.0, 60.0));
    CHECK(!v7_bp2_outline_too_small(0.0, 6.0));

    // The contour counts only where the roof has points nearly everywhere. Points
    // on all of the L pass, points on its left third alone do not.
    static double pts[3 * 1000];
    size_t all = 0, part = 0;
    for (int pass = 0; pass < 2; pass++)     // left third first
        for (double x = 0.25; x < 12; x += 0.5)
            for (double y = 0.25; y < (x < 6 ? 10 : 6); y += 0.5) {
                if ((x < 4) != (pass == 0)) continue;
                pts[3 * all] = x; pts[3 * all + 1] = y; pts[3 * all + 2] = 3;
                all++;
                part += pass == 0;
            }
    CHECK(v7_bp2_contour_has_points(&c, pts, all, &flat));
    CHECK(!v7_bp2_contour_has_points(&c, pts, part, &flat));
    CHECK(!v7_bp2_contour_has_points(&c, NULL, 0, &flat));

    // Not enough to make an outline from.
    const double two[] = {0, 1}, same[] = {2, 2, 2, 2};
    const v7_bp2_contour_t line = {two, two, 2, false}, dot = {same, same, 4, false};
    CHECK(v7_bp2_outline_from_contour(&line, NULL, 0, &flat, ou, ov, at) == 0);
    CHECK(v7_bp2_outline_from_contour(&dot, NULL, 0, &flat, ou, ov, at) == 0);
}

int main(void) {
    test_uncross();
    test_scattered_corners_keep_an_outline();
    test_outline_from_contour();
    printf("v7_boundary_polygons_2_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
