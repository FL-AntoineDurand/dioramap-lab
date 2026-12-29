// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// core/tests/extract_buildings_test.c
//
// Which building a laser point outside its footprint belongs to, for houses
// in a row.

// Include the step source directly to reach its static functions.
#include "extract-buildings.c"

#include <stdio.h>

static int g_failed = 0;
#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            g_failed++;                                                                            \
        }                                                                                          \
    } while (0)

// Does a point outside footprint `self` stay with it?
static bool keeps(const footprint_t* fps, size_t n, size_t self, double x, double y) {
    return !nearer_to_another(fps, n, self, x, y,
                              dist_to_polygon_xy_squared(fps[self].xyz, fps[self].n, x, y));
}

int main(void) {
    // Two houses, 10 m wide and 8 m deep, that share the wall x = 10. The
    // second is a MultiPolygon, with a shed of its own further away.
    const char* text =
        "[{\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[[[0,0],[10,0],[10,8],[0,8],[0,0]]]}},"
        " {\"geometry\":{\"type\":\"Point\",\"coordinates\":[1,1]}},"
        " {\"geometry\":{\"type\":\"MultiPolygon\",\"coordinates\":["
        "   [[[10,0],[20,0],[20,8],[10,8],[10,0]]], [[[30,0],[33,0],[33,3],[30,3],[30,0]]]]}}]";
    json_t* features = json_loads(text, 0, NULL);
    footprint_t* fps = NULL;
    size_t n = 0;
    CHECK(features && read_footprints(features, &fps, &n) == 0);
    CHECK(n == 3);
    if (n == 3) {
        CHECK(fps[0].n == 4 && fps[1].n == 4 && fps[2].n == 4);
        CHECK(fps[1].box[0] == 10 && fps[1].box[2] == 20 && fps[2].box[0] == 30);
        // The roof next door, its street front and the street before it.
        CHECK(!keeps(fps, n, 0, 12, 4));
        CHECK(!keeps(fps, n, 0, 12, -0.1));
        CHECK(!keeps(fps, n, 0, 12, -3));
        // The street before the house itself, and beside its free end.
        CHECK(keeps(fps, n, 0, 8, -3));
        CHECK(keeps(fps, n, 0, -3, 4));
        // Between two houses that stand apart, each takes its half.
        CHECK(keeps(fps, n, 1, 24, 1) && !keeps(fps, n, 2, 24, 1));
        CHECK(!keeps(fps, n, 1, 26, 1) && keeps(fps, n, 2, 26, 1));
        // Alone, a building keeps everything around it.
        CHECK(keeps(fps, 1, 0, 12, 4));
    }
    free_footprints(fps, n);
    json_decref(features);
    if (g_failed) return 1;
    printf("extract_buildings_test: ok\n");
    return 0;
}
