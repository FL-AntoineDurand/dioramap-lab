// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-elevation
// Reads:  canonical-location
// Params: {"grid_size": int (default 512), "layer": string (default: the provider's)}
// Writes: elevation-f32 — F32 bare-earth heights in the v3 raster_format
//         header (kind AK_RASTER_F32).

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "raster-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return elevation_fetch_exec(ctx, EXTENT_SCENE, 512, "elevation-f32");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "elevation-f32",
     .kind = AK_RASTER_F32,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_elevation_def = {
    .name = "fetch-elevation",
    // v2: wrap raw BIL F32 bytes in the standard v3 raster_format header
    // (u32 cols/rows/n_channels=1) — see fetch-elevation-surround for the
    // rationale.
    .version = 2,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
