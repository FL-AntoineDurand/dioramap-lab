// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Terrain rasters: GeoTIFF decoding, no-data handling, hole filling.

#include "raster.h"

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tiffio.h>

#include "provider.h"

// ---------------------------------------------------------------------------
// GeoTIFF from memory
// ---------------------------------------------------------------------------

typedef struct mem_tiff {
    const uint8_t* bytes;
    size_t len;
    size_t pos;
} mem_tiff_t;

static tmsize_t mt_read(thandle_t h, void* buf, tmsize_t n) {
    mem_tiff_t* m = h;
    if (n <= 0 || m->pos >= m->len)
        return 0;
    size_t left = m->len - m->pos;
    size_t k = (size_t)n < left ? (size_t)n : left;
    memcpy(buf, m->bytes + m->pos, k);
    m->pos += k;
    return (tmsize_t)k;
}

static tmsize_t mt_write(thandle_t h, void* buf, tmsize_t n) {
    (void)h;
    (void)buf;
    (void)n;
    return 0;
}

static toff_t mt_seek(thandle_t h, toff_t off, int whence) {
    mem_tiff_t* m = h;
    toff_t base = whence == SEEK_CUR ? m->pos : whence == SEEK_END ? m->len : 0;
    m->pos = (size_t)(base + off);
    return m->pos;
}

static int mt_close(thandle_t h) {
    (void)h;
    return 0;
}

static toff_t mt_size(thandle_t h) {
    return ((mem_tiff_t*)h)->len;
}

static void quiet_libtiff(void) {
    // libtiff prints to stderr by default; failures are reported by the step.
    TIFFSetErrorHandler(NULL);
    TIFFSetWarningHandler(NULL);
}

static bool read_blocks(TIFF* tif, float* out, uint32_t w, uint32_t h) {
    const bool tiled = TIFFIsTiled(tif) != 0;
    uint32_t bw = w, bh = h;
    if (tiled) {
        if (!TIFFGetField(tif, TIFFTAG_TILEWIDTH, &bw) ||
            !TIFFGetField(tif, TIFFTAG_TILELENGTH, &bh))
            return false;
    } else {
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &bh);
        if (bh > h)
            bh = h;
    }
    if (bw == 0 || bh == 0 || bw > 65536 || bh > 65536)
        return false;
    const tmsize_t need = (tmsize_t)bw * (tmsize_t)bh * (tmsize_t)sizeof(float);
    const tmsize_t size = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    if (size <= 0 || size > need)
        return false;
    float* block = calloc(1, (size_t)need);
    if (!block)
        return false;
    bool ok = true;
    for (uint32_t y = 0; ok && y < h; y += bh) {
        for (uint32_t x = 0; ok && x < w; x += bw) {
            tmsize_t got =
                tiled ? TIFFReadEncodedTile(tif, TIFFComputeTile(tif, x, y, 0, 0), block, size)
                      : TIFFReadEncodedStrip(tif, TIFFComputeStrip(tif, y, 0), block, size);
            const uint32_t rows = h - y < bh ? h - y : bh;
            const uint32_t cols = w - x < bw ? w - x : bw;
            if (got < (tmsize_t)rows * (tmsize_t)bw * (tmsize_t)sizeof(float)) {
                ok = false;
                break;
            }
            for (uint32_t r = 0; r < rows; r++)
                memcpy(out + (size_t)(y + r) * w + x, block + (size_t)r * bw, cols * sizeof(float));
        }
    }
    free(block);
    return ok;
}

float* geotiff_decode_f32(const uint8_t* bytes, size_t len, int width, int height, char* err,
                          size_t err_len) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, quiet_libtiff);

    mem_tiff_t m = {.bytes = bytes, .len = len};
    TIFF* tif = bytes && width > 0 && height > 0
                    ? TIFFClientOpen("elevation", "rm", &m, mt_read, mt_write, mt_seek, mt_close,
                                     mt_size, NULL, NULL)
                    : NULL;
    if (!tif) {
        snprintf(err, err_len, "not a TIFF file");
        return NULL;
    }
    float* out = NULL;
    uint32_t w = 0, h = 0;
    uint16_t bits = 0, format = SAMPLEFORMAT_UINT, samples = 1;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &format);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &samples);
    if (w != (uint32_t)width || h != (uint32_t)height) {
        snprintf(err, err_len, "raster is %ux%u, asked for %dx%d", w, h, width, height);
    } else if (bits != 32 || format != SAMPLEFORMAT_IEEEFP || samples != 1) {
        snprintf(err, err_len, "raster is not single-band float32 (%u bits, format %u, %u bands)",
                 bits, format, samples);
    } else if (!(out = malloc((size_t)w * h * sizeof(float)))) {
        snprintf(err, err_len, "out of memory");
    } else if (!read_blocks(tif, out, w, h)) {
        free(out);
        out = NULL;
        snprintf(err, err_len, "raster data is corrupt or truncated");
    }
    TIFFClose(tif);
    return out;
}

// ---------------------------------------------------------------------------
// No data
// ---------------------------------------------------------------------------

size_t raster_normalise_no_data(float* z, size_t n) {
    size_t valid = 0;
    for (size_t i = 0; i < n; i++) {
        // Dead Sea shore -430 m, Everest 8849 m. The comparison is false for NaN.
        if (z[i] > -1000.0f && z[i] < 9000.0f)
            valid++;
        else
            z[i] = PROVIDER_NO_DATA_M;
    }
    return valid;
}

int raster_fill_holes(float* z, int width, int height) {
    const size_t n = (size_t)width * (size_t)height;
    uint32_t* queue = malloc(n * sizeof(uint32_t));
    if (!queue)
        return -1;
    // Breadth-first from the known cells: a hole cell takes the value of the
    // cell that reaches it first, i.e. a nearest one.
    size_t head = 0, tail = 0;
    for (size_t i = 0; i < n; i++) {
        if (z[i] != PROVIDER_NO_DATA_M)
            queue[tail++] = (uint32_t)i;
    }
    const size_t n_known = tail;
    if (n_known > 0) {
        while (head < tail) {
            const uint32_t i = queue[head++];
            const int x = (int)(i % (uint32_t)width), y = (int)(i / (uint32_t)width);
            const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
            for (int k = 0; k < 4; k++) {
                if (nb[k][0] < 0 || nb[k][0] >= width || nb[k][1] < 0 || nb[k][1] >= height)
                    continue;
                const size_t j = (size_t)nb[k][1] * (size_t)width + (size_t)nb[k][0];
                if (z[j] != PROVIDER_NO_DATA_M)
                    continue;
                z[j] = z[i];
                queue[tail++] = (uint32_t)j;
            }
        }
        // The nearest-value fill leaves steps in the middle of holes. Relax
        // the filled cells (queue[n_known..]) towards their neighbours' mean.
        for (int pass = 0; pass < 40; pass++) {
            for (size_t q = n_known; q < n; q++) {
                const size_t i = queue[q];
                const int x = (int)(i % (size_t)width), y = (int)(i / (size_t)width);
                float sum = 0;
                int cnt = 0;
                if (x > 0)
                    sum += z[i - 1], cnt++;
                if (x + 1 < width)
                    sum += z[i + 1], cnt++;
                if (y > 0)
                    sum += z[i - (size_t)width], cnt++;
                if (y + 1 < height)
                    sum += z[i + (size_t)width], cnt++;
                if (cnt)
                    z[i] = sum / (float)cnt;
            }
        }
    }
    free(queue);
    return n_known > 0 ? 0 : -1;
}
