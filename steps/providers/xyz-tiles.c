// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Terrain published as files on a regular grid of tiles, zipped "x y z" text or
// GeoTIFF, as several German states do.

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#include "v3/cached_compute.h"
#include "v3/fetch.h"
#include "v3/hash.h"
#include "v3/store.h"

#include "drivers.h"
#include "raster.h"
#include "upstream.h"
#include "whole-file.h"

// ---------------------------------------------------------------------------
// Decoding
// ---------------------------------------------------------------------------

static uint32_t le16(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t* p) {
    return le16(p) | le16(p + 2) << 16;
}

// Does the directory entry at `e` name a file that ends in `suffix`?
static bool entry_ends_with(const uint8_t* e, size_t room, const char* suffix) {
    enum { ENTRY_LEN = 46 };
    const size_t name = le16(e + 28), want = strlen(suffix);
    if (name < want || name > room - ENTRY_LEN)
        return false;
    for (size_t i = 0; i < want; i++)
        if (tolower(e[ENTRY_LEN + name - want + i]) != suffix[i])
            return false;
    return true;
}

size_t zip_directory(const uint8_t* zip, size_t len, uint32_t* at, uint32_t* size) {
    enum { END_LEN = 22, MAX_COMMENT = 65535 };
    if (!zip || len < END_LEN)
        return 0;
    size_t end = len - END_LEN;
    const size_t stop = end > MAX_COMMENT ? end - MAX_COMMENT : 0;
    while (le32(zip + end) != 0x06054b50) {
        if (end == stop)
            return 0;
        end--;
    }
    *size = le32(zip + end + 12);
    *at = le32(zip + end + 16);
    return end;
}

bool zip_find_entry(const uint8_t* dir, size_t len, const char* suffix, zip_entry_t* out) {
    enum { ENTRY_LEN = 46 };
    size_t entry = 0;
    for (;;) {
        if (entry > len || len - entry < ENTRY_LEN || le32(dir + entry) != 0x02014b50)
            return false;
        if (entry_ends_with(dir + entry, len - entry, suffix))
            break;
        entry += ENTRY_LEN + le16(dir + entry + 28) + le16(dir + entry + 30) +
                 le16(dir + entry + 32); // name, extra field, comment
    }
    *out = (zip_entry_t){.method = le16(dir + entry + 10),
                         .packed = le32(dir + entry + 20),
                         .size = le32(dir + entry + 24),
                         .local = le32(dir + entry + 42)};
    return true;
}

char* zip_read_file(const uint8_t* zip, size_t len, const char* suffix, size_t max_len,
                    size_t* out_len) {
    enum { LOCAL_LEN = 30 };
    // The sizes in front of the data may be blank; the directory has them.
    uint32_t dir = 0, dir_len = 0;
    zip_entry_t e;
    if (zip_directory(zip, len, &dir, &dir_len) == 0 || dir > len ||
        !zip_find_entry(zip + dir, len - dir, suffix, &e))
        return NULL;
    const size_t packed = e.packed, size = e.size, local = e.local;
    if (local > len || len - local < LOCAL_LEN || le32(zip + local) != 0x04034b50)
        return NULL;
    const size_t data = local + LOCAL_LEN + le16(zip + local + 26) + le16(zip + local + 28);
    if (data > len || packed > len - data || size > max_len || size > UINT32_MAX - 1)
        return NULL;

    char* out = malloc(size + 1);
    if (!out)
        return NULL;
    bool ok = false;
    if (e.method == ZIP_STORED && packed == size) {
        memcpy(out, zip + data, size);
        ok = true;
    } else if (e.method == ZIP_DEFLATED) {
        z_stream z = {.next_in = (z_const Bytef*)(uintptr_t)(zip + data),
                      .avail_in = (uInt)packed,
                      .next_out = (Bytef*)out,
                      .avail_out = (uInt)size};
        if (inflateInit2(&z, -MAX_WBITS) == Z_OK) {
            ok = inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == size;
            inflateEnd(&z);
        }
    }
    if (!ok) {
        free(out);
        return NULL;
    }
    out[size] = '\0';
    *out_len = size;
    return out;
}

// A decimal number. The files hold millions of plain "123.45"; strtod would
// take most of the run time and depend on the locale.
static bool read_number(const char** at, const char* end, double* out) {
    const char* s = *at;
    while (s < end && (*s == ' ' || *s == '\t' || *s == ',' || *s == ';'))
        s++;
    const bool negative = s < end && *s == '-';
    if (negative)
        s++;
    double v = 0, unit = 1;
    int digits = 0;
    for (; s < end && *s >= '0' && *s <= '9'; s++, digits++)
        v = v * 10 + (*s - '0');
    if (s < end && *s == '.')
        for (s++; s < end && *s >= '0' && *s <= '9'; s++, digits++) {
            v = v * 10 + (*s - '0');
            unit *= 10;
        }
    *at = s;
    *out = (negative ? -v : v) / unit;
    return digits > 0;
}

