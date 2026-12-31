// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// LiDAR tile index drivers: WFS query, GeoJSON index files, the shapefile indexes
// of the Open LiDAR Data archive and of OpenTopography, and file names in a bucket.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/coords.h"
#include "v3/fetch.h"
#include "v3/store.h"

#include "drivers.h"
#include "raster.h"
#include "upstream.h"
#include "whole-file.h"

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

// Tiles of one index that touch the scene, and how much of it they cover.
// Coverage is sampled on a COV × COV grid of points inside the bbox.
enum { COV = 16 };
typedef struct tile_pick {
    const double* bbox;
    const char* edition;
    const double* read; // what to read of the files, when it is not `bbox`
    const char* format; // "laz": plain files, whose size the item tells; NULL: COPC
    char** items;       // copc-tile-urls elements
    size_t n, cap;
    bool covered[COV][COV];
} tile_pick_t;

static bool pick_touches(const tile_pick_t* pk, const double b[4]) {
    const double* q = pk->bbox;
    return b[0] < q[2] && b[2] > q[0] && b[1] < q[3] && b[3] > q[1];
}

// Returns 0, or -1 when out of memory.
static int pick_add(tile_pick_t* pk, const double b[4], const char* url, const char* version,
                    uint64_t size) {
    const double* q = pk->bbox;
    for (int r = 0; r < COV; r++) {
        for (int c = 0; c < COV; c++) {
            const double x = q[0] + (q[2] - q[0]) * (c + 0.5) / COV;
            const double y = q[1] + (q[3] - q[1]) * (r + 0.5) / COV;
            if (x >= b[0] && x < b[2] && y >= b[1] && y < b[3])
                pk->covered[r][c] = true;
        }
    }
    if (pk->n == pk->cap) {
        const size_t cap = pk->cap ? pk->cap * 2 : 4;
        char** grown = realloc(pk->items, cap * sizeof(char*));
        if (!grown)
            return -1;
        pk->items = grown;
        pk->cap = cap;
    }
    // The item is what the download step is cached on. `version` changes when
    // the agency republishes the file under the same URL.
    q = pk->read ? pk->read : q;
    json_t* it = json_pack("{s:s, s:s, s:s, s:b, s:[f,f,f,f], s:s}", "url", url, "name",
                           basename_of(url), "edition", pk->edition, "range", 1, "bbox", q[0], q[1],
                           q[2], q[3], "version", version ? version : "");
    if (it && pk->format) {
        json_object_set_new(it, "format", json_string(pk->format));
        json_object_set_new(it, "size", json_integer((json_int_t)size));
    }
    char* txt = it ? json_dumps(it, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
    json_decref(it);
    if (!txt)
        return -1;
    pk->items[pk->n++] = txt;
    return 0;
}

static double pick_finish(tile_pick_t* pk) {
    int hits = 0;
    for (int r = 0; r < COV; r++)
        for (int c = 0; c < COV; c++)
            hits += pk->covered[r][c];
    if (pk->n > 1)
        qsort(pk->items, pk->n, sizeof(char*), cmp_cstr);
    return (double)hits / (COV * COV);
}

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
    tile_pick_t pk = {.bbox = bbox, .edition = edition};
    int rc = 0;
    size_t i;
    json_t* f;
    json_array_foreach(features, i, f) {
        double b[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
        grow_bounds(json_object_get(json_object_get(f, "geometry"), "coordinates"), b);
        if (!pick_touches(&pk, b))
            continue;
        json_t* props = json_object_get(f, "properties");
        const char* url = json_string_value(json_object_get(props, file_property));
        if (!url)
            continue;
        const char* version = json_string_value(json_object_get(props, "sha256"));
        if (!version)
            version = json_string_value(json_object_get(props, "mtime"));
        rc = pick_add(&pk, b, url, version, 0);
        if (rc != 0)
            break;
    }
    json_decref(doc);
    if (rc != 0) {
        free_items(pk.items, pk.n);
        return -1;
    }
    *coverage = pick_finish(&pk);
    *out_items = pk.items;
    *out_n = pk.n;
    return 0;
}

// Indexes grow while a survey is under way: each one is kept for a day.
static void today(char* out, size_t len) {
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(out, len, "%Y-%m-%d", &tm);
}

// Reads one index. Returns 0, or -1 with the step failed. `file` is NULL for a survey
// that has no index file.
typedef int (*index_reader_t)(step_context_t* ctx, const provider_tiles_t* src,
                              const provider_tile_index_t* ix, const store_handle_t* file,
                              const provider_location_t* loc, char*** items, size_t* n,
                              double* coverage);

// Newest first; an older generation is only looked at when the newer ones
// leave part of the scene empty, and only wins if it covers more.
static int find_in_generations(step_context_t* ctx, const provider_tiles_t* src,
                               const provider_location_t* loc, index_reader_t read_index,
                               char*** out_items, size_t* out_n) {
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    store_t* store = step_runner_store(ctx);
    intent_map_t* im = step_runner_intent_map(ctx);

    char day[16];
    today(day, sizeof(day));

    char** best = NULL;
    size_t n_best = 0;
    double best_cov = 0;
    bool joined = false; // the survey before this one is in `best`
    for (size_t i = 0; i < src->n_indexes; i++) {
        const provider_tile_index_t* ix = &src->indexes[i];
        // The names of tiles that are cut do not tell how much of them is left.
        if (best_cov >= 1.0 && !(ix->goes_on && joined))
            continue;
        const double* b = ix->bounds;
        if (b[0] < b[2] && (b[0] >= loc->bbox[2] || b[2] <= loc->bbox[0] || b[1] >= loc->bbox[3] ||
                            b[3] <= loc->bbox[1]))
            continue;
        char key[1024];
        snprintf(key, sizeof(key), "%s#%s", ix->url, day);
        hash_t blob;
        store_handle_t h;
        if (!ix->name && fetch_and_cache_as(client, store, im, ix->url, key, &blob) != 0) {
            free_items(best, n_best);
            return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index (%s) download failed",
                             src->label, ix->edition);
        }
        if (!ix->name && store_lookup(store, &blob, &h) != 0) {
            free_items(best, n_best);
            return step_fail(ctx, V3_ERR_INTERNAL, "cached tile index vanished from the store");
        }
        char** items = NULL;
        size_t n = 0;
        double cov = 0;
        int rc = read_index(ctx, src, ix, ix->name ? NULL : &h, loc, &items, &n, &cov);
        if (!ix->name)
            store_release(store, &h);
        if (rc != 0) {
            free_items(best, n_best);
            fetch_cache_forget(im, key);
            return -1;
        }
        if (ix->goes_on && joined && n > 0) {
            char** grown = realloc(best, (n_best + n) * sizeof(*best));
            if (!grown) {
                free_items(items, n);
                free_items(best, n_best);
                return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
            }
            best = grown;
            memcpy(best + n_best, items, n * sizeof(*best));
            free(items);
            n_best += n;
            best_cov = fmin(best_cov + cov, 1);
            continue;
        }
        joined = cov > best_cov;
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

static int read_geojson_index(step_context_t* ctx, const provider_tiles_t* src,
                              const provider_tile_index_t* ix, const store_handle_t* file,
                              const provider_location_t* loc, char*** items, size_t* n,
                              double* coverage) {
    const double* bbox = loc->bbox;
    if (tile_index_select((const char*)file->bytes, file->len, src->file_property, ix->edition,
                          bbox, items, n, coverage) == 0)
        return 0;
    return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                     "%s tile index (%s) is not a GeoJSON FeatureCollection", src->label,
                     ix->edition);
}

int driver_geojson_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    return find_in_generations(ctx, src, loc, read_geojson_index, out_items, out_n);
}

