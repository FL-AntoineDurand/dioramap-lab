// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_JP2_TILES_H
#define V3_STEPS_PROVIDER_JP2_TILES_H

// Partial reads of JPEG 2000 files made of independent tiles.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct jp2_head {
    size_t start; // of the codestream in the file
    size_t len;   // of its main header; the first tile follows
    uint32_t width, height;
    uint32_t tile_w, tile_h;
    uint32_t bands;
} jp2_head_t;

// Read the main header from the first bytes of a file. Returns -1 when it is not
// a JPEG 2000 file of 8-bit bands whose tiles start in the top left corner, or when
// the header does not fit in `len`.
int jp2_read_head(const uint8_t* bytes, size_t len, jp2_head_t* out);

// Number and length of the tile that starts with these 12 bytes. False when they
// do not start a tile, or when the tile comes in several parts.
bool jp2_read_tile_mark(const uint8_t bytes[12], uint32_t* tile, uint32_t* len);

// Decode one tile. `head` are the bytes of the main header, `data` those of the
// tile. Returns malloc'ed pixels, bands interleaved, first row first.
uint8_t* jp2_decode_tile(const jp2_head_t* h, const uint8_t* head, uint32_t tile,
                         const uint8_t* data, size_t data_len, int* out_w, int* out_h);

#endif
