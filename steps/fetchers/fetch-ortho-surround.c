// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-ortho-surround
// Reads:  canonical-location
// Params: {"size_px": int (default 1024), "radius_m": number (default 600),
//          "layer": string (default: the provider's)}
// Writes: ortho-surround-jpeg — raw JPEG bytes (kind AK_IMAGE_JPEG).
//
// The "surround" ortho is a wider-radius context tile (default 600m vs the
// ~50-100m core tile that drives coregistration). It's used by the lab UI
// as a ground-texture backdrop so the core scene has context; it's never
// read by algorithmic steps. Sits in the DAG as a leaf that only fires
// when a subscriber asks for `ortho-surround-jpeg` — see PLAN-VIEWER-PORT
// §4.2 note on subscription-gated surround.

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "raster-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return ortho_fetch_exec(ctx, ORTHO_RGB, EXTENT_SURROUND, 1024, "ortho-surround-jpeg");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "ortho-surround-jpeg",
     .kind = AK_IMAGE_JPEG,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_ortho_surround_def = {
    .name = "fetch-ortho-surround",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
