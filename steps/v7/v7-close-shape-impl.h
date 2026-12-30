// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-close-shape — pure compute. Turns the roof and wall polygons of a
// building into one closed shape:
//
//   1) the plan is cut into cells by the lines that matter: where two roof
//      planes meet, where the walls stand, where the eaves end;
//   2) each cell gets the roof plane that covers it, or nothing. Small gaps
//      between outlines are filled, larger ones where the laser saw nothing
//      below them, and slivers go to their neighbour;
//   3) the faces follow from the cells: one roof face per group of cells on
//      the same plane, a wall wherever the height jumps or the roof ends, and
//      a floor. Faces share their vertices, so the shape has no gap and no
//      face crosses another;
//   4) the parts of the roof past the walls are separate overhang faces. They
//      share the vertices of the wall tops but are not part of the closed shape.
//
// Round parts (v7-round-parts) come in after 2), as regular flat sides: inside
// their outline the higher of the round roof and the other roofs is kept.

#ifndef V3_STEPS_V7_CLOSE_SHAPE_IMPL_H
#define V3_STEPS_V7_CLOSE_SHAPE_IMPL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/thread_pool.h"
#include "v7-round-parts-impl.h"

#ifdef __cplusplus
extern "C" {
#endif

// ── Inputs (building-local, z up) ─────────────────────────────────

typedef struct v7_cs_plane {
    uint32_t id;
    uint8_t  type;        // rg_plane_type_t
    bool     rejected;
    double   normal[3];
    double   d;           // normal · p + d = 0
} v7_cs_plane_t;

typedef struct v7_cs_polygon {
    uint32_t plane_id;
    uint32_t n_points;
    double*  points;      // x,y,z triples
} v7_cs_polygon_t;

// ── Outputs ───────────────────────────────────────────────────────

typedef enum v7_cs_kind {
    V7_CS_ROOF     = 0,
    V7_CS_WALL     = 1,
    V7_CS_FLOOR    = 2,
    V7_CS_OVERHANG = 3,   // not part of the closed shape
} v7_cs_kind_t;

typedef struct v7_cs_face {
    uint32_t     plane_id;
    int32_t      source;      // index of the input plane with this id, -1 for a new plane
    v7_cs_kind_t kind;
    double       normal[3];   // unit, pointing out of the building
    double       d;
    double       centroid[3];
    double       area_m2;
    uint32_t     first_ring, n_rings;   // the first ring is the outline, the others are holes
} v7_cs_face_t;

typedef struct v7_cs_ring { uint32_t first, n; } v7_cs_ring_t;   // range in `indices`

// Outlines run counter-clockwise seen from outside, holes clockwise.
typedef struct v7_cs_outputs {
    double*       points;   size_t n_points;     // x,y,z triples
    uint32_t*     indices;  size_t n_indices;
    v7_cs_ring_t* rings;    size_t n_rings;
    v7_cs_face_t* faces;    size_t n_faces;
} v7_cs_outputs_t;

void v7_cs_outputs_free(v7_cs_outputs_t* o);

// `points` are the laser points of the building (x,y,z triples), or NULL. They
// tell an empty gap between two roofs from one that nobody saw. `planes_of` is
// the id of the plane each point belongs to, or -1, and may be NULL: it decides
// which roof goes where, the outlines only do so where no point is near.
// Returns 0, or -1 when out of memory. No roof gives an empty shape.
/*@
  requires \valid(out);
  requires n_planes   == 0 || \valid_read(planes + (0 .. n_planes - 1));
  requires n_points   == 0 || points == \null || \valid_read(points + (0 .. 3 * n_points - 1));
  requires n_points   == 0 || planes_of == \null || \valid_read(planes_of + (0 .. n_points - 1));
  requires n_polygons == 0 || \valid_read(polygons + (0 .. n_polygons - 1));
  assigns *out;
  ensures \result == 0 || \result == -1;
*/
int v7_cs_compute(const v7_cs_plane_t* planes, size_t n_planes,
                  const v7_cs_polygon_t* polygons, size_t n_polygons,
                  const double* points, const int* planes_of, size_t n_points, v7_cs_outputs_t* out);

// The same with the round parts of the building. The idle threads of `pool`
// take part, with the same result; it may be NULL.
/*@
  requires \valid(out);
  requires n_parts == 0 || \valid_read(parts + (0 .. n_parts - 1));
  assigns *out;
  ensures \result == 0 || \result == -1;
*/
int v7_cs_compute_round(const v7_cs_plane_t* planes, size_t n_planes,
                        const v7_cs_polygon_t* polygons, size_t n_polygons,
                        const double* points, const int* planes_of, size_t n_points,
                        const v7_rp_part_t* parts, size_t n_parts,
                        thread_pool_t* pool, v7_cs_outputs_t* out);

#ifdef __cplusplus
}
#endif
#endif
