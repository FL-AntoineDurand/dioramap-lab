// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs from ArcGIS image services. An agency may have several, one for each
// round of surveys, and the newest does not cover everything yet.

//
// These servers draw every picture anew and can take a minute for it. So all the
// bands are asked for at once, as one TIFF file that serves the colour and the
// infrared picture.

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/fetch.h"

#include "cog.h"
#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"

enum { JPEG_QUALITY = 90, N_LOCKS = 16 };
// Less than this is a dark roof or a shadow, not a missing picture.
static const double k_some = 0.002;

size_t fill_empty_pixels(uint8_t* pixels, const uint8_t* other, int bands, size_t n) {
    static const uint8_t k_zero[8] = {0};
    size_t left = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t* q = pixels + i * (size_t)bands;
        if (memcmp(q, k_zero, (size_t)bands) != 0)
            continue;
        memcpy(q, other + i * (size_t)bands, (size_t)bands);
        left += memcmp(q, k_zero, (size_t)bands) == 0;
    }
    return left;
}

// The steps for the two pictures of a scene run side by side: the second one waits
// here for the file the first one is downloading, and then finds it in the cache.
static pthread_mutex_t g_locks[N_LOCKS];
static void init_locks(void) {
    for (int i = 0; i < N_LOCKS; i++)
        pthread_mutex_init(&g_locks[i], NULL);
}
static int fetch_once(step_context_t* ctx, const char* url, hash_t* blob) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, init_locks);
    unsigned h = 0;
    for (const char* c = url; *c; c++)
        h = h * 31 + (unsigned char)*c;
    pthread_mutex_lock(&g_locks[h % N_LOCKS]);
    const int rc = fetch_and_cache(upstream_client(), step_runner_store(ctx),
                                   step_runner_intent_map(ctx), url, blob);
    pthread_mutex_unlock(&g_locks[h % N_LOCKS]);
    return rc;
}

static int read_memory(void* user, uint64_t at, size_t len, uint8_t* to) {
    const store_handle_t* h = user;
    if (at > h->len || len > h->len - at)
        return -1;
    memcpy(to, (const uint8_t*)h->bytes + at, len);
    return 0;
}

static int get_bands(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const char* service, const double b[4], int size_px, cog_window_t* out) {
    char url[1024];
    const int n = snprintf(url, sizeof(url),
                           "%s/exportImage?f=image&format=tiff&compression=LZW"
                           "&bbox=%.3f,%.3f,%.3f,%.3f&bboxSR=%d&imageSR=%d"
                           "&size=%d,%d&interpolation=RSP_BilinearInterpolation",
                           service, b[0], b[1], b[2], b[3], p->epsg, p->epsg, size_px, size_px);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    hash_t blob;
    store_handle_t h;
    if (fetch_once(ctx, url, &blob) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s request failed", src->label);
    if (store_lookup(step_runner_store(ctx), &blob, &h) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cached picture vanished from the store");
    char why[160];
    int rc = 0;
    if (cog_decode_window(read_memory, &h, h.len, b, (b[2] - b[0]) / size_px, out, why,
                          sizeof(why)) != COG_OK ||
        !out->u8 || out->w != size_px || out->h != size_px) {
        fetch_cache_forget(step_runner_intent_map(ctx), url);
        cog_window_free(out);
        rc = upstream_fail_bad_body(ctx, src->label, url, h.bytes, h.len, "a TIFF picture");
    }
    store_release(step_runner_store(ctx), &h);
    return rc;
}

int driver_arcgis_image(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                        const double bbox[4], int size_px, const char* layer, uint8_t** out,
                        size_t* out_len) {
    int band[3];
    if (!layer)
        layer = src->layer;
    if (sscanf(layer, "%d,%d,%d", &band[0], &band[1], &band[2]) != 3 || band[0] < 1 ||
        band[1] < 1 || band[2] < 1)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: \"%s\" is not a list of three bands",
                         src->label, layer);
    if (src->max_px > 0 && size_px > src->max_px)
        size_px = src->max_px;
    if (!upstream_client())
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");

    const size_t n = (size_t)size_px * (size_t)size_px;
    cog_window_t sum = {0};
    double missing = 1;
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < src->n_surveys && missing > k_some; i++) {
        const double* s = src->surveys[i].bounds;
        if (s[0] < s[2] &&
            (s[0] >= bbox[2] || s[2] <= bbox[0] || s[1] >= bbox[3] || s[3] <= bbox[1]))
            continue;
        cog_window_t w = {0};
        rc = get_bands(ctx, p, src, src->surveys[i].url, bbox, size_px, &w);
        if (rc == 0 && (w.bands > 8 || (sum.u8 && w.bands != sum.bands)))
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: a picture of %d bands", src->label,
                           w.bands);
        if (rc == 0 && !sum.u8) {
            sum = w;
            missing = (double)fill_empty_pixels(sum.u8, sum.u8, sum.bands, n) / (double)n;
            continue;
        }
        if (rc == 0)
            missing = (double)fill_empty_pixels(sum.u8, w.u8, sum.bands, n) / (double)n;
        cog_window_free(&w);
    }
    if (rc == 0 && missing == 1)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s has no picture here", src->label);
    for (int k = 0; rc == 0 && k < 3; k++)
        if (band[k] > sum.bands)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: no band %d in a picture of %d",
                           src->label, band[k], sum.bands);
    uint8_t* rgb = rc == 0 ? malloc(n * 3) : NULL;
    for (size_t i = 0; rgb && i < n; i++)
        for (size_t k = 0; k < 3; k++)
            rgb[3 * i + k] = sum.u8[i * (size_t)sum.bands + (size_t)band[k] - 1];
    if (rc == 0 &&
        (!rgb || jpeg_encode_rgb(rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0))
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the picture");
    free(rgb);
    cog_window_free(&sum);
    return rc;
}
