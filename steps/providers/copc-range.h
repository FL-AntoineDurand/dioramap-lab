// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_COPC_RANGE_H
#define V3_STEPS_PROVIDER_COPC_RANGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"

// Read from a remote COPC file only the byte ranges `bbox` needs, as a sparse
// container (laz_build_sparse in v3/lazperf.h, also for max_spacing_m). Returns
// 0, or -1 with *bad_file telling a broken file from a failed download.
int copc_read_ranges(fetch_client_t* client, const char* url, const double bbox[4],
                     double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_file);

#endif