// ---------------------------------------------------------------------------
// Open LiDAR Data archive: a shapefile lists the tiles, one polygon each. The
// polygons (.shp) are small and read whole. The attributes (.dbf) take 1.5 kB
// per tile, so only the records of the tiles found are read.
// ---------------------------------------------------------------------------

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

int shapefile_find(const uint8_t* shp, size_t len, const double bbox[4], shapefile_hit_t** out,
                   size_t* out_n) {
    enum { HEADER = 100, RECORD_HEADER = 8 };
    *out = NULL;
    *out_n = 0;
    if (len < HEADER || be32(shp) != 9994 || !shape_is_polygon(le32(shp + 32)))
        return -1;
    shapefile_hit_t* hits = NULL;
    size_t n = 0, cap = 0;
    uint32_t row = 0;
    for (size_t o = HEADER; o < len; row++) {
        if (len - o < RECORD_HEADER)
            goto bad;
        const size_t size = (size_t)be32(shp + o + 4) * 2; // counted in 16-bit words
        o += RECORD_HEADER;
        if (size < 4 || size > len - o)
            goto bad;
        double b[4];
        // A null shape holds its type only.
        if (shape_is_polygon(le32(shp + o)) && size >= 4 + sizeof(b)) {
            memcpy(b, shp + o + 4, sizeof(b));
            if (b[0] < bbox[2] && b[2] > bbox[0] && b[1] < bbox[3] && b[3] > bbox[1]) {
                if (n == cap) {
                    cap = cap ? cap * 2 : 8;
                    shapefile_hit_t* grown = realloc(hits, cap * sizeof(*hits));
                    if (!grown)
                        goto bad;
                    hits = grown;
                }
                hits[n].row = row;
                hits[n].at = o;
                memcpy(hits[n].bounds, b, sizeof(b));
                n++;
            }
        }
        o += size;
    }
    *out = hits;
    *out_n = n;
    return 0;
bad:
    free(hits);
    return -1;
}

