// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Photographs and terrain published as large tiled GeoTIFF files, one per sheet of
// the agency's grid, survey after survey.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cog.h"
#include "drivers.h"
#include "jpeg_decode.h"
#include "upstream.h"

enum { MAX_SHEETS = 64, READ_THREADS = 4, JPEG_QUALITY = 92 };

// One pixel in a thousand may stay without a picture: not worth an older survey.
enum { MISSING_SHARE = 1000 };

static bool touches(const double a[4], const double b[4]) {
    return a[0] < b[2] && a[2] > b[0] && a[1] < b[3] && a[3] > b[1];
}

// The sheets of one survey under the scene, read side by side.
typedef struct sheet_job {
    char url[512];
    char err[160];
    cog_result_t rc;
    cog_window_t window;
} sheet_job_t;

typedef struct sheet_queue {
    cog_client_t* client;
    const double* bbox;
    double cell_m;
    sheet_job_t* jobs;
    size_t n, next;
    pthread_mutex_t lock;
} sheet_queue_t;

static void* read_sheets(void* vq) {
    sheet_queue_t* q = vq;
    for (;;) {
        pthread_mutex_lock(&q->lock);
        const size_t i = q->next < q->n ? q->next++ : q->n;
        pthread_mutex_unlock(&q->lock);
        if (i == q->n)
            return NULL;
        sheet_job_t* job = &q->jobs[i];
        job->rc = cog_read_window(q->client, job->url, q->bbox, q->cell_m, &job->window, job->err,
                                  sizeof(job->err));
    }
}

// Returns the number of sheets, or 0 when the survey has no grid there.
static size_t list_sheets(const provider_survey_t* survey, provider_sheet_fn sheet,
                          const double bbox[4], sheet_job_t* jobs) {
    size_t n = 0;
    double b[4];
    for (double y = bbox[1]; y < bbox[3]; y = b[3])
        for (double x = bbox[0]; x < bbox[2]; x = b[2])
            if (n == MAX_SHEETS || !sheet(survey, x, y, jobs[n].url, sizeof(jobs[n].url), b) ||
                !(b[2] > x) || !(b[3] > y))
                return 0;
            else
                n++;
    return n;
}

// The picture or the heights being made.
typedef struct canvas {
    const double* bbox;
    int size_px;
    size_t missing;
    int pick[3];
    uint8_t* rgb;
    uint8_t* known; // 1 per pixel that has a picture
    float* z;
} canvas_t;

// First and last pixel, counted from `from`, whose centre is between `lo` and `hi`.
static void pixel_range(double from, double to, int n, double lo, double hi, int* first,
                        int* last) {
    const double px = (to - from) / n;
    *first = (int)fmin(fmax(ceil((lo - from) / px - 0.5), 0), n);
    *last = (int)fmin(fmax(floor((hi - from) / px - 0.5), -1), n - 1);
}

// Returns -1 when the file does not hold what the canvas needs.
static int paint(canvas_t* cv, const cog_window_t* w) {
    if (cv->z ? !w->f32 : !w->u8)
        return -1;
    if (!cv->z)
        for (int k = 0; k < 3; k++)
            if (cv->pick[k] >= w->bands)
                return -1;
    const double* b = cv->bbox;
    const double px = (b[2] - b[0]) / cv->size_px, py = (b[3] - b[1]) / cv->size_px;
    int c0, c1, r0, r1;
    pixel_range(b[0], b[2], cv->size_px, w->x0, w->x0 + w->w * w->cell_m, &c0, &c1);
    // Rows go south.
    pixel_range(-b[3], -b[1], cv->size_px, -w->y0, -w->y0 + w->h * w->cell_m, &r0, &r1);
    for (int r = r0; r <= r1; r++) {
        const double y = b[3] - (r + 0.5) * py;
        for (int c = c0; c <= c1; c++) {
            const size_t i = (size_t)r * (size_t)cv->size_px + (size_t)c;
            const double x = b[0] + (c + 0.5) * px;
            if (cv->z) {
                if (cv->z[i] == PROVIDER_NO_DATA_M &&
                    (cv->z[i] = cog_sample_f32(w, x, y)) != PROVIDER_NO_DATA_M)
                    cv->missing--;
            } else if (!cv->known[i] && cog_sample_u8(w, x, y, cv->pick, 3, cv->rgb + 3 * i)) {
                cv->known[i] = 1;
                cv->missing--;
            }
        }
    }
    return 0;
}

