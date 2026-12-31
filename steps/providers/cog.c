// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand

#define _POSIX_C_SOURCE 200809L

#include "cog.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tiffio.h>

#include "v3/cached_compute.h"
#include "v3/hash.h"
#include "v3/store.h"

#include "provider.h"
#include "raster.h"

enum {
    HEAD_LEN = 64 << 10,
    READ_THREADS = 4,
    MAX_WINDOW = 8192, // cells
    MAX_TILE_SIDE = 4096,
    MAX_TILES = 1024,
    MAX_TILE_LEN = 64 << 20,
    MAX_BANDS = 8,
    MAX_IDLE = 8,
    TAG_CELL_SIZE = 33550, // ModelPixelScale
    TAG_TIE_POINT = 33922, // ModelTiepoint
};

// ---------------------------------------------------------------------------
// The file, as libtiff sees it: the pieces read so far, and a way to get more
// ---------------------------------------------------------------------------

typedef struct piece {
    uint64_t at;
    size_t len;
    uint8_t* bytes;
} piece_t;

typedef struct sparse_file {
    cog_read_t read;
    void* user;
    uint64_t size, pos;
    piece_t* pieces;
    size_t n, cap;
    bool failed;
} sparse_file_t;

static bool add_piece(sparse_file_t* f, uint64_t at, size_t len, uint8_t* bytes) {
    if (f->n == f->cap) {
        const size_t cap = f->cap ? f->cap * 2 : 16;
        piece_t* grown = realloc(f->pieces, cap * sizeof(*grown));
        if (!grown)
            return false;
        f->pieces = grown;
        f->cap = cap;
    }
    f->pieces[f->n++] = (piece_t){at, len, bytes};
    return true;
}

static const piece_t* find_piece(const sparse_file_t* f, uint64_t at) {
    for (size_t i = f->n; i-- > 0;)
        if (at >= f->pieces[i].at && at - f->pieces[i].at < f->pieces[i].len)
            return &f->pieces[i];
    return NULL;
}

static tmsize_t sf_read(thandle_t h, void* buf, tmsize_t n) {
    sparse_file_t* f = h;
    tmsize_t done = 0;
    while (done < n && f->pos < f->size) {
        const piece_t* p = find_piece(f, f->pos);
        if (!p) {
            const uint64_t left = f->size - f->pos;
            size_t len = (size_t)(n - done) > HEAD_LEN ? (size_t)(n - done) : HEAD_LEN;
            if (len > left)
                len = (size_t)left;
            uint8_t* bytes = len <= MAX_TILE_LEN ? malloc(len) : NULL;
            if (!bytes || f->read(f->user, f->pos, len, bytes) != 0 ||
                !add_piece(f, f->pos, len, bytes)) {
                free(bytes);
                f->failed = true;
                return 0;
            }
            p = &f->pieces[f->n - 1];
        }
        const size_t skip = (size_t)(f->pos - p->at);
        size_t k = p->len - skip;
        if (k > (size_t)(n - done))
            k = (size_t)(n - done);
        memcpy((uint8_t*)buf + done, p->bytes + skip, k);
        done += (tmsize_t)k;
        f->pos += k;
    }
    return done;
}

static tmsize_t sf_write(thandle_t h, void* buf, tmsize_t n) {
    (void)h;
    (void)buf;
    (void)n;
    return 0;
}

static toff_t sf_seek(thandle_t h, toff_t off, int whence) {
    sparse_file_t* f = h;
    const uint64_t base = whence == SEEK_CUR ? f->pos : whence == SEEK_END ? f->size : 0;
    f->pos = base + off;
    return f->pos;
}

static int sf_close(thandle_t h) {
    (void)h;
    return 0;
}

static toff_t sf_size(thandle_t h) {
    return ((sparse_file_t*)h)->size;
}

// ---------------------------------------------------------------------------
// Tiles of the window, downloaded side by side
// ---------------------------------------------------------------------------

