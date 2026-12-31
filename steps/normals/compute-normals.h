// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// The calculation of the compute-normals step, on the processor and on the GPU.

#ifndef V3_STEPS_NORMALS_COMPUTE_NORMALS_H
#define V3_STEPS_NORMALS_COMPUTE_NORMALS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#else
#include "v3/thread_pool.h"

// `normals` takes 3*n floats and `spacing` n. The idle threads of `pool` take part;
// it may be NULL. Returns 0, or -1 when out of memory.
int normals_on_cpu(thread_pool_t* pool, const double* positions, size_t n, int k, int min_neighbors, float* normals,
                   float* spacing);
#endif

enum { NORMALS_GPU_MAX_K = 32 };

// Milliseconds, each part waited for.
typedef struct normals_gpu_times { double upload, grid, search, download; int passes; } normals_gpu_times_t;

// The same on the GPU, only in a build with DIORAMAP_CUDA. The neighbours are the
// same too, except which one is taken of several at exactly the same distance.
// `times` may be NULL. Returns NULL, or what went wrong.
const char* normals_on_gpu(const double* positions, size_t n, int k, int min_neighbors, float* normals, float* spacing,
                           normals_gpu_times_t* times);

#ifdef __cplusplus
}
#endif

#endif
