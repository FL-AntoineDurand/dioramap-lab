// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_WHOLE_FILE_H
#define V3_STEPS_PROVIDER_WHOLE_FILE_H

// Large files that have no index and so must be read whole, alone or in a zip
// archive. They are downloaded in pieces over several connections, and kept
// unpacked in the store.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"
#include "v3/hash.h"
#include "v3/step.h"

typedef struct whole_file_kind {
    const char* suffix; // of the file in the archive, lower case
    const char* magic;  // first bytes of the file
    size_t magic_len;
} whole_file_kind_t;

// Length of a remote file, from its first bytes. Returns -1 when there is none;
// `status` is then the HTTP status.
int whole_file_size(fetch_client_t* client, const char* url, uint64_t* size, uint32_t* status);

// Store hash of the unpacked file. `size` is the length whole_file_size gave: a
// file that the agency replaces gets another cache entry. Returns -1 with
// *bad_file telling a file of another kind from a failed download.
int whole_file_fetch(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                     const whole_file_kind_t* kind, hash_t* out, bool* bad_file);

#endif
