// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs published as web map tiles in PMTiles archives.

#define _POSIX_C_SOURCE 200809L

#include "pmtiles.h"

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include <webp/decode.h>

#include "v3/coords.h"

#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"

enum {
    HEADER_LEN = 127,
    // The header and the first directory are in the first 16 KiB of every archive.
    HEAD_LEN = 16 << 10,
    MAX_DIR_LEN = 32 << 20, // unpacked
    MAX_DEPTH = 4,
    MAX_ZOOM = 26,
    MAX_WINDOW = 8192, // pixels
    MAX_TILES = 1024,
    MAX_TILE_LEN = 16 << 20,
    // Neighbours on the map are close in the file: read them together.
    MAX_GAP = 32 << 10,
    MAX_READ = 1 << 20,
    READ_THREADS = 4,
    GZIP = 2,
    PLAIN = 1,
    WEBP = 4,
    JPEG_QUALITY = 92,
    NODES = 33, // of the grid between the two projections, per side
};

// Half the way around the earth in EPSG:3857.
#define MERCATOR_HALF 20037508.342789244

// ---------------------------------------------------------------------------
// Directory
// ---------------------------------------------------------------------------

typedef struct entry {
    uint64_t id, at;
    uint64_t len, run; // run 0: `at` is a directory of the entries from `id` on
} entry_t;

typedef struct directory {
    uint64_t at; // in the file
    entry_t* entries;
    size_t n;
} directory_t;

typedef struct archive {
    cog_read_t read;
    void* user;
    uint64_t size;
    uint64_t root, root_len, leaves, leaves_len, tiles, tiles_len;
    int packing, min_zoom, max_zoom;
    directory_t* dirs; // read so far, the first one first
    size_t n_dirs;
    bool failed; // a download did
} archive_t;

uint64_t pmtiles_tile_id(int zoom, uint32_t x, uint32_t y) {
    uint64_t id = (((uint64_t)1 << (2 * zoom)) - 1) / 3; // the tiles of all lower levels
    for (uint32_t s = zoom > 0 ? (uint32_t)1 << (zoom - 1) : 0; s > 0; s /= 2) {
        const uint32_t rx = (x & s) != 0, ry = (y & s) != 0;
        id += (uint64_t)s * s * ((3 * rx) ^ ry);
        if (ry == 0) {
            if (rx == 1) {
                x = s - 1 - (x & (s - 1));
                y = s - 1 - (y & (s - 1));
            }
            const uint32_t t = x;
            x = y;
            y = t;
        }
        x &= s - 1;
        y &= s - 1;
    }
    return id;
}

static uint64_t le64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 8; i-- > 0;)
        v = v << 8 | p[i];
    return v;
}

static uint8_t* unpack(const uint8_t* bytes, size_t len, size_t* out_len) {
    z_stream z = {.next_in = (Bytef*)(uintptr_t)bytes, .avail_in = (uInt)len};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK)
        return NULL;
    size_t cap = len * 4 + 1024;
    uint8_t* out = NULL;
    int rc = Z_OK;
    while (rc == Z_OK && z.total_out < MAX_DIR_LEN) {
        uint8_t* grown = realloc(out, cap);
        if (!grown)
            break;
        out = grown;
        z.next_out = out + z.total_out;
        z.avail_out = (uInt)(cap - z.total_out);
        rc = inflate(&z, Z_NO_FLUSH);
        cap *= 2;
    }
    *out_len = z.total_out;
    inflateEnd(&z);
    if (rc == Z_STREAM_END)
        return out;
    free(out);
    return NULL;
}

typedef struct cursor {
    const uint8_t *p, *end;
    bool bad;
} cursor_t;

static uint64_t varint(cursor_t* c) {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (c->p == c->end)
            break;
        const uint8_t b = *c->p++;
        v |= (uint64_t)(b & 0x7F) << shift;
        if (b < 0x80)
            return v;
    }
    c->bad = true;
    return 0;
}

static bool parse_directory(const uint8_t* bytes, size_t len, directory_t* d) {
    cursor_t c = {bytes, bytes + len, false};
    const uint64_t n = varint(&c);
    // At least four bytes for each entry.
    if (c.bad || n == 0 || n > len / 4)
        return false;
    d->entries = calloc((size_t)n, sizeof(*d->entries));
    if (!d->entries)
        return false;
    d->n = (size_t)n;
    uint64_t id = 0;
    for (size_t i = 0; i < d->n; i++)
        d->entries[i].id = id += varint(&c);
    for (size_t i = 0; i < d->n; i++)
        d->entries[i].run = varint(&c);
    for (size_t i = 0; i < d->n; i++)
        d->entries[i].len = varint(&c);
    for (size_t i = 0; i < d->n; i++) {
        const uint64_t at = varint(&c);
        // 0: right after the one before.
        if (at > 0)
            d->entries[i].at = at - 1;
        else if (i > 0)
            d->entries[i].at = d->entries[i - 1].at + d->entries[i - 1].len;
        else
            c.bad = true;
    }
    return !c.bad;
}

