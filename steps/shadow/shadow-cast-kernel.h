// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_SHADOW_CAST_KERNEL_H
#define V3_STEPS_SHADOW_CAST_KERNEL_H

// Inner ray-march shadow kernel — shared between cast-shadows-from-dsm
// (one cast per pipeline run) and find-best-sun-time (hundreds of casts
// during the coarse-to-fine sun search).
//
// Header-only inline. Each output cell depends on its own ray only: a future CUDA
// kernel can run one thread per cell, with the dsm, its ceiling and the paths of the
// direction as read-only inputs.

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "v3/thread_pool.h"

// Where nothing can stand in the way of a ray: the highest cell of the grid, and
// the highest one around each block of 16 x 16 cells. The kernel uses it to skip
// lookups that cannot find anything, and changes no result.
enum { SHADOW_BLOCK_SHIFT = 4, SHADOW_BLOCK = 1 << SHADOW_BLOCK_SHIFT };

typedef struct shadow_ceiling {
    float top, bottom; // of the whole grid
    float* near_top;   // per block, of itself and its eight neighbours
    uint32_t block_cols, block_rows;
} shadow_ceiling_t;

static inline void shadow_ceiling_free(shadow_ceiling_t* t) {
    free(t->near_top);
    t->near_top = NULL;
}

// Returns 0, or -1 when out of memory.
static inline int shadow_ceiling_init(shadow_ceiling_t* t, const float* maxZ, uint32_t cols,
                                      uint32_t rows) {
    t->top = -INFINITY;
    t->bottom = INFINITY;
    t->block_cols = (cols + SHADOW_BLOCK - 1) >> SHADOW_BLOCK_SHIFT;
    t->block_rows = (rows + SHADOW_BLOCK - 1) >> SHADOW_BLOCK_SHIFT;
    const size_t n = (size_t)t->block_cols * t->block_rows;
    t->near_top = (float*)malloc((n ? n : 1) * sizeof(float));
    if (!t->near_top)
        return -1;
    for (size_t i = 0; i < n; i++)
        t->near_top[i] = -INFINITY;
    for (uint32_t r = 0; r < rows; r++) {
        for (uint32_t c = 0; c < cols; c++) {
            const float v = maxZ[(size_t)r * cols + c];
            if (isnan(v))
                continue;
            if (v > t->top)
                t->top = v;
            if (v < t->bottom)
                t->bottom = v;
            const int br = (int)(r >> SHADOW_BLOCK_SHIFT), bc = (int)(c >> SHADOW_BLOCK_SHIFT);
            for (int y = br - 1; y <= br + 1; y++) {
                for (int x = bc - 1; x <= bc + 1; x++) {
                    if (y < 0 || x < 0 || y >= (int)t->block_rows || x >= (int)t->block_cols)
                        continue;
                    float* m = &t->near_top[(size_t)y * t->block_cols + (size_t)x];
                    if (v > *m)
                        *m = v;
                }
            }
        }
    }
    return 0;
}

enum { SHADOW_LANES = 16 };

// Four lanes, which every 64-bit processor handles in one instruction. Wider vectors
// were no faster here, and GCC splits them badly where they do not exist.
enum { SHADOW_WIDTH = 4, SHADOW_VECS = SHADOW_LANES / SHADOW_WIDTH };
typedef float shadow_floats_t __attribute__((vector_size(SHADOW_WIDTH * sizeof(float))));
typedef int32_t shadow_ints_t __attribute__((vector_size(SHADOW_WIDTH * sizeof(int32_t))));

// Whether any ray is below `limit`.
static inline int shadow_any_below(const shadow_floats_t z[SHADOW_VECS], float limit) {
    const shadow_ints_t m = (z[0] < limit) | (z[1] < limit) | (z[2] < limit) | (z[3] < limit);
    int64_t half[2];
    memcpy(half, &m, sizeof(half));
    return (half[0] | half[1]) != 0;
}

// One direction, for a whole grid. Every ray moves by the same amounts, so its
// column depends only on the step and the column it starts from, and its row only
// on the step and the row it starts from. Neither is worked out per cell.
//
// Starting columns go by groups of SHADOW_LANES. `shift` holds, for each group and
// step, the first column of the group when the lanes still sit side by side,
// SHADOW_SPLIT when rounding or the edge of the grid separates them (then `col`
// has each lane), and SHADOW_OUT when they all left.
enum { SHADOW_SPLIT = -1, SHADOW_OUT = -2 };

// Cell of a coordinate, or -1 outside. The bounds are tested before the
// conversion, which is undefined for values an int cannot hold.
static inline int32_t shadow_cell(float x, float cell, uint32_t n) {
    const float v = x / cell; // not negative, so the conversion rounds down
    return v >= 0.0f && v < (float)n ? (int32_t)v : -1;
}

