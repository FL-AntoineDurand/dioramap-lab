// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-rooftop-objects — pure compute. Finds what stands on a finished roof
// (chimneys, air conditioning units, vents) from the laser points that the
// closed building shape does not explain:
//
//   1) keep the points over the roof that are away from every face;
//   2) group those that are close to each other;
//   3) put an upright box around each group, turned like the roof below it;
//   4) tell solid objects from things the laser passed through (branches,
//      wires, stray points) and from pieces of roof that the model missed;
//   5) add the objects that the shape already carries, as small level roofs
//      raised over the roof all around.
//
// The building shape is only read, never changed.

#ifndef V3_STEPS_V7_ROOFTOP_OBJECTS_IMPL_H
#define V3_STEPS_V7_ROOFTOP_OBJECTS_IMPL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ── Inputs (building-local, z up) ─────────────────────────────────

typedef enum v7_ro_face_kind {
    V7_RO_ROOF  = 0,   // overhangs included
    V7_RO_OTHER = 1,   // walls and floor
} v7_ro_face_kind_t;

typedef struct v7_ro_face {
    uint32_t          plane_id;
    v7_ro_face_kind_t kind;
    double            normal[3];   // unit
    double            d;           // normal · p + d = 0
    const double*     points;      // x,y,z triples, ring after ring
    const uint32_t*   ring_sizes;  // the first ring is the outline, the others are holes
    uint32_t          n_rings;
} v7_ro_face_t;

typedef struct v7_ro_params {
    double min_height_m;    // closer to the model than this is the model itself
    int    min_points;      // smaller groups are dropped
    double max_area_m2;     // a larger box is a piece of roof, not an object
} v7_ro_params_t;

v7_ro_params_t v7_ro_defaults(void);

// ── Outputs ───────────────────────────────────────────────────────

typedef enum v7_ro_kind {
    V7_RO_OBJECT      = 0,
    V7_RO_ROOF_PART   = 1,   // too large, a sloping top, or a wall: something the model missed
    V7_RO_SEE_THROUGH = 2,   // the laser went into it or past it: branches, wires, stray points
    V7_RO_IN_MODEL    = 3,   // an object that the shape already carries as a small raised roof
} v7_ro_kind_t;

typedef struct v7_ro_box {
    v7_ro_kind_t kind;
    uint32_t     plane_id;     // roof face under the middle of the box
    uint32_t     n_points;
    double       centre[2];    // plan
    double       size[2];      // plan, along `angle` and across it
    double       angle;        // radians, counter-clockwise from +x, in [0, pi)
    double       z_base;       // lowest roof height under the box
    double       z_top;
    double       height;       // top above the roof at the middle of the box
} v7_ro_box_t;

typedef struct v7_ro_outputs {
    v7_ro_box_t* boxes;
    size_t       n_boxes;
} v7_ro_outputs_t;

void v7_ro_outputs_free(v7_ro_outputs_t* o);

// `classes` are LAS classes, one per point, or NULL when there are none.
// Returns 0, or -1 when out of memory. No roof gives no box.
/*@
  requires \valid(out) && \valid_read(params);
  requires n_faces  == 0 || \valid_read(faces + (0 .. n_faces - 1));
  requires n_points == 0 || \valid_read(points + (0 .. 3 * n_points - 1));
  requires classes == \null || n_points == 0 || \valid_read(classes + (0 .. n_points - 1));
  assigns *out;
  ensures \result == 0 || \result == -1;
*/
int v7_ro_compute(const v7_ro_face_t* faces, size_t n_faces,
                  const double* points, const uint8_t* classes, size_t n_points,
                  const v7_ro_params_t* params, v7_ro_outputs_t* out);

#ifdef __cplusplus
}
#endif
#endif
