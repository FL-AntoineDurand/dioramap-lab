// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-ortho-rgb
// Reads:  canonical-location
// Params: {"size_px": int (default 2048), "layer": string (default: the provider's)}
// Writes: ortho-rgb-jpeg — raw JPEG bytes (kind AK_IMAGE_JPEG).
//
// The request is fully determined by canonical-location + params, which IS the
// step identity, so a plain GET + `step_write_output` is the right choice
// (PLAN-FETCHERS F4b): same identity → runner-level intent-map hit → no HTTP.

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "raster-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return ortho_fetch_exec(ctx, ORTHO_RGB, EXTENT_SCENE, 2048, "ortho-rgb-jpeg");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "ortho-rgb-jpeg",
     .kind = AK_IMAGE_JPEG,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_ortho_rgb_def = {
    .name = "fetch-ortho-rgb",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
