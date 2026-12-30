// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Raster protocol drivers: WMS (JPEG, BIL) and WCS (GeoTIFF).

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/fetch.h"

#include "drivers.h"
#include "raster.h"
#include "upstream.h"

// GET `url`. On failure the step has failed with "<label> request (layer X)
// failed" and the caller returns -1.
static int get(step_context_t* ctx, const char* url, const char* label, const char* layer,
               fetch_response_t* resp) {
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    if (fetch_get(client, url, resp) != 0) {
        free(resp->body);
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s request (layer %s) failed", label, layer);
    }
    return 0;
}

static int wms_url(step_context_t* ctx, char* url, size_t url_len, const char* endpoint,
                   const char* layer, int epsg, const double bbox[4], bool northing_first,
                   int size_px, const char* format) {
    const int e = northing_first ? 1 : 0; // first of the two numbers of a corner
    int n = snprintf(url, url_len,
                     "%s?SERVICE=WMS&VERSION=1.3.0"
                     "&REQUEST=GetMap&LAYERS=%s&STYLES=&CRS=EPSG:%d"
                     "&BBOX=%.3f,%.3f,%.3f,%.3f&WIDTH=%d&HEIGHT=%d&FORMAT=%s",
                     endpoint, layer, epsg, bbox[e], bbox[1 - e], bbox[2 + e], bbox[3 - e], size_px,
                     size_px, format);
    if (n < 0 || (size_t)n >= url_len)
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes", url_len);
    return 0;
}

int driver_wms_jpeg(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                    const double bbox[4], int size_px, const char* layer, uint8_t** out,
                    size_t* out_len) {
    if (!layer)
        layer = src->layer;
    // Consumers read the picture's own dimensions, so a smaller one is fine.
    if (src->max_px > 0 && size_px > src->max_px)
        size_px = src->max_px;
    char url[2048];
    if (wms_url(ctx, url, sizeof(url), src->url, layer, p->epsg, bbox, src->northing_first, size_px,
                "image/jpeg") != 0)
        return -1;
    fetch_response_t resp;
    if (get(ctx, url, src->label, layer, &resp) != 0)
        return -1;
    if (!upstream_is_jpeg(resp.body, resp.body_len)) {
        char what[192];
        snprintf(what, sizeof(what), "%s (layer %s)", src->label, layer);
        int rc = upstream_fail_bad_body(ctx, what, url, resp.body, resp.body_len, "a JPEG image");
        free(resp.body);
        return rc;
    }
    *out = resp.body;
    *out_len = resp.body_len;
    return 0;
}

int finish_elevation(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                     int size_px, float* z, float** out) {
    if (src->fill_holes) {
        const size_t n = (size_t)size_px * (size_t)size_px;
        const size_t valid = raster_normalise_no_data(z, n);
        if (valid == 0) {
            free(z);
            return step_fail(ctx, V3_ERR_NO_DATA,
                             "%s has no terrain height here (open water or "
                             "outside %s)",
                             src->label, p->country);
        }
        if (valid < n && raster_fill_holes(z, size_px, size_px) != 0) {
            free(z);
            return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
        }
    }
    *out = z;
    return 0;
}

int driver_wms_bil(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                   const double bbox[4], int size_px, const char* layer, float** out) {
    if (!layer)
        layer = src->layer;
    char url[2048];
    if (wms_url(ctx, url, sizeof(url), src->url, layer, p->epsg, bbox, false, size_px,
                "image/x-bil;bits=32") != 0)
        return -1;
    fetch_response_t resp;
    if (get(ctx, url, src->label, layer, &resp) != 0)
        return -1;
    const size_t expected_bil = (size_t)size_px * (size_t)size_px * sizeof(float);
    if (resp.body_len != expected_bil) {
        char what[192], expected[96];
        snprintf(what, sizeof(what), "%s (layer %s)", src->label, layer);
        snprintf(expected, sizeof(expected), "%zu bytes of float32 BIL (%dx%d)", expected_bil,
                 size_px, size_px);
        int rc = upstream_fail_bad_body(ctx, what, url, resp.body, resp.body_len, expected);
        free(resp.body);
        return rc;
    }
    // malloc'ed by the HTTP client, so suitably aligned for float.
    return finish_elevation(ctx, p, src, size_px, (float*)(void*)resp.body, out);
}