int dbf_find_field(const uint8_t* dbf, size_t len, const char* name, dbf_field_t* out) {
    enum { DESCRIPTOR = 32, END = 0x0D };
    if (len < DESCRIPTOR)
        return -1;
    out->n_rows = le32(dbf + 4);
    out->first_row = (uint32_t)dbf[8] | (uint32_t)dbf[9] << 8;
    out->row_len = (uint32_t)dbf[10] | (uint32_t)dbf[11] << 8;
    uint32_t offset = 1; // a deletion mark starts every row
    for (size_t o = DESCRIPTOR; o + DESCRIPTOR <= len && dbf[o] != END; o += DESCRIPTOR) {
        const uint32_t width = dbf[o + 16];
        if (strncmp((const char*)dbf + o, name, 11) == 0 && offset + width <= out->row_len) {
            out->offset = offset;
            out->width = width;
            return 0;
        }
        offset += width;
    }
    return -1;
}

static int get_range(fetch_client_t* client, fetch_range_session_t* s, const char* url,
                     uint64_t offset, size_t len, fetch_response_t* resp) {
    if (fetch_get_range(client, s, url, offset, len, resp) == 0)
        return 0;
    free(resp->body);
    resp->body = NULL;
    return -1;
}

// `ix->url` is <survey>/shp/<name>.shp, next to <survey>/copc/.
static int read_archive_index(step_context_t* ctx, const provider_tiles_t* src,
                              const provider_tile_index_t* ix, const store_handle_t* file,
                              const provider_location_t* loc, char*** items, size_t* n,
                              double* coverage) {
    const double* bbox = loc->bbox;
    enum { DBF_HEAD = 4096 };
    shapefile_hit_t* hits;
    size_t n_hits;
    if (shapefile_find(file->bytes, file->len, bbox, &hits, &n_hits) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s tile index (%s) is not a shapefile",
                         src->label, ix->edition);
    if (n_hits == 0)
        return 0;

    const char* shp_dir = strstr(ix->url, "/shp/");
    char dbf_url[512];
    const int m = snprintf(dbf_url, sizeof(dbf_url), "%.*s.dbf", (int)strlen(ix->url) - 4, ix->url);
    if (!shp_dir || m < 0 || (size_t)m >= sizeof(dbf_url)) {
        free(hits);
        return step_fail(ctx, V3_ERR_INTERNAL, "bad tile index URL %s", ix->url);
    }

    fetch_client_t* client = upstream_client();
    fetch_range_session_t* session = fetch_range_session_new();
    fetch_response_t resp = {0};
    dbf_field_t field;
    tile_pick_t pk = {.bbox = bbox, .edition = ix->edition};
    int rc = 0;
    if (get_range(client, session, dbf_url, 0, DBF_HEAD, &resp) != 0) {
        rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index (%s) download failed", src->label,
                       ix->edition);
    } else {
        if (dbf_find_field(resp.body, resp.body_len, src->file_property, &field) != 0)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s tile index (%s) has no field \"%s\"",
                           src->label, ix->edition, src->file_property);
        free(resp.body);
    }
    for (size_t i = 0; rc == 0 && i < n_hits; i++) {
        const uint64_t at = field.first_row + (uint64_t)hits[i].row * field.row_len + field.offset;
        if (hits[i].row >= field.n_rows ||
            get_range(client, session, dbf_url, at, field.width, &resp) != 0) {
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index (%s): row %u cannot be read",
                           src->label, ix->edition, hits[i].row);
            break;
        }
        size_t w = resp.body_len;
        while (w > 0 && (resp.body[w - 1] == ' ' || resp.body[w - 1] == '\0'))
            w--;
        char url[1024];
        const int k = snprintf(url, sizeof(url), "%.*s/copc/%.*s", (int)(shp_dir - ix->url),
                               ix->url, (int)w, (const char*)resp.body);
        free(resp.body);
        if (w == 0 || k < 0 || (size_t)k >= sizeof(url))
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s tile index (%s): row %u has no file",
                           src->label, ix->edition, hits[i].row);
        else if (pick_add(&pk, hits[i].bounds, url, NULL, 0) != 0)
            rc = step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    fetch_range_session_free(session);
    free(hits);
    if (rc != 0) {
        free_items(pk.items, pk.n);
        return -1;
    }
    *coverage = pick_finish(&pk);
    *items = pk.items;
    *n = pk.n;
    return 0;
}

