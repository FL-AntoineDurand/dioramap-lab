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

static int get_jpeg(step_context_t* ctx, const char* url, const char* label, const char* layer,
                    uint8_t** out, size_t* out_len) {
    fetch_response_t resp;
    if (get(ctx, url, label, layer, &resp) != 0)
        return -1;
    if (!upstream_is_jpeg(resp.body, resp.body_len)) {
        char what[192];
        snprintf(what, sizeof(what), "%s (layer %s)", label, layer);
        int rc = upstream_fail_bad_body(ctx, what, url, resp.body, resp.body_len, "a JPEG image");
        free(resp.body);
        return rc;
    }
    *out = resp.body;
    *out_len = resp.body_len;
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
    return get_jpeg(ctx, url, src->label, layer, out, out_len);
}

int driver_arcgis_map(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len) {
    (void)layer;
    if (src->max_px > 0 && size_px > src->max_px)
        size_px = src->max_px;
    char url[1024];
    const int m =
        snprintf(url, sizeof(url),
                 "%s/export?bbox=%.3f,%.3f,%.3f,%.3f&bboxSR=%d&imageSR=%d&size=%d,%d"
                 "&format=jpg&f=image",
                 src->url, bbox[0], bbox[1], bbox[2], bbox[3], p->epsg, p->epsg, size_px, size_px);
    if (m < 0 || (size_t)m >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    return get_jpeg(ctx, url, src->label, "photographs", out, out_len);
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