size_t xyz_to_grid(const char* text, size_t len, double x0, double y0, double cell_m, int n,
                   float* out) {
    for (size_t i = 0; i < (size_t)n * (size_t)n; i++)
        out[i] = PROVIDER_NO_DATA_M;
    size_t points = 0;
    const char* end = text + len;
    for (const char* s = text; s < end;) {
        double x, y, z;
        if (read_number(&s, end, &x) && read_number(&s, end, &y) && read_number(&s, end, &z)) {
            const double c = floor((x - x0) / cell_m);
            const double r = floor((y - y0) / cell_m);
            if (c >= 0 && c < n && r >= 0 && r < n) {
                out[(size_t)(n - 1 - (int)r) * (size_t)n + (size_t)c] = (float)z;
                points++; // also where the file says "no height", often -9999
            }
        }
        const char* nl = memchr(s, '\n', (size_t)(end - s));
        s = nl ? nl + 1 : end;
    }
    raster_normalise_no_data(out, (size_t)n * (size_t)n);
    return points;
}

float grid_sample(const float* z, double x0, double y0, double cell_m, int n, double x, double y) {
    // In cells, between the four nearest cell centres.
    const double c = (x - x0) / cell_m - 0.5;
    const double r = n - 0.5 - (y - y0) / cell_m;
    const double c0 = floor(c), r0 = floor(r);
    double sum = 0, weight = 0;
    for (int k = 0; k < 4; k++) {
        const double cc = c0 + (k & 1), rr = r0 + (k >> 1);
        if (cc < 0 || rr < 0 || cc >= n || rr >= n)
            continue;
        const float v = z[(size_t)rr * (size_t)n + (size_t)cc];
        const double w = (1 - fabs(c - cc)) * (1 - fabs(r - rr));
        if (v == PROVIDER_NO_DATA_M || w <= 0)
            continue;
        sum += w * v;
        weight += w;
    }
    return weight > 0 ? (float)(sum / weight) : PROVIDER_NO_DATA_M;
}

// ---------------------------------------------------------------------------
// Driver
// ---------------------------------------------------------------------------

enum { MAX_TILES = 16, MAX_CELLS = 8192 };

typedef struct tile_job {
    fetch_client_t* client;
    store_t* store;
    intent_map_t* im;
    char url[512];
    double x0, y0, cell_m;
    int n;
    int first_year; // 0: `url` is the address, else a pattern with {year}
    // result
    pthread_t thread;
    bool started;
    bool missing;  // the agency has no such tile
    bool bad_file; // not a grid
    int rc;
    uint32_t http_status;
    hash_t grid;
} tile_job_t;

static bool is_tiff(const uint8_t* b, size_t len) {
    return len >= 4 && (memcmp(b, "II*\0", 4) == 0 || memcmp(b, "MM\0*", 4) == 0);
}

// compute_fn_t: runs on a cache miss.
static int build_grid(void* vjob, uint8_t** out, size_t* out_len) {
    tile_job_t* job = vjob;
    // Now and then a server of a group refuses a file that the others have: ask
    // again, twice at most.
    fetch_response_t resp;
    int got = fetch_get(job->client, job->url, &resp);
    for (int again = 0; got != 0 && resp.status_code == 403 && again < 2; again++) {
        free(resp.body);
        nanosleep(&(struct timespec){.tv_nsec = 300 * 1000 * 1000}, NULL);
        got = fetch_get(job->client, job->url, &resp);
    }
    job->http_status = resp.status_code;
    if (got != 0) {
        free(resp.body);
        job->missing = resp.status_code == 404;
        return -1;
    }
    const size_t cells = (size_t)job->n * (size_t)job->n;
    size_t len = 0;
    // No line of such a file is near 100 characters long.
    float* z = NULL;
    size_t points = 0;
    if (is_tiff(resp.body, resp.body_len)) {
        char why[160];
        z = geotiff_decode_f32(resp.body, resp.body_len, job->n, job->n, why, sizeof(why));
        if (z) {
            raster_normalise_no_data(z, cells);
            points = cells;
        }
    } else {
        char* text = zip_read_file(resp.body, resp.body_len, "", cells * 100, &len);
        z = text ? malloc(cells * sizeof(float)) : NULL;
        points = z ? xyz_to_grid(text, len, job->x0, job->y0, job->cell_m, job->n, z) : 0;
        free(text);
    }
    free(resp.body);
    if (points == 0) {
        free(z);
        job->bad_file = true;
        return -1;
    }
    *out = (uint8_t*)z;
    *out_len = cells * sizeof(float);
    return 0;
}

static void* run_job(void* vjob) {
    tile_job_t* job = vjob;
    if (job->first_year > 0) {
        char url[sizeof(job->url)];
        uint64_t size;
        job->rc =
            dated_tile_find(job->client, job->url, lround(job->x0 / 1000), lround(job->y0 / 1000),
                            job->first_year, url, sizeof(url), &size, &job->http_status);
        job->missing = job->rc != 0 && job->http_status == 404;
        if (job->rc != 0)
            return NULL;
        memcpy(job->url, url, sizeof(url));
    }
    char key[640];
    snprintf(key, sizeof(key), "%s#%d#%g", job->url, job->n, job->cell_m);
    const hash_t identity = hash_namespaced("xyz-grid-2", key, strlen(key));
    job->rc = cached_compute(job->im, job->store, &identity, build_grid, job, &job->grid);
    return NULL;
}