// ---------------------------------------------------------------------------
// OpenTopography: the table of a shapefile holds all there is to know
// ---------------------------------------------------------------------------

// A trimmed copy of a field. False when it does not fit.
static bool dbf_text(const uint8_t* row, const dbf_field_t* f, char* out, size_t out_len) {
    const char* s = (const char*)row + f->offset;
    size_t n = f->width;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\0'))
        n--;
    while (n > 0 && *s == ' ') {
        s++;
        n--;
    }
    if (n >= out_len)
        return false;
    memcpy(out, s, n);
    out[n] = '\0';
    return true;
}

int dbf_files_in(const uint8_t* dbf, size_t len, const char* file_property, const double bbox[4],
                 int (*each)(void* user, const double bounds[4], const char* url), void* user) {
    static const char* const k_names[4][2] = {
        {"min_x", "MinX"}, {"min_y", "MinY"}, {"max_x", "MaxX"}, {"max_y", "MaxY"}};
    dbf_field_t side[4], url;
    for (int k = 0; k < 4; k++)
        if (dbf_find_field(dbf, len, k_names[k][0], &side[k]) != 0 &&
            dbf_find_field(dbf, len, k_names[k][1], &side[k]) != 0)
            return -1;
    if (dbf_find_field(dbf, len, file_property, &url) != 0)
        return -1;
    for (uint32_t i = 0; i < url.n_rows; i++) {
        const uint64_t at = url.first_row + (uint64_t)i * url.row_len;
        if (at + url.row_len > len)
            return -1;
        char text[256];
        double b[4];
        bool ok = true;
        for (int k = 0; ok && k < 4; k++) {
            char* end = text;
            ok = dbf_text(dbf + at, &side[k], text, sizeof(text));
            if (ok)
                b[k] = strtod(text, &end);
            ok = ok && end != text && isfinite(b[k]);
        }
        if (!ok || b[0] >= bbox[2] || b[2] <= bbox[0] || b[1] >= bbox[3] || b[3] <= bbox[1])
            continue;
        if (!dbf_text(dbf + at, &url, text, sizeof(text)) || each(user, b, text) != 0)
            return -1;
    }
    return 0;
}

typedef struct opentopo_pick {
    tile_pick_t pk;
    step_context_t* ctx;
    const provider_tiles_t* src;
    bool failed; // the step has already been told
} opentopo_pick_t;

static int add_opentopo_file(void* user, const double bounds[4], const char* url) {
    opentopo_pick_t* op = user;
    char name[256];
    snprintf(name, sizeof(name), "\"%s\"", basename_of(url));
    for (size_t i = 0; i < op->pk.n; i++)
        if (strstr(op->pk.items[i], name))
            return 0; // some files are listed twice
    uint64_t size = 0;
    uint32_t status = 0;
    if (whole_file_size(upstream_client(), url, &size, &status) != 0) {
        op->failed = true;
        return step_fail(op->ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)",
                         op->src->label, url, status);
    }
    return pick_add(&op->pk, bounds, url, NULL, size);
}

static int read_opentopo_index(step_context_t* ctx, const provider_tiles_t* src,
                               const provider_tile_index_t* ix, const store_handle_t* file,
                               const provider_location_t* loc, char*** items, size_t* n,
                               double* coverage) {
    const double* bbox = loc->bbox;
    const size_t max_len = (size_t)256 << 20;
    size_t len = 0;
    char* dbf = zip_read_file(file->bytes, file->len, ".dbf", max_len, &len);
    opentopo_pick_t op = {
        .pk = {.bbox = bbox, .edition = ix->edition, .format = "laz"}, .ctx = ctx, .src = src};
    const int rc = dbf ? dbf_files_in((const uint8_t*)dbf, len, src->file_property, bbox,
                                      add_opentopo_file, &op)
                       : -1;
    free(dbf);
    if (rc != 0) {
        free_items(op.pk.items, op.pk.n);
        return op.failed ? -1
                         : step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                                     "%s tile index (%s) is not a zipped table of files",
                                     src->label, ix->edition);
    }
    *coverage = pick_finish(&op.pk);
    *items = op.pk.items;
    *n = op.pk.n;
    return 0;
}

int driver_opentopo_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                          const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    return find_in_generations(ctx, src, loc, read_opentopo_index, out_items, out_n);
}

// ---------------------------------------------------------------------------
// ArcGIS services that list the files, one polygon each
// ---------------------------------------------------------------------------

