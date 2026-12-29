// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-cadastre-buildings
// Reads:  canonical-location
// Params: { "max_count": int (default 5000) }
// Writes: cadastre-buildings-geojson — raw GeoJSON bytes (AK_OPAQUE_JSON).
//
// Building outlines as a FeatureCollection of polygon/multipolygon geometries
// in the scene CRS (metres). Downstream steps parse the bytes themselves; the
// fetcher stays format-agnostic.

#include "v3/artifact.h"
#include "v3/store.h"

#include "fetchers.h"
#include "vector-fetch.h"

static int exec_fn(step_context_t* ctx) {
    return vector_fetch_exec(ctx, VECTOR_BUILDINGS, 5000, "cadastre-buildings-geojson");
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "cadastre-buildings-geojson", .kind = AK_OPAQUE_JSON,
     .visibility = STEP_VIS_PUBLIC},
};

const step_def_t fetch_cadastre_buildings_def = {
    .name = "fetch-cadastre-buildings",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
