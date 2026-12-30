// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand

#define _POSIX_C_SOURCE 200809L

#include "whole-file.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/cached_compute.h"
#include "v3/store.h"

#include "raster.h"

// The agencies serve one connection slowly and several at full speed. Short
// pieces also stay clear of the request timeout.
enum { READ_THREADS = 4, PIECE_LEN = 4 << 20 };

#define MAX_FILE_LEN ((uint64_t)2 << 30)

typedef struct file_job {
    fetch_client_t* client;
    const char* url;
    const whole_file_kind_t* kind;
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

// compute_fn_t: the file, unpacked. Runs on a cache miss.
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
        char* file = zip_read_file(job->bytes, job->len, job->kind->suffix, MAX_FILE_LEN, &len);
        free(job->bytes);
        job->bytes = (uint8_t*)file;
        job->len = len;
    }
    if (!job->bytes || job->len < job->kind->magic_len ||
        memcmp(job->bytes, job->kind->magic, job->kind->magic_len) != 0) {
        free(job->bytes);
        job->bad_file = true;
        return -1;
    }
    *out = job->bytes;
    *out_len = job->len;
    return 0;
}

int whole_file_size(fetch_client_t* client, const char* url, uint64_t* size, uint32_t* status) {
    fetch_response_t resp;
    const int rc = fetch_get_range(client, NULL, url, 0, 4, &resp);
    free(resp.body);
    *status = resp.status_code;
    *size = resp.total_len;
    return rc == 0 && resp.total_len > 0 ? 0 : -1;
}

int dated_tile_find(fetch_client_t* client, const char* pattern, long x, long y, int first_year,
                    char* url, size_t url_len, uint64_t* size, uint32_t* status) {
    char dated[512];
    const char* at = strstr(pattern, "{year}");
    *status = 0;
    if (!at)
        return tile_url(pattern, x, y, url, url_len) ? whole_file_size(client, url, size, status)
                                                     : -1;
    const time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);
    for (int year = utc.tm_year + 1900; year >= first_year; year--) {
        const int n = snprintf(dated, sizeof(dated), "%.*s%d%s", (int)(at - pattern), pattern, year,
                               at + strlen("{year}"));
        if (n < 0 || (size_t)n >= sizeof(dated) || !tile_url(dated, x, y, url, url_len))
            return -1;
        if (whole_file_size(client, url, size, status) == 0)
            return 0;
        if (*status != 404)
            return -1;
    }
    return -1;
}

int whole_file_fetch(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                     const whole_file_kind_t* kind, hash_t* out, bool* bad_file) {
    *bad_file = false;
    if (size == 0 || size > MAX_FILE_LEN) {
        *bad_file = true;
        return -1;
    }
    char key[640];
    snprintf(key, sizeof(key), "%s#%llu", url, (unsigned long long)size);
    const hash_t identity = hash_namespaced("whole-file-1", key, strlen(key));
    file_job_t job = {.client = client, .url = url, .kind = kind, .len = (size_t)size};
    pthread_mutex_init(&job.lock, NULL);
    const int rc = cached_compute(step_runner_intent_map(ctx), step_runner_store(ctx), &identity,
                                  download_file, &job, out);
    pthread_mutex_destroy(&job.lock);
    *bad_file = job.bad_file;
    return rc;
}
