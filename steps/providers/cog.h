// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_COG_H
#define V3_STEPS_PROVIDER_COG_H

// Partial reads of remote GeoTIFF files made of tiles, with smaller copies of the
// picture inside ("Cloud Optimized GeoTIFF"). Only the head of the file and the
// tiles under the scene are downloaded, whatever the size of the file.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"
#include "v3/step.h"

typedef struct cog_window {
    double x0, y0; // north-west corner, CRS of the file
    double cell_m;
    int w, h;       // cells, north row first
    int bands;      // interleaved
    bool has_alpha; // the last band is 0 where the file has no picture
    // One of the two, by type of file.
    uint8_t* u8;
    float* f32;
} cog_window_t;

typedef enum cog_result {
    COG_OK = 0,
    COG_OUTSIDE,  // the file does not touch the bbox
    COG_MISSING,  // no such file
    COG_HTTP,     // download failed
    COG_BAD_FILE, // not a file of this kind; `err` says why
} cog_result_t;

// Connections kept open from one file to the next: these servers are often on the
// other side of the world. Can be used by several threads at once.
typedef struct cog_client cog_client_t;
cog_client_t* cog_client_new(step_context_t* ctx, fetch_client_t* client);
void cog_client_free(cog_client_t* c);

// Read the part of `url` under `bbox` and one cell around it, from the smallest
// copy whose cells are not larger than `cell_m`. Call cog_window_free after COG_OK.
cog_result_t cog_read_window(cog_client_t* client, const char* url, const double bbox[4],
                             double cell_m, cog_window_t* out, char* err, size_t err_len);
void cog_window_free(cog_window_t* w);

// The file behind a window reader: reads `len` bytes at `at`. Returns 0, or -1.
typedef int (*cog_read_t)(void* user, uint64_t at, size_t len, uint8_t* to);

// The same on any file of `size` bytes, without a cache. Exposed for unit tests.
cog_result_t cog_decode_window(cog_read_t read, void* user, uint64_t size, const double bbox[4],
                               double cell_m, cog_window_t* out, char* err, size_t err_len);

// Pieces of any other file on such a server. The first `len` bytes, or all of a
// shorter file, and its size; not kept. Then `len` bytes at `at`, kept for the next
// scenes. Both return 0, or -1.
int cog_read_head(cog_client_t* client, const char* url, size_t len, fetch_response_t* resp);
int cog_read_part(cog_client_t* client, const char* url, uint64_t size, uint64_t at, size_t len,
                  uint8_t* to);

// The bands in `pick` at (x, y), interpolated between the cells that have a
// picture. False where there is none.
bool cog_sample_u8(const cog_window_t* w, double x, double y, const int* pick, int n_pick,
                   uint8_t* out);

// Height at (x, y), in the same way. PROVIDER_NO_DATA_M where there is none.
float cog_sample_f32(const cog_window_t* w, double x, double y);

#endif
