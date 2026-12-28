// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-elevation-surround
// Reads:  canonical-location
// Params: {"grid_size": int (default 256), "radius_m": number (default 600),
//          "layer": string (default: the provider's)}
// Writes: elevation-surround-f32 — F32 grid wrapped in v3 raster_format
//         header (kind AK_RASTER_F32).
//
// Wider-radius elevation grid for context. Default grid_size=256 (vs 512 for
// the core) — surround only needs to reconstruct coarse terrain shape, not
// drive DSM/NDSM math. See PLAN-VIEWER-PORT §4.2.

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "raster-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return elevation_fetch_exec(ctx, EXTENT_SURROUND, 256, "elevation-surround-f32");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "elevation-surround-f32",
     .kind = AK_RASTER_F32,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_elevation_surround_def = {
    .name = "fetch-elevation-surround",
    // v2: wrap raw BIL F32 bytes in the standard v3 raster_format header
    // (u32 cols/rows/n_channels=1) so AK_RASTER_F32 consumers decode
    // without special-casing. v1 emitted bare BIL bytes which the
    // browser's decodeRasterF32 mis-parsed (cols/rows = garbage).
    .version = 2,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
