// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_RASTER_H
#define V3_STEPS_PROVIDER_RASTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Decode a single-band float32 GeoTIFF held in memory. It must be exactly
// width × height. Returns malloc'ed cells, first row first, or NULL with a
// reason in `err`.
float* geotiff_decode_f32(const uint8_t* bytes, size_t len, int width, int height, char* err,
                          size_t err_len);

// Is this a plausible height on Earth? Dead Sea shore -430 m, Everest 8849 m.
// False for NaN.
static inline bool raster_is_height(float z) {
    return z > -1000.0f && z < 9000.0f;
}

// Set every cell that is not a plausible height on Earth (NaN, infinities,
// "no data" sentinels such as ±3.4e38 or -9999) to PROVIDER_NO_DATA_M.
// Returns the number of cells with data.
size_t raster_normalise_no_data(float* z, size_t n);

// Fill PROVIDER_NO_DATA_M cells from their surroundings: nearest known
// height, then smoothing inside the holes. Cells with data are not changed.
// Returns 0, or -1 when there is no data at all or no memory.
int raster_fill_holes(float* z, int width, int height);

// Unpack from a zip archive (stored or deflated) the first file whose name ends
// in `suffix`, given in lower case; "" takes the first file. Returns malloc'ed
// bytes, or NULL when there is none, the archive is damaged or the file is
// larger than `max_len`.
char* zip_read_file(const uint8_t* zip, size_t len, const char* suffix, size_t max_len,
                    size_t* out_len);

// Pieces of the above, for archives too large to download whole.
enum { ZIP_STORED = 0, ZIP_DEFLATED = 8 };
typedef struct zip_entry {
    uint32_t method, packed, size;
    uint32_t local; // where the file's own header starts in the archive
} zip_entry_t;
// Finds the directory from the last bytes of an archive: where it starts in the
// archive, and its length. Returns 0 when there is none.
size_t zip_directory(const uint8_t* tail, size_t len, uint32_t* at, uint32_t* size);
// First file of a directory whose name ends in `suffix`, in lower case.
bool zip_find_entry(const uint8_t* dir, size_t len, const char* suffix, zip_entry_t* out);

// `pattern` with {x} and {y} replaced. False when `out` is too small.
bool tile_url(const char* pattern, long x, long y, char* out, size_t out_len);

// Read "x y z" lines into a grid of n × n cells whose south-west corner is
// (x0, y0). North row first; cells without a line get PROVIDER_NO_DATA_M.
// Returns the number of points inside the grid.
size_t xyz_to_grid(const char* text, size_t len, double x0, double y0, double cell_m, int n,
                   float* out);

// Height at (x, y) in such a grid, interpolated between the cells with data.
float grid_sample(const float* z, double x0, double y0, double cell_m, int n, double x, double y);

#endif