static int read_arcgis_index(step_context_t* ctx, const provider_tiles_t* src,
                             const provider_tile_index_t* ix, const store_handle_t* file,
                             const provider_location_t* loc, char*** items, size_t* n,
                             double* coverage) {
    (void)file;
    const double* q = loc->bbox;
    const int epsg = loc->provider->epsg;
    char day[16], url[1024], key[1100];
    today(day, sizeof(day));
    const int m =
        snprintf(url, sizeof(url),
                 "%s/query?where=1%%3D1&geometry=%.0f,%.0f,%.0f,%.0f"
                 "&geometryType=esriGeometryEnvelope&inSR=%d&outSR=%d"
                 "&spatialRel=esriSpatialRelIntersects&outFields=%s&f=geojson",
                 ix->url, floor(q[0]), floor(q[1]), ceil(q[2]), ceil(q[3]), epsg, epsg, ix->name);
    if (m < 0 || (size_t)m >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    snprintf(key, sizeof(key), "%s#%s", url, day);
    store_t* store = step_runner_store(ctx);
    hash_t blob;
    store_handle_t h;
    if (fetch_and_cache_as(upstream_client(), store, step_runner_intent_map(ctx), url, key,
                           &blob) != 0 ||
        store_lookup(store, &blob, &h) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s tile index (%s) request failed", src->label,
                         ix->edition);
    char** found = NULL;
    size_t n_found = 0;
    // An error comes as HTTP 200 and a JSON object too, but without features.
    int rc = tile_index_select((const char*)h.bytes, h.len, ix->name, ix->edition, q, &found,
                               &n_found, coverage);
    store_release(store, &h);
    if (rc != 0) {
        fetch_cache_forget(step_runner_intent_map(ctx), key);
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                         "%s tile index (%s) is not a GeoJSON FeatureCollection", src->label,
                         ix->edition);
    }
    // The files are plain LAZ: say so, and how large each one is.
    for (size_t i = 0; rc == 0 && i < n_found; i++) {
        json_t* it = json_loads(found[i], 0, NULL);
        const char* tile = json_string_value(json_object_get(it, "url"));
        uint64_t size = 0;
        uint32_t status = 0;
        if (whole_file_size(upstream_client(), tile, &size, &status) != 0)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)",
                           src->label, tile, status);
        json_object_set_new(it, "format", json_string("laz"));
        json_object_set_new(it, "size", json_integer((json_int_t)size));
        char* txt = json_dumps(it, JSON_COMPACT | JSON_REAL_PRECISION(12));
        json_decref(it);
        if (rc == 0 && !txt)
            rc = step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
        if (txt) {
            free(found[i]);
            found[i] = txt;
        }
    }
    if (rc != 0) {
        free_items(found, n_found);
        return -1;
    }
    *items = found;
    *n = n_found;
    return 0;
}

int driver_arcgis_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                             const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    return find_in_generations(ctx, src, loc, read_arcgis_index, out_items, out_n);
}

// ---------------------------------------------------------------------------
// S3 buckets: files named after their place
// ---------------------------------------------------------------------------

enum { X_DIGITS = 6, Y_DIGITS = 7 };
enum { DEGREES = 4326 };

// "{x4}" or "{X2}" at `p`: which axis, how many digits, and the value of the last one
// in metres. `turn`: after how many metres the digits start again, 0 for never.
typedef struct name_field {
    char axis;
    int digits;
    double unit, turn;
} name_field_t;

static double power_of_ten(int n) {
    double v = 1;
    while (n-- > 0)
        v *= 10;
    return v;
}

static bool name_field(const char* p, name_field_t* f) {
    if (p[0] != '{' || !p[1] || !strchr("xyXY", p[1]) || p[2] < '1' || p[2] > '7' || p[3] != '}')
        return false;
    const bool turns = p[1] == 'X' || p[1] == 'Y';
    f->axis = p[1] == 'x' || p[1] == 'X' ? 'x' : 'y';
    f->digits = p[2] - '0';
    const int all = f->axis == 'x' ? X_DIGITS : Y_DIGITS;
    if (f->digits > (turns ? all - 3 : all))
        return false;
    f->unit = turns ? 1000 : power_of_ten(all - f->digits);
    f->turn = turns ? f->unit * power_of_ten(f->digits) : 0;
    return true;
}

// Two digits, or -1.
static int two_digits(const char* s) {
    return s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9' ? (s[0] - '0') * 10 + s[1] - '0'
                                                                    : -1;
}

// The numbers and letters of Canadian map sheets go from the south-east corner to the
// west, then back in the next row. South-west corner of cell `i`, `cols` in a row.
static void snake(int i, int cols, double width, double height, double* lon, double* lat) {
    const int row = i / cols, col = i % cols;
    *lon += width * (row % 2 ? col : cols - 1 - col);
    *lat += height * row;
}

