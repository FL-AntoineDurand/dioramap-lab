// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// The laser points that a building model stands for.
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
#include "modelled-points.h"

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

int modelled_points_flag_small(const double* xyz, const uint8_t* cls, size_t n, uint8_t* flags) {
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

int modelled_points_of(const uint8_t* record, const double* xyz, const uint8_t* cls, size_t n, uint32_t** ids,
                       size_t* n_ids) {
    *ids = NULL;
    *n_ids = 0;
    bm_model_t m;
    if (((const bm_header_t*)(const void*)record)->status != BM_OK) return 0;
    if (n >= UINT32_MAX || bm_open(&m, record) != 0) return -1;
    size_t cap = 0;
    int rc = 0;
    const double* o = m.head->origin;
    const double x0 = o[0] + m.lo[0] - ON_MODEL_M, x1 = o[0] + m.hi[0] + ON_MODEL_M;
    const double y0 = o[1] + m.lo[1] - ON_MODEL_M, y1 = o[1] + m.hi[1] + ON_MODEL_M;
    for (size_t i = 0; i < n; i++) {
        const double* p = xyz + 3 * i;
        if (p[0] < x0 || p[0] > x1 || p[1] < y0 || p[1] > y1 || never(cls[i])) continue;
        const double q[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
        if (!bm_under_roof(&m, q, ON_MODEL_M) && !bm_on_surface(&m, q, ON_MODEL_M)) continue;
        if (*n_ids == cap) {
            cap = cap ? 2 * cap : 1024;
            uint32_t* more = (uint32_t*)realloc(*ids, cap * sizeof(uint32_t));
            if (!more) { rc = -1; break; }
            *ids = more;
        }
        (*ids)[(*n_ids)++] = (uint32_t)i;
    }
    bm_close(&m);
    if (rc != 0) {
        free(*ids);
        *ids = NULL;
        *n_ids = 0;
    }
    return rc;
}
