// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// k nearest neighbours in a grid of cubes, for the GPU. Plain C, so that the tests
// can run it on the processor too.

#ifndef V3_STEPS_NORMALS_GRID_KNN_H
#define V3_STEPS_NORMALS_GRID_KNN_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "kd_tree.h"
#include "pca-impl.h"   // PCA_FN

typedef struct knn_grid {
    double lo[3], cell;           // corner of the grid, side of a cube
    int32_t n[3];                 // cubes along x, y, z
    const int32_t* start;         // points of cube c: start[c] .. start[c + 1], n[0]*n[1]*n[2] + 1 entries
    const double* positions;      // sorted by cube
    const int32_t* original;      // which point of the input each one is
} knn_grid_t;

PCA_FN int32_t grid_at(const knn_grid_t* g, int axis, double v) {
    const double c = floor((v - g->lo[axis]) / g->cell);
    return c < 0.0 ? 0 : c >= g->n[axis] ? g->n[axis] - 1 : (int32_t)c;
}

PCA_FN int32_t grid_cube(const knn_grid_t* g, int32_t x, int32_t y, int32_t z) {
    return (z * g->n[1] + y) * g->n[0] + x;
}

// Sorted by distance, then by the number of the point in the input.
PCA_FN void grid_consider(const knn_grid_t* g, const double q[3], int32_t from, int32_t end, int k, kd_neighbor_t* out,
                          int* n) {
    for (int32_t p = from; p < end; p++) {
        const double dx = g->positions[3 * (size_t)p] - q[0], dy = g->positions[3 * (size_t)p + 1] - q[1],
                     dz = g->positions[3 * (size_t)p + 2] - q[2];
        const double d = dx * dx + dy * dy + dz * dz;
        if (*n == k && d > out[k - 1].dist_sq) continue;
        int j = *n < k ? *n : k;
        while (j > 0 && (out[j - 1].dist_sq > d ||
                         (out[j - 1].dist_sq == d && g->original[out[j - 1].idx] > g->original[p]))) {
            if (j < k) out[j] = out[j - 1];
            j--;
        }
        if (j == k) continue;
        out[j].idx = p;
        out[j].dist_sq = d;
        if (*n < k) (*n)++;
    }
}

// Goes through the cubes around q, ring by ring, at most `rings` of them. False when
// closer points may still lie further out: a grid of larger cubes will tell.
PCA_FN bool grid_knn(const knn_grid_t* g, const double q[3], int k, int rings, kd_neighbor_t* out, int* count) {
    const int32_t c[3] = {grid_at(g, 0, q[0]), grid_at(g, 1, q[1]), grid_at(g, 2, q[2])};
    *count = 0;
    for (int r = 0; r <= rings; r++) {
        for (int32_t z = c[2] - r; z <= c[2] + r; z++) {
            if (z < 0 || z >= g->n[2]) continue;
            for (int32_t y = c[1] - r; y <= c[1] + r; y++) {
                if (y < 0 || y >= g->n[1]) continue;
                const bool whole = z == c[2] - r || z == c[2] + r || y == c[1] - r || y == c[1] + r;
                // Cubes next to each other along x hold points next to each other.
                for (int part = 0; part < (whole ? 1 : 2); part++) {
                    int32_t x0 = part ? c[0] + r : c[0] - r, x1 = whole ? c[0] + r : x0;
                    if (x0 < 0) x0 = 0;
                    if (x1 >= g->n[0]) x1 = g->n[0] - 1;
                    if (x0 > x1) continue;
                    grid_consider(g, q, g->start[grid_cube(g, x0, y, z)], g->start[grid_cube(g, x1, y, z) + 1], k, out,
                                  count);
                }
            }
        }
        // All points closer than this have been seen.
        double reach = INFINITY;
        for (int a = 0; a < 3; a++) {
            if (c[a] - r > 0) reach = fmin(reach, q[a] - (g->lo[a] + (c[a] - r) * g->cell));
            if (c[a] + r < g->n[a] - 1) reach = fmin(reach, g->lo[a] + (c[a] + r + 1) * g->cell - q[a]);
        }
        if (isinf(reach)) return true;
        reach -= 1e-6 * g->cell;    // a point on the side of a cube can be in either
        if (*count == k && reach > 0.0 && out[k - 1].dist_sq < reach * reach) return true;
    }
    return false;
}

#endif
