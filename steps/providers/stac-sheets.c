// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Point clouds listed by a STAC API, one item per sheet of 1 km and survey.

#include <jansson.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/coords.h"
#include "v3/fetch.h"

#include "drivers.h"
#include "upstream.h"
#include "whole-file.h"

static const double k_sheet_m = 1000;

static bool ends_with(const char* s, const char* end) {
    const size_t a = strlen(s), b = strlen(end);
    return a >= b && strcmp(s + a - b, end) == 0;
}

// Address of the file to read: COPC when there is one.
static const char* sheet_file(json_t* item) {
    const char* las = NULL;
    const char* key;
    json_t* asset;
    json_object_foreach(json_object_get(item, "assets"), key, asset) {
        const char* href = json_string_value(json_object_get(asset, "href"));
        if (href && ends_with(href, ".copc.laz"))
            return href;
        if (href && ends_with(href, ".las.zip"))
            las = href;
    }
    return las;
}

int stac_sheets_select(json_t* page, const double bbox[4], json_t* best) {
    json_t* features = json_object_get(page, "features");
    if (!json_is_array(features))
        return -1;
    size_t i;
    json_t* item;
    json_array_foreach(features, i, item) {
        const char* id = json_string_value(json_object_get(item, "id"));
        const char* date =
            json_string_value(json_object_get(json_object_get(item, "properties"), "datetime"));
        const char* sheet = id ? strrchr(id, '_') : NULL;
        long x, y;
        if (!sheet || !date || !sheet_file(item) || sscanf(sheet, "_%ld-%ld", &x, &y) != 2)
            continue;
        // The service was asked for a box in degrees, which is a little larger.
        const double x0 = (double)x * k_sheet_m, y0 = (double)y * k_sheet_m;
        if (x0 >= bbox[2] || x0 + k_sheet_m <= bbox[0] || y0 >= bbox[3] ||
            y0 + k_sheet_m <= bbox[1])
            continue;
        const char* before = json_string_value(json_object_get(
            json_object_get(json_object_get(best, sheet + 1), "properties"), "datetime"));
        if (!before || strcmp(date, before) > 0)
            json_object_set(best, sheet + 1, item);
    }
    return 0;
}

static json_t* describe(step_context_t* ctx, const provider_tiles_t* src, const char* sheet,
                        json_t* item, const double b[4]) {
    const char* url = sheet_file(item);
    char edition[96];
    snprintf(edition, sizeof(edition), "%s %.4s", src->label,
             json_string_value(json_object_get(json_object_get(item, "properties"), "datetime")));
    json_t* o =
        json_pack("{s:s, s:s, s:s, s:b, s:[f,f,f,f], s:i}", "url", url, "name", sheet, "edition",
                  edition, "range", 1, "bbox", b[0], b[1], b[2], b[3], "version", 1);
    if (o && ends_with(url, ".zip")) {
        uint64_t size = 0;
        uint32_t status = 0;
        if (whole_file_size(upstream_client(), url, &size, &status) != 0) {
            step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)", src->label,
                      url, status);
            json_decref(o);
            return NULL;
        }
        json_object_set_new(o, "format", json_string("las"));
        json_object_set_new(o, "size", json_integer((json_int_t)size));
    }
    if (!o)
        step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    return o;
}

int driver_stac_sheets(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                       const provider_location_t* loc, char*** out_items, size_t* out_n) {
    enum { MAX_PAGES = 10, PAGE = 100 };
    if (!upstream_client())
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    const double* b = loc->bbox;
    double ll[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    for (int i = 0; i < 4; i++) {
        double lon, lat;
        if (projected_to_wgs84(p->epsg, b[i & 1 ? 2 : 0], b[i & 2 ? 3 : 1], &lon, &lat) != 0)
            return step_fail(ctx, V3_ERR_INTERNAL, "cannot locate the scene in WGS84");
        ll[0] = fmin(ll[0], lon);
        ll[1] = fmin(ll[1], lat);
        ll[2] = fmax(ll[2], lon);
        ll[3] = fmax(ll[3], lat);
    }
    char url[1024];
    const int len = snprintf(url, sizeof(url), "%s?limit=%d&bbox=%.6f,%.6f,%.6f,%.6f", src->url,
                             PAGE, ll[0], ll[1], ll[2], ll[3]);
    if (len < 0 || (size_t)len >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));

    json_t* best = json_object();
    int rc = best ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    for (int k = 0; rc == 0 && url[0] && k < MAX_PAGES; k++) {
        fetch_response_t resp;
        if (fetch_get(upstream_client(), url, &resp) != 0) {
            free(resp.body);
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: list of sheets failed", src->label);
            break;
        }
        json_error_t je;
        json_t* page = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
        if (stac_sheets_select(page, b, best) != 0)
            rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                        "a STAC FeatureCollection");
        url[0] = '\0';
        size_t i;
        json_t* link;
        json_array_foreach(json_object_get(page, "links"), i, link) {
            const char* rel = json_string_value(json_object_get(link, "rel"));
            const char* href = json_string_value(json_object_get(link, "href"));
            // Only follow links back to the service we were configured with.
            if (rel && href && strcmp(rel, "next") == 0 &&
                strncmp(href, src->url, strlen(src->url)) == 0 && strlen(href) < sizeof(url))
                memcpy(url, href, strlen(href) + 1);
        }
        json_decref(page);
        free(resp.body);
    }
    if (rc == 0 && json_object_size(best) == 0) {
        char detail[96];
        snprintf(detail, sizeof(detail), "{\"lat\":%.6f,\"lon\":%.6f}", loc->lat, loc->lon);
        rc = step_fail_detail(ctx, V3_ERR_NO_DATA, detail,
                              "no %s sheet is published at lat=%.5f lon=%.5f", src->label, loc->lat,
                              loc->lon);
    }
    size_t n = 0;
    char** items = rc == 0 ? calloc(json_object_size(best), sizeof(char*)) : NULL;
    if (rc == 0 && !items)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    const char* sheet;
    json_t* item;
    json_object_foreach(best, sheet, item) {
        if (rc != 0)
            break;
        json_t* o = describe(ctx, src, sheet, item, b);
        items[n] = o ? json_dumps(o, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
        json_decref(o);
        if (items[n])
            n++;
        else
            rc = -1;
    }
    json_decref(best);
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
