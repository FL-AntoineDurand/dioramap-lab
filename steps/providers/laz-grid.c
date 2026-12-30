// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Point clouds published as plain LAZ files on a regular grid of tiles, as
// several German states do. Their points are in no useful order and the files
// carry no index, so a scene needs the whole file.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "v3/cached_compute.h"
#include "v3/hash.h"
#include "v3/lazperf.h"
#include "v3/store.h"

#include "copc-range.h"
#include "drivers.h"
#include "raster.h"
#include "upstream.h"

// ---------------------------------------------------------------------------
// Downloading a file
// ---------------------------------------------------------------------------

// The agencies serve one connection slowly and several at full speed. Short
// pieces also stay clear of the request timeout.
enum { READ_THREADS = 4, PIECE_LEN = 4 << 20 };

#define MAX_FILE_LEN ((uint64_t)2 << 30)

typedef struct file_job {
    fetch_client_t* client;
    const char* url;
    uint8_t* bytes;
    size_t len;
    bool bad_file;
    pthread_mutex_t lock;
    size_t next; // first byte nobody reads yet
    bool failed;
} file_job_t;

static void* download_pieces(void* vjob) {
    file_job_t* job = vjob;
    fetch_range_session_t* session = fetch_range_session_new(); // NULL works too
    for (;;) {
        pthread_mutex_lock(&job->lock);
        const size_t at = job->failed ? job->len : job->next;
        const size_t len = job->len - at < PIECE_LEN ? job->len - at : PIECE_LEN;
        job->next = at + len;
        pthread_mutex_unlock(&job->lock);
        if (len == 0)
            break;
        fetch_response_t resp;
        const int rc = fetch_get_range(job->client, session, job->url, at, len, &resp);
        const bool ok = rc == 0 && resp.body_len == len;
        if (ok)
            memcpy(job->bytes + at, resp.body, len);
        free(resp.body);
        if (!ok) {
            pthread_mutex_lock(&job->lock);
            job->failed = true;
            pthread_mutex_unlock(&job->lock);
        }
    }
    fetch_range_session_free(session);
    return NULL;
}

// compute_fn_t: the LAZ file, unpacked. Runs on a cache miss.
static int download_file(void* vjob, uint8_t** out, size_t* out_len) {
    file_job_t* job = vjob;
    job->bytes = malloc(job->len);
    if (!job->bytes)
        return -1;
    pthread_t threads[READ_THREADS];
    int n = 0;
    while (n < READ_THREADS - 1 && pthread_create(&threads[n], NULL, download_pieces, job) == 0)
        n++;
    download_pieces(job);
    for (int i = 0; i < n; i++)
        pthread_join(threads[i], NULL);
    if (job->failed) {
        free(job->bytes);
        return -1;
    }
    if (job->len >= 4 && memcmp(job->bytes, "PK\x03\x04", 4) == 0) {
        size_t len = 0;
        char* laz = zip_read_file(job->bytes, job->len, ".laz", MAX_FILE_LEN, &len);
        free(job->bytes);
        job->bytes = (uint8_t*)laz;
        job->len = len;
    }
    if (!job->bytes || job->len < 4 || memcmp(job->bytes, "LASF", 4) != 0) {
        free(job->bytes);
        job->bad_file = true;
        return -1;
    }
    *out = job->bytes;
    *out_len = job->len;
    return 0;
}

int laz_file_read(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                  const double bbox[4], uint8_t** out, size_t* out_len, bool* bad_file) {
    *bad_file = false;
    if (size == 0 || size > MAX_FILE_LEN) {
        *bad_file = true;
        return -1;
    }
    char key[640];
    snprintf(key, sizeof(key), "%s#%llu", url, (unsigned long long)size);
    const hash_t identity = hash_namespaced("laz-file-1", key, strlen(key));
    file_job_t job = {.client = client, .url = url, .len = (size_t)size};
    pthread_mutex_init(&job.lock, NULL);
    store_t* store = step_runner_store(ctx);
    hash_t file;
    int rc =
        cached_compute(step_runner_intent_map(ctx), store, &identity, download_file, &job, &file);
    pthread_mutex_destroy(&job.lock);
    *bad_file = job.bad_file;
    store_handle_t h;
    if (rc != 0 || store_lookup(store, &file, &h) != 0)
        return -1;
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
        // The first bytes tell whether the tile exists, and its size: a file
        // that the agency replaces gets another cache entry.
        fetch_response_t resp;
        const int got = fetch_get_range(client, NULL, url, 0, 4, &resp);
        free(resp.body);
        if (got != 0 && resp.status_code == 404)
            continue;
        if (got != 0 || resp.total_len == 0) {
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)",
                           src->label, url, resp.status_code);
            break;
        }
        char name[48];
        snprintf(name, sizeof(name), "%ld_%ld", x, y);
        json_t* it =
            json_pack("{s:s, s:s, s:s, s:b, s:s, s:I, s:[f,f,f,f], s:i}", "url", url, "name", name,
                      "edition", src->label, "range", 1, "format", "laz", "size",
                      (json_int_t)resp.total_len, "bbox", b[0], b[1], b[2], b[3], "version", 1);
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
