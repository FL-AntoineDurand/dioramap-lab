// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// building-models artifact: one record per building of the scene, back to back.
// A record is a multiple of 8 bytes, so the bytes up to the end of any record
// are a valid artifact too.
//
//   bm_header_t
//   f32 corners[n_corners][3]   relative to origin, z up
//   bm_ring_t rings[n_rings]    an outline, followed by its holes
//   u32 indices[n_indices]      into corners
//   zeros up to a multiple of 8
//
// Outlines are counter-clockwise seen from outside, holes clockwise. Only
// records with status BM_OK have geometry.
#ifndef V3_BUILDING_MODEL_FORMAT_H
#define V3_BUILDING_MODEL_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BM_VERSION 1u

enum {
    BM_OK = 0,
    BM_NO_MODEL = 1,   // the roof chain found nothing to build
    BM_TOO_LARGE = 2,  // more laser points than max_points
    BM_POOR = 3,       // the model explains too few of the laser points
    BM_FAILED = 4,     // the roof chain stopped with an error
};

enum { BM_ROOF = 1, BM_WALL = 2, BM_FLOOR = 3 };
#define BM_KIND_MASK 0x0Fu
#define BM_OVERHANG  0x10u // roof past the walls, not part of the closed shape
#define BM_HOLE      0x20u // hole in the outline before it

typedef struct bm_header {
    uint32_t len; // whole record, in bytes
    uint32_t version;
    uint32_t status;
    uint32_t n_points; // laser points of the building
    float    explained; // share of its laser points that lie on the model
    uint32_t n_corners;
    uint32_t n_rings;
    uint32_t n_indices;
    double   origin[3]; // scene CRS: middle of the outline, lowest laser point
    double   reserved;
} bm_header_t;

_Static_assert(sizeof(bm_header_t) == 64, "building-models header size");

typedef struct bm_ring {
    uint32_t face; // id of the plane in the roof graph
    uint32_t kind; // BM_ROOF, BM_WALL or BM_FLOOR, with BM_OVERHANG and BM_HOLE
    uint32_t first;
    uint32_t count;
} bm_ring_t;

// Reads the record at *cursor and moves on. Returns 1, 0 at the end, -1 when
// the record is malformed.
int bm_next(const uint8_t* bytes, size_t len, size_t* cursor, const uint8_t** record);

// One model, ready for questions about points.
typedef struct bm_face {
    uint32_t kind;
    double   normal[3], d; // unit normal; normal . p + d = 0, relative to the origin
    double   lo[3], hi[3];
    uint32_t first_ring, n_rings;
} bm_face_t;

typedef struct bm_model {
    const bm_header_t* head;
    const float*       corners;
    const bm_ring_t*   rings;
    const uint32_t*    indices;
    bm_face_t*         faces;
    size_t             n_faces;
    double             lo[3], hi[3];
} bm_model_t;

// Returns 0, or -1 when out of memory or without geometry. `record` must stay alive.
int bm_open(bm_model_t* m, const uint8_t* record);
void bm_close(bm_model_t* m);

// True when p (relative to the origin) lies within tol of a roof, wall or overhang.
bool bm_on_surface(const bm_model_t* m, const double p[3], double tol);
// True when p lies under a roof of the closed shape, or less than tol above it.
bool bm_under_roof(const bm_model_t* m, const double p[3], double tol);

#ifdef __cplusplus
}
#endif
#endif
