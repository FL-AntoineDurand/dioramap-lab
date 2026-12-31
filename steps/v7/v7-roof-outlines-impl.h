// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-roof-outlines — pure compute. Draws the outline of a roof from its laser
// points, in plan, as whole straight sides. Corners are never searched for:
// they are the places where two sides meet.
//
//   1. Contour: a wheel of WHEEL_M radius rolls around the points of the roof.
//      Where the laser saw nothing at all between those points, or a round tower
//      stands, the roof may go on: such bare places are counted in.
//   2. Evidence: a piece of contour only shows where the roof ends when the
//      laser saw something else just beyond it. It counts less the further away
//      that is, and not at all beside a bare place or a tower.
//   3. Sides: of all ways to divide the contour into straight sides, the one
//      with the lowest cost. A side costs a fixed amount, plus its squared
//      distance to the contour. Sides along or across the slope cost less,
//      because roofs mostly end that way.
//   4. Corners: neighbouring sides are extended until they meet.
//   5. Bare places beside the roof: the laser sees something everywhere, so the
//      roof ends where it saw something else, not where its points stop. The
//      outline is drawn again with the bare places it reaches between the roofs
//      of its building, without crossing a side with something seen beyond it.
//
// What the laser saw shows more than where it is: its beam came down through the
// height of the roof somewhere, and where it did, there is no roof. That is why
// the scan is looked at in the plane of each roof (v7_ro_scan_at_roof).
//
// Frame: metres, x and y in plan.

#ifndef V3_STEPS_V7_ROOF_OUTLINES_IMPL_H
#define V3_STEPS_V7_ROOF_OUTLINES_IMPL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct v7_ro_disc { double x, y, r; } v7_ro_disc_t;

// All points of the scan by place, to look up what lies beyond a roof.
typedef struct v7_ro_scan {
    const double* xy;       // aliases the caller's array, x and y of each point
    const int*    owner;    // same, the roof each point is on
    size_t        n;
    double        x0, y0, cell;
    int           nx, ny;
    uint32_t*     start;    // nx * ny + 1
    uint32_t*     idx;
    const double* house;    // points of all roofs of the building, n_house of them, or NULL
    size_t        n_house;
    double*       held_xy;      // arrays of its own, or NULL
    int*          held_owner;
} v7_ro_scan_t;

// The laser points behind the first n points of a scan.
typedef struct v7_ro_beams {
    const double*  xyz;
    const float*   dir;         // unit direction of each beam, going down, or NULL when not known
    const uint8_t* cls;         // class of each point, or NULL
    size_t         n;
} v7_ro_beams_t;

int  v7_ro_scan_init(v7_ro_scan_t* s, const double* xy, const int* owner, size_t n);
void v7_ro_scan_free(v7_ro_scan_t* s);

// The scan as the roof `own` sees it, whose points are xy (n of them), on the
// plane a x + b y + c z + d = 0 with c not 0. A point under the plane goes to
// where its beam crossed the plane: beside a wall, the ground is only seen
// further out, but the beam came down close to the eave. Trees above the plane are left
// out: they say nothing about the roof under them. Only holds what is near the
// roof. Free it with v7_ro_scan_free. Returns 0, or -1 when out of memory.
int v7_ro_scan_at_roof(v7_ro_scan_t* s, const v7_ro_scan_t* scan, const v7_ro_beams_t* beams, const double plane[4],
                       const double* xy, size_t n, int own);

// Outline of the roof `own`, whose points are xy (n of them), counter-clockwise.
// `angle` is the direction of its slope in plan; a flat roof takes the main
// direction of the building, or NAN to use that of its own points. `hidden`
// are the round towers. `scan` may be NULL: then every edge counts.
// *out holds *n_out corners (x, y pairs), which the caller frees; *n_out is 0
// when the points make no roof. Returns 0, or -1 when out of memory.
/*@
  requires n == 0 || \valid_read(xy + (0 .. 2 * n - 1));
  requires n_hidden == 0 || \valid_read(hidden + (0 .. n_hidden - 1));
  requires \valid(out) && \valid(n_out);
  assigns *out, *n_out;
  ensures \result == 0 || \result == -1;
*/
int v7_ro_outline(const double* xy, size_t n, double angle, int own, const v7_ro_scan_t* scan,
                  const v7_ro_disc_t* hidden, size_t n_hidden, double** out, size_t* n_out);

// Two roofs can lie on one plane, with something else between them. After the
// outline `ring` of n_ring corners: moves the points of the plane that are not
// on that roof to the front of xy, and returns their number.
/*@
  requires n_ring >= 3 && \valid_read(ring + (0 .. 2 * n_ring - 1));
  requires n == 0 || \valid(xy + (0 .. 2 * n - 1));
  assigns xy[0 .. 2 * n - 1];
  ensures \result <= n;
*/
size_t v7_ro_points_left(const double* ring, size_t n_ring, double* xy, size_t n);

// Is the outline of such points another roof? xy are the n points it was drawn
// around. Scraps are not, nor is a place where more than half of the points of
// the scan are on something else.
bool v7_ro_is_next_roof(const double* ring, size_t n_ring, const double* xy, size_t n, const v7_ro_scan_t* scan);

#ifdef __cplusplus
}
#endif
#endif
