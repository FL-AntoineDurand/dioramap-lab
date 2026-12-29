// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// vector-fetch.c — see header.
#include "vector-fetch.h"

#include <jansson.h>
#include <stdlib.h>
#include <string.h>

#include "v3/json_int.h"

#include "provider.h"

int vector_fetch_exec(step_context_t* ctx, vector_theme_t theme, int default_max_count,
                      const char* output_artifact) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    int max_count = default_max_count;
    const char* params_str = step_get_params(ctx);
    json_error_t je;
    json_t* params = params_str ? json_loads(params_str, 0, &je) : NULL;
    if (params) {
        int bad = json_int_or_default(json_object_get(params, "max_count"), 1, 100000, "max_count",
                                      &max_count);
        json_decref(params);
        if (bad != 0)
            return step_fail(ctx, V3_ERR_INVALID_INPUT,
                             "param max_count must be an integer in [1, 100000]");
    }

    const provider_t* p = loc.provider;
    const provider_vector_t* src = theme == VECTOR_PARCELS ? &p->parcels : &p->buildings;
    if (!src->fetch) {
        static const char k_empty[] = "{\"type\":\"FeatureCollection\",\"features\":[]}";
        return step_write_output(ctx, output_artifact, k_empty, strlen(k_empty));
    }
    uint8_t* json = NULL;
    size_t len = 0;
    if (src->fetch(ctx, p, src, loc.bbox, max_count, &json, &len) != 0)
        return -1;
    int rc = step_write_output(ctx, output_artifact, json, len);
    free(json);
    return rc;
}
