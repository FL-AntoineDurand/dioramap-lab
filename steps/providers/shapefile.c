// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Polygons published as shapefiles, one per district, each a file of its own or
// one of the many files of a large archive.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "v3/cached_compute.h"
#include "v3/coords.h"
#include "v3/hash.h"
#include "v3/store.h"

#include "drivers.h"
#include "raster.h"
#include "upstream.h"
#include "whole-file.h"

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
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
    enum { HEAD = 44, POINT = 16 };
    if (at > len || len - at < HEAD || !shape_is_polygon(le32(shp + at)))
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

// ---------------------------------------------------------------------------
// Part of a very large shapefile, still deflated
// ---------------------------------------------------------------------------

int shapefile_cut(const uint8_t* packed, size_t len, uint64_t size, const double box[4],
                  uint8_t** out, size_t* out_len) {
    enum { HEADER = 100, RECORD_HEADER = 8, STEP = 1 << 20, MAX_RECORD = 64 << 20 };
    if (len > UINT32_MAX)
        return -1;
    z_stream z = {.next_in = (z_const Bytef*)(uintptr_t)packed, .avail_in = (uInt)len};
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
        return -1;
    // `buf` holds what is unpacked and not looked at yet, `kept` the result.
    size_t cap = 2 * (size_t)STEP, n = 0, kept_cap = STEP, kept_n = 0;
    uint8_t *buf = malloc(cap), *kept = malloc(kept_cap);
    bool ok = buf && kept, ended = false, started = false;
    while (ok && !ended) {
        if (cap - n < STEP) {
            uint8_t* grown = cap < 2 * (size_t)MAX_RECORD ? realloc(buf, cap * 2) : NULL;
            if (!grown) {
                ok = false;
                break;
            }
            buf = grown;
            cap *= 2;
        }
        z.next_out = buf + n;
        z.avail_out = STEP;
        const int rc = inflate(&z, Z_NO_FLUSH);
        n += STEP - z.avail_out;
        ended = rc == Z_STREAM_END;
        ok = rc == Z_OK || ended;
        size_t o = 0;
        if (ok && !started && n >= HEADER) {
            ok = be32(buf) == 9994 && shape_is_polygon(le32(buf + 32));
            memcpy(kept, buf, HEADER);
            kept_n = o = HEADER;
            started = true;
        }
        while (ok && started && n - o >= RECORD_HEADER) {
            const size_t record = RECORD_HEADER + (size_t)be32(buf + o + 4) * 2;
            if (record > MAX_RECORD) {
                ok = false;
                break;
            }
            if (record > n - o)
                break;
            double b[4];
            if (record >= RECORD_HEADER + 4 + sizeof(b)) {
                memcpy(b, buf + o + RECORD_HEADER + 4, sizeof(b));
                if (shape_is_polygon(le32(buf + o + RECORD_HEADER)) && b[0] < box[2] &&
                    b[2] > box[0] && b[1] < box[3] && b[3] > box[1]) {
                    if (kept_cap - kept_n < record) {
                        const size_t want = kept_cap * 2 + record;
                        uint8_t* grown = realloc(kept, want);
                        if (!grown) {
                            ok = false;
                            break;
                        }
                        kept = grown;
                        kept_cap = want;
                    }
                    memcpy(kept + kept_n, buf + o, record);
                    kept_n += record;
                }
            }
            o += record;
        }
        memmove(buf, buf + o, n - o);
        n -= o;
    }
    ok = ok && started && n == 0 && z.total_out == size;
    inflateEnd(&z);
    free(buf);
    if (!ok) {
        free(kept);
        return -1;
    }
    *out = kept;
    *out_len = kept_n;
    return 0;
}

typedef struct cut_job {
    step_context_t* ctx;
    fetch_client_t* client;
    const char* url;
    zip_member_t member;
    double box[4];
    bool bad_file;
} cut_job_t;

// compute_fn_t: runs on a cache miss.
static int cut_member(void* vjob, uint8_t** out, size_t* out_len) {
    cut_job_t* job = vjob;
    store_t* store = step_runner_store(job->ctx);
    hash_t packed;
    store_handle_t h;
    if (zip_member_fetch(job->ctx, job->client, job->url, &job->member, &packed) != 0 ||
        store_lookup(store, &packed, &h) != 0)
        return -1;
    const int rc = shapefile_cut(h.bytes, h.len, job->member.size, job->box, out, out_len);
    store_release(store, &h);
    job->bad_file = rc != 0;
    return rc;
}

// The shapes around the scene. Unpacking the whole file takes seconds, so they
// are kept for the squares of 5 km that the scene touches.
static int member_part(step_context_t* ctx, fetch_client_t* client, const provider_file_t* f,
                       const double bbox[4], hash_t* out, bool* bad_file) {
    const double cell = 5000;
    cut_job_t job = {.ctx = ctx, .client = client, .url = f->url};
    if (zip_member_find(client, f->url, f->member, &job.member, bad_file) != 0)
        return -1;
    for (int k = 0; k < 4; k++)
        job.box[k] = (k < 2 ? floor(bbox[k] / cell) : ceil(bbox[k] / cell)) * cell;
    char key[768];
    snprintf(key, sizeof(key), "%s#%s#%llu+%llu#%.0f,%.0f,%.0f,%.0f", f->url, f->member,
             (unsigned long long)job.member.at, (unsigned long long)job.member.packed, job.box[0],
             job.box[1], job.box[2], job.box[3]);
    const hash_t identity = hash_namespaced("shapefile-part-1", key, strlen(key));
    const int rc = cached_compute(step_runner_intent_map(ctx), step_runner_store(ctx), &identity,
                                  cut_member, &job, out);
    *bad_file = job.bad_file;
    return rc;
}

// ---------------------------------------------------------------------------
// Driver
// ---------------------------------------------------------------------------

static int add_file(step_context_t* ctx, const provider_vector_t* src, const provider_file_t* f,
                    const double bbox[4], size_t max_count, json_t* features) {
    static const whole_file_kind_t k_shp = {
        .suffix = ".shp", .magic = "\x00\x00\x27\x0a", .magic_len = 4};
    const char* url = f->url;
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    uint64_t size = 0;
    uint32_t status = 0;
    hash_t file;
    bool bad_file = false;
    if (!f->member && whole_file_size(client, url, &size, &status) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)", src->label,
                         url, status);
    if ((f->member ? member_part(ctx, client, f, bbox, &file, &bad_file)
                   : whole_file_fetch(ctx, client, url, size, &k_shp, &file, &bad_file)) != 0)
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
            rc = add_file(ctx, src, f, bbox, max_count > 0 ? (size_t)max_count : 0, features);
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
