// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// LiDAR tile index drivers: WFS query, and whole GeoJSON index files.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/fetch.h"
#include "v3/store.h"

#include "drivers.h"
#include "upstream.h"

static int cmp_cstr(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static void free_items(char** items, size_t n) {
    for (size_t i = 0; items && i < n; i++)
        free(items[i]);
    free(items);
}

static const char* basename_of(const char* url) {
    const char* slash = strrchr(url, '/');
    return slash ? slash + 1 : url;
}

static int fail_no_tile(step_context_t* ctx, const char* message_label, const char* rollout,
                        const provider_location_t* loc) {
    char detail[256];
    snprintf(detail, sizeof(detail),
             "{\"lat\":%.6f,\"lon\":%.6f,\"bbox_l93\":[%.1f,%.1f,%.1f,%.1f]}", loc->lat, loc->lon,
             loc->bbox[0], loc->bbox[1], loc->bbox[2], loc->bbox[3]);
    return step_fail_detail(ctx, V3_ERR_NO_DATA, detail,
                            "no %s tile is published at lat=%.5f lon=%.5f%s", message_label,
                            loc->lat, loc->lon, rollout);
}

// ---------------------------------------------------------------------------
// WFS, one feature per tile
// ---------------------------------------------------------------------------

int driver_wfs_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                          const provider_location_t* loc, char*** out_items, size_t* out_n) {
    char url[1024];
    int n = snprintf(url, sizeof(url),
                     "%s?SERVICE=WFS&VERSION=2.0.0"
                     "&REQUEST=GetFeature&TYPENAMES=%s"
                     "&COUNT=9&BBOX=%.3f,%.3f,%.3f,%.3f,EPSG:%d"
                     "&SRSNAME=EPSG:%d&OUTPUTFORMAT=application/json",
                     src->url, src->layer, loc->bbox[0], loc->bbox[1], loc->bbox[2], loc->bbox[3],
                     p->epsg, p->epsg);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "WFS URL does not fit in %zu bytes", sizeof(url));

    // Route through fetch_and_cache — same URL → same cached blob → second
    // run of find-copc-tiles skips the HTTP round-trip entirely (PLAN-FETCHERS §F4b).
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    store_t* store = step_runner_store(ctx);
    intent_map_t* im = step_runner_intent_map(ctx);
    hash_t blob_hash;
    if (fetch_and_cache(client, store, im, url, &blob_hash) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index query (WFS %s) failed",
                         src->label, src->layer);
    store_handle_t wfs_handle;
    if (store_lookup(store, &blob_hash, &wfs_handle) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cached WFS response vanished from the store");

    json_error_t je;
    json_t* doc = json_loadb((const char*)wfs_handle.bytes, wfs_handle.len, 0, &je);
    if (!doc) {
        fetch_cache_forget(im, url);
        char head[161] = {0};
        size_t hl = wfs_handle.len < 160 ? wfs_handle.len : 160;
        memcpy(head, wfs_handle.bytes, hl);
        for (size_t i = 0; i < hl; i++)
            if ((unsigned char)head[i] < 0x20)
                head[i] = ' ';
        store_release(store, &wfs_handle);
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                         "%s WFS tile index answered with non-JSON content (%s); starts with: %s",
                         src->label, je.text, head);
    }
    store_release(store, &wfs_handle);
    json_t* features = json_object_get(doc, "features");
    if (!json_is_array(features)) {
        json_decref(doc);
        fetch_cache_forget(im, url);
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                         "%s WFS tile index answer has no \"features\" array", src->label);
    }
    size_t nf = json_array_size(features);
    if (nf == 0) {
        json_decref(doc);
        // Surveys are published progressively: an empty index today may list
        // tiles next month. Never keep "nothing here" in the URL cache.
        fetch_cache_forget(im, url);
        return fail_no_tile(ctx, src->label, " yet (coverage is still being rolled out)", loc);
    }

    char** items = calloc(nf, sizeof(char*));
    if (!items) {
        json_decref(doc);
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    size_t n_items = 0;
    for (size_t i = 0; i < nf; i++) {
        json_t* props = json_object_get(json_array_get(features, i), "properties");
        const char* tile_url = json_string_value(json_object_get(props, src->file_property));
        if (!tile_url)
            tile_url = json_string_value(json_object_get(props, "url"));
        if (!tile_url)
            continue;
        const char* name = json_string_value(json_object_get(props, "name"));
        if (!name)
            name = json_string_value(json_object_get(props, "nom_pkk"));
        if (!name)
            name = basename_of(tile_url);
        char buf[1024];
        int m = snprintf(buf, sizeof(buf), "{\"url\":\"%s\",\"name\":\"%s\"}", tile_url, name);
        if (m < 0 || (size_t)m >= sizeof(buf))
            continue;
        char* item = strdup(buf);
        if (item)
            items[n_items++] = item;
    }
    json_decref(doc);
    if (n_items == 0) {
        free(items);
        fetch_cache_forget(im, url);
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                         "%s WFS returned %zu tile feature(s) but none has a %s/url "
                         "property (layer schema changed?)",
                         src->label, nf, src->file_property);
    }
    qsort(items, n_items, sizeof(char*), cmp_cstr);
    *out_items = items;
    *out_n = n_items;
    return 0;
}

// ---------------------------------------------------------------------------
// Static GeoJSON indexes
// ---------------------------------------------------------------------------

