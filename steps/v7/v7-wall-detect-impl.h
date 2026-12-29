// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-wall-detect — pure compute. Builds the walls of a building from its
// finished roof outlines:
//
//   1) a roof edge carries a wall where no other roof continues it or
//      covers it just outside;
//   2) the wall stands behind the eave, where the LiDAR hit it. A wall the
//      LiDAR did not hit takes the overhang seen elsewhere on the building;
//   3) its ends are where the wall line meets the neighbouring edges of the
//      outline, so walls close at the corners;
//   4) it goes from the roof plane down to whatever is just outside: a lower
//      roof, or the ground. One edge can give several walls;
//   5) unassigned points on a wall are given to it.
//
// Raw planes fitted on wall points only lend their id to the wall built in
// the same place. Their own outlines are not reliable enough to deliver.

#ifndef V3_STEPS_V7_WALL_DETECT_IMPL_H
#define V3_STEPS_V7_WALL_DETECT_IMPL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v7-boundary-corners-impl.h"  // v7_bc_input_plane_t

#ifdef __cplusplus
extern "C" {
#endif

typedef struct v7_wd_params {
    double overhang_cap_m;      // 1.5  — largest distance from eave to wall
    double default_overhang_m;  // 0.3  — used when no wall of the building was hit
    double merge_angle_deg;     // 10   — max angle between a wall and the raw plane it takes over
    double wall_tilt_min_deg;   // 72   — planes at least this steep are not roofs when untyped
    double point_match_dist_m;  // 0 == "use the building's point-plane threshold"
} v7_wd_params_t;

void v7_wd_params_default(v7_wd_params_t* p);

// ── Inputs (building-local, y up) ─────────────────────────────────

typedef v7_bc_input_plane_t v7_wd_input_plane_t;

// Outline of one plane. `points` holds x,y,z triples.
typedef struct v7_wd_input_ring {
    uint32_t plane_id;
    uint32_t n_points;
    double*  points;
} v7_wd_input_ring_t;

// Part of the footprint outline, in plan, that another building shares.
typedef struct v7_wd_shared_edge {
    double ax, az, bx, bz;
} v7_wd_shared_edge_t;

// ── Outputs ───────────────────────────────────────────────────────

typedef enum v7_wd_overhang_source {
    V7_WD_OVERHANG_SEEN    = 0,  // wall points behind this eave
    V7_WD_OVERHANG_GUESSED = 1,  // from other walls, ground under the eave, the default, or
                                 // none where the next building shares the wall
} v7_wd_overhang_source_t;

typedef struct v7_wd_wall_plane {
    uint32_t id;                    // raw wall plane id, or a fresh one
    bool     is_merged;             // id belongs to a raw wall plane
    double   centroid[3];
    double   normal[3];             // unit, horizontal, pointing outwards
    double   d;
    double   area_m2;
    double   overhang_m;            // distance from eave to wall
    v7_wd_overhang_source_t overhang_source;
    uint32_t roof_plane_id;         // roof whose edge carries this wall
    uint32_t polygon_corner_ids[4]; // top_a, top_b, bot_b, bot_a
} v7_wd_wall_plane_t;

typedef struct v7_wd_wall_corner {
    uint32_t id;
    uint32_t plane_id;
    double   point[3];
    char     name[24];              // "W{plane}_{topA|topB|botB|botA}"
} v7_wd_wall_corner_t;

typedef struct v7_wd_outputs {
    v7_wd_wall_plane_t*  wall_planes;   size_t n_wall_planes;
    v7_wd_wall_corner_t* wall_corners;  size_t n_wall_corners;  // 4 per wall, same order
    uint32_t n_walls_created;
    uint32_t n_walls_merged;
    uint32_t n_points_grabbed;
} v7_wd_outputs_t;

void v7_wd_outputs_init(v7_wd_outputs_t* o);
void v7_wd_outputs_free(v7_wd_outputs_t* o);

// ── Compute ───────────────────────────────────────────────────────
//
// `next_plane_id` and `next_corner_id` are the first free ids. `owner_inout`
// is modified in place. Returns 0, or -1 on bad input or out of memory.
/*@
  requires \valid_read(params);
  requires \valid(out);
  requires n_planes == 0 || \valid_read(planes + (0 .. n_planes - 1));
  requires n_rings  == 0 || \valid_read(rings + (0 .. n_rings - 1));
  requires n_shared == 0 || \valid_read(shared + (0 .. n_shared - 1));
  requires n_points == 0 || \valid_read(positions + (0 .. 3 * n_points - 1));
  requires n_points == 0 || \valid(owner_inout + (0 .. n_points - 1));
  assigns *out;
  assigns owner_inout[0 .. n_points - 1];
  ensures \result == 0 || \result == -1;
*/
int v7_wd_compute(
    const v7_wd_input_plane_t* planes, size_t n_planes,
    const v7_wd_input_ring_t* rings, size_t n_rings,
    const v7_wd_shared_edge_t* shared, size_t n_shared,
    const float* positions, size_t n_points,
    int32_t* owner_inout,
    double point_plane_dist_threshold,
    uint32_t next_plane_id, uint32_t next_corner_id,
    const v7_wd_params_t* params,
    v7_wd_outputs_t* out);

#ifdef __cplusplus
}
#endif
#endif
