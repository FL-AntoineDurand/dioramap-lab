// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// A stand-in for infrared photographs, made from the colour ones.

#include <stdlib.h>
#include <string.h>

#include "drivers.h"
#include "jpeg_decode.h"

enum { JPEG_QUALITY = 92 };

// Half the side of the square that a pixel's colour is averaged over. A leaf or a
// tile says little: the grain of the photograph is as strong as its colour.
static const double k_half_side_m = 0.5;

// Lakes and rivers are green too, but a blue green: water swallows red, leaves
// swallow blue. What blue has over red beyond k_blue_from counts against a place.
static const double k_blue_from = 0.01;
static const double k_blue_weight = 3;

static double clamp(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

int greenness_picture(const uint8_t* rgba, int w, int h, int radius, double leaf_green,
                      uint8_t* rgb) {
    // Sums of each channel over all pixels above and left, to average any square.
    const size_t row = (size_t)w + 1;
    uint32_t* sum = calloc(row * ((size_t)h + 1) * 3, sizeof(*sum));
    if (!sum)
        return -1;
    for (size_t y = 1; y <= (size_t)h; y++)
        for (size_t x = 1; x <= (size_t)w; x++)
            for (size_t k = 0; k < 3; k++)
                sum[3 * (y * row + x) + k] =
                    rgba[4 * ((y - 1) * (size_t)w + x - 1) + k] + sum[3 * ((y - 1) * row + x) + k] +
                    sum[3 * (y * row + x - 1) + k] - sum[3 * ((y - 1) * row + x - 1) + k];
    for (int y = 0; y < h; y++) {
        const size_t y0 = (size_t)(y > radius ? y - radius : 0);
        const size_t y1 = (size_t)(y + radius + 1 < h ? y + radius + 1 : h);
        for (int x = 0; x < w; x++) {
            const size_t x0 = (size_t)(x > radius ? x - radius : 0);
            const size_t x1 = (size_t)(x + radius + 1 < w ? x + radius + 1 : w);
            const double area = (double)((x1 - x0) * (y1 - y0));
            double c[3];
            for (size_t k = 0; k < 3; k++)
                c[k] =
                    (double)(uint32_t)(sum[3 * (y1 * row + x1) + k] - sum[3 * (y0 * row + x1) + k] -
                                       sum[3 * (y1 * row + x0) + k] +
                                       sum[3 * (y0 * row + x0) + k]) /
                    area;
            // Between -1 and 1. In deep shade the colour is mostly noise: the
            // constant pulls it towards grey.
            double green = (2 * c[1] - c[0] - c[2]) / (2 * c[1] + c[0] + c[2] + 16);
            const double blue = (c[2] - c[0]) / (c[2] + c[0] + 16) - k_blue_from;
            if (blue > 0)
                green -= k_blue_weight * blue;
            // Such that (red - green) / (red + green) of the result, which is
            // where the vegetation index looks, is 0.1 at the threshold.
            const double index = clamp(0.1 + 2 * (green - leaf_green), -0.9, 0.9);
            uint8_t* o = rgb + 3 * ((size_t)y * (size_t)w + (size_t)x);
            o[0] = (uint8_t)(127.5 * (1 + index) + 0.5);
            o[1] = o[2] = (uint8_t)(127.5 * (1 - index) + 0.5);
        }
    }
    free(sum);
    return 0;
}

int driver_greenness(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const double bbox[4], int size_px, const char* layer, uint8_t** out,
                     size_t* out_len) {
    (void)layer; // names a layer of a service, and there is none here
    uint8_t* jpeg = NULL;
    size_t len = 0;
    if (p->ortho_rgb.fetch(ctx, p, &p->ortho_rgb, bbox, size_px, NULL, &jpeg, &len) != 0)
        return -1;
    decoded_image_t img;
    const int decoded = jpeg_decode_rgba(jpeg, len, &img);
    free(jpeg);
    if (decoded != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: the colour photograph is damaged",
                         src->label);
    const double px_m = (bbox[2] - bbox[0]) / img.w;
    uint8_t* rgb = malloc((size_t)img.w * (size_t)img.h * 3);
    int rc = 0;
    if (!rgb ||
        greenness_picture(img.rgba, img.w, img.h, (int)(k_half_side_m / px_m + 0.5),
                          src->leaf_green, rgb) != 0 ||
        jpeg_encode_rgb(rgb, img.w, img.h, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    free(rgb);
    decoded_image_free(&img);
    return rc;
}