// "083H", a national map sheet (NTS) of 2 by 1 degree. Returns the end, or NULL.
static const char* nts_sheet(const char* name, double* lon, double* lat) {
    const int column = two_digits(name);
    if (column < 0 || name[2] < '0' || name[2] > '9' || (name[3] | 32) < 'a' ||
        (name[3] | 32) > 'p')
        return NULL;
    *lon = -56 - 8 * column;
    *lat = 40 + 4 * (name[2] - '0');
    snake((name[3] | 32) - 'a', 4, 2, 1, lon, lat);
    return name + 4;
}

// "SW": moves to that quarter of a cell. Returns the end, or NULL.
static const char* nts_quarter(const char* name, double width, double height, double* lon,
                               double* lat) {
    if ((name[0] != 'N' && name[0] != 'S') || (name[1] != 'E' && name[1] != 'W'))
        return NULL;
    *lon += name[1] == 'E' ? width / 2 : 0;
    *lat += name[0] == 'N' ? height / 2 : 0;
    return name + 2;
}

// "083H12SE18SW": one of the 16 sheets of a national one, its quarter, one of the 48
// blocks there, and the quarter of that.
static const char* nts_corner(const char* name, double* lon, double* lat) {
    name = nts_sheet(name, lon, lat);
    const int sheet = name ? two_digits(name) : -1;
    if (sheet < 1 || sheet > 16)
        return NULL;
    snake(sheet - 1, 4, 0.5, 0.25, lon, lat);
    name = nts_quarter(name + 2, 0.5, 0.25, lon, lat);
    const int block = name ? two_digits(name) : -1;
    if (block < 1 || block > 48)
        return NULL;
    snake(block - 1, 8, 0.25 / 8, 0.125 / 6, lon, lat);
    return nts_quarter(name + 2, 0.25 / 8, 0.125 / 6, lon, lat);
}

// "092g025_3_4_2", a sheet of British Columbia (BCGS): one of the 10 by 10 sheets of a
// national one, from the south-west, then quarters of quarters of quarters.
static const char* bcgs_corner(const char* name, double* lon, double* lat) {
    name = nts_sheet(name, lon, lat);
    // Three digits, 001 to 100.
    const int tens = name && (name[0] == '0' || name[0] == '1') ? two_digits(name + 1) : -1;
    const int sheet = tens < 0 ? -1 : (name[0] - '0') * 100 + tens - 1;
    if (sheet < 0 || sheet > 99)
        return NULL;
    *lon += 0.2 * (sheet % 10);
    *lat += 0.1 * (sheet / 10);
    name += 3;
    double side = 0.1;
    for (int i = 0; i < 3; i++, name += 2, side /= 2) {
        if (name[0] != '_' || name[1] < '1' || name[1] > '4')
            return NULL;
        *lon += side * ((name[1] - '1') % 2);
        *lat += side / 2 * ((name[1] - '1') / 2);
    }
    return name;
}

// Names that are map sheets, which give the corner in degrees.
typedef struct sheet_names {
    const char* field;
    const char* (*corner)(const char* name, double* lon, double* lat);
    double size[2];
} sheet_names_t;
static const sheet_names_t k_sheet_names[] = {
    {"{bcgs}", bcgs_corner, {0.025, 0.0125}},
    {"{nts}", nts_corner, {0.25 / 16, 0.125 / 12}},
};

static const sheet_names_t* sheet_field(const char* pattern) {
    for (size_t i = 0; i < sizeof(k_sheet_names) / sizeof(k_sheet_names[0]); i++)
        if (strncmp(pattern, k_sheet_names[i].field, strlen(k_sheet_names[i].field)) == 0)
            return &k_sheet_names[i];
    return NULL;
}

bool tile_name_corner(const char* pattern, const char* name, const double near[2], double* x,
                      double* y) {
    bool have_x = false, have_y = false;
    name_field_t f;
    while (*pattern) {
        if (name_field(pattern, &f)) {
            double v = 0;
            for (int i = 0; i < f.digits; i++, name++) {
                if (*name < '0' || *name > '9')
                    return false;
                v = v * 10 + (*name - '0');
            }
            v *= f.unit;
            if (f.turn > 0)
                v += f.turn * round((near[f.axis == 'x' ? 0 : 1] - v) / f.turn);
            *(f.axis == 'x' ? x : y) = v;
            *(f.axis == 'x' ? &have_x : &have_y) = true;
            pattern += 4;
        } else if (sheet_field(pattern)) {
            name = sheet_field(pattern)->corner(name, x, y);
            if (!name)
                return false;
            have_x = have_y = true;
            pattern += strlen(sheet_field(pattern)->field);
        } else if (*pattern == '#' ? *name >= '0' && *name <= '9' : *name == *pattern) {
            pattern++;
            name++;
        } else {
            return false;
        }
    }
    return have_x && have_y;
}

