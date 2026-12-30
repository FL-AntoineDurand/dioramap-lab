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

// Address and length of a tile whose name may hold the year of its survey: in
// `pattern`, {x} and {y} are as for tile_url, and {year} is tried from this year
// back to `first_year`. Returns as whole_file_size; `status` 404 means that there
// is no such tile.
int dated_tile_find(fetch_client_t* client, const char* pattern, long x, long y, int first_year,
                    char* url, size_t url_len, uint64_t* size, uint32_t* status);

// Store hash of the unpacked file. `size` is the length whole_file_size gave: a
// file that the agency replaces gets another cache entry. Returns -1 with
// *bad_file telling a file of another kind from a failed download.
int whole_file_fetch(step_context_t* ctx, fetch_client_t* client, const char* url, uint64_t size,
                     const whole_file_kind_t* kind, hash_t* out, bool* bad_file);

// One deflated file inside a remote zip archive that is too large to download.
typedef struct zip_member {
    uint64_t at;     // where its data starts in the archive
    uint64_t packed; // length there
    uint64_t size;   // length once unpacked
} zip_member_t;

// The first file whose name ends in `suffix`, in lower case. Reads the end of
// the archive only. Returns -1 with *bad_file as above.
int zip_member_find(fetch_client_t* client, const char* url, const char* suffix, zip_member_t* out,
                    bool* bad_file);

// Store hash of its bytes as they are in the archive, still deflated.
int zip_member_fetch(step_context_t* ctx, fetch_client_t* client, const char* url,
                     const zip_member_t* m, hash_t* out);

#endif