// The directory at `at`, from memory or from the file. NULL when it is damaged.
static const directory_t* get_directory(archive_t* a, uint64_t at, uint64_t len) {
    for (size_t i = 0; i < a->n_dirs; i++)
        if (a->dirs[i].at == at)
            return &a->dirs[i];
    if (len == 0 || len > MAX_DIR_LEN || at > a->size || len > a->size - at)
        return NULL;
    directory_t* grown = realloc(a->dirs, (a->n_dirs + 1) * sizeof(*grown));
    if (!grown)
        return NULL;
    a->dirs = grown;
    uint8_t* bytes = malloc((size_t)len);
    size_t n = (size_t)len;
    if (!bytes || a->read(a->user, at, n, bytes) != 0) {
        a->failed = bytes != NULL;
        free(bytes);
        return NULL;
    }
    if (a->packing == GZIP) {
        uint8_t* plain = unpack(bytes, n, &n);
        free(bytes);
        bytes = plain;
    }
    directory_t* d = &a->dirs[a->n_dirs];
    *d = (directory_t){.at = at};
    const bool ok = bytes && parse_directory(bytes, n, d);
    free(bytes);
    if (!ok) {
        free(d->entries);
        return NULL;
    }
    a->n_dirs++;
    return d;
}

// Where a tile is in the file. `*len` is 0 when there is none. Returns -1 when a
// directory cannot be read.
static int find_tile(archive_t* a, uint64_t id, uint64_t* at, uint64_t* len) {
    *len = 0;
    uint64_t dir = a->root, dir_len = a->root_len;
    for (int depth = 0; depth < MAX_DEPTH; depth++) {
        const directory_t* d = get_directory(a, dir, dir_len);
        if (!d)
            return -1;
        // The last entry that does not come after the tile.
        size_t lo = 0, hi = d->n;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (d->entries[mid].id <= id)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == 0)
            return 0;
        const entry_t* e = &d->entries[lo - 1];
        const uint64_t area = e->run ? a->tiles_len : a->leaves_len;
        if (e->run && id - e->id >= e->run)
            return 0;
        if (e->at > area || e->len > area - e->at)
            return -1;
        if (e->run) {
            *at = a->tiles + e->at;
            *len = e->len;
            return 0;
        }
        dir = a->leaves + e->at;
        dir_len = e->len;
    }
    return -1;
}

static bool read_header(archive_t* a) {
    uint8_t h[HEADER_LEN];
    if (a->size < HEADER_LEN)
        return false;
    if (a->read(a->user, 0, sizeof(h), h) != 0) {
        a->failed = true;
        return false;
    }
    if (memcmp(h, "PMTiles\3", 8) != 0)
        return false;
    a->root = le64(h + 8);
    a->root_len = le64(h + 16);
    a->leaves = le64(h + 40);
    a->leaves_len = le64(h + 48);
    a->tiles = le64(h + 56);
    a->tiles_len = le64(h + 64);
    a->packing = h[97];
    a->min_zoom = h[100];
    a->max_zoom = h[101];
    return (a->packing == GZIP || a->packing == PLAIN) && h[98] == PLAIN && h[99] == WEBP &&
           a->min_zoom <= a->max_zoom && a->max_zoom <= MAX_ZOOM && a->leaves <= a->size &&
           a->leaves_len <= a->size - a->leaves && a->tiles <= a->size &&
           a->tiles_len <= a->size - a->tiles;
}

// ---------------------------------------------------------------------------
// Tiles
// ---------------------------------------------------------------------------

typedef struct tile {
    uint64_t at;
    size_t len;
    int left, top; // in the window
} tile_t;

static int by_place(const void* a, const void* b) {
    const uint64_t x = ((const tile_t*)a)->at, y = ((const tile_t*)b)->at;
    return (x > y) - (x < y);
}

typedef struct tile_queue {
    archive_t* archive;
    const tile_t* tiles;
    size_t n, next;
    int tile_px;
    cog_window_t* out;
    cog_result_t rc;
    pthread_mutex_t lock;
} tile_queue_t;