// Bounding box of a Polygon / MultiPolygon. Tiles are axis-aligned squares.
static void grow_bounds(json_t* coords, double b[4]) {
    if (json_is_number(json_array_get(coords, 0))) {
        const double x = json_number_value(json_array_get(coords, 0));
        const double y = json_number_value(json_array_get(coords, 1));
        b[0] = fmin(b[0], x);
        b[1] = fmin(b[1], y);
        b[2] = fmax(b[2], x);
        b[3] = fmax(b[3], y);
        return;
    }
    size_t i;
    json_t* c;
    json_array_foreach(coords, i, c) {
        if (json_is_array(c))
            grow_bounds(c, b);
    }
}

// Coverage is sampled on a COV × COV grid of points inside the bbox.
enum { COV = 16 };

int tile_index_select(const char* json, size_t len, const char* file_property, const char* edition,
                      const double bbox[4], char*** out_items, size_t* out_n, double* coverage) {
    *out_items = NULL;
    *out_n = 0;
    *coverage = 0;
    json_error_t je;
    json_t* doc = json_loadb(json, len, 0, &je);
    json_t* features = json_object_get(doc, "features");
    if (!json_is_array(features)) {
        json_decref(doc);
        return -1;
    }
    bool covered[COV][COV] = {{false}};
    char** items = NULL;
    size_t n = 0, cap = 0;
    int rc = 0;
    size_t i;
    json_t* f;
    json_array_foreach(features, i, f) {
        double b[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
        grow_bounds(json_object_get(json_object_get(f, "geometry"), "coordinates"), b);
        if (!(b[0] < bbox[2] && b[2] > bbox[0] && b[1] < bbox[3] && b[3] > bbox[1]))
            continue;
        json_t* props = json_object_get(f, "properties");
        const char* url = json_string_value(json_object_get(props, file_property));
        if (!url)
            continue;
        for (int r = 0; r < COV; r++) {
            for (int c = 0; c < COV; c++) {
                const double x = bbox[0] + (bbox[2] - bbox[0]) * (c + 0.5) / COV;
                const double y = bbox[1] + (bbox[3] - bbox[1]) * (r + 0.5) / COV;
                if (x >= b[0] && x < b[2] && y >= b[1] && y < b[3])
                    covered[r][c] = true;
            }
        }
        // The item is what the download step is cached on. `version` changes
        // when the agency republishes the file under the same URL.
        const char* version = json_string_value(json_object_get(props, "sha256"));
        if (!version)
            version = json_string_value(json_object_get(props, "mtime"));
        json_t* it = json_pack("{s:s, s:s, s:s, s:b, s:[f,f,f,f], s:s}", "url", url, "name",
                               basename_of(url), "edition", edition, "range", 1, "bbox", bbox[0],
                               bbox[1], bbox[2], bbox[3], "version", version ? version : "");
        char* txt = it ? json_dumps(it, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
        json_decref(it);
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            char** grown = realloc(items, cap * sizeof(char*));
            if (!grown) {
                free(txt);
                rc = -1;
                break;
            }
            items = grown;
        }
        if (!txt) {
            rc = -1;
            break;
        }
        items[n++] = txt;
    }
    json_decref(doc);
    if (rc != 0) {
        free_items(items, n);
        return -1;
    }
    int hits = 0;
    for (int r = 0; r < COV; r++)
        for (int c = 0; c < COV; c++)
            hits += covered[r][c];
    if (n > 1)
        qsort(items, n, sizeof(char*), cmp_cstr);
    *out_items = items;
    *out_n = n;
    *coverage = (double)hits / (COV * COV);
    return 0;
}

int driver_geojson_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    store_t* store = step_runner_store(ctx);
    intent_map_t* im = step_runner_intent_map(ctx);

    // The files grow while a survey is under way. Keep each one for a day.
    char day[16];
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(day, sizeof(day), "%Y-%m-%d", &tm);

    char** best = NULL;
    size_t n_best = 0;
    double best_cov = 0;
    // Newest first; an older generation is only looked at when the newer ones
    // leave part of the scene empty, and only wins if it covers more.
    for (size_t i = 0; i < src->n_indexes && best_cov < 1.0; i++) {
        const provider_tile_index_t* ix = &src->indexes[i];
        char key[1024];
        snprintf(key, sizeof(key), "%s#%s", ix->url, day);
        hash_t blob;
        store_handle_t h;
        if (fetch_and_cache_as(client, store, im, ix->url, key, &blob) != 0) {
            free_items(best, n_best);
            return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index (%s) download failed",
                             src->label, ix->edition);
        }
        if (store_lookup(store, &blob, &h) != 0) {
            free_items(best, n_best);
            return step_fail(ctx, V3_ERR_INTERNAL, "cached tile index vanished from the store");
        }
        char** items;
        size_t n;
        double cov;
        int rc = tile_index_select((const char*)h.bytes, h.len, src->file_property, ix->edition,
                                   loc->bbox, &items, &n, &cov);
        store_release(store, &h);
        if (rc != 0) {
            free_items(best, n_best);
            fetch_cache_forget(im, key);
            return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                             "%s tile index (%s) is not a GeoJSON FeatureCollection", src->label,
                             ix->edition);
        }
        if (cov > best_cov) {
            free_items(best, n_best);
            best = items;
            n_best = n;
            best_cov = cov;
        } else {
            free_items(items, n);
        }
    }
    if (n_best == 0)
        return fail_no_tile(ctx, src->label, "", loc);
    *out_items = best;
    *out_n = n_best;
    return 0;
}
