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
    uint64_t start; // of the bytes in the remote file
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
        const int rc = fetch_get_range(job->client, session, job->url, job->start + at, len, &resp);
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

static int download(file_job_t* job) {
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
        job->bytes = NULL;
        return -1;
    }
    return 0;
}

// compute_fn_t: the bytes as they are. Runs on a cache miss.
static int download_part(void* vjob, uint8_t** out, size_t* out_len) {
    file_job_t* job = vjob;
    if (download(job) != 0)
        return -1;
    *out = job->bytes;
    *out_len = job->len;
    return 0;
}

// compute_fn_t: the file, unpacked. Runs on a cache miss.
static int download_file(void* vjob, uint8_t** out, size_t* out_len) {
    file_job_t* job = vjob;
    if (download(job) != 0)
        return -1;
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
    *status = 0;
    if (!strstr(pattern, "{year}"))
        return tile_url(pattern, x, y, url, url_len) ? whole_file_size(client, url, size, status)
                                                     : -1;
    const time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);
    for (int year = utc.tm_year + 1900; year >= first_year; year--) {
        char dated[512] = "";
        size_t n = 0;
        for (const char* s = pattern; *s && n < sizeof(dated);) {
            const char* at = strstr(s, "{year}");
            const int len = at ? (int)(at - s) : (int)strlen(s);
            n += (size_t)snprintf(dated + n, sizeof(dated) - n, "%.*s", len, s);
            if (at && n < sizeof(dated))
                n += (size_t)snprintf(dated + n, sizeof(dated) - n, "%d", year);
            s = at ? at + strlen("{year}") : s + len;
        }
        if (n >= sizeof(dated) || !tile_url(dated, x, y, url, url_len))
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

// `len` bytes at `at`, malloc'ed, or NULL.
static uint8_t* read_part(fetch_client_t* client, const char* url, uint64_t at, size_t len) {
    fetch_response_t resp;
    if (fetch_get_range(client, NULL, url, at, len, &resp) == 0 && resp.body_len == len)
        return resp.body;
    free(resp.body);
    return NULL;
}

int zip_member_find(fetch_client_t* client, const char* url, const char* suffix, zip_member_t* out,
                    bool* bad_file) {
    enum { TAIL_LEN = 65536 + 22, MAX_DIRECTORY = 16 << 20, LOCAL_LEN = 30 };
    *bad_file = false;
    uint64_t size = 0;
    uint32_t status = 0;
    if (whole_file_size(client, url, &size, &status) != 0)
        return -1;
    const size_t tail_len = size < TAIL_LEN ? (size_t)size : TAIL_LEN;
    uint8_t* tail = read_part(client, url, size - tail_len, tail_len);
    if (!tail)
        return -1;
    uint32_t at = 0, len = 0;
    const size_t found = zip_directory(tail, tail_len, &at, &len);
    free(tail);
    // Archives of 4 GB and more keep these numbers elsewhere: not supported.
    if (found == 0 || len == 0 || len > MAX_DIRECTORY || (uint64_t)at + len > size) {
        *bad_file = true;
        return -1;
    }
    uint8_t* dir = read_part(client, url, at, len);
    if (!dir)
        return -1;
    zip_entry_t e;
    const bool ok = zip_find_entry(dir, len, suffix, &e) && e.method == ZIP_DEFLATED &&
                    (uint64_t)e.local + LOCAL_LEN + e.packed <= size;
    free(dir);
    if (!ok) {
        *bad_file = true;
        return -1;
    }
    uint8_t* head = read_part(client, url, e.local, LOCAL_LEN);
    if (!head)
        return -1;
    *bad_file = memcmp(head, "PK\x03\x04", 4) != 0;
    // The name and an extra field stand between this header and the data.
    out->at = (uint64_t)e.local + LOCAL_LEN + (uint64_t)(head[26] | head[27] << 8) +
              (uint64_t)(head[28] | head[29] << 8);
    out->packed = e.packed;
    out->size = e.size;
    free(head);
    *bad_file = *bad_file || out->packed == 0 || out->at + out->packed > size;
    return *bad_file ? -1 : 0;
}

int zip_member_fetch(step_context_t* ctx, fetch_client_t* client, const char* url,
                     const zip_member_t* m, hash_t* out) {
    char key[640];
    snprintf(key, sizeof(key), "%s#%llu+%llu", url, (unsigned long long)m->at,
             (unsigned long long)m->packed);
    const hash_t identity = hash_namespaced("zip-member-1", key, strlen(key));
    file_job_t job = {.client = client, .url = url, .start = m->at, .len = (size_t)m->packed};
    pthread_mutex_init(&job.lock, NULL);
    const int rc = cached_compute(step_runner_intent_map(ctx), step_runner_store(ctx), &identity,
                                  download_part, &job, out);
    pthread_mutex_destroy(&job.lock);
    return rc;
}
