// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "missing-outlines.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define CELL_M      0.5
#define CLEAR_M     1.0  // this far from an outline, a point is not part of it
#define MIN_AREA_M2 12.0
#define MIN_CORE    6    // cells with four neighbours in the group
#define BUILDING    6

typedef struct grid {
    int      nx, ny;
    double   x0, y0;
    uint8_t* loose; // building points and no outline
    int*     group; // 0 = none
} grid_t;

static bool loose(const grid_t* g, int i, int j) {
    return i >= 0 && j >= 0 && i < g->nx && j < g->ny && g->loose[(size_t)j * g->nx + i];
}

static double edge_dist2(double x, double y, const double* a, const double* b) {
    const double dx = b[0] - a[0], dy = b[1] - a[1], len2 = dx * dx + dy * dy;
    double t = len2 > 0.0 ? ((x - a[0]) * dx + (y - a[1]) * dy) / len2 : 0.0;
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    const double ex = x - a[0] - t * dx, ey = y - a[1] - t * dy;
    return ex * ex + ey * ey;
}

// Clears the cells inside the ring or within CLEAR_M of it.
static int clear_ring(grid_t* g, json_t* ring) {
    const size_t n = json_array_size(ring);
    if (n < 3) return 0;
    double* p = (double*)malloc(n * 2 * sizeof(double));
    if (!p) return -1;
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (size_t i = 0; i < n; i++)
        for (size_t k = 0; k < 2; k++) {
            p[2 * i + k] = json_number_value(json_array_get(json_array_get(ring, i), k));
            lo[k] = fmin(lo[k], p[2 * i + k]);
            hi[k] = fmax(hi[k], p[2 * i + k]);
        }
    const int i0 = (int)fmax(0.0, floor((lo[0] - CLEAR_M - g->x0) / CELL_M));
    const int j0 = (int)fmax(0.0, floor((lo[1] - CLEAR_M - g->y0) / CELL_M));
    const int i1 = (int)fmin(g->nx - 1, floor((hi[0] + CLEAR_M - g->x0) / CELL_M));
    const int j1 = (int)fmin(g->ny - 1, floor((hi[1] + CLEAR_M - g->y0) / CELL_M));
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            uint8_t* cell = &g->loose[(size_t)j * g->nx + i];
            if (!*cell) continue;
            const double x = g->x0 + (i + 0.5) * CELL_M, y = g->y0 + (j + 0.5) * CELL_M;
            bool in = false, near = false;
            for (size_t k = 0; k < n && !near; k++) {
                const double *a = p + 2 * k, *b = p + 2 * ((k + 1) % n);
                near = edge_dist2(x, y, a, b) <= CLEAR_M * CLEAR_M;
                if ((a[1] > y) != (b[1] > y) && x < a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) in = !in;
            }
            if (in || near) *cell = 0;
        }
    free(p);
    return 0;
}

// The outer edge of a group, starting under its lowest, then leftmost cell and
// keeping the group on the left. Where two cells touch at a corner only, turn
// so that they stay apart.
static json_t* trace(const grid_t* g, int id, int si, int sj) {
    static const int DX[4] = {1, 0, -1, 0}, DY[4] = {0, 1, 0, -1};
    // Cell to the left of an edge leaving corner (i, j) in direction d.
    static const int LX[4] = {0, -1, -1, 0}, LY[4] = {0, 0, -1, -1};
    json_t* ring = json_array();
    int i = si, j = sj, d = 0, last = -1;
    do {
        if (d != last) {
            json_array_append_new(ring, json_pack("[f,f]", g->x0 + i * CELL_M, g->y0 + j * CELL_M));
            last = d;
        }
        i += DX[d];
        j += DY[d];
        // Left first, then straight on, then right.
        for (int turn = 1; turn >= -1; turn--) {
            const int e = (d + turn + 4) % 4, r = (e + 3) % 4;
            const int li = i + LX[e], lj = j + LY[e];         // cell on the left
            const int ri = i + LX[r], rj = j + LY[r];         // cell on the right
            const bool left = li >= 0 && lj >= 0 && li < g->nx && lj < g->ny && g->group[(size_t)lj * g->nx + li] == id;
            const bool right = ri >= 0 && rj >= 0 && ri < g->nx && rj < g->ny && g->group[(size_t)rj * g->nx + ri] == id;
            if (left && !right) { d = e; break; }
        }
    } while (i != si || j != sj);
    json_array_append(ring, json_array_get(ring, 0));
    return ring;
}

