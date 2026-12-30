// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Read part of a remote COPC file over parallel range requests.

#define _POSIX_C_SOURCE 200809L

#include "copc-range.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "v3/lazperf.h"

#include "ept.h"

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

int copc_read_ranges(fetch_client_t* client, const char* url, const double bbox[4],
                     double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_file) {
    range_reader_t r = {.client = client, .url = url};
    int rc = LAZ_SPARSE_READ_FAILED;
    if (fetch_get_range(client, NULL, url, 0, HEAD_LEN, &r.head) == 0 && r.head.total_len > 0 &&
        pthread_key_create(&r.session, free_session) == 0) {
        rc = laz_build_sparse(read_range, &r, r.head.total_len, bbox, max_spacing_m, RANGE_THREADS,
                              out, out_len);
        // Key destructors run when a thread ends; this one goes on.
        fetch_range_session_free(pthread_getspecific(r.session));
        pthread_key_delete(r.session);
    }
    free(r.head.body);
    *bad_file = rc == LAZ_SPARSE_BAD_FILE;
    return rc == 0 ? 0 : -1;
}

int tile_read_part(step_context_t* ctx, fetch_client_t* client, json_t* item, const double bbox[4],
                   double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_file) {
    const char* url = json_string_value(json_object_get(item, "url"));
    const char* format = json_string_value(json_object_get(item, "format"));
    *bad_file = false;
    if (!url)
        return -1;
    if (format && strcmp(format, "ept") == 0)
        return ept_read(client, url, (int)json_integer_value(json_object_get(item, "epsg")), bbox,
                        max_spacing_m, out, out_len, bad_file);
    if (format && (strcmp(format, "laz") == 0 || strcmp(format, "las") == 0))
        return laz_file_read(ctx, client, url,
                             (uint64_t)json_integer_value(json_object_get(item, "size")),
                             format[2] == 'z' ? ".laz" : ".las", bbox, out, out_len, bad_file);
    return copc_read_ranges(client, url, bbox, max_spacing_m, out, out_len, bad_file);
}