bool tile_name_prefix(const char* pattern, double x, char* out, size_t out_len) {
    size_t n = 0;
    name_field_t f;
    for (; *pattern && *pattern != '#' && !sheet_field(pattern); pattern++) {
        if (name_field(pattern, &f)) {
            if (f.axis == 'y')
                break;
            const long v = (long)floor((f.turn > 0 ? fmod(x, f.turn) : x) / f.unit);
            const int m = snprintf(out + n, out_len - n, "%0*ld", f.digits, v);
            if (v < 0 || m != f.digits || n + (size_t)m >= out_len)
                return false;
            n += (size_t)m;
            pattern += 3;
        } else {
            if (n + 1 >= out_len)
                return false;
            out[n++] = *pattern;
        }
    }
    if (n >= out_len)
        return false;
    out[n] = '\0';
    return true;
}

// Text of the first <tag> in [from, to). False when there is none.
static bool xml_text(const char* from, const char* to, const char* tag, char* out, size_t out_len) {
    char open[32];
    const int m = snprintf(open, sizeof(open), "<%s>", tag);
    const char* s = strstr(from, open);
    const char* e = s && s < to ? strstr(s, "</") : NULL;
    if (m < 0 || !e || e > to || (size_t)(e - s - m) >= out_len)
        return false;
    memcpy(out, s + m, (size_t)(e - s - m));
    out[e - s - m] = '\0';
    return true;
}

// Adds the tiles of one page of a listing. `last` receives its last key, or "" when
// there are no more pages. Returns -1 when the page is not a listing.
static int add_listed_tiles(const char* xml, const provider_tile_index_t* ix, size_t bucket_len,
                            const double tile[2], tile_pick_t* pk, char* last, size_t last_len) {
    const char* folder = ix->url + bucket_len;
    const char* end = xml + strlen(xml);
    char more[8] = "";
    if (!strstr(xml, "<ListBucketResult"))
        return -1;
    xml_text(xml, end, "IsTruncated", more, sizeof(more));
    last[0] = '\0';
    const double near[2] = {(pk->bbox[0] + pk->bbox[2] - tile[0]) / 2,
                            (pk->bbox[1] + pk->bbox[3] - tile[1]) / 2};
    const char* s = xml;
    while ((s = strstr(s, "<Contents>")) != NULL) {
        const char* e = strstr(s, "</Contents>");
        char url[512], tag[80], *key = url + bucket_len;
        if (!e || bucket_len >= sizeof(url))
            return -1;
        memcpy(url, ix->url, bucket_len);
        if (!xml_text(s, e, "Key", key, sizeof(url) - bucket_len) ||
            !xml_text(s, e, "ETag", tag, sizeof(tag)))
            return -1;
        s = e;
        if (strcmp(more, "true") == 0)
            snprintf(last, last_len, "%s", key);
        double b[4];
        const size_t folder_len = strlen(folder), key_len = strlen(key);
        static const char k_suffix[] = ".copc.laz";
        if (key_len < sizeof(k_suffix) ||
            strcmp(key + key_len - sizeof(k_suffix) + 1, k_suffix) != 0 ||
            strncmp(key, folder, folder_len) != 0 ||
            !tile_name_corner(ix->name, key + folder_len, near, &b[0], &b[1]))
            continue;
        if (ix->name_at_north)
            b[1] -= tile[1];
        b[2] = b[0] + tile[0];
        b[3] = b[1] + tile[1];
        if (pick_touches(pk, b) && pick_add(pk, b, url, tag, 0) != 0)
            return -1;
    }
    return 0;
}

// Width and height of the tiles of a survey, in the units of its names.
static void size_of_tile(const provider_tile_index_t* ix, double usual, double tile[2]) {
    tile[0] = ix->tile_m > 0 ? ix->tile_m : usual;
    tile[1] = tile[0];
    for (const char* at = ix->name; *at; at++)
        if (sheet_field(at))
            memcpy(tile, sheet_field(at)->size, 2 * sizeof(double));
}

int s3_page_select(const char* xml, const provider_tile_index_t* ix, double tile_m,
                   const double bbox[4], char*** items, size_t* n, char* last, size_t last_len) {
    tile_pick_t pk = {.bbox = bbox, .edition = ix->edition};
    double tile[2];
    size_of_tile(ix, tile_m, tile);
    const char* host = strstr(ix->url, "://");
    const char* folder = host ? strchr(host + 3, '/') : NULL;
    if (!folder ||
        add_listed_tiles(xml, ix, (size_t)(folder + 1 - ix->url), tile, &pk, last, last_len) != 0) {
        free_items(pk.items, pk.n);
        return -1;
    }
    *items = pk.items;
    *n = pk.n;
    return 0;
}