// Tiles do not overlap, so threads write to the window side by side.
static bool draw_tile(const tile_queue_t* q, const tile_t* t, const uint8_t* bytes) {
    int w = 0, h = 0;
    if (!WebPGetInfo(bytes, t->len, &w, &h) || w != q->tile_px || h != q->tile_px)
        return false;
    uint8_t* px = WebPDecodeRGBA(bytes, t->len, &w, &h);
    if (!px)
        return false;
    const cog_window_t* o = q->out;
    const int c0 = t->left > 0 ? t->left : 0, c1 = t->left + w < o->w ? t->left + w : o->w;
    const int r0 = t->top > 0 ? t->top : 0, r1 = t->top + h < o->h ? t->top + h : o->h;
    for (int r = r0; r < r1; r++)
        memcpy(o->u8 + ((size_t)r * (size_t)o->w + (size_t)c0) * 4,
               px + ((size_t)(r - t->top) * (size_t)w + (size_t)(c0 - t->left)) * 4,
               (size_t)(c1 - c0) * 4);
    WebPFree(px);
    return true;
}

static void* read_tiles(void* vq) {
    tile_queue_t* q = vq;
    for (;;) {
        pthread_mutex_lock(&q->lock);
        const size_t i = q->rc == COG_OK ? q->next : q->n;
        size_t end = i;
        uint64_t to = 0;
        while (end < q->n) {
            const tile_t* t = &q->tiles[end];
            const uint64_t stop = t->at + t->len;
            if (end > i && (t->at > to + MAX_GAP || stop - q->tiles[i].at > MAX_READ))
                break;
            if (stop > to)
                to = stop;
            end++;
        }
        if (i < q->n)
            q->next = end;
        pthread_mutex_unlock(&q->lock);
        if (i >= q->n)
            return NULL;
        const uint64_t from = q->tiles[i].at;
        const size_t len = (size_t)(to - from);
        uint8_t* bytes = malloc(len);
        cog_result_t rc = COG_OK;
        if (!bytes || q->archive->read(q->archive->user, from, len, bytes) != 0)
            rc = COG_HTTP;
        for (size_t k = i; rc == COG_OK && k < end; k++)
            if (!draw_tile(q, &q->tiles[k], bytes + (q->tiles[k].at - from)))
                rc = COG_BAD_FILE;
        free(bytes);
        if (rc != COG_OK) {
            pthread_mutex_lock(&q->lock);
            q->rc = rc;
            pthread_mutex_unlock(&q->lock);
        }
    }
}

static cog_result_t bad(const archive_t* a, char* err, size_t err_len, const char* why) {
    snprintf(err, err_len, "%s", a->failed ? "download failed" : why);
    return a->failed ? COG_HTTP : COG_BAD_FILE;
}

