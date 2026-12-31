// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs of a WMS that has one layer for each survey.
//
// The layers are asked for one by one, the preferred one first, until the picture is
// full. One request with all of them would do, but a server that cannot read one of
// them may leave it out without a word, and the scene then shows another year.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/coords.h"
#include "v3/fetch.h"

#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"

enum { JPEG_QUALITY = 92, TRIES = 3 };
// Less than this is not worth another request.
static const double k_some = 0.002;
// Where a layer has nothing, the server paints this. Near it JPEG blurs the colours.
#define NOTHING "0xFF00FF"
enum { BLUR_PX = 8 };

static bool is_nothing(const uint8_t* q) {
    return q[0] > 190 && q[1] < 90 && q[2] > 190;
}

size_t mosaic_nothing_mask(const uint8_t* rgba, int w, int h, uint8_t* mask) {
    // Along the rows, then along the columns.
    uint8_t* row = calloc((size_t)w * (size_t)h, 1);
    if (!row)
        return SIZE_MAX;
    for (int y = 0; y < h; y++)
        for (int x = 0, last = -BLUR_PX - 1; x < w; x++) {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            if (!is_nothing(rgba + 4 * i)) {
                row[i] |= x - last <= BLUR_PX;
                continue;
            }
            for (int k = 0; k <= BLUR_PX && k <= x && (k == 0 || x - k > last); k++)
                row[i - (size_t)k] = 1;
            last = x;
        }
    memset(mask, 0, (size_t)w * (size_t)h);
    size_t n = 0;
    for (int x = 0; x < w; x++)
        for (int y = 0, last = -BLUR_PX - 1; y < h; y++) {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            if (!row[i]) {
                mask[i] |= y - last <= BLUR_PX;
                continue;
            }
            for (int k = 0; k <= BLUR_PX && k <= y && (k == 0 || y - k > last); k++)
                mask[i - (size_t)k * (size_t)w] = 1;
            last = y;
        }
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++)
        n += mask[i];
    free(row);
    return n;
}

// One layer: its picture and where it shows nothing. A server may answer with an error
// text once and with the picture the next time.
static int get_layer(step_context_t* ctx, const provider_image_t* src, const char* layer,
                     const char* url, int size_px, decoded_image_t* img, uint8_t* mask) {
    for (int i = 1;; i++) {
        hash_t blob;
        store_handle_t h;
        if (upstream_fetch_once(ctx, url, &blob) != 0)
            return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s request (layer %s) failed", src->label,
                             layer);
        if (store_lookup(step_runner_store(ctx), &blob, &h) != 0)
            return step_fail(ctx, V3_ERR_INTERNAL, "cached picture vanished from the store");
        const bool good =
            upstream_is_jpeg(h.bytes, h.len) && jpeg_decode_rgba(h.bytes, h.len, img) == 0;
        int rc = 0;
        if (!good) {
            fetch_cache_forget(step_runner_intent_map(ctx), url);
            if (i == TRIES) {
                char what[192];
                snprintf(what, sizeof(what), "%s (layer %s)", src->label, layer);
                rc = upstream_fail_bad_body(ctx, what, url, h.bytes, h.len, "a JPEG image");
            }
        }
        store_release(step_runner_store(ctx), &h);
        if (rc != 0)
            return rc;
        if (good)
            break;
        nanosleep(&(struct timespec){.tv_nsec = 300000000L * i}, NULL);
    }
    if (img->w == size_px && img->h == size_px &&
        mosaic_nothing_mask(img->rgba, img->w, img->h, mask) != SIZE_MAX)
        return 0;
    const bool other_size = img->w != size_px || img->h != size_px;
    decoded_image_free(img);
    return other_size
               ? step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: a picture of another size", src->label)
               : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
}

int driver_wms_mosaic(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len) {
    if (src->max_px > 0 && size_px > src->max_px)
        size_px = src->max_px;
    if (!upstream_client())
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    double box[4] = {HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    for (int i = 0; i < 4; i++) {
        double lon, lat;
        if (projected_to_wgs84(p->epsg, bbox[i & 1 ? 2 : 0], bbox[i & 2 ? 3 : 1], &lon, &lat) != 0)
            return step_fail(ctx, V3_ERR_INTERNAL, "cannot place the picture");
        box[0] = fmin(box[0], lon);
        box[1] = fmin(box[1], lat);
        box[2] = fmax(box[2], lon);
        box[3] = fmax(box[3], lat);
    }

    const int e = src->northing_first ? 1 : 0; // first of the two numbers of a corner
    const size_t n = (size_t)size_px * (size_t)size_px;
    uint8_t* rgb = malloc(3 * n);
    uint8_t* missing = malloc(n);
    uint8_t* mask = malloc(n);
    int rc = rgb && missing && mask ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    size_t left = n;
    if (rc == 0) {
        memset(rgb, 255, 3 * n);
        memset(missing, 1, n);
    }
    for (size_t i = 0; rc == 0 && i < src->n_surveys && (double)left > k_some * (double)n; i++) {
        const provider_survey_t* s = &src->surveys[i];
        if (s->bounds[0] >= box[2] || s->bounds[2] <= box[0] || s->bounds[1] >= box[3] ||
            s->bounds[3] <= box[1] || (layer && strcmp(layer, s->layer) != 0))
            continue;
        char url[2048];
        const int m = snprintf(url, sizeof(url),
                               "%s?SERVICE=WMS&VERSION=1.3.0&REQUEST=GetMap&LAYERS=%s&STYLES="
                               "&CRS=EPSG:%d&BBOX=%.3f,%.3f,%.3f,%.3f&WIDTH=%d&HEIGHT=%d"
                               "&FORMAT=image/jpeg&TRANSPARENT=false&BGCOLOR=" NOTHING,
                               src->url, s->layer, p->epsg, bbox[e], bbox[1 - e], bbox[2 + e],
                               bbox[3 - e], size_px, size_px);
        if (m < 0 || (size_t)m >= sizeof(url)) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                           sizeof(url));
            break;
        }
        decoded_image_t img;
        rc = get_layer(ctx, src, s->layer, url, size_px, &img, mask);
        if (rc != 0)
            break;
        for (size_t k = 0; k < n; k++) {
            if (!missing[k] || mask[k])
                continue;
            memcpy(rgb + 3 * k, img.rgba + 4 * k, 3);
            missing[k] = 0;
            left--;
        }
        decoded_image_free(&img);
    }
    if (rc == 0 && left == n)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s: no picture of this place", src->label);
    if (rc == 0 && jpeg_encode_rgb(rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the picture");
    free(rgb);
    free(missing);
    free(mask);
    return rc;
}
