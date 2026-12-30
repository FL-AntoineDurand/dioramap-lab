// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs published as JPEG 2000 files of 200 MB and more, one per square
// tile of a regular grid. Inside, such a file is made of small tiles that can be
// decoded alone, but nothing lists where they start: each one gives its length,
// so the driver steps from one to the next, once per file, and keeps the list.

#define _POSIX_C_SOURCE 200809L

#include "jp2-tiles.h"

#include <math.h>
#include <openjpeg.h>
#include <stdlib.h>
#include <string.h>

#include "v3/cached_compute.h"
#include "v3/fetch.h"
#include "v3/hash.h"
#include "v3/store.h"

#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"
#include "whole-file.h"

// ---------------------------------------------------------------------------
// File format
// ---------------------------------------------------------------------------

enum { SOC = 0xff4f, SIZ = 0xff51, SOT = 0xff90, EOC = 0xffd9, MARK_LEN = 12, SIZ_LEN = 38 };

static uint32_t be16(const uint8_t* p) {
    return (uint32_t)p[0] << 8 | p[1];
}

static uint32_t be32(const uint8_t* p) {
    return be16(p) << 16 | be16(p + 2);
}

static void put_be32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (24 - 8 * i));
}

int jp2_read_head(const uint8_t* b, size_t len, jp2_head_t* out) {
    memset(out, 0, sizeof(*out));
    // Boxes, up to the one with the codestream. A bare codestream has none.
    size_t o = 0;
    if (len >= 2 && be16(b) != SOC) {
        for (;;) {
            if (len - o < 16)
                return -1;
            const uint32_t size = be32(b + o);
            if (memcmp(b + o + 4, "jp2c", 4) == 0) {
                o += size == 1 ? 16 : 8;
                break;
            }
            if (size < 8 || size > len - o)
                return -1;
            o += size;
        }
    }
    out->start = o;
    if (len - o < 4 || be16(b + o) != SOC || be16(b + o + 2) != SIZ)
        return -1;
    for (size_t m = o + 2;;) {
        if (len - m < 4)
            return -1;
        const uint32_t mark = be16(b + m);
        if (mark == SOT) {
            out->len = m - o;
            break;
        }
        const size_t size = 2 + (size_t)be16(b + m + 2);
        if (mark < 0xff00 || size < 4 || size > len - m)
            return -1;
        if (mark == SIZ) {
            if (size < 2 + SIZ_LEN)
                return -1;
            const uint8_t* s = b + m + 6; // after the marker, the length and the profile
            out->width = be32(s);
            out->height = be32(s + 4);
            out->tile_w = be32(s + 16);
            out->tile_h = be32(s + 20);
            out->bands = be16(s + 32);
            // An image or tiles that do not start at 0.
            if ((be32(s + 8) | be32(s + 12) | be32(s + 24) | be32(s + 28)) != 0 ||
                size != 2 + SIZ_LEN + 3 * (size_t)out->bands)
                return -1;
            for (uint32_t k = 0; k < out->bands; k++)
                if (s[34 + 3 * k] != 7 || s[35 + 3 * k] != 1 || s[36 + 3 * k] != 1)
                    return -1; // 8 bits, not signed, full size
        }
        m += size;
    }
    enum { MAX_SIDE = 1 << 20, MAX_TILE_SIDE = 4096, MAX_BANDS = 8 };
    return out->width > 0 && out->width <= MAX_SIDE && out->height > 0 && out->height <= MAX_SIDE &&
                   out->tile_w > 0 && out->tile_w <= MAX_TILE_SIDE && out->tile_h > 0 &&
                   out->tile_h <= MAX_TILE_SIDE && out->bands > 0 && out->bands <= MAX_BANDS
               ? 0
               : -1;
}

bool jp2_read_tile_mark(const uint8_t b[12], uint32_t* tile, uint32_t* len) {
    *tile = be16(b + 4);
    *len = be32(b + 6);
    return be16(b) == SOT && be16(b + 2) == 10 && b[10] == 0 && b[11] <= 1 && *len > MARK_LEN;
}