static int paint_survey(step_context_t* ctx, cog_client_t* client, const char* label,
                        const provider_survey_t* survey, provider_sheet_fn sheet, double cell_m,
                        canvas_t* cv) {
    sheet_job_t* jobs = calloc(MAX_SHEETS, sizeof(*jobs));
    if (!jobs)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    sheet_queue_t q = {.client = client, .bbox = cv->bbox, .cell_m = cell_m, .jobs = jobs};
    q.n = list_sheets(survey, sheet, cv->bbox, jobs);
    int rc =
        q.n > 0 ? 0
                : step_fail(ctx, V3_ERR_INVALID_INPUT,
                            "%s: the area is off the grid of %s, or too large", label, survey->url);
    pthread_mutex_init(&q.lock, NULL);
    pthread_t threads[READ_THREADS];
    size_t started = 0;
    while (rc == 0 && started < READ_THREADS - 1 && started + 1 < q.n &&
           pthread_create(&threads[started], NULL, read_sheets, &q) == 0)
        started++;
    read_sheets(&q);
    for (size_t i = 0; i < started; i++)
        pthread_join(threads[i], NULL);
    pthread_mutex_destroy(&q.lock);

    for (size_t i = 0; i < q.n; i++) {
        sheet_job_t* job = &jobs[i];
        if (job->rc == COG_OK && rc == 0 && paint(cv, &job->window) != 0)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT, "%s: %s holds another kind of data", label,
                           job->url);
        else if ((job->rc == COG_HTTP || job->rc == COG_BAD_FILE) && rc == 0)
            rc = step_fail(ctx, job->rc == COG_HTTP ? V3_ERR_UPSTREAM_HTTP : V3_ERR_UPSTREAM_FORMAT,
                           "%s: %s cannot be read: %s", label, job->url, job->err);
        cog_window_free(&job->window);
    }
    free(jobs);
    return rc;
}

static int paint_surveys(step_context_t* ctx, const char* label, const provider_survey_t* surveys,
                         size_t n_surveys, provider_sheet_fn sheet, canvas_t* cv) {
    cog_client_t* client = cog_client_new(ctx, upstream_client());
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    const size_t cells = (size_t)cv->size_px * (size_t)cv->size_px;
    const double cell_m = (cv->bbox[2] - cv->bbox[0]) / cv->size_px;
    cv->missing = cells;
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < n_surveys && cv->missing > cells / MISSING_SHARE; i++)
        if (touches(surveys[i].bounds, cv->bbox))
            rc = paint_survey(ctx, client, label, &surveys[i], sheet, cell_m, cv);
    cog_client_free(client);
    return rc;
}

int driver_cog_photos(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len) {
    (void)p;
    canvas_t cv = {.bbox = bbox, .size_px = size_px};
    if (sscanf(layer ? layer : src->layer, "%d,%d,%d", &cv.pick[0], &cv.pick[1], &cv.pick[2]) !=
            3 ||
        cv.pick[0] < 1 || cv.pick[1] < 1 || cv.pick[2] < 1)
        return step_fail(ctx, V3_ERR_INVALID_INPUT, "%s: bands are given as \"4,1,2\"", src->label);
    for (int k = 0; k < 3; k++)
        cv.pick[k]--;
    const size_t cells = (size_t)size_px * (size_t)size_px;
    cv.rgb = malloc(cells * 3);
    cv.known = calloc(cells, 1);
    int rc = cv.rgb && cv.known ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    if (rc == 0) {
        memset(cv.rgb, 255, cells * 3); // white where there is no photograph
        rc = paint_surveys(ctx, src->label, src->surveys, src->n_surveys, src->sheet, &cv);
    }
    if (rc == 0 && cv.missing == cells)
        rc = step_fail(ctx, V3_ERR_NO_DATA, "%s has no picture here", src->label);
    if (rc == 0 && jpeg_encode_rgb(cv.rgb, size_px, size_px, JPEG_QUALITY, out, out_len) != 0)
        rc = step_fail(ctx, V3_ERR_INTERNAL, "cannot write the picture");
    free(cv.rgb);
    free(cv.known);
    return rc;
}

int driver_cog_terrain(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                       const double bbox[4], int size_px, const char* layer, float** out) {
    (void)layer;
    const size_t cells = (size_t)size_px * (size_t)size_px;
    canvas_t cv = {.bbox = bbox, .size_px = size_px, .z = malloc(cells * sizeof(float))};
    if (!cv.z)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    for (size_t i = 0; i < cells; i++)
        cv.z[i] = PROVIDER_NO_DATA_M;
    if (paint_surveys(ctx, src->label, src->surveys, src->n_surveys, src->sheet, &cv) != 0) {
        free(cv.z);
        return -1;
    }
    return finish_elevation(ctx, p, src, size_px, cv.z, out);
}
