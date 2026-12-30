// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Polygons published as whole shapefiles, one per district.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <stdlib.h>
#include <string.h>

#include "v3/coords.h"
#include "v3/store.h"

#include "drivers.h"
#include "raster.h"
#include "upstream.h"
#include "whole-file.h"

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Twice the signed area, relative to the first point: negative for a ring that
// turns clockwise, which in a shapefile is the outside of a polygon.
static double ring_area2(const double* xy, size_t n) {
    double a = 0;
    for (size_t i = 1; i + 1 < n; i++)
        a += (xy[2 * i] - xy[0]) * (xy[2 * i + 3] - xy[1]) -
             (xy[2 * i + 2] - xy[0]) * (xy[2 * i + 1] - xy[1]);
    return a;
}

static bool ring_holds(json_t* ring, double x, double y) {
    bool in = false;
    const size_t n = json_array_size(ring);
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        json_t *a = json_array_get(ring, i), *b = json_array_get(ring, j);
        const double ax = json_real_value(json_array_get(a, 0));
        const double ay = json_real_value(json_array_get(a, 1));
        const double bx = json_real_value(json_array_get(b, 0));
        const double by = json_real_value(json_array_get(b, 1));
        if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax)
            in = !in;
    }
    return in;
}

json_t* shapefile_polygon(const uint8_t* shp, size_t len, size_t at) {
    enum { HEAD = 44, POINT = 16, POLYGON = 5 };
    if (at > len || len - at < HEAD || le32(shp + at) != POLYGON)
        return NULL;
    const size_t n_parts = le32(shp + at + 36), n_points = le32(shp + at + 40);
    size_t room = len - at - HEAD;
    if (n_parts == 0 || n_parts > room / 4)
        return NULL;
    room -= n_parts * 4;
    if (n_points > room / POINT)
        return NULL;
    const uint8_t* parts = shp + at + HEAD;
    const uint8_t* points = parts + n_parts * 4;

    json_t* polygons = json_array();
    for (size_t k = 0; k < n_parts; k++) {
        const size_t from = le32(parts + 4 * k);
        const size_t to = k + 1 < n_parts ? le32(parts + 4 * (k + 1)) : n_points;
        if (from > to || to > n_points) {
            json_decref(polygons);
            return NULL;
        }
        const size_t n = to - from;
        if (n < 4)
            continue;
        double* xy = malloc(n * POINT);
        json_t* ring = json_array();
        if (!xy || !ring) {
            free(xy);
            json_decref(ring);
            json_decref(polygons);
            return NULL;
        }
        memcpy(xy, points + from * POINT, n * POINT);
        for (size_t i = 0; i < n; i++)
            json_array_append_new(ring, json_pack("[f,f]", xy[2 * i], xy[2 * i + 1]));
        // A hole follows the outside it belongs to, by custom and not by rule.
        json_t* owner = NULL;
        if (ring_area2(xy, n) > 0)
            for (size_t i = json_array_size(polygons); i-- > 0 && !owner;) {
                json_t* polygon = json_array_get(polygons, i);
                if (ring_holds(json_array_get(polygon, 0), xy[0], xy[1]))
                    owner = polygon;
            }
        if (owner)
            json_array_append_new(owner, ring);
        else
            json_array_append_new(polygons, json_pack("[o]", ring));
        free(xy);
    }
    if (json_array_size(polygons) == 0) {
        json_decref(polygons);
        return NULL;
    }
    if (json_array_size(polygons) == 1) {
        json_t* one =
            json_pack("{s:s, s:O}", "type", "Polygon", "coordinates", json_array_get(polygons, 0));
        json_decref(polygons);
        return one;
    }
    return json_pack("{s:s, s:o}", "type", "MultiPolygon", "coordinates", polygons);
}

static int add_file(step_context_t* ctx, const provider_vector_t* src, const char* url,
                    const double bbox[4], size_t max_count, json_t* features) {
    static const whole_file_kind_t k_shp = {
        .suffix = ".shp", .magic = "\x00\x00\x27\x0a", .magic_len = 4};
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    uint64_t size = 0;
    uint32_t status = 0;
    hash_t file;
    bool bad_file = false;
    if (whole_file_size(client, url, &size, &status) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)", src->label,
                         url, status);
    if (whole_file_fetch(ctx, client, url, size, &k_shp, &file, &bad_file) != 0)
        return step_fail(ctx, bad_file ? V3_ERR_UPSTREAM_FORMAT : V3_ERR_UPSTREAM_HTTP,
                         bad_file ? "%s: %s holds no shapefile" : "%s: download of %s failed",
                         src->label, url);
    store_t* store = step_runner_store(ctx);
    store_handle_t h;
    if (store_lookup(store, &file, &h) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cached shapefile vanished from the store");
    shapefile_hit_t* hits = NULL;
    size_t n = 0;
    int rc = 0;
    if (shapefile_find(h.bytes, h.len, bbox, &hits, &n) != 0)
        rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: %s is not a shapefile of polygons",
                       src->label, url);
    for (size_t i = 0; i < n && json_array_size(features) < max_count; i++) {
        json_t* geometry = shapefile_polygon(h.bytes, h.len, hits[i].at);
        if (geometry)
            json_array_append_new(features, json_pack("{s:s, s:{}, s:o}", "type", "Feature",
                                                      "properties", "geometry", geometry));
    }
    free(hits);
    store_release(store, &h);
    return rc;
}

int driver_shapefiles(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                      const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    // The centre and the corners: a scene is small beside the margin of the outlines.
    double lon[5], lat[5];
    for (int k = 0; k < 5; k++) {
        const double x = k == 4 ? (bbox[0] + bbox[2]) / 2 : bbox[k & 1 ? 2 : 0];
        const double y = k == 4 ? (bbox[1] + bbox[3]) / 2 : bbox[k & 2 ? 3 : 1];
        if (projected_to_wgs84(p->epsg, x, y, &lon[k], &lat[k]) != 0)
            return step_fail(ctx, V3_ERR_INTERNAL, "cannot locate the scene in WGS84");
    }
    json_t* features = json_array();
    int rc = features ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    for (size_t i = 0; rc == 0 && i < src->n_files; i++) {
        const provider_file_t* f = &src->files[i];
        bool touches = false;
        for (int k = 0; k < 5; k++)
            touches |= ring_contains_point(f->outline, f->n_outline, lon[k], lat[k]);
        if (touches)
            rc = add_file(ctx, src, f->url, bbox, max_count > 0 ? (size_t)max_count : 0, features);
    }
    if (rc != 0) {
        json_decref(features);
        return -1;
    }
    json_t* doc = json_pack("{s:s, s:o}", "type", "FeatureCollection", "features", features);
    char* text = doc ? json_dumps(doc, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
    json_decref(doc);
    if (!text)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    *out = (uint8_t*)text;
    *out_len = strlen(text);
    return 0;
}
