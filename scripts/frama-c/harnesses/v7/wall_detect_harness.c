// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Per-impl Frama-C harness for v7-wall-detect-impl.c.
//
// Drives v7_wd_compute directly with one flat roof whose outline has finite but
// unknown coordinates, a ground plane, and a few points. RTE goal: no UB (OOB on
// the outline, sample and point buffers, division by zero on short edges).
//
// Build: not built by CMake. Driven via:
//   scripts/frama-c/audit-module.sh v7_wd_impl

#include "v7-wall-detect-impl.h"

#include <__fc_builtin.h>     // Frama_C_double_interval
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define N_CORNERS 4
#define N_PTS     3

static double fin(void) { return Frama_C_double_interval(-100.0, 100.0); }

int main(void) {
    v7_wd_input_plane_t planes[2];
    memset(planes, 0, sizeof(planes));
    planes[0].id = 0; planes[0].plane_type = 1;   // roof, y = 5
    planes[0].normal[1] = 1.0; planes[0].d = -5.0;
    planes[1].id = 1; planes[1].plane_type = 3;   // ground, y = 0
    planes[1].normal[1] = 1.0;

    double pts[3 * N_CORNERS];
    for (int i = 0; i < 3 * N_CORNERS; i++) pts[i] = fin();
    v7_wd_input_ring_t rings[1] = {{.plane_id = 0, .n_points = N_CORNERS, .points = pts}};

    float positions[3 * N_PTS] = { 1.0f, 0.0f, 0.5f,  3.0f, 0.0f, 0.5f,  2.0f, 0.1f, 0.5f };
    int32_t owner[N_PTS] = { 1, 1, -1 };

    v7_wd_params_t params;
    v7_wd_params_default(&params);
    v7_wd_outputs_t out;
    (void)v7_wd_compute(planes, 2, rings, 1, NULL, 0, positions, N_PTS, owner,
                        /*point_plane_dist_threshold=*/0.1, 2, N_CORNERS, &params, &out);
    v7_wd_outputs_free(&out);
    return 0;
}
