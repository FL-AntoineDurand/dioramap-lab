// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs listed by a STAC API and cut out by a TiTiler service, as on
// Microsoft's Planetary Computer. The archive is made of overlapping sheets, of
// several years: this file chooses among them, and joins them where a scene
// lies on several.

#include <jansson.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/coords.h"
#include "v3/fetch.h"

#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"

enum { MAX_SHEETS = 40, MAX_CORNERS = 8, MAX_JOINED = 6, JPEG_QUALITY = 90 };

// The pictures are blank or ragged along their edge.
static const double k_edge_m = 15.0;

typedef struct sheet {
    const char* id;
    double ring[MAX_CORNERS][2]; // scene CRS
    int n;
} sheet_t;

// Distance from a point inside a convex sheet to its edge, negative outside.
static double depth_inside(const sheet_t* s, double x, double y) {
    double area = 0;
    for (int i = 0, j = s->n - 1; i < s->n; j = i++)
        area += s->ring[j][0] * s->ring[i][1] - s->ring[i][0] * s->ring[j][1];
    const double turn = area >= 0 ? 1.0 : -1.0;
    double depth = HUGE_VAL;
    for (int i = 0, j = s->n - 1; i < s->n; j = i++) {
        const double dx = s->ring[i][0] - s->ring[j][0], dy = s->ring[i][1] - s->ring[j][1];
        const double len = hypot(dx, dy);
        if (len > 0)
            depth = fmin(depth, turn * (dx * (y - s->ring[j][1]) - dy * (x - s->ring[j][0])) / len);
    }
    return depth;
}

static bool sheet_covers(const sheet_t* s, const double b[4]) {
    return depth_inside(s, b[0], b[1]) >= k_edge_m && depth_inside(s, b[2], b[1]) >= k_edge_m &&
           depth_inside(s, b[0], b[3]) >= k_edge_m && depth_inside(s, b[2], b[3]) >= k_edge_m;
}

// Sheets of a STAC answer, newest first, as the service sorted them.
static int read_sheets(json_t* features, int epsg, sheet_t* out) {
    int n = 0;
    size_t i;
    json_t* f;
    json_array_foreach(features, i, f) {
        sheet_t s = {.id = json_string_value(json_object_get(f, "id"))};
        json_t* geometry = json_object_get(f, "geometry");
        const char* type = json_string_value(json_object_get(geometry, "type"));
        json_t* ring = json_array_get(json_object_get(geometry, "coordinates"), 0);
        const size_t corners = json_array_size(ring);
        // The first corner is repeated at the end.
        if (!s.id || !type || strcmp(type, "Polygon") != 0 || corners < 4 ||
            corners > MAX_CORNERS + 1 || n == MAX_SHEETS)
            continue;
        bool ok = true;
        for (size_t k = 0; k + 1 < corners; k++) {
            json_t* c = json_array_get(ring, k);
            ok = ok && wgs84_to_projected(epsg, json_number_value(json_array_get(c, 0)),
                                          json_number_value(json_array_get(c, 1)), &s.ring[k][0],
                                          &s.ring[k][1]) == 0;
        }
        s.n = (int)corners - 1;
        if (ok)
            out[n++] = s;
    }
    return n;
}

static int get_sheet(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const char* id, const double b[4], int size_px, const char* bands,
                     uint8_t** out, size_t* out_len) {
    char url[1024];
    const int n =
        snprintf(url, sizeof(url),
                 "%s/data/v1/item/bbox/%.3f,%.3f,%.3f,%.3f/%dx%d.jpg?collection=%s&item=%s"
                 "&assets=image&asset_bidx=image%%7C%s&coord_crs=epsg:%d&dst_crs=epsg:%d"
                 "&resampling=bilinear",
                 src->url, b[0], b[1], b[2], b[3], size_px, size_px, src->collection, id, bands,
                 p->epsg, p->epsg);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    fetch_response_t resp;
    if (fetch_get(upstream_client(), url, &resp) != 0) {
        free(resp.body);
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s request (sheet %s) failed", src->label, id);
    }
    if (!upstream_is_jpeg(resp.body, resp.body_len)) {
        const int rc =
            upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len, "a JPEG image");
        free(resp.body);
        return rc;
    }
    *out = resp.body;
    *out_len = resp.body_len;
    return 0;
}

