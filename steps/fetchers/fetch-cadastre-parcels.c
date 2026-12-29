// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-cadastre-parcels
// Reads:  canonical-location
// Params: { "max_count": int (default 2000) }
// Writes: cadastre-parcels-geojson — raw GeoJSON bytes (AK_OPAQUE_JSON).
//
// Same shape as fetch-cadastre-buildings, for parcel boundaries.

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "vector-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return vector_fetch_exec(ctx, VECTOR_PARCELS, 2000, "cadastre-parcels-geojson");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "cadastre-parcels-geojson", .kind = AK_OPAQUE_JSON,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_cadastre_parcels_def = {
    .name = "fetch-cadastre-parcels",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
