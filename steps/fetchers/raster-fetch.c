// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// raster-fetch.c — see header.
#include "raster-fetch.h"

#include <jansson.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/json_int.h"

typedef struct raster_params {
    int size;
    double radius_m;
    char layer[128]; // "" = the provider's default
} raster_params_t;

static int parse_params(step_context_t* ctx, const char* size_name, raster_params_t* out) {
    const char* params_str = step_get_params(ctx);
    json_error_t je;
    json_t* params = params_str ? json_loads(params_str, 0, &je) : NULL;
    if (!params)
        return 0;
    if (json_int_or_default(json_object_get(params, size_name), 1, 16384, size_name, &out->size) !=
        0) {
        json_decref(params);
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "param %s must be an integer in [1, 16384]",
                         size_name);
    }
    json_t* j_radius = json_object_get(params, "radius_m");
    if (json_is_number(j_radius)) {
        double v = json_number_value(j_radius);
        if (v > 0 && v < 100000)
            out->radius_m = v;
    }
    json_t* j_layer = json_object_get(params, "layer");
    if (json_is_string(j_layer))
        snprintf(out->layer, sizeof(out->layer), "%s", json_string_value(j_layer));
    json_decref(params);
    return 0;
}

static void extent_bbox(const provider_location_t* loc, fetch_extent_t extent, double radius_m,
                        double bbox[4]) {
    if (extent == EXTENT_SCENE) {
        memcpy(bbox, loc->bbox, 4 * sizeof(double));
        return;
    }
    bbox[0] = loc->center[0] - radius_m;
    bbox[1] = loc->center[1] - radius_m;
    bbox[2] = loc->center[0] + radius_m;
    bbox[3] = loc->center[1] + radius_m;
}

int ortho_fetch_exec(step_context_t* ctx, ortho_channel_t channel, fetch_extent_t extent,
                     int default_size_px, const char* output_artifact) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    raster_params_t prm = {.size = default_size_px, .radius_m = 600.0};
    if (parse_params(ctx, "size_px", &prm) != 0)
        return -1;
    double bbox[4];
    extent_bbox(&loc, extent, prm.radius_m, bbox);

    const provider_t* p = loc.provider;
    const provider_image_t* src = channel == ORTHO_NIR ? &p->ortho_nir : &p->ortho_rgb;
    if (!src->fetch)
        return step_fail(ctx, V3_ERR_NO_DATA, "no %s aerial photograph source for %s",
                         channel == ORTHO_NIR ? "infrared" : "colour", p->country);
    uint8_t* jpeg = NULL;
    size_t len = 0;
    if (src->fetch(ctx, p, src, bbox, prm.size, prm.layer[0] ? prm.layer : NULL, &jpeg, &len) != 0)
        return -1;
    int rc = step_write_output(ctx, output_artifact, jpeg, len);
    free(jpeg);
    return rc;
}

int elevation_fetch_exec(step_context_t* ctx, fetch_extent_t extent, int default_grid_size,
                         const char* output_artifact) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    raster_params_t prm = {.size = default_grid_size, .radius_m = 600.0};
    if (parse_params(ctx, "grid_size", &prm) != 0)
        return -1;
    double bbox[4];
    extent_bbox(&loc, extent, prm.radius_m, bbox);

    const provider_t* p = loc.provider;
    if (!p->terrain.fetch)
        return step_fail(ctx, V3_ERR_NO_DATA, "no terrain model source for %s", p->country);
    float* z = NULL;
    if (p->terrain.fetch(ctx, p, &p->terrain, bbox, prm.size, prm.layer[0] ? prm.layer : NULL,
                         &z) != 0)
        return -1;
    const size_t payload = (size_t)prm.size * (size_t)prm.size * sizeof(float);
    uint8_t* out = malloc(12 + payload);
    if (!out) {
        free(z);
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    const uint32_t header[3] = {(uint32_t)prm.size, (uint32_t)prm.size, 1};
    memcpy(out, header, sizeof(header));
    memcpy(out + sizeof(header), z, payload);
    free(z);
    return step_write_output_owned(ctx, output_artifact, out, 12 + payload);
}
