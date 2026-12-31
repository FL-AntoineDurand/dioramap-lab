// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Point normals on the GPU. Same search and same formulas as on the processor, in
// 64 bits: there is so little to calculate per point that their speed on a GeForce
// card (1/64) does not matter.
//
// The points are sorted into a grid of cubes, about as wide as the k nearest points
// of a surface reach. Points that find their neighbours in the cubes around them are
// done; the few others go to a grid of cubes four times as wide, and so on.

#include <cuda_runtime.h>

#include <thrust/device_vector.h>
#include <thrust/copy.h>
#include <thrust/iterator/counting_iterator.h>
#include <thrust/scan.h>
#include <thrust/sort.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

#include "compute-normals.h"
#include "grid-knn.h"
#include "normal-of-points.h"

namespace {

enum { BLOCK = 128, RINGS = 2, MAX_CUBES = 1 << 25 };

void check(cudaError_t err) {
    if (err != cudaSuccess) throw std::runtime_error(cudaGetErrorString(err));
}

dim3 blocks(size_t n) { return dim3((unsigned)((n + BLOCK - 1) / BLOCK)); }

__device__ size_t my_index() { return (size_t)blockIdx.x * blockDim.x + threadIdx.x; }

__global__ void find_cubes(knn_grid_t g, const double* positions, int32_t n, int32_t* cube, int32_t* order,
                           int32_t* count) {
    const size_t i = my_index();
    if (i >= (size_t)n) return;
    const double* p = positions + 3 * i;
    cube[i] = grid_cube(&g, grid_at(&g, 0, p[0]), grid_at(&g, 1, p[1]), grid_at(&g, 2, p[2]));
    order[i] = (int32_t)i;
    atomicAdd(&count[cube[i]], 1);
}

__global__ void lay_out(const double* positions, const int32_t* order, int32_t n, double* sorted) {
    const size_t i = my_index();
    if (i >= (size_t)n) return;
    for (int a = 0; a < 3; a++) sorted[3 * i + a] = positions[3 * (size_t)order[i] + a];
}

// The points in `todo`, or all in the order of the grid when it is null.
__global__ void find_normals(knn_grid_t g, const double* positions, const int32_t* todo, int32_t n, int k,
                             int min_neighbors, float* normals, float* spacing, uint8_t* left) {
    const size_t t = my_index();
    if (t >= (size_t)n) return;
    const int32_t i = todo ? todo[t] : g.original[t];
    const double q[3] = {positions[3 * (size_t)i], positions[3 * (size_t)i + 1], positions[3 * (size_t)i + 2]};
    kd_neighbor_t near[NORMALS_GPU_MAX_K];
    int count;
    left[i] = !grid_knn(&g, q, k, RINGS, near, &count);
    if (left[i]) return;
    double normal[3] = {0.0, 0.0, 1.0};
    const bool enough = count >= min_neighbors;
    if (enough && normal_of_points(g.positions, near, count, normal) != 0) {
        normal[0] = normal[1] = 0.0;
        normal[2] = 1.0;
    }
    for (int a = 0; a < 3; a++) normals[3 * (size_t)i + a] = (float)normal[a];
    spacing[i] = enough ? (float)sqrt(near[k / 2 < count ? k / 2 : count - 1].dist_sq) : 1.0f;
}

struct is_left {
    __host__ __device__ bool operator()(uint8_t l) const { return l != 0; }
};

struct clock_ms {
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    double lap() {
        check(cudaDeviceSynchronize());
        const auto now = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        return ms;
    }
};

void compute(const double* positions, int32_t n, int k, int min_neighbors, float* normals, float* spacing,
             normals_gpu_times_t* times) {
    double lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (int32_t i = 0; i < n; i++)
        for (int a = 0; a < 3; a++) {
            const double v = positions[3 * (size_t)i + a];
            if (!std::isfinite(v)) throw std::runtime_error("a point has no position");
            lo[a] = std::fmin(lo[a], v);
            hi[a] = std::fmax(hi[a], v);
        }

    clock_ms clock;
    thrust::device_vector<double> pos(positions, positions + 3 * (size_t)n), sorted(3 * (size_t)n);
    thrust::device_vector<int32_t> cube(n), order(n), start, todo;
    thrust::device_vector<float> out_normals(3 * (size_t)n), out_spacing(n);
    thrust::device_vector<uint8_t> left(n);
    times->upload += clock.lap();

    // How far k points of a flat surface reach, and some more: with it, 1 point in 100
    // needs a second grid.
    const double area = std::fmax(1e-6, (hi[0] - lo[0]) * (hi[1] - lo[1]));
    double cell = std::fmax(1e-3, 1.4 * std::sqrt(area * k / (3.14159265358979 * n)));
    int32_t n_todo = n;
    for (bool all = true; n_todo; all = false, cell *= 4.0) {
        times->passes++;
        knn_grid_t g;
        double cubes;
        for (;; cell *= 1.25) {
            cubes = 1.0;
            for (int a = 0; a < 3; a++) cubes *= std::floor((hi[a] - lo[a]) / cell) + 1.0;
            if (cubes <= MAX_CUBES) break;
        }
        for (int a = 0; a < 3; a++) {
            g.lo[a] = lo[a];
            g.n[a] = (int32_t)std::floor((hi[a] - lo[a]) / cell) + 1;
        }
        g.cell = cell;
        start.assign((size_t)cubes + 1, 0);
        find_cubes<<<blocks(n), BLOCK>>>(g, pos.data().get(), n, cube.data().get(), order.data().get(),
                                         start.data().get());
        check(cudaGetLastError());
        thrust::exclusive_scan(start.begin(), start.end(), start.begin());
        thrust::stable_sort_by_key(cube.begin(), cube.end(), order.begin());
        lay_out<<<blocks(n), BLOCK>>>(pos.data().get(), order.data().get(), n, sorted.data().get());
        check(cudaGetLastError());
        g.start = start.data().get();
        g.positions = sorted.data().get();
        g.original = order.data().get();
        times->grid += clock.lap();

        find_normals<<<blocks(n_todo), BLOCK>>>(g, pos.data().get(), all ? nullptr : todo.data().get(), n_todo, k,
                                                min_neighbors, out_normals.data().get(), out_spacing.data().get(),
                                                left.data().get());
        check(cudaGetLastError());
        thrust::device_vector<int32_t> next(n_todo);
        const auto from = thrust::counting_iterator<int32_t>(0);
        n_todo = (int32_t)(thrust::copy_if(from, from + n, left.begin(), next.begin(),
                                           is_left()) - next.begin());
        next.resize(n_todo);
        todo.swap(next);
        times->search += clock.lap();
    }
    check(cudaMemcpy(normals, out_normals.data().get(), 3 * (size_t)n * sizeof(float), cudaMemcpyDeviceToHost));
    check(cudaMemcpy(spacing, out_spacing.data().get(), (size_t)n * sizeof(float), cudaMemcpyDeviceToHost));
    times->download += clock.lap();
}

}  // namespace

extern "C" const char* normals_on_gpu(const double* positions, size_t n, int k, int min_neighbors, float* normals,
                                      float* spacing, normals_gpu_times_t* times) {
    static thread_local std::string error;
    normals_gpu_times_t unused = {};
    if (k < 1 || k > NORMALS_GPU_MAX_K || n > INT32_MAX / 3) return "too many points or neighbours";
    if (times) *times = unused;
    try {
        if (n) compute(positions, (int32_t)n, k, min_neighbors, normals, spacing, times ? times : &unused);
    } catch (const std::exception& e) {
        error = e.what();
        return error.c_str();
    }
    return nullptr;
}
