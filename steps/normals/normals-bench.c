// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// normals-bench <lidar-positions.bin>... : point normals on the processor and on the
// GPU for the same points: times, and how much the results differ.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "compute-normals.h"

enum { K = 16, MIN_NEIGHBORS = 3, RUNS = 5 };

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}

static double* read_points(const char* path, size_t* n) {
    FILE* f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END) != 0) { if (f) fclose(f); return NULL; }
    const long bytes = ftell(f);
    rewind(f);
    double* p = bytes > 0 ? malloc((size_t)bytes) : NULL;
    if (p && fread(p, 1, (size_t)bytes, f) != (size_t)bytes) { free(p); p = NULL; }
    fclose(f);
    *n = p ? (size_t)bytes / (3 * sizeof(double)) : 0;
    return p;
}

static void compare(size_t n, const float* a, const float* b, const float* sa, const float* sb) {
    size_t same = 0, same_spacing = 0, over[4] = {0};
    const double limits[4] = {0.01, 1.0, 5.0, 30.0};   // degrees
    for (size_t i = 0; i < n; i++) {
        same += memcmp(&a[3 * i], &b[3 * i], 3 * sizeof(float)) == 0;
        same_spacing += sa[i] == sb[i];
        const double x = (double)a[3 * i + 1] * b[3 * i + 2] - (double)a[3 * i + 2] * b[3 * i + 1],
                     y = (double)a[3 * i + 2] * b[3 * i] - (double)a[3 * i] * b[3 * i + 2],
                     z = (double)a[3 * i] * b[3 * i + 1] - (double)a[3 * i + 1] * b[3 * i];
        const double dot = (double)a[3 * i] * b[3 * i] + (double)a[3 * i + 1] * b[3 * i + 1] + (double)a[3 * i + 2] * b[3 * i + 2];
        const double angle = atan2(sqrt(x * x + y * y + z * z), fabs(dot)) * 180.0 / 3.14159265358979;
        for (int k = 0; k < 4; k++) over[k] += angle > limits[k];
    }
    printf("  same bytes: %.3f%% of normals, %.3f%% of spacings\n", 100.0 * (double)same / (double)n,
           100.0 * (double)same_spacing / (double)n);
    for (int k = 0; k < 4; k++)
        printf("  more than %g degrees apart: %zu points (%.4f%%)\n", limits[k], over[k], 100.0 * (double)over[k] / (double)n);
}

int main(int argc, char** argv) {
    const long cores = sysconf(_SC_NPROCESSORS_ONLN);
    printf("%ld cores\n", cores);
    for (int f = 1; f < argc; f++) {
        size_t n;
        double* points = read_points(argv[f], &n);
        float *a = malloc(3 * n * sizeof(float)), *sa = malloc(n * sizeof(float));
        float *b = malloc(3 * n * sizeof(float)), *sb = malloc(n * sizeof(float));
        if (!points || !a || !sa || !b || !sb) { fprintf(stderr, "cannot read %s\n", argv[f]); return 1; }
        printf("%s: %zu points\n", argv[f], n);
        const long threads[] = {1, 4, cores};
        for (int t = 0; t < 3; t++) {
            // The thread that asks takes part too.
            thread_pool_t* pool = threads[t] > 1 ? pool_create((size_t)threads[t] - 1, 64) : NULL;
            double best = INFINITY;
            for (int r = 0; r < RUNS; r++) {
                const double t0 = now_ms();
                if (normals_on_cpu(pool, points, n, K, MIN_NEIGHBORS, a, sa) != 0) return 1;
                best = fmin(best, now_ms() - t0);
            }
            printf("  processor, %2ld threads: %8.1f ms (best of %d)\n", threads[t], best, RUNS);
            if (pool) { pool_shutdown(pool); pool_destroy(pool); }
        }
        for (int r = 0; r < RUNS; r++) {
            normals_gpu_times_t g;
            const double t0 = now_ms();
            const char* err = normals_on_gpu(points, n, K, MIN_NEIGHBORS, b, sb, &g);
            if (err) { fprintf(stderr, "GPU: %s\n", err); return 1; }
            printf("  GPU, run %d:            %8.1f ms (start and upload %.1f, grid %.1f, search %.1f, download %.1f; %d grids)\n",
                   r + 1, now_ms() - t0, g.upload, g.grid, g.search, g.download, g.passes);
        }
        compare(n, a, b, sa, sb);
        free(points); free(a); free(sa); free(b); free(sb);
    }
    return 0;
}
