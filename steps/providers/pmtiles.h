// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_PMTILES_H
#define V3_STEPS_PROVIDER_PMTILES_H

// Partial reads of PMTiles archives (version 3): one file that holds the picture tiles
// of a web map, at all its zoom levels, and a directory of them.
// https://github.com/protomaps/PMTiles/blob/main/spec/v3/spec.md

#include "cog.h"

// Number of a tile along the curve that orders the archive. y goes south.
uint64_t pmtiles_tile_id(int zoom, uint32_t x, uint32_t y);

// The part under `box` (web mercator, EPSG:3857), from the coarsest zoom level whose
// pixels are not larger than `cell`, as four bands: red, green, blue, and 0 where there
// is no picture. `tile_px`: side of a tile. WebP tiles only. `read` may be called by
// several threads at once.
cog_result_t pmtiles_read_window(cog_read_t read, void* user, uint64_t size, int tile_px,
                                 const double box[4], double cell, cog_window_t* out, char* err,
                                 size_t err_len);

#endif
