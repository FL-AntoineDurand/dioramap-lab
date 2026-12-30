// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Terrain from the ground points of the LiDAR tiles, for places whose agency
// offers no terrain service.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "v3/coords.h"
#include "v3/lazperf.h"

#include "copc-range.h"
#include "drivers.h"
#include "raster.h"
#include "upstream.h"

static int add_tile(step_context_t* ctx, const provider_elevation_t* src, const char* item,
                    const double bbox[4], double cell_m, int size_px, double* sum,
                    uint32_t* count) {
    fetch_client_t* client = upstream_client();
    json_error_t je;
    json_t* obj = json_loads(item, 0, &je);
    const char* url = json_string_value(json_object_get(obj, "url"));
    if (!client || !url) {
        json_decref(obj);
        return step_fail(ctx, V3_ERR_INTERNAL, "%s: bad tile item", src->label);
    }
    uint8_t* bytes = NULL;
    size_t len = 0;
    bool bad_file = false;
    int rc = tile_read_part(ctx, client, obj, bbox, cell_m, &bytes, &len, &bad_file);
    if (rc != 0 && !bad_file)
        rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: download of %s failed", src->label, url);
    else if (rc != 0 || laz_ground_sums(bytes, len, bbox, cell_m, src->ground,
                                        strnlen((const char*)src->ground, sizeof(src->ground)),
                                        size_px, sum, count) != 0)
        rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: %s is not readable", src->label, url);
    free(bytes);
    json_decref(obj);
    return rc;
}

int driver_lidar_ground(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                        const double bbox[4], int size_px, const char* layer, float** out) {
    (void)layer;
    const size_t cells = (size_t)size_px * (size_t)size_px;
    const double cell_m = fmin(bbox[2] - bbox[0], bbox[3] - bbox[1]) / size_px;
    provider_location_t loc = {.provider = p,
                               .center = {(bbox[0] + bbox[2]) / 2, (bbox[1] + bbox[3]) / 2},
                               .radius_m = (bbox[2] - bbox[0]) / 2,
                               .bbox = {bbox[0], bbox[1], bbox[2], bbox[3]}};
    // For the message when there is no tile.
    if (projected_to_wgs84(p->epsg, loc.center[0], loc.center[1], &loc.lon, &loc.lat) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cannot place the scene");
    char** items = NULL;
    size_t n = 0;
    if (p->tiles.find(ctx, p, &p->tiles, &loc, &items, &n) != 0)
        return -1;
    double* sum = calloc(cells, sizeof(double));
    uint32_t* count = calloc(cells, sizeof(uint32_t));
    float* z = malloc(cells * sizeof(float));
    int rc = sum && count && z ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    for (size_t i = 0; i < n; i++) {
        if (rc == 0)
            rc = add_tile(ctx, src, items[i], bbox, cell_m, size_px, sum, count);
        free(items[i]);
    }
    free(items);
    for (size_t i = 0; rc == 0 && i < cells; i++)
        z[i] = count[i] ? (float)(sum[i] / count[i]) : PROVIDER_NO_DATA_M;
    free(sum);
    free(count);
    if (rc != 0) {
        free(z);
        return -1;
    }
    return finish_elevation(ctx, p, src, size_px, z, out);
}