bool tile_url(const char* pattern, long x, long y, char* out, size_t out_len) {
    size_t o = 0;
    for (const char* s = pattern; *s;) {
        const bool is_x = strncmp(s, "{x}", 3) == 0;
        if (is_x || strncmp(s, "{y}", 3) == 0) {
            const int w = snprintf(out + o, out_len - o, "%ld", is_x ? x : y);
            if (w < 0 || (size_t)w >= out_len - o)
                return false;
            o += (size_t)w;
            s += 3;
        } else {
            if (o + 1 >= out_len)
                return false;
            out[o++] = *s++;
        }
    }
    out[o] = '\0';
    return true;
}

// Copy the part of the output that lies on this tile.
static void sample_tile(const tile_job_t* job, const float* grid, const double bbox[4], int size_px,
                        float* out) {
    const double side = job->n * job->cell_m;
    for (int r = 0; r < size_px; r++) {
        const double y = bbox[3] - (bbox[3] - bbox[1]) * (r + 0.5) / size_px;
        if (y < job->y0 || y >= job->y0 + side)
            continue;
        for (int c = 0; c < size_px; c++) {
            const double x = bbox[0] + (bbox[2] - bbox[0]) * (c + 0.5) / size_px;
            if (x >= job->x0 && x < job->x0 + side)
                out[(size_t)r * (size_t)size_px + (size_t)c] =
                    grid_sample(grid, job->x0, job->y0, job->cell_m, job->n, x, y);
        }
    }
}

int driver_xyz_tiles(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                     const double bbox[4], int size_px, const char* layer, float** out) {
    (void)layer;
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    const long tx0 = (long)floor(bbox[0] / src->tile_m), tx1 = (long)floor(bbox[2] / src->tile_m);
    const long ty0 = (long)floor(bbox[1] / src->tile_m), ty1 = (long)floor(bbox[3] / src->tile_m);
    const int n = (int)lround(src->tile_m / src->cell_m);
    const size_t n_tiles = (size_t)(tx1 - tx0 + 1) * (size_t)(ty1 - ty0 + 1);
    if (n < 1 || n > MAX_CELLS || n_tiles > MAX_TILES)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: the area needs %zu tiles, at most %d",
                         src->label, n_tiles, MAX_TILES);

    const size_t cells = (size_t)size_px * (size_t)size_px;
    tile_job_t* jobs = calloc(n_tiles, sizeof(*jobs));
    float* z = malloc(cells * sizeof(float));
    if (!jobs || !z) {
        free(jobs);
        free(z);
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    for (size_t i = 0; i < cells; i++)
        z[i] = PROVIDER_NO_DATA_M;

    store_t* store = step_runner_store(ctx);
    size_t k = 0;
    int rc = 0;
    for (long ty = ty0; ty <= ty1; ty++) {
        for (long tx = tx0; tx <= tx1; tx++, k++) {
            tile_job_t* job = &jobs[k];
            job->client = client;
            job->store = store;
            job->im = step_runner_intent_map(ctx);
            job->x0 = (double)tx * src->tile_m;
            job->y0 = (double)ty * src->tile_m;
            job->cell_m = src->cell_m;
            job->n = n;
            job->first_year = src->first_year;
            if (src->first_year > 0)
                snprintf(job->url, sizeof(job->url), "%s", src->url);
            else if (!tile_url(src->url, lround(job->x0 / 1000), lround(job->y0 / 1000), job->url,
                               sizeof(job->url)))
                rc = step_fail(ctx, V3_ERR_INTERNAL, "bad tile URL %s", src->url);
        }
    }
    // The files are large and the services slow: download side by side.
    for (k = 0; rc == 0 && k < n_tiles; k++) {
        jobs[k].started = pthread_create(&jobs[k].thread, NULL, run_job, &jobs[k]) == 0;
        if (!jobs[k].started)
            run_job(&jobs[k]);
    }
    for (k = 0; k < n_tiles; k++)
        if (jobs[k].started)
            pthread_join(jobs[k].thread, NULL);

    for (k = 0; rc == 0 && k < n_tiles; k++) {
        const tile_job_t* job = &jobs[k];
        if (job->missing)
            continue;
        store_handle_t h;
        if (job->bad_file) {
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                           "%s: %s is neither a zipped xyz grid nor a GeoTIFF", src->label,
                           job->url);
        } else if (job->rc != 0) {
            rc = step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s: download of %s failed (HTTP %u)",
                           src->label, job->url, job->http_status);
        } else if (store_lookup(store, &job->grid, &h) != 0) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "cached terrain tile vanished from the store");
        } else {
            sample_tile(job, (const float*)(const void*)h.bytes, bbox, size_px, z);
            store_release(store, &h);
        }
    }
    free(jobs);
    if (rc != 0) {
        free(z);
        return -1;
    }
    return finish_elevation(ctx, p, src, size_px, z, out);
}