typedef struct tile_queue {
    sparse_file_t* file;
    piece_t* wanted;
    size_t n, next;
    bool failed;
    pthread_mutex_t lock;
} tile_queue_t;

static void* read_tiles(void* vq) {
    tile_queue_t* q = vq;
    for (;;) {
        pthread_mutex_lock(&q->lock);
        const size_t i = q->failed ? q->n : q->next;
        if (i < q->n)
            q->next++;
        pthread_mutex_unlock(&q->lock);
        if (i >= q->n)
            return NULL;
        piece_t* p = &q->wanted[i];
        p->bytes = malloc(p->len);
        if (!p->bytes || q->file->read(q->file->user, p->at, p->len, p->bytes) != 0) {
            pthread_mutex_lock(&q->lock);
            q->failed = true;
            pthread_mutex_unlock(&q->lock);
        }
    }
}

// Takes `wanted`, whose bytes are empty, into the file.
static bool prefetch(sparse_file_t* f, piece_t* wanted, size_t n) {
    tile_queue_t q = {.file = f, .wanted = wanted, .n = n};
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
    bool ok = !q.failed;
    for (size_t i = 0; i < n; i++)
        if (wanted[i].bytes &&
            (!ok || !add_piece(f, wanted[i].at, wanted[i].len, wanted[i].bytes))) {
            free(wanted[i].bytes);
            ok = false;
        }
    if (!ok)
        f->failed = true;
    return ok;
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

typedef struct layout {
    uint32_t w, h, tile_w, tile_h;
    uint16_t bits, format, bands, planar;
    bool has_alpha;
} layout_t;

static bool read_layout(TIFF* tif, layout_t* l) {
    memset(l, 0, sizeof(*l));
    l->format = SAMPLEFORMAT_UINT;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &l->w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &l->h);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &l->bits);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &l->format);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &l->bands);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &l->planar);
    uint16_t n_extra = 0;
    uint16_t* extra = NULL;
    if (TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &n_extra, &extra) && n_extra > 0)
        l->has_alpha = extra[n_extra - 1] == EXTRASAMPLE_ASSOCALPHA ||
                       extra[n_extra - 1] == EXTRASAMPLE_UNASSALPHA;
    return TIFFIsTiled(tif) && TIFFGetField(tif, TIFFTAG_TILEWIDTH, &l->tile_w) &&
           TIFFGetField(tif, TIFFTAG_TILELENGTH, &l->tile_h);
}

static bool layout_is_supported(const layout_t* l) {
    const bool u8 = l->bits == 8 && l->format == SAMPLEFORMAT_UINT;
    const bool f32 = l->bits == 32 && l->format == SAMPLEFORMAT_IEEEFP && l->bands == 1;
    return (u8 || f32) && l->bands >= 1 && l->bands <= MAX_BANDS &&
           (l->planar == PLANARCONFIG_CONTIG || l->bands == 1) && l->w > 0 && l->h > 0 &&
           l->tile_w > 0 && l->tile_w <= MAX_TILE_SIDE && l->tile_h > 0 &&
           l->tile_h <= MAX_TILE_SIDE;
}

// North-west corner and cell size of the full picture.
static bool read_place(TIFF* tif, double* x0, double* y0, double* cell) {
    uint16_t n_cell = 0, n_tie = 0;
    double *size = NULL, *tie = NULL;
    // Tags that libtiff does not know come with a 32-bit count.
    uint32_t n32 = 0;
    if (TIFFGetField(tif, TAG_CELL_SIZE, &n32, &size))
        n_cell = (uint16_t)n32;
    if (n_cell < 2 || !(size[0] > 0) || fabs(size[0] - size[1]) > 1e-6 * size[0])
        return false;
    *cell = size[0];
    if (TIFFGetField(tif, TAG_TIE_POINT, &n32, &tie))
        n_tie = (uint16_t)n32;
    if (n_tie < 6)
        return false;
    *x0 = tie[3] - tie[0] * *cell;
    *y0 = tie[4] + tie[1] * *cell;
    return isfinite(*x0) && isfinite(*y0) && isfinite(*cell);
}

