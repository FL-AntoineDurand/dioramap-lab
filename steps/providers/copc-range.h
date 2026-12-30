// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_COPC_RANGE_H
#define V3_STEPS_PROVIDER_COPC_RANGE_H

#include <jansson.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"
#include "v3/step.h"

// Read from a remote COPC file only the byte ranges `bbox` needs, as a sparse
// container (laz_build_sparse in v3/lazperf.h, also for max_spacing_m). Returns
// 0, or -1 with *bad_file telling a broken file from a failed download.
int copc_read_ranges(fetch_client_t* client, const char* url, const double bbox[4],
                     double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_file);

// The points of a plain LAS or LAZ file, alone or in a zip archive, that lie
// inside `bbox`, as a point container (laz_points_pack). The whole file is
// downloaded and kept in the store. `size` is its length in bytes, `suffix` the
// end of its name in the archive.
int laz_file_read(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                  const char* suffix, const double bbox[4], uint8_t** out, size_t* out_len,
                  bool* bad_file);

// The same for an element of copc-tile-urls, whatever its format: "ept" is a
// whole survey (ept.h), "laz" or "las" a plain file, otherwise a COPC file.
int tile_read_part(step_context_t* ctx, fetch_client_t* client, json_t* item, const double bbox[4],
                   double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_file);

#endif
