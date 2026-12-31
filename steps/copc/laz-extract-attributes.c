// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// laz-extract-attributes
// Reads:  copc-raw-tiles (ARRAY_BY_HASH of LAZ blobs)
//         canonical-location
// Writes: scan-angles       — F32 per point, degrees
//         point-source-ids  — U16 per point (flight line)
//         return-numbers    — U8 per point
//         number-of-returns — U8 per point
//
// How each point was acquired, for the roof modelling steps (v7-*). Same
// points in the same order as laz-extract-disc. A separate step, so that
// viewer pipelines neither compute nor store these columns.

#include <stdint.h>
#include <stdlib.h>

#include "v3/artifact.h"
#include "v3/lazperf.h"
#include "v3/store.h"

#include "copc-steps.h"
#include "provider.h"

static int exec_fn(step_context_t* ctx) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    const size_t n_tiles = step_array_len(ctx, "copc-raw-tiles");
    if (n_tiles == 0)
        return step_fail(ctx, V3_ERR_NO_DATA, "no %s tile covers this place",
                         loc.provider->tiles.label);

    laz_attrbuf_t ab = {0};
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < n_tiles; i++) {
        store_handle_t h;
        if (step_array_open(ctx, "copc-raw-tiles", i, &h) != 0) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot open copc-raw-tiles[%zu] from the store",
                           i);
            break;
        }
        if (laz_extract_attributes_from_tile(h.bytes, h.len, loc.bbox, loc.center[0], loc.center[1],
                                             loc.radius_m, provider_drop_classes(loc.provider),
                                             &ab, step_runner_pool(ctx)) != 0)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                           "cannot decode LiDAR tile %zu of %zu (%zu bytes) as COPC/LAZ", i + 1,
                           n_tiles, h.len);
        store_release(step_runner_store(ctx), &h);
    }
    const size_t n = ab.n_points;
    if (rc == 0)
        rc = step_write_output(ctx, "scan-angles", ab.scan_angles_deg, n * sizeof(float));
    if (rc == 0)
        rc = step_write_output(ctx, "point-source-ids", ab.point_source_ids, n * sizeof(uint16_t));
    if (rc == 0)
        rc = step_write_output(ctx, "return-numbers", ab.return_numbers, n);
    if (rc == 0)
        rc = step_write_output(ctx, "number-of-returns", ab.number_of_returns, n);
    laz_attrbuf_free(&ab);
    return rc;
}

static const step_read_t reads_arr[] = {
    {.name = "copc-raw-tiles", .array = true},
    {.name = "canonical-location"},
};
static const step_write_t writes_arr[] = {
    {.name = "scan-angles", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_DEBUG},
    {.name = "point-source-ids", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_DEBUG},
    {.name = "return-numbers", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_DEBUG},
    {.name = "number-of-returns", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_DEBUG},
};

const step_def_t laz_extract_attributes_def = {
    .name = "laz-extract-attributes",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 2,
    .writes = writes_arr,
    .n_writes = 4,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