static cog_result_t bad(char* err, size_t err_len, const char* why) {
    snprintf(err, err_len, "%s", why);
    return COG_BAD_FILE;
}

static cog_result_t copy_window(TIFF* tif, sparse_file_t* f, const layout_t* l, int c0, int r0,
                                cog_window_t* out, char* err, size_t err_len) {
    const uint32_t tx0 = (uint32_t)c0 / l->tile_w, tx1 = (uint32_t)(c0 + out->w - 1) / l->tile_w;
    const uint32_t ty0 = (uint32_t)r0 / l->tile_h, ty1 = (uint32_t)(r0 + out->h - 1) / l->tile_h;
    const size_t n = (size_t)(tx1 - tx0 + 1) * (ty1 - ty0 + 1);
    if (n > MAX_TILES)
        return bad(err, err_len, "the area needs too many tiles");
    const size_t px = (size_t)l->bands * l->bits / 8;
    const size_t need = (size_t)l->tile_w * l->tile_h * px;
    if (TIFFTileSize(tif) != (tmsize_t)need)
        return bad(err, err_len, "its tiles have an unexpected size");

    piece_t* wanted = calloc(n, sizeof(*wanted));
    uint8_t* block = malloc(need);
    uint8_t* to = calloc((size_t)out->w * (size_t)out->h, px);
    cog_result_t rc = COG_OK;
    size_t n_wanted = 0;
    if (!wanted || !block || !to)
        rc = bad(err, err_len, "out of memory");
    for (uint32_t ty = ty0; rc == COG_OK && ty <= ty1; ty++) {
        for (uint32_t tx = tx0; rc == COG_OK && tx <= tx1; tx++) {
            const uint32_t k = TIFFComputeTile(tif, tx * l->tile_w, ty * l->tile_h, 0, 0);
            const uint64_t at = TIFFGetStrileOffset(tif, k), len = TIFFGetStrileByteCount(tif, k);
            if (len == 0)
                continue; // no picture there
            if (len > MAX_TILE_LEN || at > f->size || len > f->size - at)
                rc = bad(err, err_len, "a tile lies outside the file");
            else if (!find_piece(f, at) || !find_piece(f, at + len - 1))
                wanted[n_wanted++] = (piece_t){.at = at, .len = (size_t)len};
        }
    }
    if (rc == COG_OK && !prefetch(f, wanted, n_wanted))
        rc = COG_HTTP;
    for (uint32_t ty = ty0; rc == COG_OK && ty <= ty1; ty++) {
        for (uint32_t tx = tx0; rc == COG_OK && tx <= tx1; tx++) {
            const uint32_t k = TIFFComputeTile(tif, tx * l->tile_w, ty * l->tile_h, 0, 0);
            if (TIFFGetStrileByteCount(tif, k) == 0)
                continue;
            if (TIFFReadEncodedTile(tif, k, block, (tmsize_t)need) != (tmsize_t)need) {
                rc = bad(err, err_len, "a tile is damaged");
                break;
            }
            const int left = (int)(tx * l->tile_w), top = (int)(ty * l->tile_h);
            const int from = left > c0 ? left : c0;
            const int end =
                left + (int)l->tile_w < c0 + out->w ? left + (int)l->tile_w : c0 + out->w;
            for (int r = top > r0 ? top : r0; r < top + (int)l->tile_h && r < r0 + out->h; r++)
                memcpy(to + ((size_t)(r - r0) * (size_t)out->w + (size_t)(from - c0)) * px,
                       block + ((size_t)(r - top) * l->tile_w + (size_t)(from - left)) * px,
                       (size_t)(end - from) * px);
        }
    }
    free(wanted);
    free(block);
    if (rc != COG_OK) {
        free(to);
        return rc;
    }
    if (l->bits == 32)
        out->f32 = (float*)(void*)to;
    else
        out->u8 = to;
    return COG_OK;
}