// `n` is what snprintf returned for `url`, a buffer of `url_size` bytes.
static int get_geotiff(step_context_t* ctx, const provider_elevation_t* src, const char* url, int n,
                       size_t url_size, int size_px, const char* layer, float** out) {
    if (n < 0 || (size_t)n >= url_size)
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes", url_size);
    fetch_response_t resp;
    if (get(ctx, url, src->label, layer, &resp) != 0)
        return -1;
    char why[160] = {0};
    float* z = geotiff_decode_f32(resp.body, resp.body_len, size_px, size_px, why, sizeof(why));
    if (!z) {
        char what[192], expected[256];
        snprintf(what, sizeof(what), "%s (coverage %s)", src->label, layer);
        snprintf(expected, sizeof(expected), "a float32 GeoTIFF of %dx%d (%s)", size_px, size_px,
                 why);
        int rc = upstream_fail_bad_body(ctx, what, url, resp.body, resp.body_len, expected);
        free(resp.body);
        return rc;
    }
    free(resp.body);
    *out = z;
    return 0;
}

int driver_wcs_geotiff(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                       const double bbox[4], int size_px, const char* layer, float** out) {
    if (!layer)
        layer = src->layer;
    char url[2048];
    int n = snprintf(url, sizeof(url),
                     "%s?SERVICE=WCS&VERSION=2.0.1&REQUEST=GetCoverage&COVERAGEID=%s"
                     "&FORMAT=image/tiff&SUBSET=x(%.3f,%.3f)&SUBSET=y(%.3f,%.3f)"
                     "&SCALESIZE=x(%d),y(%d)",
                     src->url, layer, bbox[0], bbox[2], bbox[1], bbox[3], size_px, size_px);
    float* z = NULL;
    if (get_geotiff(ctx, src, url, n, sizeof(url), size_px, layer, &z) != 0)
        return -1;
    return finish_elevation(ctx, p, src, size_px, z, out);
}

int driver_wcs_1_0_geotiff(step_context_t* ctx, const provider_t* p,
                           const provider_elevation_t* src, const double bbox[4], int size_px,
                           const char* layer, float** out) {
    if (!layer)
        layer = src->layer;
    // With cell_m: the model's own cells around the bbox, one more on each side.
    double box[4] = {bbox[0], bbox[1], bbox[2], bbox[3]};
    int side_px = size_px;
    const double cell = src->cell_m;
    if (cell > 0) {
        box[0] = (floor(bbox[0] / cell) - 1) * cell;
        box[1] = (floor(bbox[1] / cell) - 1) * cell;
        side_px = (int)ceil(fmax(bbox[2] - box[0], bbox[3] - box[1]) / cell) + 1;
        box[2] = box[0] + side_px * cell;
        box[3] = box[1] + side_px * cell;
        if (side_px > 4096)
            return step_fail(ctx, V3_ERR_INVALID_INPUT,
                             "%s: the area is %d cells wide, at most 4096", src->label, side_px);
    }
    char url[2048];
    int n = snprintf(url, sizeof(url),
                     "%s?SERVICE=WCS&VERSION=1.0.0&REQUEST=GetCoverage&COVERAGE=%s"
                     "&FORMAT=GeoTIFF&CRS=EPSG:%d&BBOX=%.3f,%.3f,%.3f,%.3f&WIDTH=%d&HEIGHT=%d",
                     src->url, layer, p->epsg, box[0], box[1], box[2], box[3], side_px, side_px);
    float* z = NULL;
    if (get_geotiff(ctx, src, url, n, sizeof(url), side_px, layer, &z) != 0)
        return -1;
    if (cell > 0) {
        raster_normalise_no_data(z, (size_t)side_px * (size_t)side_px);
        float* fine = z;
        z = malloc((size_t)size_px * (size_t)size_px * sizeof(float));
        if (!z) {
            free(fine);
            return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
        }
        for (int r = 0; r < size_px; r++) {
            const double y = bbox[3] - (bbox[3] - bbox[1]) * (r + 0.5) / size_px;
            for (int c = 0; c < size_px; c++) {
                const double x = bbox[0] + (bbox[2] - bbox[0]) * (c + 0.5) / size_px;
                z[(size_t)r * (size_t)size_px + (size_t)c] =
                    grid_sample(fine, box[0], box[1], cell, side_px, x, y);
            }
        }
        free(fine);
    }
    return finish_elevation(ctx, p, src, size_px, z, out);
}
