// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// The normal of a few points, for the processor and the GPU.

#ifndef V3_STEPS_NORMALS_NORMAL_OF_POINTS_H
#define V3_STEPS_NORMALS_NORMAL_OF_POINTS_H

#include <stddef.h>

#include "kd_tree.h"
#include "pca-impl.h"

// Direction in which the points spread least, pointing up (+z). Returns -1 when
// there is none.
PCA_FN int normal_of_points(const double* positions, const kd_neighbor_t* neighbors, int n, double normal[3]) {
    // Match bench-v2: sum then divide by n at the end (one division pass), no Welford.
    double cx = 0, cy = 0, cz = 0;
    for (int j = 0; j < n; j++) {
        const double* p = &positions[(size_t)neighbors[j].idx * 3];
        cx += p[0];
        cy += p[1];
        cz += p[2];
    }
    cx /= n;
    cy /= n;
    cz /= n;

    double c00 = 0, c01 = 0, c02 = 0, c11 = 0, c12 = 0, c22 = 0;
    for (int j = 0; j < n; j++) {
        const double* p = &positions[(size_t)neighbors[j].idx * 3];
        const double dx = p[0] - cx, dy = p[1] - cy, dz = p[2] - cz;
        c00 += dx * dx;
        c01 += dx * dy;
        c02 += dx * dz;
        c11 += dy * dy;
        c12 += dy * dz;
        c22 += dz * dz;
    }
    const double cov[9] = {
        c00 / n, c01 / n, c02 / n,
        c01 / n, c11 / n, c12 / n,
        c02 / n, c12 / n, c22 / n,
    };
    if (pca_smallest(cov, normal) != 0) return -1;
    if (normal[2] < 0.0) {
        normal[0] = -normal[0];
        normal[1] = -normal[1];
        normal[2] = -normal[2];
    }
    return 0;
}

#endif
