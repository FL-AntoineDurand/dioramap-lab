// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_UPSTREAM_H
#define V3_STEPS_PROVIDER_UPSTREAM_H

// What every request to an upstream data service shares: the process-wide
// HTTP client and the checks on response bodies.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"
#include "v3/step.h"

// Created on first use. NULL only when out of memory.
fetch_client_t* upstream_client(void);

// Release the client on process teardown. Idempotent.
void upstream_shutdown(void);

// Download `url` into the store, or find it there. The steps for the two
// pictures of a scene run side by side: the second one waits here for the file the
// first one is downloading, and then finds it.
int upstream_fetch_once(step_context_t* ctx, const char* url, hash_t* blob);

// Fail the step with UPSTREAM_FORMAT when a 2xx response body is not what
// was asked for (e.g. a WMS answers HTTP 200 + an XML ServiceException
// instead of a JPEG). Puts the URL, size and a printable excerpt of the
// body into the failure detail. Always returns -1.
int upstream_fail_bad_body(step_context_t* ctx, const char* what, const char* url,
                           const uint8_t* body, size_t len, const char* expected);

// True when the buffer starts with a JPEG SOI marker.
static inline bool upstream_is_jpeg(const uint8_t* b, size_t n) {
    return n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF;
}

// True when the buffer's first non-whitespace byte is '{'.
static inline bool upstream_is_json_object(const uint8_t* b, size_t n) {
    size_t i = 0;
    while (i < n && (b[i] == ' ' || b[i] == '\n' || b[i] == '\r' || b[i] == '\t'))
        i++;
    return i < n && b[i] == '{';
}

#endif
