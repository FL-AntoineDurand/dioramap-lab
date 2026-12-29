// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_RASTER_H
#define V3_STEPS_PROVIDER_RASTER_H

#include <stddef.h>
#include <stdint.h>

// Decode a single-band float32 GeoTIFF held in memory. It must be exactly
// width × height. Returns malloc'ed cells, first row first, or NULL with a
// reason in `err`.
float* geotiff_decode_f32(const uint8_t* bytes, size_t len, int width, int height, char* err,
                          size_t err_len);

// Set every cell that is not a plausible height on Earth (NaN, infinities,
// "no data" sentinels such as ±3.4e38 or -9999) to PROVIDER_NO_DATA_M.
// Returns the number of cells with data.
size_t raster_normalise_no_data(float* z, size_t n);

// Fill PROVIDER_NO_DATA_M cells from their surroundings: nearest known
// height, then smoothing inside the holes. Cells with data are not changed.
// Returns 0, or -1 when there is no data at all or no memory.
int raster_fill_holes(float* z, int width, int height);

#endif
