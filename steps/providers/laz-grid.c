// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Point clouds published as plain LAZ files on a regular grid of tiles, as
// several German states do. Their points are in no useful order and the files
// carry no index, so a scene needs the whole file.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "v3/hash.h"
#include "v3/lazperf.h"
#include "v3/store.h"

#include "copc-range.h"
#include "drivers.h"
#include "raster.h"
#include "upstream.h"
#include "whole-file.h"

// ---------------------------------------------------------------------------
// Points of a file
// ---------------------------------------------------------------------------

int laz_file_read(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                  const char* suffix, const double bbox[4], uint8_t** out, size_t* out_len,
                  bool* bad_file) {
    const whole_file_kind_t kind = {.suffix = suffix, .magic = "LASF", .magic_len = 4};
    hash_t file;
    if (whole_file_fetch(ctx, client, url, size, &kind, &file, bad_file) != 0)
        return -1;
    store_t* store = step_runner_store(ctx);
    store_handle_t h;
    if (store_lookup(store, &file, &h) != 0)
        return -1;
    int rc;
    laz_points_t* points = laz_points_new(bbox);
    if (!points) {
        rc = -1;
    } else if (laz_points_add(points, h.bytes, h.len, bbox, NULL, NULL) != 0) {
        *bad_file = true;
        rc = -1;
    } else {
        rc = laz_points_pack(points, out, out_len);
    }
    laz_points_free(points);
    store_release(store, &h);
    return rc;
}

// ---------------------------------------------------------------------------
// Tiles of a scene
// ---------------------------------------------------------------------------

int driver_laz_grid(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                    const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    enum { MAX_TILES = 9 };
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    const double* b = loc->bbox;
    const long x0 = (long)floor(b[0] / src->tile_m), x1 = (long)floor(b[2] / src->tile_m);
    const long y0 = (long)floor(b[1] / src->tile_m), y1 = (long)floor(b[3] / src->tile_m);
    const size_t n_tiles = (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1);
    if (n_tiles > MAX_TILES)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: the area needs %zu tiles, at most %d",
                         src->label, n_tiles, MAX_TILES);
    char** items = calloc(n_tiles, sizeof(char*));
    if (!items)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");

    int rc = 0;
    size_t n = 0;
    for (size_t i = 0; rc == 0 && i < n_tiles; i++) {
        const size_t side = (size_t)(x1 - x0 + 1);
        const long x = lround(((double)x0 + (double)(i % side)) * src->tile_m / 1000);
        const long y = lround(((double)y0 + (double)(i / side)) * src->tile_m / 1000);
        char url[512];
        if (!tile_url(src->url, x, y, url, sizeof(url))) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "bad tile URL %s", src->url);
            break;
        }
        uint64_t size = 0;
        uint32_t status = 0;
        if (whole_file_size(client, url, &size, &status) != 0) {
            if (status == 404)
                continue;
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)",
                           src->label, url, status);
            break;
        }
        char name[48];
        snprintf(name, sizeof(name), "%ld_%ld", x, y);
        json_t* it =
            json_pack("{s:s, s:s, s:s, s:b, s:s, s:I, s:[f,f,f,f], s:i}", "url", url, "name", name,
                      "edition", src->label, "range", 1, "format", "laz", "size", (json_int_t)size,
                      "bbox", b[0], b[1], b[2], b[3], "version", 1);
        items[n] = it ? json_dumps(it, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
        json_decref(it);
        if (!items[n++])
            rc = step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    if (rc == 0 && n == 0) {
        char detail[96];
        snprintf(detail, sizeof(detail), "{\"lat\":%.6f,\"lon\":%.6f}", loc->lat, loc->lon);
        rc = step_fail_detail(ctx, V3_ERR_NO_DATA, detail,
                              "no %s tile is published at lat=%.5f lon=%.5f", src->label, loc->lat,
                              loc->lon);
    }
    if (rc != 0) {
        for (size_t i = 0; i < n; i++)
            free(items[i]);
        free(items);
        return -1;
    }
    *out_items = items;
    *out_n = n;
    return 0;
}
