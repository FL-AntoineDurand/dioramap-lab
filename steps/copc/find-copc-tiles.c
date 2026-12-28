// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// find-copc-tiles
// Reads:  canonical-location
// Writes: copc-tile-urls — ARRAY_INLINE. Each element is a variable-length
//         JSON object: {"url":"...","name":"..."}, with further fields for
//         tiles read by byte range (provider_tiles_t in provider.h).
//
// Asks the scene's country provider which LiDAR tiles overlap the bbox,
// typically 1–4. An empty answer is a NO_DATA failure, never an empty array.

#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/blob.h"

#include "copc-steps.h"
#include "provider.h"

static int exec_fn(step_context_t* ctx) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    const provider_t* p = loc.provider;
    // Sorted by the driver: canonical ordering, the §6 contract.
    char** items = NULL;
    size_t n_items = 0;
    if (p->tiles.find(ctx, p, &p->tiles, &loc, &items, &n_items) != 0)
        return -1;

    // --- serialize as ARRAY_INLINE variable-length (stride=0) via
    //     blob_push (8-byte-aligned framing).
    blob_t b = {0};
    int rc = 0;
    for (size_t i = 0; i < n_items; i++) {
        if (rc == 0) {
            if (blob_push(&b, items[i], strlen(items[i])) != 0)
                rc = -1;
        }
        free(items[i]);
    }
    free(items);

    if (rc == 0) {
        rc = step_write_array_inline(ctx, "copc-tile-urls", b.bytes, b.len, b.n_records, 0);
    }
    blob_free(&b);
    if (rc != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "failed to write copc-tile-urls");
    return 0;
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    // Internal plumbing — lab UI may inspect; viewer SDK never does.
    {.name = "copc-tile-urls",
     .kind = AK_ARRAY_INLINE,
     .visibility = STEP_VIS_DEBUG,
     .array = true},
};

const step_def_t find_copc_tiles_def = {
    .name = "find-copc-tiles",
    .version = 2, // 5.1d: ARRAY_INLINE 8-byte aligned format
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