static cog_result_t read_window(TIFF* tif, sparse_file_t* f, const double bbox[4], double cell_m,
                                cog_window_t* out, char* err, size_t err_len) {
    layout_t full, level;
    double x0, y0, cell;
    if (!read_layout(tif, &full) || !layout_is_supported(&full))
        return bad(err, err_len, "its cells are not 8-bit bands or float32 heights in tiles");
    if (!read_place(tif, &x0, &y0, &cell))
        return bad(err, err_len, "it does not say where it lies");
    if (x0 >= bbox[2] || x0 + full.w * cell <= bbox[0] || y0 <= bbox[1] ||
        y0 - full.h * cell >= bbox[3])
        return COG_OUTSIDE;

    // The smaller copies follow, among other things such as masks.
    const tdir_t n_dirs = TIFFNumberOfDirectories(tif);
    tdir_t best = 0;
    double best_cell = cell;
    for (tdir_t d = 1; d < n_dirs; d++) {
        uint32_t type = 0;
        if (!TIFFSetDirectory(tif, d))
            break;
        TIFFGetFieldDefaulted(tif, TIFFTAG_SUBFILETYPE, &type);
        if (type != FILETYPE_REDUCEDIMAGE || !read_layout(tif, &level) ||
            !layout_is_supported(&level) || level.bands != full.bands || level.bits != full.bits)
            continue;
        const double c = cell * full.w / level.w;
        if (c > best_cell && c <= cell_m * 1.01) {
            best = d;
            best_cell = c;
        }
    }
    if (!TIFFSetDirectory(tif, best) || !read_layout(tif, &level))
        return bad(err, err_len, "its directory is damaged");

    const double fc0 = floor((bbox[0] - x0) / best_cell) - 1;
    const double fr0 = floor((y0 - bbox[3]) / best_cell) - 1;
    const double fc1 = ceil((bbox[2] - x0) / best_cell) + 1;
    const double fr1 = ceil((y0 - bbox[1]) / best_cell) + 1;
    const int c0 = (int)fmax(fc0, 0), r0 = (int)fmax(fr0, 0);
    const int c1 = (int)fmin(fc1, level.w), r1 = (int)fmin(fr1, level.h);
    if (c1 <= c0 || r1 <= r0)
        return COG_OUTSIDE;
    if (c1 - c0 > MAX_WINDOW || r1 - r0 > MAX_WINDOW)
        return bad(err, err_len, "the area is too large for its cells");
    *out = (cog_window_t){.x0 = x0 + c0 * best_cell,
                          .y0 = y0 - r0 * best_cell,
                          .cell_m = best_cell,
                          .w = c1 - c0,
                          .h = r1 - r0,
                          .bands = level.bands,
                          .has_alpha = level.has_alpha};
    return copy_window(tif, f, &level, c0, r0, out, err, err_len);
}

static void quiet_libtiff(void) {
    TIFFSetErrorHandler(NULL);
    TIFFSetWarningHandler(NULL);
}

cog_result_t cog_decode_window(cog_read_t read, void* user, uint64_t size, const double bbox[4],
                               double cell_m, cog_window_t* out, char* err, size_t err_len) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, quiet_libtiff);
    memset(out, 0, sizeof(*out));
    snprintf(err, err_len, "download failed");
    sparse_file_t f = {.read = read, .user = user, .size = size};
    TIFF* tif =
        TIFFClientOpen("cog", "rm", &f, sf_read, sf_write, sf_seek, sf_close, sf_size, NULL, NULL);
    cog_result_t rc = tif ? read_window(tif, &f, bbox, cell_m, out, err, err_len)
                          : bad(err, err_len, "it is not a TIFF file");
    if (tif)
        TIFFClose(tif);
    for (size_t i = 0; i < f.n; i++)
        free(f.pieces[i].bytes);
    free(f.pieces);
    if (rc == COG_BAD_FILE && f.failed) {
        snprintf(err, err_len, "download failed");
        rc = COG_HTTP;
    }
    return rc;
}