enum { SHADOW_PART_ROWS = 32 };

typedef struct shadow_work {
    const float* maxZ;
    const shadow_ceiling_t* ceiling;
    uint32_t cols, rows;
    size_t groups, steps;
    const int32_t *shift, *col; // paths of the columns, see above
    int32_t* row;               // for each starting row and step, the row
    float cell, step_y, step_z, eps;
    float* out;
} shadow_work_t;

// Marches the rays of SHADOW_PART_ROWS rows, a group of lanes at a time. The sums are
// done step by step, so that each result is what a ray marched on its own would give.
static inline void cast_shadow_rows(void* arg, size_t part) {
    const shadow_work_t* w = (const shadow_work_t*)arg;
    const float* maxZ = w->maxZ;
    const shadow_ceiling_t* ceiling = w->ceiling;
    const uint32_t cols = w->cols;
    const size_t steps = w->steps, groups = w->groups;
    const float step_z = w->step_z;
    const uint32_t first = (uint32_t)part * SHADOW_PART_ROWS;
    const uint32_t last = w->rows - first < SHADOW_PART_ROWS ? w->rows : first + SHADOW_PART_ROWS;
    for (uint32_t r = first; r < last; r++) {
        int32_t* row = &w->row[(size_t)r * steps];
        float y = ((float)(int)r + 0.5f) * w->cell;
        for (size_t s = 0; s < steps; s++) {
            y += w->step_y;
            row[s] = shadow_cell(y, w->cell, w->rows);
        }
        for (size_t g = 0; g < groups; g++) {
            const size_t c0 = g * SHADOW_LANES;
            const int lanes = cols - c0 < SHADOW_LANES ? (int)(cols - c0) : SHADOW_LANES;
            // A lane that is done has a z of +inf, which nothing can exceed.
            float start[SHADOW_LANES];
            shadow_floats_t z[SHADOW_VECS];
            shadow_ints_t hit[SHADOW_VECS] = {{0}};
            for (int i = 0; i < SHADOW_LANES; i++) {
                const float z0 = i < lanes ? maxZ[(size_t)r * cols + c0 + (size_t)i] : NAN;
                start[i] = isnan(z0) ? INFINITY : z0 + w->eps;
            }
            memcpy(z, start, sizeof(z));
            const int32_t* sh = &w->shift[g * steps];
            for (size_t s = 0; s < steps && shadow_any_below(z, ceiling->top);) {
                const size_t end = s + SHADOW_BLOCK / 2 < steps ? s + SHADOW_BLOCK / 2 : steps;
                // Nothing around the group reaches its lowest ray: no lookup needed yet.
                const int32_t at = s ? sh[s - 1] : (int32_t)c0, ar = s ? row[s - 1] : (int32_t)r;
                if (at >= 0) {
                    const float* near_top =
                        &ceiling->near_top[(size_t)(ar >> SHADOW_BLOCK_SHIFT) * ceiling->block_cols];
                    const size_t b = (size_t)at >> SHADOW_BLOCK_SHIFT;
                    const size_t b2 = b + 1 < ceiling->block_cols ? b + 1 : b;
                    const float around = near_top[b] > near_top[b2] ? near_top[b] : near_top[b2];
                    if (!shadow_any_below(z, around)) {
                        if (row[end - 1] < 0 || sh[end - 1] == SHADOW_OUT)
                            break;
                        for (; s < end; s++)
                            for (int v = 0; v < SHADOW_VECS; v++)
                                z[v] += step_z;
                        continue;
                    }
                }
                int gone = 0;
                for (; s < end; s++) {
                    for (int v = 0; v < SHADOW_VECS; v++)
                        z[v] += step_z;
                    if (row[s] < 0 || sh[s] == SHADOW_OUT) {
                        gone = 1;
                        break;
                    }
                    const float* line = &maxZ[(size_t)row[s] * cols];
                    if (sh[s] >= 0) {
                        shadow_floats_t d[SHADOW_VECS];
                        memcpy(d, line + sh[s], sizeof(d));
                        for (int v = 0; v < SHADOW_VECS; v++)
                            hit[v] |= d[v] > z[v];
                    } else {
                        const int32_t* cc = &w->col[(g * steps + s) * SHADOW_LANES];
                        for (int i = 0; i < SHADOW_LANES; i++) {
                            const int v = i / SHADOW_WIDTH, l = i % SHADOW_WIDTH;
                            if (cc[i] < 0)
                                z[v][l] = INFINITY;
                            else if (line[cc[i]] > z[v][l])
                                hit[v][l] = -1;
                        }
                    }
                }
                if (gone)
                    break;
                const shadow_floats_t done = (shadow_floats_t){0} + INFINITY;
                for (int v = 0; v < SHADOW_VECS; v++)
                    z[v] = (shadow_floats_t)((hit[v] & (shadow_ints_t)done) |
                                             (~hit[v] & (shadow_ints_t)z[v]));
            }
            for (int i = 0; i < lanes; i++)
                w->out[(size_t)r * cols + c0 + (size_t)i] =
                    hit[i / SHADOW_WIDTH][i % SHADOW_WIDTH] ? 1.0f : 0.0f;
        }
    }
}

