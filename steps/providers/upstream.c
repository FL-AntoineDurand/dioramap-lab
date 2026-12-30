// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// The process-wide fetch_client_t, created lazily on first use, and the
// failure report for unusable response bodies.

#include "upstream.h"

#include <jansson.h>
#include <pthread.h>
#include <stdlib.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static fetch_client_t* g_client = NULL;

fetch_client_t* upstream_client(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_client) {
        g_client = fetch_client_new(&(fetch_client_config_t){
            .per_host_concurrency = 4,
            // 180 s per request: IGN COPC LiDAR HD tiles are ~100 MB each
            // and the data.geopf.fr CDN throttles to 1 req/s per client
            // (x-ratelimit-limit-second header). With 3 retries, the
            // worst-case wall-clock for a single tile is 9 min — loud
            // failure if IGN goes deeply slow, no false negatives on
            // healthy-but-slow first-loads.
            // Proper per-host policy (token bucket + ratelimit-header
            // honoring) is tracked as F9 in PLAN-FETCHERS.md.
            .default_timeout_sec = 180,
        });
    }
    fetch_client_t* c = g_client;
    pthread_mutex_unlock(&g_lock);
    return c;
}

void upstream_shutdown(void) {
    pthread_mutex_lock(&g_lock);
    if (g_client) {
        fetch_client_free(g_client);
        g_client = NULL;
    }
    pthread_mutex_unlock(&g_lock);
}

enum { N_LOCKS = 16 };
static pthread_mutex_t g_url_locks[N_LOCKS];
static void init_locks(void) {
    for (int i = 0; i < N_LOCKS; i++)
        pthread_mutex_init(&g_url_locks[i], NULL);
}

int upstream_fetch_once(step_context_t* ctx, const char* url, hash_t* blob) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, init_locks);
    unsigned h = 0;
    for (const char* c = url; *c; c++)
        h = h * 31 + (unsigned char)*c;
    pthread_mutex_lock(&g_url_locks[h % N_LOCKS]);
    const int rc = fetch_and_cache(upstream_client(), step_runner_store(ctx),
                                   step_runner_intent_map(ctx), url, blob);
    pthread_mutex_unlock(&g_url_locks[h % N_LOCKS]);
    return rc;
}

int upstream_fail_bad_body(step_context_t* ctx, const char* what, const char* url,
                           const uint8_t* body, size_t len, const char* expected) {
    char excerpt[401] = {0};
    size_t o = 0;
    for (size_t i = 0; body && i < len && o + 1 < sizeof(excerpt); i++) {
        unsigned char ch = body[i];
        excerpt[o++] = (ch >= 0x20 && ch < 0x7f) ? (char)ch : (ch == '\n' ? ' ' : '.');
    }
    // OGC exception text, when present, is the useful bit.
    char why[200];
    fetch_ogc_exception_text((const char*)body, body ? len : 0, why, sizeof(why));
    json_t* d = json_object();
    char* dtxt = NULL;
    if (d) {
        json_object_set_new(d, "url", json_string(url ? url : ""));
        json_object_set_new(d, "expected", json_string(expected));
        json_object_set_new(d, "body_bytes", json_integer((json_int_t)len));
        json_object_set_new(d, "body_excerpt", json_string(excerpt));
        dtxt = json_dumps(d, JSON_COMPACT);
        json_decref(d);
    }
    int rc;
    if (why[0]) {
        rc = step_fail_detail(ctx, V3_ERR_UPSTREAM_FORMAT, dtxt,
                              "%s: expected %s, the service answered: %s", what, expected, why);
    } else {
        rc = step_fail_detail(ctx, V3_ERR_UPSTREAM_FORMAT, dtxt,
                              "%s: expected %s, got %zu bytes starting with \"%.60s\"", what,
                              expected, len, excerpt);
    }
    free(dtxt);
    return rc;
}