// ---------------------------------------------------------------------------
// Remote files. The pieces are kept: the colour and the infrared picture of a
// scene often come from the same tiles.
// ---------------------------------------------------------------------------

struct cog_client {
    step_context_t* ctx;
    fetch_client_t* client;
    pthread_mutex_t lock;
    fetch_range_session_t* idle[MAX_IDLE];
    int n_idle;
};

cog_client_t* cog_client_new(step_context_t* ctx, fetch_client_t* client) {
    cog_client_t* c = client ? calloc(1, sizeof(*c)) : NULL;
    if (!c)
        return NULL;
    c->ctx = ctx;
    c->client = client;
    pthread_mutex_init(&c->lock, NULL);
    return c;
}

void cog_client_free(cog_client_t* c) {
    if (!c)
        return;
    for (int i = 0; i < c->n_idle; i++)
        fetch_range_session_free(c->idle[i]);
    pthread_mutex_destroy(&c->lock);
    free(c);
}

static int get_range(cog_client_t* c, const char* url, uint64_t at, size_t len,
                     fetch_response_t* resp) {
    pthread_mutex_lock(&c->lock);
    fetch_range_session_t* s = c->n_idle > 0 ? c->idle[--c->n_idle] : NULL;
    pthread_mutex_unlock(&c->lock);
    if (!s)
        s = fetch_range_session_new(); // NULL works too
    const int rc = fetch_get_range(c->client, s, url, at, len, resp);
    pthread_mutex_lock(&c->lock);
    if (s && c->n_idle < MAX_IDLE) {
        c->idle[c->n_idle++] = s;
        s = NULL;
    }
    pthread_mutex_unlock(&c->lock);
    fetch_range_session_free(s);
    return rc;
}

int cog_read_head(cog_client_t* c, const char* url, size_t len, fetch_response_t* resp) {
    return get_range(c, url, 0, len, resp);
}

typedef struct part_job {
    cog_client_t* client;
    const char* url;
    uint64_t at;
    size_t len;
} part_job_t;

// compute_fn_t: runs on a cache miss.
static int download_part(void* vjob, uint8_t** out, size_t* out_len) {
    const part_job_t* job = vjob;
    fetch_response_t resp;
    if (get_range(job->client, job->url, job->at, job->len, &resp) != 0 ||
        resp.body_len != job->len) {
        free(resp.body);
        return -1;
    }
    *out = resp.body;
    *out_len = resp.body_len;
    return 0;
}

int cog_read_part(cog_client_t* c, const char* url, uint64_t size, uint64_t at, size_t len,
                  uint8_t* to) {
    char key[640];
    snprintf(key, sizeof(key), "%s#%llu#%llu+%zu", url, (unsigned long long)size,
             (unsigned long long)at, len);
    const hash_t identity = hash_namespaced("cog-part-1", key, strlen(key));
    part_job_t job = {c, url, at, len};
    store_t* store = step_runner_store(c->ctx);
    hash_t part;
    store_handle_t h;
    if (cached_compute(step_runner_intent_map(c->ctx), store, &identity, download_part, &job,
                       &part) != 0 ||
        store_lookup(store, &part, &h) != 0)
        return -1;
    const bool ok = h.len == len;
    if (ok)
        memcpy(to, h.bytes, len);
    store_release(store, &h);
    return ok ? 0 : -1;
}

typedef struct remote {
    cog_client_t* client;
    const char* url;
    uint64_t size;
    fetch_response_t head;
} remote_t;

