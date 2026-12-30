// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// flag-modelled-points
// Reads:  lidar-positions, lidar-classifications, building-models
// Writes: modelled-flags — U8 per point, 1 = a building model stands in for it
//
// A viewer that draws the models leaves these points out:
//   - the points on a roof, a wall or an overhang, and the ones under a roof;
//   - what is left next to a model in pieces under SMALL_M2 seen from above: a
//     chimney, an aerial, a bit of gutter. A few points like that make no shape,
//     only specks on a clean roof.
// Larger pieces stay, since they are parts that the model misses. So do ground
// and trees.

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "building-model-format.h"
#include "building-models-steps.h"
#include "v3/artifact.h"
#include "v3/step.h"

#define ON_MODEL_M 0.6 // the noise of walls, gutters and window frames is inside this
#define VOXEL_M    0.7 // pieces: points in voxels that touch
#define SMALL_M2   4.0

// ASPRS: ground, low to high vegetation.
static bool never(uint8_t c) { return c >= 2 && c <= 5; }

// ── Small pieces next to a model ──────────────────────────────────

typedef struct voxel { int32_t at[3]; uint32_t parent, columns; bool model, touches; } voxel_t;
typedef struct grid { voxel_t* v; uint32_t* slot; size_t n, cap; } grid_t; // slot: index + 1

static size_t slot_of(const grid_t* g, const int32_t at[3]) {
    uint64_t h = (uint64_t)(uint32_t)at[0] * 0x9E3779B97F4A7C15u ^ (uint64_t)(uint32_t)at[1] * 0xC2B2AE3D27D4EB4Fu ^
                 (uint64_t)(uint32_t)at[2] * 0x165667B19E3779F9u;
    size_t i = (size_t)(h ^ h >> 29) & (g->cap - 1);
    while (g->slot[i] && memcmp(g->v[g->slot[i] - 1].at, at, sizeof(g->v->at)) != 0) i = (i + 1) & (g->cap - 1);
    return i;
}

static uint32_t root(voxel_t* v, uint32_t i) {
    while (v[i].parent != i) i = v[i].parent = v[v[i].parent].parent;
    return i;
}

