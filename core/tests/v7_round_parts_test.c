// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/v7_round_parts_test.c
//
// Implementation tests for v7-round-parts, on exact roofs sampled on a grid
// that is a little uneven. Frame: metres, z up.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v7-round-parts-impl.h"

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
#define CHECK_CLOSE(a, b, eps) CHECK(fabs((a) - (b)) <= (eps))

#define MOST 40000
static double pts[3 * MOST];
static size_t n_pts;
static v7_rp_part_t* parts = NULL;
static size_t n_parts = 0;

// Height of a roof at x, y, or NAN beside it.
typedef double (*roof_fn)(double x, double y);

// Same uneven grid and noise on every run.
static double wobble(double size) {
    static uint32_t state = 1;
    state = state * 1664525u + 1013904223u;
    return size * ((double)(state >> 8) / (double)(1u << 24) - 0.5);
}

static size_t find(roof_fn roof) {
    n_pts = 0;
    for (double x = -10; x < 10; x += 0.25)
        for (double y = -10; y < 10; y += 0.25) {
            const double px = x + wobble(0.2), py = y + wobble(0.2), z = roof(px, py);
            if (isnan(z)) continue;
            pts[3 * n_pts] = px;
            pts[3 * n_pts + 1] = py;
            pts[3 * n_pts++ + 2] = z + wobble(0.05);
        }
    free(parts);
    CHECK(v7_rp_find(pts, n_pts, &parts, &n_parts) == 0);
    return n_parts;
}

static double cone_at(double x, double y, double r, double eave, double apex) {
    const double d = hypot(x, y);
    return d < r ? apex - d / r * (apex - eave) : NAN;
}

static double cone(double x, double y) { return cone_at(x - 1.3, y + 2.1, 3.0, 5.0, 9.0); }
static double dome(double x, double y) { const double d = hypot(x, y); return d < 4.0 ? 5.0 + sqrt(16.0 - d * d) : NAN; }
static double dome_on_deck(double x, double y) { const double z = dome(x, y); return isnan(z) ? 4.0 : z; }
static double gable(double x, double y) { return fabs(x) < 5 && fabs(y) < 7 ? 8.0 - 0.7 * fabs(x) : NAN; }
static double tower_on_gable(double x, double y) {
    const double z = cone_at(x - 5.0, y - 3.0, 1.6, 6.5, 9.5);
    return isnan(z) ? gable(x, y) : z;
}
static double pyramid(double x, double y) { const double d = fmax(fabs(x), fabs(y)); return d < 5 ? 9.0 - d : NAN; }
static double hexagon(double x, double y) {
    double d = 0;
    for (int k = 0; k < 6; k++) d = fmax(d, x * cos(k * M_PI / 3) + y * sin(k * M_PI / 3));
    return d < 4 ? 10.0 - 1.4 * d : NAN;
}
static double half_cone(double x, double y) { return x > 0 ? cone_at(x, y, 4.0, 5.0, 8.0) : NAN; }
static double flat_disc(double x, double y) { return hypot(x, y) < 4 ? 6.0 : NAN; }

static void test_cone(void) {
    CHECK(find(cone) == 1);
    if (n_parts != 1) return;
    CHECK_CLOSE(parts[0].cx, 1.3, 0.05);
    CHECK_CLOSE(parts[0].cy, -2.1, 0.05);
    CHECK_CLOSE(parts[0].radius, 3.0, 0.12);
    CHECK_CLOSE(v7_rp_height(&parts[0], 0.0), 9.0, 0.15);
    CHECK_CLOSE(v7_rp_height(&parts[0], 1.5), 7.0, 0.06);
    CHECK_CLOSE(v7_rp_height(&parts[0], 2.9), 5.13, 0.1);
    CHECK(parts[0].n_rings == 2);      // one straight slope
    CHECK(parts[0].rings[0].r == 0.0 && parts[0].rings[1].r == parts[0].radius);
}

static void test_dome(void) {
    for (int deck = 0; deck < 2; deck++) {
        CHECK(find(deck ? dome_on_deck : dome) == 1);
        if (n_parts != 1) return;
        CHECK_CLOSE(parts[0].radius, 4.0, 0.15);
        CHECK(parts[0].n_rings >= 4);
        for (double r = 0; r < 3.5; r += 0.25) CHECK_CLOSE(v7_rp_height(&parts[0], r), 5.0 + sqrt(16.0 - r * r), 0.15);
    }
}

static void test_small_tower(void) {
    CHECK(find(tower_on_gable) == 1);
    if (n_parts != 1) return;
    CHECK_CLOSE(parts[0].cx, 5.0, 0.06);
    CHECK_CLOSE(parts[0].cy, 3.0, 0.06);
    CHECK_CLOSE(parts[0].radius, 1.6, 0.12);
}

static void test_not_round(void) {
    CHECK(find(gable) == 0);
    CHECK(find(pyramid) == 0);
    CHECK(find(hexagon) == 0);
    CHECK(find(half_cone) == 0);
    CHECK(find(flat_disc) == 0);
    CHECK(v7_rp_find(pts, 5, &parts, &n_parts) == 0 && n_parts == 0 && !parts);
    CHECK(v7_rp_find(NULL, 0, &parts, &n_parts) == 0 && n_parts == 0);
}

static void test_record(void) {
    uint8_t rec[8 + 2 * sizeof(v7_rp_part_t)] = {0};
    const uint32_t head[2] = {V7_RP_SCHEMA, 2};
    const uint8_t* from = NULL;
    memcpy(rec, head, sizeof(head));
    CHECK(v7_rp_record_parts(rec, sizeof(rec), &from) == 2 && from == rec + 8);
    CHECK(v7_rp_record_parts(rec, sizeof(rec) - 1, &from) == 0);     // cut short
    CHECK(v7_rp_record_parts(NULL, 0, &from) == 0);
    rec[0] = 9;
    CHECK(v7_rp_record_parts(rec, sizeof(rec), &from) == 0);         // another layout
}

int main(void) {
    test_cone();
    test_dome();
    test_small_tower();
    test_not_round();
    test_record();
    free(parts);
    printf("v7_round_parts_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