static cog_result_t read_window(archive_t* a, int tile_px, const double box[4], double cell,
                                cog_window_t* out, char* err, size_t err_len) {
    if (!read_header(a))
        return bad(a, err, err_len, "it is not a PMTiles archive of WebP pictures");
    int zoom = a->min_zoom;
    while (zoom < a->max_zoom && 2 * MERCATOR_HALF / tile_px / (double)(1u << zoom) > cell * 1.01)
        zoom++;
    const double px = 2 * MERCATOR_HALF / tile_px / (double)(1u << zoom);
    const double all = (double)tile_px * (double)(1u << zoom);
    // Counted from the north-west corner of the world, one pixel more on each side.
    const double c0 = fmax(floor((box[0] + MERCATOR_HALF) / px) - 1, 0);
    const double r0 = fmax(floor((MERCATOR_HALF - box[3]) / px) - 1, 0);
    const double c1 = fmin(ceil((box[2] + MERCATOR_HALF) / px) + 1, all);
    const double r1 = fmin(ceil((MERCATOR_HALF - box[1]) / px) + 1, all);
    if (!(c1 > c0) || !(r1 > r0))
        return COG_OUTSIDE;
    const uint32_t tx0 = (uint32_t)(c0 / tile_px), tx1 = (uint32_t)((c1 - 1) / tile_px);
    const uint32_t ty0 = (uint32_t)(r0 / tile_px), ty1 = (uint32_t)((r1 - 1) / tile_px);
    if (c1 - c0 > MAX_WINDOW || r1 - r0 > MAX_WINDOW ||
        (uint64_t)(tx1 - tx0 + 1) * (ty1 - ty0 + 1) > MAX_TILES)
        return bad(a, err, err_len, "the area is too large for its pixels");

    *out = (cog_window_t){.x0 = c0 * px - MERCATOR_HALF,
                          .y0 = MERCATOR_HALF - r0 * px,
                          .cell_m = px,
                          .w = (int)(c1 - c0),
                          .h = (int)(r1 - r0),
                          .bands = 4,
                          .has_alpha = true};
    tile_t* tiles = calloc((size_t)(tx1 - tx0 + 1) * (ty1 - ty0 + 1), sizeof(*tiles));
    size_t n = 0;
    cog_result_t rc = tiles ? COG_OK : bad(a, err, err_len, "out of memory");
    for (uint32_t ty = ty0; rc == COG_OK && ty <= ty1; ty++)
        for (uint32_t tx = tx0; rc == COG_OK && tx <= tx1; tx++) {
            uint64_t at = 0, len = 0;
            if (find_tile(a, pmtiles_tile_id(zoom, tx, ty), &at, &len) != 0 || len > MAX_TILE_LEN)
                rc = bad(a, err, err_len, "its directory is damaged");
            else if (len > 0)
                tiles[n++] = (tile_t){at, (size_t)len, (int)((double)tx * tile_px - c0),
                                      (int)((double)ty * tile_px - r0)};
        }
    if (rc == COG_OK && n == 0)
        rc = COG_OUTSIDE;
    if (rc == COG_OK && !(out->u8 = calloc((size_t)out->w * (size_t)out->h, 4)))
        rc = bad(a, err, err_len, "out of memory");
    if (rc == COG_OK) {
        qsort(tiles, n, sizeof(*tiles), by_place);
        tile_queue_t q = {
            .archive = a, .tiles = tiles, .n = n, .tile_px = tile_px, .out = out, .rc = COG_OK};
        pthread_mutex_init(&q.lock, NULL);
        pthread_t threads[READ_THREADS];
        int started = 0;
        while (started < READ_THREADS - 1 && (size_t)started + 1 < n &&
               pthread_create(&threads[started], NULL, read_tiles, &q) == 0)
            started++;
        read_tiles(&q);
        for (int i = 0; i < started; i++)
            pthread_join(threads[i], NULL);
        pthread_mutex_destroy(&q.lock);
        a->failed = q.rc == COG_HTTP;
        if (q.rc != COG_OK)
            rc = bad(a, err, err_len, "a tile is damaged, or of another size");
    }
    free(tiles);
    if (rc != COG_OK)
        cog_window_free(out);
    return rc;
}

cog_result_t pmtiles_read_window(cog_read_t read, void* user, uint64_t size, int tile_px,
                                 const double box[4], double cell, cog_window_t* out, char* err,
                                 size_t err_len) {
    memset(out, 0, sizeof(*out));
    err[0] = '\0';
    archive_t a = {.read = read, .user = user, .size = size};
    const cog_result_t rc = read_window(&a, tile_px, box, cell, out, err, err_len);
    for (size_t i = 0; i < a.n_dirs; i++)
        free(a.dirs[i].entries);
    free(a.dirs);
    return rc;
}

// ---------------------------------------------------------------------------
// Driver
// ---------------------------------------------------------------------------

typedef struct remote {
    cog_client_t* client;
    const char* url;
    fetch_response_t head;
} remote_t;

static int read_remote(void* user, uint64_t at, size_t len, uint8_t* to) {
    const remote_t* r = user;
    if (at + len <= r->head.body_len) {
        memcpy(to, r->head.body + at, len);
        return 0;
    }
    return cog_read_part(r->client, r->url, r->head.total_len, at, len, to);
}

// Web mercator places of a grid over the scene. Between its nodes, straight lines are
// good to a fraction of a millimetre.
typedef struct warp {
    double xy[NODES][NODES][2]; // row 0 is the north side
    double box[4];              // of all nodes
    double degrees[4];
    double stretch; // mercator metres in a metre
} warp_t;