static int read_remote(void* user, uint64_t at, size_t len, uint8_t* to) {
    const remote_t* r = user;
    if (at + len <= r->head.body_len) {
        memcpy(to, r->head.body + at, len);
        return 0;
    }
    return cog_read_part(r->client, r->url, r->size, at, len, to);
}

cog_result_t cog_read_window(cog_client_t* client, const char* url, const double bbox[4],
                             double cell_m, cog_window_t* out, char* err, size_t err_len) {
    memset(out, 0, sizeof(*out));
    remote_t r = {.client = client, .url = url};
    cog_result_t rc = COG_HTTP;
    if (get_range(client, url, 0, HEAD_LEN, &r.head) != 0) {
        snprintf(err, err_len, "HTTP %u", r.head.status_code);
        if (r.head.status_code == 404)
            rc = COG_MISSING;
    } else if (r.head.total_len == 0) {
        snprintf(err, err_len, "the server does not tell the size of the file");
    } else {
        r.size = r.head.total_len;
        rc = cog_decode_window(read_remote, &r, r.size, bbox, cell_m, out, err, err_len);
    }
    free(r.head.body);
    return rc;
}

void cog_window_free(cog_window_t* w) {
    free(w->u8);
    free(w->f32);
    w->u8 = NULL;
    w->f32 = NULL;
}

float cog_sample_f32(const cog_window_t* w, double x, double y) {
    const double c = (x - w->x0) / w->cell_m - 0.5, r = (w->y0 - y) / w->cell_m - 0.5;
    const double c0 = floor(c), r0 = floor(r);
    double sum = 0, total = 0;
    for (int k = 0; k < 4; k++) {
        const double cc = c0 + (k & 1), rr = r0 + (k >> 1);
        const double part = (1 - fabs(c - cc)) * (1 - fabs(r - rr));
        if (part <= 0 || cc < 0 || rr < 0 || cc >= w->w || rr >= w->h)
            continue;
        const float v = w->f32[(size_t)rr * (size_t)w->w + (size_t)cc];
        if (!raster_is_height(v))
            continue;
        sum += part * v;
        total += part;
    }
    return total > 0 ? (float)(sum / total) : PROVIDER_NO_DATA_M;
}

bool cog_sample_u8(const cog_window_t* w, double x, double y, const int* pick, int n_pick,
                   uint8_t* out) {
    const double fc = (x - w->x0) / w->cell_m, fr = (w->y0 - y) / w->cell_m;
    if (fc < 0 || fr < 0 || fc >= w->w || fr >= w->h)
        return false;
    const size_t row = (size_t)w->w * (size_t)w->bands;
    const uint8_t* own = w->u8 + (size_t)fr * row + (size_t)fc * (size_t)w->bands;
    if (w->has_alpha && own[w->bands - 1] == 0)
        return false;
    const double cc = fmin(fmax(fc - 0.5, 0), w->w - 1), rr = fmin(fmax(fr - 0.5, 0), w->h - 1);
    const int c0 = (int)cc, r0 = (int)rr;
    double sum[MAX_BANDS] = {0}, total = 0;
    for (int k = 0; k < 4; k++) {
        const int c = c0 + (k & 1), r = r0 + (k >> 1);
        const double part = (k & 1 ? cc - c0 : 1 - (cc - c0)) * (k >> 1 ? rr - r0 : 1 - (rr - r0));
        if (part <= 0 || c >= w->w || r >= w->h)
            continue;
        const uint8_t* q = w->u8 + (size_t)r * row + (size_t)c * (size_t)w->bands;
        if (w->has_alpha && q[w->bands - 1] == 0)
            continue;
        for (int i = 0; i < n_pick; i++)
            sum[i] += part * q[pick[i]];
        total += part;
    }
    for (int i = 0; i < n_pick; i++)
        out[i] = total > 0 ? (uint8_t)(sum[i] / total + 0.5) : own[pick[i]];
    return true;
}