// ---------------------------------------------------------------------------
// Decoding one tile: OpenJPEG gets a file that holds only this tile
// ---------------------------------------------------------------------------

typedef struct memory {
    const uint8_t* bytes;
    size_t len, at;
} memory_t;

static OPJ_SIZE_T memory_read(void* to, OPJ_SIZE_T n, void* vm) {
    memory_t* m = vm;
    if (m->at >= m->len)
        return (OPJ_SIZE_T)-1;
    if (n > m->len - m->at)
        n = m->len - m->at;
    memcpy(to, m->bytes + m->at, n);
    m->at += n;
    return n;
}

static OPJ_OFF_T memory_skip(OPJ_OFF_T n, void* vm) {
    memory_t* m = vm;
    if (n < 0 || (uint64_t)n > m->len - m->at)
        return -1;
    m->at += (size_t)n;
    return n;
}

static OPJ_BOOL memory_seek(OPJ_OFF_T to, void* vm) {
    memory_t* m = vm;
    if (to < 0 || (uint64_t)to > m->len)
        return OPJ_FALSE;
    m->at = (size_t)to;
    return OPJ_TRUE;
}

static opj_image_t* decode(const uint8_t* bytes, size_t len) {
    memory_t m = {bytes, len, 0};
    opj_stream_t* stream = opj_stream_default_create(OPJ_TRUE);
    opj_codec_t* codec = opj_create_decompress(OPJ_CODEC_J2K);
    opj_image_t* image = NULL;
    opj_dparameters_t params;
    opj_set_default_decoder_parameters(&params);
    bool ok = false;
    if (stream && codec) {
        opj_stream_set_user_data(stream, &m, NULL);
        opj_stream_set_user_data_length(stream, len);
        opj_stream_set_read_function(stream, memory_read);
        opj_stream_set_skip_function(stream, memory_skip);
        opj_stream_set_seek_function(stream, memory_seek);
        ok = opj_setup_decoder(codec, &params) && opj_read_header(stream, codec, &image) &&
             opj_decode(codec, stream, image);
    }
    if (codec)
        opj_destroy_codec(codec);
    if (stream)
        opj_stream_destroy(stream);
    if (!ok && image) {
        opj_image_destroy(image);
        image = NULL;
    }
    return image;
}

