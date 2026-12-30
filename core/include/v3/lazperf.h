// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_LAZPERF_H
#define V3_LAZPERF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Thin C wrapper over copc-lib + laz-perf. See PLAN-VIEWER-PORT §8.
//
// Given a COPC-LAZ tile in memory (the whole file, or a sparse container made
// by laz_build_sparse), decompress the nodes that overlap
// a bbox_l93 rectangle and append the points whose (x,y) falls inside a
// disc into caller-provided growable buffers.
//
// The caller builds one output struct per tile (or reuses across tiles to
// collect a union). We own the typed-array memory; caller frees via
// laz_pointbuf_free.

// Class codes, for the drop_class argument of the functions below.
enum {
    LAZ_DROP_NONE = -1,
    LAZ_DROP_NOISE = 7, // low noise, and with it class 18, high noise
};

typedef struct laz_pointbuf {
    // Positions in the tile's CRS, metres, interleaved (x, y, z, x, y, z, ...).
    double* xyz;
    size_t n_points;
    size_t cap_points;
    // Per-point columns (length n_points each).
    uint8_t* classifications;
    uint16_t* intensities;
    uint8_t* num_returns;
} laz_pointbuf_t;

void laz_pointbuf_init(laz_pointbuf_t* pb);
void laz_pointbuf_free(laz_pointbuf_t* pb);

// Decompress nodes of the COPC tile (bytes / len) that intersect
// bbox_l93 = {xmin, ymin, xmax, ymax}, and append points whose (x,y) lies
// inside the disc centred at (disc_cx, disc_cy) with radius disc_r.
// Appends to `out` — repeat calls across multiple tiles accumulate.
// max_depth bounds the octree descent (deeper = more points; typical 8).
// Points of class drop_class are left out (LAZ_DROP_NONE keeps them all).
// Returns 0 on success, -1 on parse / decompress error.
int laz_extract_disc_from_tile(const uint8_t* bytes, size_t len, const double bbox_l93[4],
                               double disc_cx, double disc_cy, double disc_r, int max_depth,
                               int drop_class, laz_pointbuf_t* out);

// How each point was acquired, for the roof modelling steps. Zero-initialise.
typedef struct laz_attrbuf {
    size_t n_points;
    size_t cap_points;
    float* scan_angles_deg;
    uint16_t* point_source_ids; // flight line
    uint8_t* return_numbers;
    uint8_t* number_of_returns;
} laz_attrbuf_t;

void laz_attrbuf_free(laz_attrbuf_t* ab);

// Same points, in the same order, as laz_extract_disc_from_tile given the
// same tile, bbox, disc and drop_class. Appends to `out`.
int laz_extract_attributes_from_tile(const uint8_t* bytes, size_t len, const double bbox[4],
                                     double disc_cx, double disc_cy, double disc_r,
                                     int drop_class, laz_attrbuf_t* out);

// Read exactly `len` bytes at `offset` of a remote file into `dst`. Returns 0
// on success. Called from several threads at once.
typedef int (*laz_read_range_fn)(void* ctx, uint64_t offset, size_t len, uint8_t* dst);

enum {
    LAZ_SPARSE_READ_FAILED = -1, // the reader failed, or out of memory
    LAZ_SPARSE_BAD_FILE = -2,    // not a readable COPC file
};

// Read from a remote COPC file only what laz_extract_* needs for `bbox`, and
// pack it into a malloc'ed container those functions accept in place of the
// file. Uses up to `n_threads` threads. Returns 0 or LAZ_SPARSE_*.
//
// max_spacing_m > 0 stops at the first octree level whose points are at most
// that far apart. Such a container is only for laz_ground_sums with the same
// value; 0 takes every level.
int laz_build_sparse(laz_read_range_fn read, void* ctx, uint64_t file_size, const double bbox[4],
                     double max_spacing_m, int n_threads, uint8_t** out, size_t* out_len);

// Add up the heights of the points of the given classes in a grid of
// size_px * size_px cells over `bbox`, north row first. `sum` and `count` are
// the caller's, zeroed before the first tile. Returns 0, or -1 on a bad tile.
int laz_ground_sums(const uint8_t* bytes, size_t len, const double bbox[4], double max_spacing_m,
                    const uint8_t* classes, size_t n_classes, int size_px, double* sum,
                    uint32_t* count);

#ifdef __cplusplus
}
#endif
#endif
