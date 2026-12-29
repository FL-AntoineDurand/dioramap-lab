// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-round-parts — pure compute. Finds the cones and domes of a building:
// round towers, turrets, domes on a hall.
//
// On such a roof every slope points away from one vertical axis. So each laser
// point votes for the places its slope points away from, at every distance it
// may be from the axis, and an axis is a place with votes from many directions.
// Around it the height only depends on the distance to the axis: the profile.
// Flat round roofs and half-round ends are left to the other steps.

#ifndef V3_STEPS_V7_ROUND_PARTS_IMPL_H
#define V3_STEPS_V7_ROUND_PARTS_IMPL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define V7_RP_MAX_RINGS 16

typedef struct v7_rp_ring { double r, z; } v7_rp_ring_t;   // height at this distance from the axis

// The roof is straight between two rings. The first ring is the axis itself
// (r = 0), the last one is the eave (r = radius).
typedef struct v7_rp_part {
    double       cx, cy, radius;
    double       floor_z;             // ground beside it, for a part that stands alone
    uint32_t     n_sides, n_rings;    // n_sides: flat sides to draw it with
    v7_rp_ring_t rings[V7_RP_MAX_RINGS];
} v7_rp_part_t;

// `points`: x,y,z triples of the building points, z up. On success *parts holds
// *n_parts round parts, which the caller frees. floor_z is left at 0.
// Returns 0, or -1 when out of memory.
/*@
  requires n == 0 || \valid_read(points + (0 .. 3 * n - 1));
  requires \valid(parts) && \valid(n_parts);
  assigns *parts, *n_parts;
  ensures \result == 0 || \result == -1;
*/
int v7_rp_find(const double* points, size_t n, v7_rp_part_t** parts, size_t* n_parts);

// Height of the round roof at distance r from its axis.
double v7_rp_height(const v7_rp_part_t* p, double r);

// ── Artifact `round-parts`: one record per building ───────────────
// u32 schema (1), u32 number of parts, then the parts as they are above,
// in the frame of building-local-frames.

#define V7_RP_SCHEMA 1u

// Number of parts in a record, 0 when it is empty or malformed. *parts may be unaligned.
static inline size_t v7_rp_record_parts(const uint8_t* rec, size_t len, const uint8_t** parts) {
    uint32_t head[2];
    if (!rec || len < sizeof(head)) return 0;
    memcpy(head, rec, sizeof(head));
    if (head[0] != V7_RP_SCHEMA || (len - sizeof(head)) / sizeof(v7_rp_part_t) < head[1]) return 0;
    *parts = rec + sizeof(head);
    return head[1];
}

#ifdef __cplusplus
}
#endif
#endif
