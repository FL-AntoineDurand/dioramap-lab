// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_BUILDINGS_MISSING_OUTLINES_H
#define V3_BUILDINGS_MISSING_OUTLINES_H

#include <jansson.h>
#include <stddef.h>
#include <stdint.h>

// Adds an outline to `collection` (a GeoJSON FeatureCollection in metres) for
// every group of laser points classed as building (6) that no outline covers.
//
// The points are put on a 0.5 m grid aligned with the map. Cells more than 1 m
// from every outline form groups; groups under 12 m2, without a core at least
// 1.5 m wide, or that touch the edge of the disc are left out: the last may go
// on outside. The new outline follows the grid cells.
//
// Returns the number of outlines added, or -1 on failure.
int missing_outlines_add(json_t* collection, const double* xyz, const uint8_t* classes, size_t n,
                         const double center[2], double radius);

#endif
