// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// fetch-copc-tiles
// Reads:  copc-tile-urls (ARRAY_INLINE of {url, name} JSON objects)
// Writes: copc-raw-tiles — ARRAY_BY_HASH. Each element is a COPC-LAZ blob
//         stored under its content hash: the whole file, or for elements
//         marked "range" a sparse container holding only the byte ranges the
//         scene needs (laz_build_sparse in v3/lazperf.h).
//
// Loops over the input array; sub-scope `fetch_and_cache` per URL records
// each (url-identity → content-hash) pair in the intent map so that two
// pipelines processing overlapping tile sets share per-URL cached blobs.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/cached_compute.h"
#include "v3/fetch.h"
#include "v3/lazperf.h"
#include "v3/store.h"

#include "copc-steps.h"
#include "upstream.h"

// ---------------------------------------------------------------------------
// Reading part of a tile
// ---------------------------------------------------------------------------

enum { RANGE_THREADS = 4, HEAD_LEN = 64 * 1024 };

typedef struct range_reader {
    fetch_client_t* client;
    const char* url;
    fetch_response_t head; // the first bytes, read to learn the file size
    pthread_key_t session; // one connection per reading thread
} range_reader_t;

static void free_session(void* s) {
    fetch_range_session_free(s);
}

static int read_range(void* vctx, uint64_t offset, size_t len, uint8_t* dst) {
    range_reader_t* r = vctx;
    if (offset + len <= r->head.body_len) {
        memcpy(dst, r->head.body + offset, len);
        return 0;
    }
    fetch_range_session_t* s = pthread_getspecific(r->session);
    if (!s && (s = fetch_range_session_new()) && pthread_setspecific(r->session, s) != 0) {
        fetch_range_session_free(s);
        s = NULL; // works without, one connection per request
    }
    fetch_response_t resp;
    int rc = fetch_get_range(r->client, s, r->url, offset, len, &resp);
    if (rc == 0 && resp.body_len == len)
        memcpy(dst, resp.body, len);
    else
        rc = -1;
    free(resp.body);
    return rc;
}

typedef struct sparse_job {
    fetch_client_t* client;
    const char* url;
    double bbox[4];
    bool bad_file;
} sparse_job_t;

// compute_fn_t: runs on a cache miss.
static int build_sparse(void* vctx, uint8_t** out, size_t* out_len) {
    sparse_job_t* job = vctx;
    range_reader_t r = {.client = job->client, .url = job->url};
    int rc = LAZ_SPARSE_READ_FAILED;
    if (fetch_get_range(job->client, NULL, job->url, 0, HEAD_LEN, &r.head) == 0 &&
        r.head.total_len > 0 && pthread_key_create(&r.session, free_session) == 0) {
        rc = laz_build_sparse(read_range, &r, r.head.total_len, job->bbox, RANGE_THREADS, out,
                              out_len);
        // Key destructors run when a thread ends; this one goes on.
        fetch_range_session_free(pthread_getspecific(r.session));
        pthread_key_delete(r.session);
    }
    free(r.head.body);
    job->bad_file = rc == LAZ_SPARSE_BAD_FILE;
    return rc == 0 ? 0 : -1;
}

// Fetch the parts of one tile, cached on the item itself: it names the file,
// its version and the bbox.
static int fetch_sparse(step_context_t* ctx, fetch_client_t* client, const uint8_t* item,
                        size_t item_len, json_t* obj, hash_t* out) {
    const char* name = json_string_value(json_object_get(obj, "name"));
    const char* edition = json_string_value(json_object_get(obj, "edition"));
    json_t* j_bbox = json_object_get(obj, "bbox");
    sparse_job_t job = {.client = client, .url = json_string_value(json_object_get(obj, "url"))};
    if (!json_is_array(j_bbox) || json_array_size(j_bbox) != 4)
        return step_fail(ctx, V3_ERR_INTERNAL, "copc-tile-urls element has no bbox");
    for (size_t i = 0; i < 4; i++)
        job.bbox[i] = json_number_value(json_array_get(j_bbox, i));

    hash_t identity = hash_namespaced("copc-sparse-1", item, item_len);
    if (cached_compute(step_runner_intent_map(ctx), step_runner_store(ctx), &identity, build_sparse,
                       &job, out) == 0)
        return 0;
    if (job.bad_file)
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s tile %s is not a readable COPC file",
                         edition ? edition : "LiDAR", name ? name : job.url);
    return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "download from %s tile %s failed",
                     edition ? edition : "LiDAR", name ? name : job.url);
}

static int exec_fn(step_context_t* ctx) {
    size_t n = step_array_len(ctx, "copc-tile-urls");
    if (n == 0) {
        // Legitimate edge: no COPC tiles cover the requested area. Emit an
        // empty manifest; downstream steps can detect and handle. Matches
        // the fan-process pattern in demo/fan-process.c.
        return step_write_array_by_hash(ctx, "copc-raw-tiles", NULL, 0);
    }

    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    store_t* store = step_runner_store(ctx);
    intent_map_t* im = step_runner_intent_map(ctx);

    hash_t* element_hashes = calloc(n, sizeof(hash_t));
    if (!element_hashes)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");

    int rc = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t* item_bytes = NULL;
        size_t item_len = 0;
        if (step_array_read_bytes(ctx, "copc-tile-urls", i, &item_bytes, &item_len) != 0) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot read copc-tile-urls[%zu]", i);
            break;
        }
        // Item is a JSON object {"url": "...", "name": "..."}.
        json_error_t je;
        json_t* obj = json_loadb((const char*)item_bytes, item_len, 0, &je);
        if (!obj) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "copc-tile-urls[%zu] is not JSON: %s", i, je.text);
            break;
        }
        const char* url = json_string_value(json_object_get(obj, "url"));
        if (!url) {
            json_decref(obj);
            rc = step_fail(ctx, V3_ERR_INTERNAL, "copc-tile-urls[%zu] has no url", i);
            break;
        }
        if (json_is_true(json_object_get(obj, "range"))) {
            rc = fetch_sparse(ctx, client, item_bytes, item_len, obj, &element_hashes[i]);
            json_decref(obj);
            if (rc != 0)
                break;
            continue;
        }
        if (fetch_and_cache(client, store, im, url, &element_hashes[i]) != 0) {
            const char* nm = json_string_value(json_object_get(obj, "name"));
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP,
                           "download of IGN LiDAR HD tile %s (%zu of %zu) failed", nm ? nm : url,
                           i + 1, n);
            json_decref(obj);
            break;
        }
        json_decref(obj);
    }

    if (rc == 0)
        rc = step_write_array_by_hash(ctx, "copc-raw-tiles", element_hashes, n);
    free(element_hashes);
    return rc;
}

static const step_read_t reads_arr[] = {
    {.name = "copc-tile-urls", .array = true},
};
static const step_write_t writes_arr[] = {
    // Raw LAZ blobs. Lab-UI debug only; the viewer consumes the
    // disc-filtered point cloud downstream, never the compressed tiles.
    {.name = "copc-raw-tiles",
     .kind = AK_ARRAY_BY_HASH,
     .visibility = STEP_VIS_DEBUG,
     .array = true},
};

const step_def_t fetch_copc_tiles_def = {
    .name = "fetch-copc-tiles",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