// Every pixel comes from the newest sheet that shows it, or failing that from
// the one that shows it best.
static int join_sheets(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                       const sheet_t* sheets, int n, const double b[4], int size_px,
                       const char* bands, uint8_t** out, size_t* out_len) {
    const size_t cells = (size_t)size_px * (size_t)size_px;
    signed char* from = malloc(cells);
    uint8_t* rgb = calloc(cells, 3);
    int rc = from && rgb ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    size_t used[MAX_SHEETS] = {0};
    for (int r = 0; rc == 0 && r < size_px; r++) {
        const double y = b[3] - (r + 0.5) * (b[3] - b[1]) / size_px;
        for (int c = 0; c < size_px; c++) {
            const double x = b[0] + (c + 0.5) * (b[2] - b[0]) / size_px;
            int best = -1;
            double best_depth = 0;
            for (int i = 0; i < n && best_depth < k_edge_m; i++) {
                const double d = depth_inside(&sheets[i], x, y);
                if (d > best_depth) {
                    best = i;
                    best_depth = d;
                }
            }
            from[(size_t)r * (size_t)size_px + (size_t)c] = (signed char)best;
            if (best >= 0)
                used[best]++;
        }
    }
    int joined = 0;
    for (int i = 0; rc == 0 && i < n; i++) {
        if (used[i] == 0 || joined == MAX_JOINED)
            continue;
        joined++;
        uint8_t* jpeg = NULL;
        size_t len = 0;
        decoded_image_t img;
        rc = get_sheet(ctx, p, src, sheets[i].id, b, size_px, bands, &jpeg, &len);
        if (rc != 0)
            break;
        if (jpeg_decode_rgba(jpeg, len, &img) != 0 || img.w != size_px || img.h != size_px)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: sheet %s is not a %d px picture",
                           src->label, sheets[i].id, size_px);
        for (size_t k = 0; rc == 0 && k < cells; k++)
            if (from[k] == i)
                memcpy(rgb + 3 * k, img.rgba + 4 * k, 3);
        decoded_image_free(&img);
        free(jpeg);
    }
    if (rc == 0 && joined == 0)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s has no picture here", src->label);
    if (rc == 0 && jpeg_encode_rgb(rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the joined picture");
    free(from);
    free(rgb);
    return rc;
}

int driver_stac_image(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len) {
    if (!layer)
        layer = src->layer;
    if (src->max_px > 0 && size_px > src->max_px)
        size_px = src->max_px;
    if (!upstream_client())
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");

    double ll[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    for (int i = 0; i < 4; i++) {
        double lon, lat;
        if (projected_to_wgs84(p->epsg, bbox[i & 1 ? 2 : 0], bbox[i & 2 ? 3 : 1], &lon, &lat) != 0)
            return step_fail(ctx, V3_ERR_INTERNAL, "cannot locate the scene in WGS84");
        ll[0] = fmin(ll[0], lon);
        ll[1] = fmin(ll[1], lat);
        ll[2] = fmax(ll[2], lon);
        ll[3] = fmax(ll[3], lat);
    }
    char url[1024];
    const int m = snprintf(url, sizeof(url),
                           "%s/stac/v1/search?collections=%s&limit=%d&sortby=-datetime"
                           "&bbox=%.6f,%.6f,%.6f,%.6f",
                           src->url, src->collection, MAX_SHEETS, ll[0], ll[1], ll[2], ll[3]);
    if (m < 0 || (size_t)m >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    fetch_response_t resp;
    if (fetch_get(upstream_client(), url, &resp) != 0) {
        free(resp.body);
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s search failed", src->label);
    }
    json_error_t je;
    json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
    json_t* features = json_object_get(doc, "features");
    int rc = 0;
    if (!json_is_array(features))
        rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                    "a STAC FeatureCollection");
    free(resp.body);
    if (rc == 0) {
        sheet_t sheets[MAX_SHEETS];
        const int n = read_sheets(features, p->epsg, sheets);
        int whole = 0;
        while (whole < n && !sheet_covers(&sheets[whole], bbox))
            whole++;
        rc = whole < n
                 ? get_sheet(ctx, p, src, sheets[whole].id, bbox, size_px, layer, out, out_len)
                 : join_sheets(ctx, p, src, sheets, n, bbox, size_px, layer, out, out_len);
    }
    json_decref(doc);
    return rc;
}