uint8_t* jp2_decode_tile(const jp2_head_t* h, const uint8_t* head, uint32_t tile,
                         const uint8_t* data, size_t data_len, int* out_w, int* out_h) {
    const uint32_t across = (h->width + h->tile_w - 1) / h->tile_w;
    const uint32_t down = (h->height + h->tile_h - 1) / h->tile_h;
    if (tile / across >= down || data_len <= MARK_LEN)
        return NULL;
    const uint32_t x0 = tile % across * h->tile_w, y0 = tile / across * h->tile_h;
    const uint32_t x1 = x0 + h->tile_w < h->width ? x0 + h->tile_w : h->width;
    const uint32_t y1 = y0 + h->tile_h < h->height ? y0 + h->tile_h : h->height;

    uint8_t* file = malloc(h->len + data_len + 2);
    if (!file)
        return NULL;
    memcpy(file, head, h->len);
    memcpy(file + h->len, data, data_len);
    // The tile keeps its place, which decides how it was cut into blocks. The
    // image shrinks around it.
    uint8_t* siz = file + 8; // after SOC, the marker, its length and the profile
    put_be32(siz, x1);
    put_be32(siz + 4, y1);
    put_be32(siz + 8, x0);
    put_be32(siz + 12, y0);
    put_be32(siz + 24, x0);
    put_be32(siz + 28, y0);
    file[h->len + 4] = file[h->len + 5] = 0; // now tile number 0
    file[h->len + data_len] = EOC >> 8;
    file[h->len + data_len + 1] = EOC & 0xff;
    opj_image_t* image = decode(file, h->len + data_len + 2);
    free(file);
    if (!image)
        return NULL;

    const size_t w = x1 - x0, n = w * (y1 - y0);
    uint8_t* px = image->numcomps == h->bands ? malloc(n * h->bands) : NULL;
    for (uint32_t k = 0; px && k < h->bands; k++) {
        const opj_image_comp_t* c = &image->comps[k];
        if (!c->data || c->w != w || (size_t)c->w * c->h != n) {
            free(px);
            px = NULL;
            break;
        }
        for (size_t i = 0; i < n; i++) {
            const int v = c->data[i];
            px[i * h->bands + k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
    opj_image_destroy(image);
    *out_w = (int)w;
    *out_h = (int)(y1 - y0);
    return px;
}

// ---------------------------------------------------------------------------
// List of the tiles of a file
// ---------------------------------------------------------------------------

enum { HEAD_ROOM = 64 << 10, MAX_TILES = 4096 };

typedef struct tile_place {
    uint64_t at;
    uint64_t len; // 0: not in the file
} tile_place_t;

// Stored as this, the bytes of the main header, then one tile_place_t per tile.
typedef struct index_head {
    jp2_head_t head;
    uint64_t n_tiles;
} index_head_t;

typedef struct index_job {
    fetch_client_t* client;
    const char* url;
    uint64_t size;
    bool bad_file;
} index_job_t;

static int read_bytes(fetch_client_t* client, fetch_range_session_t* s, const char* url,
                      uint64_t at, size_t len, uint8_t** out) {
    fetch_response_t resp;
    if (fetch_get_range(client, s, url, at, len, &resp) != 0 || resp.body_len != len) {
        free(resp.body);
        return -1;
    }
    *out = resp.body;
    return 0;
}

// compute_fn_t: runs on a cache miss.
static int build_index(void* vjob, uint8_t** out, size_t* out_len) {
    index_job_t* job = vjob;
    fetch_range_session_t* session = fetch_range_session_new();
    const size_t room = job->size < HEAD_ROOM ? (size_t)job->size : HEAD_ROOM;
    uint8_t* first = NULL;
    uint8_t* index = NULL;
    index_head_t ih = {0};
    int rc = read_bytes(job->client, session, job->url, 0, room, &first);
    if (rc == 0) {
        if (jp2_read_head(first, room, &ih.head) == 0)
            ih.n_tiles = (uint64_t)((ih.head.width + ih.head.tile_w - 1) / ih.head.tile_w) *
                         ((ih.head.height + ih.head.tile_h - 1) / ih.head.tile_h);
        job->bad_file = ih.n_tiles == 0 || ih.n_tiles > MAX_TILES;
    }
    const size_t places_at = sizeof(ih) + ih.head.len;
    if (rc == 0 && !job->bad_file)
        index = calloc(1, places_at + (size_t)ih.n_tiles * sizeof(tile_place_t));
    if (index) {
        memcpy(index, &ih, sizeof(ih));
        memcpy(index + sizeof(ih), first + ih.head.start, ih.head.len);
        uint64_t at = ih.head.start + ih.head.len;
        for (uint64_t k = 0; rc == 0 && k < ih.n_tiles && at + MARK_LEN < job->size; k++) {
            uint8_t* b = NULL;
            uint32_t tile, len;
            rc = read_bytes(job->client, session, job->url, at, MARK_LEN, &b);
            if (rc == 0 && be16(b) == EOC) {
                free(b);
                break;
            }
            if (rc == 0 && (!jp2_read_tile_mark(b, &tile, &len) || tile >= ih.n_tiles ||
                            len > job->size - at)) {
                job->bad_file = true;
                rc = -1;
            }
            free(b);
            if (rc == 0) {
                const tile_place_t place = {at, len};
                memcpy(index + places_at + tile * sizeof(place), &place, sizeof(place));
                at += len;
            }
        }
    }
    free(first);
    fetch_range_session_free(session);
    if (rc != 0 || !index) {
        free(index);
        return -1;
    }
    *out = index;
    *out_len = places_at + (size_t)ih.n_tiles * sizeof(tile_place_t);
    return 0;
}

// ---------------------------------------------------------------------------
// Driver
// ---------------------------------------------------------------------------

enum { MAX_WINDOW = 6000, JPEG_QUALITY = 90 };

// The part of the photograph under the scene, in pixels counted from the origin
// of the CRS: columns to the east, rows to the south.
typedef struct window {
    long c0, r0;
    int w, h;
    uint8_t* rgb;
    size_t filled;
} window_t;

static void copy_tile(window_t* win, const uint8_t* px, long c0, long r0, int w, int h,
                      uint32_t bands, const int pick[3]) {
    for (int r = 0; r < h; r++) {
        const long wr = r0 + r - win->r0;
        if (wr < 0 || wr >= win->h)
            continue;
        for (int c = 0; c < w; c++) {
            const long wc = c0 + c - win->c0;
            if (wc < 0 || wc >= win->w)
                continue;
            const uint8_t* from = px + ((size_t)r * (size_t)w + (size_t)c) * bands;
            uint8_t* to = win->rgb + ((size_t)wr * (size_t)win->w + (size_t)wc) * 3;
            for (int k = 0; k < 3; k++)
                to[k] = from[pick[k]];
            win->filled++;
        }
    }
}

// Read the tiles of one file that show the window. `c0`, `r0`: its first pixel.
static int read_sheet(step_context_t* ctx, const provider_image_t* src, const char* url,
                      uint64_t size, long c0, long r0, const int pick[3], window_t* win) {
    fetch_client_t* client = upstream_client();
    char key[640];
    snprintf(key, sizeof(key), "%s#%llu", url, (unsigned long long)size);
    const hash_t identity = hash_namespaced("jp2-index-1", key, strlen(key));
    index_job_t job = {.client = client, .url = url, .size = size};
    hash_t index;
    store_t* store = step_runner_store(ctx);
    if (cached_compute(step_runner_intent_map(ctx), store, &identity, build_index, &job, &index) !=
        0)
        return step_fail(ctx, job.bad_file ? V3_ERR_UPSTREAM_FORMAT : V3_ERR_UPSTREAM_HTTP,
                         job.bad_file ? "%s: %s is not a JPEG 2000 file made of tiles"
                                      : "%s: reading %s failed",
                         src->label, url);
    store_handle_t sh;
    if (store_lookup(store, &index, &sh) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cached list of tiles vanished from the store");
    index_head_t ih;
    memcpy(&ih, sh.bytes, sizeof(ih));
    const uint8_t* head = sh.bytes + sizeof(ih);
    const jp2_head_t* h = &ih.head;
    fetch_range_session_t* session = fetch_range_session_new();
    const uint32_t across = (h->width + h->tile_w - 1) / h->tile_w;
    int rc = 0;
    for (int k = 0; rc == 0 && k < 3; k++)
        if ((uint32_t)pick[k] >= h->bands)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: %s has %u bands", src->label, url,
                           h->bands);
    for (uint32_t k = 0; rc == 0 && k < ih.n_tiles; k++) {
        const long tc = c0 + (long)(k % across * h->tile_w);
        const long tr = r0 + (long)(k / across * h->tile_h);
        if (tc >= win->c0 + win->w || tc + (long)h->tile_w <= win->c0 || tr >= win->r0 + win->h ||
            tr + (long)h->tile_h <= win->r0)
            continue;
        tile_place_t place;
        memcpy(&place, head + h->len + k * sizeof(place), sizeof(place));
        if (place.len == 0)
            continue;
        uint8_t* data = NULL;
        if (read_bytes(client, session, url, place.at, (size_t)place.len, &data) != 0) {
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: reading %s failed", src->label, url);
            break;
        }
        int w, ht;
        uint8_t* px = jp2_decode_tile(h, head, k, data, (size_t)place.len, &w, &ht);
        free(data);
        if (px)
            copy_tile(win, px, tc, tr, w, ht, h->bands, pick);
        else
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: tile %u of %s is damaged", src->label,
                           k, url);
        free(px);
    }
    fetch_range_session_free(session);
    store_release(store, &sh);
    return rc;
}

// The window, resampled (bilinear) to the bbox.
static uint8_t* resample(const window_t* win, const double bbox[4], double cell_m, int size_px) {
    uint8_t* out = malloc((size_t)size_px * (size_t)size_px * 3);
    if (!out)
        return NULL;
    for (int r = 0; r < size_px; r++) {
        const double y = bbox[3] - (r + 0.5) * (bbox[3] - bbox[1]) / size_px;
        const double fr = fmin(fmax(-y / cell_m - 0.5 - (double)win->r0, 0), win->h - 1.001);
        for (int c = 0; c < size_px; c++) {
            const double x = bbox[0] + (c + 0.5) * (bbox[2] - bbox[0]) / size_px;
            const double fc = fmin(fmax(x / cell_m - 0.5 - (double)win->c0, 0), win->w - 1.001);
            const size_t ir = (size_t)fr, ic = (size_t)fc, row = (size_t)win->w * 3;
            const double tr = fr - (double)ir, tc = fc - (double)ic;
            const uint8_t* q = win->rgb + ir * row + ic * 3;
            for (int k = 0; k < 3; k++) {
                const double v = (1 - tr) * ((1 - tc) * q[k] + tc * q[k + 3]) +
                                 tr * ((1 - tc) * q[row + (size_t)k] + tc * q[row + 3 + (size_t)k]);
                out[((size_t)r * (size_t)size_px + (size_t)c) * 3 + (size_t)k] = (uint8_t)(v + 0.5);
            }
        }
    }
    return out;
}

int driver_jp2_tiles(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const double bbox[4], int size_px, const char* layer, uint8_t** out,
                     size_t* out_len) {
    if (!upstream_client())
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    int pick[3];
    if (sscanf(layer ? layer : src->layer, "%d,%d,%d", &pick[0], &pick[1], &pick[2]) != 3 ||
        pick[0] < 1 || pick[1] < 1 || pick[2] < 1)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: bands are given as \"4,1,2\"", src->label);
    for (int k = 0; k < 3; k++)
        pick[k]--;
    const double cell = src->cell_m;
    window_t win = {.c0 = (long)floor(bbox[0] / cell) - 1, .r0 = (long)floor(-bbox[3] / cell) - 1};
    const long w = (long)ceil(bbox[2] / cell) + 1 - win.c0,
               h = (long)ceil(-bbox[1] / cell) + 1 - win.r0;
    if (w > MAX_WINDOW || h > MAX_WINDOW || w < 2 || h < 2)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: the area is %ld by %ld pixels, at most %d",
                         src->label, w, h, MAX_WINDOW);
    win.w = (int)w;
    win.h = (int)h;
    win.rgb = malloc((size_t)w * (size_t)h * 3);
    if (!win.rgb)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    memset(win.rgb, 255, (size_t)w * (size_t)h * 3); // white where there is no photograph

    int rc = 0;
    for (long ty = (long)floor(bbox[1] / src->tile_m); rc == 0 && ty * src->tile_m < bbox[3];
         ty++) {
        for (long tx = (long)floor(bbox[0] / src->tile_m); rc == 0 && tx * src->tile_m < bbox[2];
             tx++) {
            char url[512];
            uint64_t size = 0;
            uint32_t status = 0;
            const long x = lround((double)tx * src->tile_m / 1000);
            const long y = lround((double)ty * src->tile_m / 1000);
            if (dated_tile_find(upstream_client(), src->url, x, y, src->first_year, url,
                                sizeof(url), &size, &status) != 0) {
                if (status != 404)
                    rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: %s does not answer (HTTP %u)",
                                   src->label, url, status);
                continue;
            }
            rc = read_sheet(ctx, src, url, size, lround((double)tx * src->tile_m / cell),
                            lround(-(double)(ty + 1) * src->tile_m / cell), pick, &win);
        }
    }
    if (rc == 0 && win.filled == 0)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s has no picture here", src->label);
    uint8_t* rgb = rc == 0 ? resample(&win, bbox, cell, size_px) : NULL;
    free(win.rgb);
    if (rc != 0)
        return -1;
    if (!rgb || jpeg_encode_rgb(rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the picture");
    free(rgb);
    (void)p;
    return rc;
}
