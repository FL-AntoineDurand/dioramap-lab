// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_SHADOW_CAST_KERNEL_H
#define V3_STEPS_SHADOW_CAST_KERNEL_H

// Inner ray-march shadow kernel — shared between cast-shadows-from-dsm
// (one cast per pipeline run) and find-best-sun-time (hundreds of casts
// during the coarse-to-fine sun search).
//
// Header-only inline. One call per output cell. No allocations in the kernel,
// no branches that depend on per-thread state. Exact 1:1 mapping target for a
// future CUDA kernel: each (r, c) becomes one CUDA thread, the dsm, its ceiling
// and the step constants are read-only inputs, the output is a single float per
// cell.

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

// Where nothing can stand in the way of a ray: the highest cell of the grid, and
// the highest one around each block of 16 x 16 cells. The kernel uses it to skip
// lookups that cannot find anything, and changes no result.
enum { SHADOW_BLOCK_SHIFT = 4, SHADOW_BLOCK = 1 << SHADOW_BLOCK_SHIFT };

typedef struct shadow_ceiling {
    float top;       // of the whole grid
    float* near_top; // per block, of itself and its eight neighbours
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

static inline float cast_shadow_kernel(const float* maxZ, const shadow_ceiling_t* ceiling,
                                       uint32_t cols, uint32_t rows, int c, int r,
                                       float cell_size, float step_x, float step_y,
                                       float step_z, int max_steps, float epsilon) {
    float z0 = maxZ[(size_t)r * cols + c];
    if (isnan(z0)) {
        return 0.0f; // no data → mark as lit so NaN cells don't look shadowy
    }
    float x = ((float)c + 0.5f) * cell_size;
    float y = ((float)r + 0.5f) * cell_size;
    float z = z0 + epsilon;
    int cc = c, rr = r;
    int s = 0;
    // The ray only rises: once above everything around, it needs no lookup until
    // it can leave the neighbouring blocks. The sums are still done step by step,
    // so that rounding stays the same.
    while (s < max_steps && z < ceiling->top) {
        const size_t block = (size_t)(rr >> SHADOW_BLOCK_SHIFT) * ceiling->block_cols +
                             (size_t)(cc >> SHADOW_BLOCK_SHIFT);
        const int clear = z >= ceiling->near_top[block];
        const int end = s + (clear ? SHADOW_BLOCK - 1 : SHADOW_BLOCK / 2);
        for (; s < end && s < max_steps; s++) {
            x += step_x;
            y += step_y;
            z += step_z;
            if (clear)
                continue;
            cc = (int)floorf(x / cell_size);
            rr = (int)floorf(y / cell_size);
            if (cc < 0 || cc >= (int)cols || rr < 0 || rr >= (int)rows)
                return 0.0f;
            const float dsmZ = maxZ[(size_t)rr * cols + cc];
            if (!isnan(dsmZ) && dsmZ > z)
                return 1.0f;
        }
        cc = (int)floorf(x / cell_size);
        rr = (int)floorf(y / cell_size);
        if (cc < 0 || cc >= (int)cols || rr < 0 || rr >= (int)rows)
            return 0.0f;
    }
    return 0.0f;
}

// Convenience wrapper: casts the whole grid using the given sun direction
// (in L93 axes, x=east, y=north, z=up). Returns the number of cells in
// shadow on success, -1 if the sun is below horizon or overhead and the
// caller should fast-path. `ceiling` is that of `maxZ`. The caller owns `out` (cells × sizeof(float)).
//
// The rules below match cast-shadows-from-dsm.c and findBestSunTime in
// the JS bench:
//   - dz <= 0: all cells in shadow.
//   - horizontal magnitude < 1e-6: no shadows possible.
//   - otherwise: per-cell ray march with 1-cellSize horizontal step.
static inline void cast_shadow_grid(const float* maxZ, const shadow_ceiling_t* ceiling,
                                    uint32_t cols, uint32_t rows,
                                    double sun_dx, double sun_dy, double sun_dz,
                                    double cell_size_m, double epsilon_m, float* out) {
    size_t cells = (size_t)cols * rows;
    if (sun_dz <= 0) {
        for (size_t i = 0; i < cells; i++) out[i] = 1.0f;
        return;
    }
    double horiz = sqrt(sun_dx * sun_dx + sun_dy * sun_dy);
    if (horiz < 1e-6) {
        for (size_t i = 0; i < cells; i++) out[i] = 0.0f;
        return;
    }
    float cell = (float)cell_size_m;
    float eps = (float)epsilon_m;
    float step_x = (float)((sun_dx / horiz) * cell_size_m);
    float step_y = (float)((sun_dy / horiz) * cell_size_m);
    float step_z = (float)((sun_dz / horiz) * cell_size_m);
    int max_steps = (int)ceil(sqrt((double)cols * cols + (double)rows * rows));
    for (uint32_t r = 0; r < rows; r++) {
        for (uint32_t c = 0; c < cols; c++) {
            out[(size_t)r * cols + c] = cast_shadow_kernel(maxZ, ceiling, cols, rows, (int)c,
                                                            (int)r, cell, step_x, step_y, step_z,
                                                            max_steps, eps);
        }
    }
}

#endif // V3_STEPS_SHADOW_CAST_KERNEL_H