static int add_feature(json_t* features, json_t* ring) {
    json_t* f = json_pack("{s:s,s:{s:s},s:{s:s,s:[o]}}", "type", "Feature", "properties", "source", "lidar",
                          "geometry", "type", "Polygon", "coordinates", ring);
    return f ? json_array_append_new(features, f) : -1;
}

int missing_outlines_add(json_t* collection, const double* xyz, const uint8_t* classes, size_t n,
                         const double center[2], double radius) {
    json_t* features = json_object_get(collection, "features");
    if (!json_is_array(features) || !(radius > 0.0) || radius > 5000.0) return -1;
    grid_t g = {0};
    g.x0 = floor((center[0] - radius) / CELL_M) * CELL_M;
    g.y0 = floor((center[1] - radius) / CELL_M) * CELL_M;
    g.nx = g.ny = (int)ceil(2.0 * radius / CELL_M) + 2;
    const size_t cells = (size_t)g.nx * (size_t)g.ny;
    int added = -1;
    g.loose = (uint8_t*)calloc(cells, 1);
    g.group = (int*)calloc(cells, sizeof(int));
    int* todo = (int*)malloc(cells * sizeof(int));
    if (!g.loose || !g.group || !todo) goto done;

    for (size_t k = 0; k < n; k++) {
        if (classes[k] != BUILDING) continue;
        const int i = (int)floor((xyz[3 * k] - g.x0) / CELL_M), j = (int)floor((xyz[3 * k + 1] - g.y0) / CELL_M);
        if (i >= 0 && j >= 0 && i < g.nx && j < g.ny) g.loose[(size_t)j * g.nx + i] = 1;
    }
    size_t f;
    json_t* feature;
    json_array_foreach(features, f, feature) {
        json_t* geom = json_object_get(feature, "geometry");
        const char* type = json_string_value(json_object_get(geom, "type"));
        json_t* coords = json_object_get(geom, "coordinates");
        const bool multi = type && strcmp(type, "MultiPolygon") == 0;
        for (size_t k = 0; k < (multi ? json_array_size(coords) : 1); k++)
            if (clear_ring(&g, json_array_get(multi ? json_array_get(coords, k) : coords, 0)) != 0) goto done;
    }

    added = 0;
    int id = 0;
    const double inner = radius - 2.0 * CELL_M;
    for (int j = 0; j < g.ny; j++)
        for (int i = 0; i < g.nx; i++) {
            if (!loose(&g, i, j) || g.group[(size_t)j * g.nx + i]) continue;
            size_t head = 0, tail = 0, core = 0;
            bool cut = false;
            id++;
            todo[tail++] = j * g.nx + i;
            g.group[(size_t)j * g.nx + i] = id;
            while (head < tail) {
                const int c = todo[head++], ci = c % g.nx, cj = c / g.nx;
                const double x = g.x0 + (ci + 0.5) * CELL_M - center[0], y = g.y0 + (cj + 0.5) * CELL_M - center[1];
                cut |= x * x + y * y > inner * inner;
                int around = 0;
                for (int e = 0; e < 4; e++) {
                    const int ni = ci + (e == 0) - (e == 2), nj = cj + (e == 1) - (e == 3);
                    if (!loose(&g, ni, nj)) continue;
                    around++;
                    int* mark = &g.group[(size_t)nj * g.nx + ni];
                    if (*mark == 0) {
                        *mark = id;
                        todo[tail++] = nj * g.nx + ni;
                    }
                }
                core += around == 4;
            }
            if (cut || core < MIN_CORE || (double)tail * CELL_M * CELL_M < MIN_AREA_M2) continue;
            if (add_feature(features, trace(&g, id, i, j)) != 0) { added = -1; goto done; }
            added++;
        }
done:
    free(g.loose);
    free(g.group);
    free(todo);
    return added;
}