// Flags the small pieces among the points that are not flagged yet.
static int flag_small_pieces(const double* xyz, const uint8_t* cls, size_t n, uint8_t* flags) {
    grid_t g = {.cap = 1024};
    while (g.cap < 2 * n) g.cap *= 2;
    g.v = (voxel_t*)calloc(n + 1, sizeof(voxel_t));
    g.slot = (uint32_t*)calloc(g.cap, sizeof(uint32_t));
    uint32_t* of = (uint32_t*)calloc(n + 1, sizeof(uint32_t)); // voxel of a loose point, + 1
    int rc = -1;
    if (!g.v || !g.slot || !of || n >= UINT32_MAX) goto done;
    for (size_t i = 0; i < n; i++) {
        if (!flags[i] && never(cls[i])) continue;
        int32_t at[3];
        for (int k = 0; k < 3; k++) at[k] = (int32_t)floor(xyz[3 * i + k] / VOXEL_M);
        // Voxels with points of a model are not part of a piece, only next to it.
        voxel_t key = {.at = {at[0], at[1], flags[i] ? at[2] + (1 << 24) : at[2]}};
        const size_t s = slot_of(&g, key.at);
        if (!g.slot[s]) {
            key.parent = (uint32_t)g.n;
            key.model = flags[i] != 0;
            g.v[g.n] = key;
            g.slot[s] = (uint32_t)++g.n;
        }
        if (!flags[i]) of[i] = g.slot[s];
    }
    for (uint32_t i = 0; i < g.n; i++) {
        if (g.v[i].model) continue;
        for (int d = 0; d < 27; d++) {
            const int32_t at[3] = {g.v[i].at[0] + d % 3 - 1, g.v[i].at[1] + d / 3 % 3 - 1, g.v[i].at[2] + d / 9 - 1};
            const uint32_t j = g.slot[slot_of(&g, at)];
            if (j) {
                const uint32_t a = root(g.v, i), b = root(g.v, j - 1);
                g.v[a > b ? a : b].parent = a > b ? b : a;
            }
        }
    }
    // Area: a voxel counts when nothing of a piece is right below it.
    for (uint32_t i = 0; i < g.n; i++) {
        if (g.v[i].model) continue;
        const uint32_t r = root(g.v, i);
        const int32_t below[3] = {g.v[i].at[0], g.v[i].at[1], g.v[i].at[2] - 1};
        g.v[r].columns += g.slot[slot_of(&g, below)] == 0;
        // Down to 4 voxels lower: of a chimney the laser may only see the top.
        for (int d = 0; d < 54 && !g.v[r].touches; d++) {
            const int32_t at[3] = {g.v[i].at[0] + d % 3 - 1, g.v[i].at[1] + d / 3 % 3 - 1,
                                   g.v[i].at[2] + 1 - d / 9 + (1 << 24)};
            g.v[r].touches = g.slot[slot_of(&g, at)] != 0;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (!of[i]) continue;
        const voxel_t* r = &g.v[root(g.v, of[i] - 1)];
        if (r->touches && r->columns * VOXEL_M * VOXEL_M < SMALL_M2) flags[i] = 1;
    }
    rc = 0;
done:
    free(g.v);
    free(g.slot);
    free(of);
    return rc;
}

static int exec_fn(step_context_t* ctx) {
    size_t pos_len = 0, cls_len = 0, len = 0;
    const double* xyz = (const double*)step_read(ctx, "lidar-positions", &pos_len);
    const uint8_t* cls = (const uint8_t*)step_read(ctx, "lidar-classifications", &cls_len);
    const uint8_t* models = (const uint8_t*)step_read(ctx, "building-models", &len);
    const size_t n = pos_len / (3 * sizeof(double));
    if (cls_len != n) return step_fail(ctx, V3_ERR_INTERNAL, "%zu points but %zu classes", n, cls_len);
    uint8_t* flags = (uint8_t*)calloc(n + 1, 1);
    if (!flags) return -1;
    size_t cursor = 0;
    const uint8_t* record;
    int more;
    while ((more = bm_next(models, len, &cursor, &record)) == 1) {
        bm_model_t m;
        if (((const bm_header_t*)(const void*)record)->status != BM_OK || bm_open(&m, record) != 0) continue;
        const double* o = m.head->origin;
        const double x0 = o[0] + m.lo[0] - ON_MODEL_M, x1 = o[0] + m.hi[0] + ON_MODEL_M;
        const double y0 = o[1] + m.lo[1] - ON_MODEL_M, y1 = o[1] + m.hi[1] + ON_MODEL_M;
        for (size_t i = 0; i < n; i++) {
            const double* p = xyz + 3 * i;
            if (flags[i] || p[0] < x0 || p[0] > x1 || p[1] < y0 || p[1] > y1 || never(cls[i])) continue;
            const double q[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
            flags[i] = bm_under_roof(&m, q, ON_MODEL_M) || bm_on_surface(&m, q, ON_MODEL_M);
        }
        bm_close(&m);
    }
    if (more < 0) {
        free(flags);
        return step_fail(ctx, V3_ERR_INTERNAL, "building-models is malformed at byte %zu", cursor);
    }
    int rc = flag_small_pieces(xyz, cls, n, flags);
    if (rc == 0) rc = step_write_output(ctx, "modelled-flags", flags, n);
    free(flags);
    return rc;
}

static const step_read_t reads_arr[] = {
    {.name = "lidar-positions"}, {.name = "lidar-classifications"}, {.name = "building-models"}};
static const step_write_t writes_arr[] = {
    {.name = "modelled-flags", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_PUBLIC},
};

const step_def_t flag_modelled_points_def = {
    .name = "flag-modelled-points",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 3,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