static int make_warp(int epsg, const double bbox[4], warp_t* w) {
    const double none[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    memcpy(w->box, none, sizeof(none));
    memcpy(w->degrees, none, sizeof(none));
    const double rad = acos(-1) / 180, radius = MERCATOR_HALF / acos(-1);
    for (int r = 0; r < NODES; r++)
        for (int c = 0; c < NODES; c++) {
            double at[2];
            if (projected_to_wgs84(epsg, bbox[0] + (bbox[2] - bbox[0]) * c / (NODES - 1),
                                   bbox[3] - (bbox[3] - bbox[1]) * r / (NODES - 1), &at[0],
                                   &at[1]) != 0)
                return -1;
            w->xy[r][c][0] = radius * at[0] * rad;
            w->xy[r][c][1] = radius * log(tan((45 + at[1] / 2) * rad));
            for (int k = 0; k < 2; k++) {
                w->box[k] = fmin(w->box[k], w->xy[r][c][k]);
                w->box[k + 2] = fmax(w->box[k + 2], w->xy[r][c][k]);
                w->degrees[k] = fmin(w->degrees[k], at[k]);
                w->degrees[k + 2] = fmax(w->degrees[k + 2], at[k]);
            }
        }
    w->stretch = 1 / cos((w->degrees[1] + w->degrees[3]) / 2 * rad);
    return 0;
}

// Fill the pixels without a picture yet from the window. Returns how many it filled.
static size_t paint(const warp_t* w, const cog_window_t* from, int size_px, uint8_t* rgb,
                    uint8_t* known) {
    static const int k_pick[3] = {0, 1, 2};
    size_t n = 0;
    for (int r = 0; r < size_px; r++) {
        const double v = (r + 0.5) / size_px * (NODES - 1);
        const int i = (int)v;
        for (int c = 0; c < size_px; c++) {
            const size_t at = (size_t)r * (size_t)size_px + (size_t)c;
            if (known[at])
                continue;
            const double u = (c + 0.5) / size_px * (NODES - 1);
            const int j = (int)u;
            double q[2];
            for (int k = 0; k < 2; k++)
                q[k] = (1 - (v - i)) *
                           ((1 - (u - j)) * w->xy[i][j][k] + (u - j) * w->xy[i][j + 1][k]) +
                       (v - i) *
                           ((1 - (u - j)) * w->xy[i + 1][j][k] + (u - j) * w->xy[i + 1][j + 1][k]);
            if (cog_sample_u8(from, q[0], q[1], k_pick, 3, rgb + 3 * at)) {
                known[at] = 1;
                n++;
            }
        }
    }
    return n;
}

static cog_result_t read_survey(cog_client_t* client, const provider_survey_t* s, const warp_t* w,
                                double cell_m, cog_window_t* out, char* err, size_t err_len) {
    remote_t r = {.client = client, .url = s->url};
    cog_result_t rc = COG_HTTP;
    memset(out, 0, sizeof(*out));
    if (cog_read_head(client, s->url, HEAD_LEN, &r.head) != 0)
        snprintf(err, err_len, "HTTP %u", r.head.status_code);
    else if (r.head.total_len == 0)
        snprintf(err, err_len, "the server does not tell the size of the file");
    else
        rc = pmtiles_read_window(read_remote, &r, r.head.total_len, s->scale, w->box,
                                 cell_m * w->stretch, out, err, err_len);
    free(r.head.body);
    return rc;
}

int driver_pmtiles(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                   const double bbox[4], int size_px, const char* layer, uint8_t** out,
                   size_t* out_len) {
    (void)layer;
    warp_t w;
    if (make_warp(p->epsg, bbox, &w) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cannot place the picture");
    cog_client_t* client = cog_client_new(ctx, upstream_client());
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    const size_t n = (size_t)size_px * (size_t)size_px;
    uint8_t* rgb = malloc(3 * n);
    uint8_t* known = calloc(n, 1);
    int rc = rgb && known ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    if (rc == 0)
        memset(rgb, 255, 3 * n); // white where there is no photograph
    size_t left = n;
    for (size_t i = 0; rc == 0 && i < src->n_surveys && left > n / 1000; i++) {
        const provider_survey_t* s = &src->surveys[i];
        if (s->bounds[0] >= w.degrees[2] || s->bounds[2] <= w.degrees[0] ||
            s->bounds[1] >= w.degrees[3] || s->bounds[3] <= w.degrees[1])
            continue;
        cog_window_t window;
        char err[160];
        const cog_result_t got =
            read_survey(client, s, &w, (bbox[2] - bbox[0]) / size_px, &window, err, sizeof(err));
        if (got == COG_OK)
            left -= paint(&w, &window, size_px, rgb, known);
        else if (got != COG_OUTSIDE)
            rc = step_fail(ctx, got == COG_HTTP ? V3_ERR_UPSTREAM_HTTP : V3_ERR_UPSTREAM_FORMAT,
                           "%s: %s cannot be read: %s", src->label, s->url, err);
        cog_window_free(&window);
    }
    cog_client_free(client);
    if (rc == 0 && left == n)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s has no picture here", src->label);
    if (rc == 0 && jpeg_encode_rgb(rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the picture");
    free(rgb);
    free(known);
    return rc;
}