// Returns 0, or -1 when out of memory.
static inline int cast_shadow_paths(
    const float* maxZ, const shadow_ceiling_t* ceiling, uint32_t cols, uint32_t rows, float cell,
    float step_x, float step_y, float step_z, int max_steps, float eps, float* out,
    thread_pool_t* pool) {
    // Even the lowest ray is above the whole grid after this many steps.
    size_t steps = 0;
    for (float z = ceiling->bottom + eps; z < ceiling->top && steps < (size_t)max_steps; steps++)
        z += step_z;
    const size_t groups = (cols + SHADOW_LANES - 1) / SHADOW_LANES;
    int32_t* shift = malloc((groups * steps + 1) * sizeof(int32_t));
    int32_t* col = malloc((groups * steps * SHADOW_LANES + 1) * sizeof(int32_t));
    int32_t* row = malloc((rows * steps + 1) * sizeof(int32_t));
    if (!shift || !col || !row) {
        free(shift);
        free(col);
        free(row);
        return -1;
    }
    for (size_t g = 0; g < groups; g++) {
        float x[SHADOW_LANES];
        for (int i = 0; i < SHADOW_LANES; i++)
            x[i] = ((float)(int)(g * SHADOW_LANES + (size_t)i) + 0.5f) * cell;
        for (size_t s = 0; s < steps; s++) {
            int32_t* c = &col[(g * steps + s) * SHADOW_LANES];
            int beside = 1, inside = 0;
            for (int i = 0; i < SHADOW_LANES; i++) {
                x[i] += step_x;
                c[i] = shadow_cell(x[i], cell, cols);
                beside &= c[i] == c[0] + i;
                inside |= c[i] >= 0;
            }
            shift[g * steps + s] = !inside ? SHADOW_OUT : beside && c[0] >= 0 ? c[0] : SHADOW_SPLIT;
        }
    }
    const shadow_work_t w = {maxZ, ceiling, cols, rows, groups, steps, shift, col,
                             row, cell, step_y, step_z, eps, out};
    const size_t parts = (rows + SHADOW_PART_ROWS - 1) / SHADOW_PART_ROWS;
    pool_parallel_for(pool, parts, cast_shadow_rows, (void*)&w);
    free(shift);
    free(col);
    free(row);
    return 0;
}

// Casts the whole grid with the given sun direction (in L93 axes, x=east, y=north,
// z=up). `ceiling` is that of `maxZ`. `out` holds one float per cell: 1 in shadow, 0
// lit. Idle threads of `pool` help, if there is one. Returns 0, or -1 when out of memory.
//
// The rules below match cast-shadows-from-dsm.c and findBestSunTime in
// the JS bench:
//   - dz <= 0: all cells in shadow.
//   - horizontal magnitude < 1e-6: no shadows possible.
//   - otherwise: per-cell ray march with 1-cellSize horizontal step.
static inline int cast_shadow_grid(const float* maxZ, const shadow_ceiling_t* ceiling,
                                   uint32_t cols, uint32_t rows,
                                   double sun_dx, double sun_dy, double sun_dz,
                                   double cell_size_m, double epsilon_m, float* out,
                                   thread_pool_t* pool) {
    size_t cells = (size_t)cols * rows;
    if (sun_dz <= 0) {
        for (size_t i = 0; i < cells; i++) out[i] = 1.0f;
        return 0;
    }
    double horiz = sqrt(sun_dx * sun_dx + sun_dy * sun_dy);
    if (horiz < 1e-6) {
        for (size_t i = 0; i < cells; i++) out[i] = 0.0f;
        return 0;
    }
    float cell = (float)cell_size_m;
    float eps = (float)epsilon_m;
    float step_x = (float)((sun_dx / horiz) * cell_size_m);
    float step_y = (float)((sun_dy / horiz) * cell_size_m);
    float step_z = (float)((sun_dz / horiz) * cell_size_m);
    int max_steps = (int)ceil(sqrt((double)cols * cols + (double)rows * rows));
    return cast_shadow_paths(maxZ, ceiling, cols, rows, cell, step_x, step_y, step_z, max_steps, eps,
                             out, pool);
}

#endif // V3_STEPS_SHADOW_CAST_KERNEL_H