static int read_s3_names(step_context_t* ctx, const provider_tiles_t* src,
                         const provider_tile_index_t* ix, const store_handle_t* file,
                         const provider_location_t* loc, char*** items, size_t* n,
                         double* coverage) {
    const double* bbox = loc->bbox;
    (void)file;
    enum { MAX_PAGES = 40 };
    const char* host = strstr(ix->url, "://");
    const char* folder = host ? strchr(host + 3, '/') : NULL;
    if (!folder)
        return step_fail(ctx, V3_ERR_INTERNAL, "bad survey address %s", ix->url);
    folder++;
    fetch_client_t* client = upstream_client();
    store_t* store = step_runner_store(ctx);
    intent_map_t* im = step_runner_intent_map(ctx);
    char day[16];
    today(day, sizeof(day));

    // The scene in the CRS of the names, a little larger when that turns it.
    double turned[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    if (ix->name_epsg) {
        for (int i = 0; i < 4; i++) {
            double lon, lat, x, y;
            if (projected_to_wgs84(loc->provider->epsg, loc->bbox[i & 1 ? 2 : 0],
                                   loc->bbox[i & 2 ? 3 : 1], &lon, &lat) != 0 ||
                (ix->name_epsg == DEGREES
                     ? (x = lon, y = lat, 0)
                     : wgs84_to_projected(ix->name_epsg, lon, lat, &x, &y)) != 0)
                return step_fail(ctx, V3_ERR_INTERNAL, "cannot place the scene in EPSG:%d",
                                 ix->name_epsg);
            turned[0] = fmin(turned[0], x);
            turned[1] = fmin(turned[1], y);
            turned[2] = fmax(turned[2], x);
            turned[3] = fmax(turned[3], y);
        }
        bbox = turned;
    }
    tile_pick_t pk = {.bbox = bbox, .read = loc->bbox, .edition = ix->edition};
    char start[256], previous[256] = "";
    int rc = 0;
    // One column of tiles after the other. Where the names do not start with the
    // column, the start is the same for all of them.
    double tile[2];
    size_of_tile(ix, src->tile_m, tile);
    for (double x = floor(bbox[0] / tile[0]) * tile[0]; rc == 0 && x < bbox[2]; x += tile[0]) {
        if (!tile_name_prefix(ix->name, x, start, sizeof(start))) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "bad pattern of tile names %s", ix->name);
            break;
        }
        if (strcmp(start, previous) == 0)
            break;
        snprintf(previous, sizeof(previous), "%s", start);
        char last[512] = "";
        int page = 0;
        do {
            char url[1536], key[1600];
            snprintf(url, sizeof(url), "%.*s?list-type=2&prefix=%s%s%s%s", (int)(folder - ix->url),
                     ix->url, folder, start, last[0] ? "&start-after=" : "", last);
            snprintf(key, sizeof(key), "%s#%s", url, day);
            hash_t blob;
            store_handle_t h;
            if (fetch_and_cache_as(client, store, im, url, key, &blob) != 0 ||
                store_lookup(store, &blob, &h) != 0) {
                rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s list of tiles (%s) download failed",
                               src->label, ix->edition);
                break;
            }
            char* xml = strndup((const char*)h.bytes, h.len);
            store_release(store, &h);
            if (!xml || add_listed_tiles(xml, ix, (size_t)(folder - ix->url), tile, &pk, last,
                                         sizeof(last)) != 0) {
                fetch_cache_forget(im, key);
                rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s list of tiles (%s) cannot be read",
                               src->label, ix->edition);
            }
            free(xml);
        } while (rc == 0 && last[0] && ++page < MAX_PAGES);
    }
    if (rc != 0) {
        free_items(pk.items, pk.n);
        return -1;
    }
    *coverage = pick_finish(&pk);
    *items = pk.items;
    *n = pk.n;
    return 0;
}

int driver_s3_tiles(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                    const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    return find_in_generations(ctx, src, loc, read_s3_names, out_items, out_n);
}

// A survey of the archive has an index, or names that tell the places of its files.
static int read_archive_survey(step_context_t* ctx, const provider_tiles_t* src,
                               const provider_tile_index_t* ix, const store_handle_t* file,
                               const provider_location_t* loc, char*** items, size_t* n,
                               double* coverage) {
    return (ix->name ? read_s3_names : read_archive_index)(ctx, src, ix, file, loc, items, n,
                                                           coverage);
}

int driver_archive_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** out_items, size_t* out_n) {
    (void)p;
    return find_in_generations(ctx, src, loc, read_archive_survey, out_items, out_n);
}
