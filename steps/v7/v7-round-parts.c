// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-round-parts — finds the cones and domes of every building and takes their
// laser points out, so that the steps that follow look for flat roofs in the
// rest. v7-close-shape puts them back. A building without a round part goes
// through unchanged. See v7-round-parts-impl.h for the method.
//
// Reads:
//   lidar-positions, lidar-classifications
//   extracted-buildings     (array, the records of extract-buildings)
//   building-local-frames   (array)
// Writes:
//   per-building-records    (array, the same records without the points of round parts)
//   round-parts             (array, layout in v7-round-parts-impl.h)

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/blob.h"
#include "v3/safe_alloc.h"
#include "v3/step.h"
#include "v7-polygon-primitives.h"
#include "v7-round-parts-impl.h"

#define HEADER_BYTES     68
#define GROUND           2
#define BUILDING         6
#define OWN_SHARE        0.5    // of a round part must stand in the footprint: else it is a neighbour's
#define PAST_M           0.25   // points of its wall lie up to this far outside the eave,
#define WALL_M           0.45   // and this far inside
#define BELOW_ROOF_M     0.3    // points this far below the round roof still belong to it
#define FLOOR_REACH_M    3.0    // ground points up to this far from the eave give the floor

typedef struct record {
    const uint8_t*  bytes;
    size_t          len, idx_off;
    uint32_t        n_verts, n_pts;
    const uint8_t*  idx;       // u32 × n_pts, may be unaligned
    double          c[3];
} record_t;

static int load_record(step_context_t* ctx, size_t i, record_t* r) {
    const uint8_t* frame = NULL;
    size_t frame_len = 0;
    uint32_t schema;
    memset(r, 0, sizeof(*r));
    if (step_array_read_bytes(ctx, "extracted-buildings", i, &r->bytes, &r->len) != 0 || !r->bytes || r->len < HEADER_BYTES) return -1;
    memcpy(&schema, r->bytes, 4);
    memcpy(&r->n_verts, r->bytes + 4, 4);
    memcpy(&r->n_pts, r->bytes + 8, 4);
    r->idx_off = HEADER_BYTES + (size_t)r->n_verts * 24;
    if (schema != 1 || r->idx_off + (size_t)r->n_pts * 4 > r->len) return -1;
    r->idx = r->bytes + r->idx_off;
    if (step_array_read_bytes(ctx, "building-local-frames", i, &frame, &frame_len) != 0 || !frame || frame_len < sizeof(r->c)) return -1;
    memcpy(r->c, frame, sizeof(r->c));
    return 0;
}

// True when enough of the round part stands in the footprint u, v (building-local).
static bool is_own(const v7_rp_part_t* p, const double* u, const double* v, uint32_t n) {
    int in = 0, all = 0;
    for (double y = -0.95; y < 1.0; y += 0.1)
        for (double x = -0.95; x < 1.0; x += 0.1) {
            if (x * x + y * y > 1.0) continue;
            all++;
            in += v7_pt_in_poly(p->cx + x * p->radius, p->cy + y * p->radius, u, v, (int)n);
        }
    return n >= 3 && in >= OWN_SHARE * all;
}

static bool belongs(const v7_rp_part_t* p, const double* q) {
    const double r = hypot(q[0] - p->cx, q[1] - p->cy);
    if (r >= p->radius + PAST_M) return false;
    double eave = INFINITY;
    for (uint32_t i = 0; i < p->n_rings; i++) eave = fmin(eave, p->rings[i].z);
    return q[2] > v7_rp_height(p, r) - BELOW_ROOF_M || (r > p->radius - WALL_M && q[2] < eave);
}

// Median height of the ground around the part, or of all ground of the building.
static double floor_near(const v7_rp_part_t* p, const double* local, const uint8_t* cls, size_t n, double* z) {
    for (int near = 1; near >= 0; near--) {
        size_t m = 0;
        for (size_t i = 0; i < n; i++)
            if (cls[i] == GROUND && (!near || hypot(local[3 * i] - p->cx, local[3 * i + 1] - p->cy) < p->radius + FLOOR_REACH_M))
                z[m++] = local[3 * i + 2];
        if (m < 5) continue;
        // Median by halving the range: the order of the points does not matter.
        double lo = INFINITY, hi = -INFINITY;
        for (size_t i = 0; i < m; i++) { lo = fmin(lo, z[i]); hi = fmax(hi, z[i]); }
        for (int k = 0; k < 40; k++) {
            const double mid = 0.5 * (lo + hi);
            size_t below = 0;
            for (size_t i = 0; i < m; i++) below += z[i] <= mid;
            if (2 * below < m) lo = mid; else hi = mid;
        }
        return hi;
    }
    double low = INFINITY;
    for (size_t i = 0; i < n; i++) low = fmin(low, local[3 * i + 2]);
    return low;
}

// One building: its record without the points of round parts, and the parts.
static int do_building(const record_t* r, const double* positions, const uint8_t* classes, size_t n_positions,
                       blob_t* records, blob_t* round) {
    int rc = -1;
    const size_t n = r->n_pts;
    double* local = (double*)safe_malloc_array(n + 1, 6 * sizeof(double));
    uint8_t* cls = (uint8_t*)safe_malloc_array(n + 1, 1);
    double* outline = (double*)safe_malloc_array((size_t)r->n_verts + 1, 2 * sizeof(double));
    uint8_t* rec = (uint8_t*)safe_malloc_array(r->len, 1);
    uint8_t* made = NULL;
    v7_rp_part_t* parts = NULL;
    size_t n_parts = 0, own = 0, m = 0;
    if (!local || !cls || !outline || !rec) goto done;
    double *roof = local + 3 * (n + 1), *u = outline, *v = outline + r->n_verts;
    for (size_t i = 0; i < n; i++) {
        uint32_t g;
        memcpy(&g, r->idx + 4 * i, 4);
        const bool ok = g < n_positions;
        for (size_t a = 0; a < 3; a++) local[3 * i + a] = ok ? positions[3 * (size_t)g + a] - r->c[a] : 0.0;
        cls[i] = ok ? classes[g] : 0;
        if (cls[i] == BUILDING) memcpy(roof + 3 * m++, local + 3 * i, 3 * sizeof(double));
    }
    if (v7_rp_find(roof, m, &parts, &n_parts) != 0) goto done;
    for (uint32_t k = 0; k < r->n_verts; k++) {
        double xy[2];
        memcpy(xy, r->bytes + HEADER_BYTES + 24 * (size_t)k, sizeof(xy));
        u[k] = xy[0] - r->c[0];
        v[k] = xy[1] - r->c[1];
    }
    for (size_t k = 0; k < n_parts; k++) {
        if (!is_own(&parts[k], u, v, r->n_verts)) continue;
        parts[own] = parts[k];
        parts[own].floor_z = floor_near(&parts[own], local, cls, n, roof);
        own++;
    }

    uint32_t kept = 0;
    memcpy(rec, r->bytes, r->len);
    for (size_t i = 0; i < n; i++) {
        bool gone = false;
        for (size_t k = 0; k < own && !gone; k++) gone = cls[i] != GROUND && belongs(&parts[k], local + 3 * i);
        if (!gone) memcpy(rec + r->idx_off + 4 * (size_t)kept++, r->idx + 4 * i, 4);
    }
    memcpy(rec + 8, &kept, 4);
    if (blob_push(records, rec, own ? r->idx_off + 4 * (size_t)kept : r->len) != 0) goto done;

    const uint32_t head[2] = {V7_RP_SCHEMA, (uint32_t)own};
    const size_t len = sizeof(head) + own * sizeof(*parts);
    made = (uint8_t*)safe_malloc_array(len, 1);
    if (!made) goto done;
    memcpy(made, head, sizeof(head));
    if (own) memcpy(made + sizeof(head), parts, own * sizeof(*parts));
    rc = blob_push(round, made, len);
done:
    free(local);
    free(cls);
    free(outline);
    free(rec);
    free(made);
    free(parts);
    return rc;
}

static int v7_round_parts_exec(step_context_t* ctx) {
    const size_t n = step_array_len(ctx, "extracted-buildings");
    if (step_array_len(ctx, "building-local-frames") != n) {
        fprintf(stderr, "[v7-round-parts] count mismatch across per-bldg arrays\n");
        return -1;
    }
    size_t pos_bytes = 0, cls_bytes = 0;
    const double* positions = (const double*)step_read(ctx, "lidar-positions", &pos_bytes);
    const uint8_t* classes = (const uint8_t*)step_read(ctx, "lidar-classifications", &cls_bytes);
    size_t n_positions = positions ? pos_bytes / (3 * sizeof(double)) : 0;
    const bool ready = classes && cls_bytes >= n_positions;
    blob_t records = {0}, round = {0};
    int rc = 0;
    for (size_t i = 0; i < n && rc == 0; i++) {
        record_t r;
        if (ready && load_record(ctx, i, &r) == 0) {
            rc = do_building(&r, positions, classes, n_positions, &records, &round);
            continue;
        }
        const uint8_t* bytes = NULL;     // pass it on as it is
        size_t len = 0;
        if (step_array_read_bytes(ctx, "extracted-buildings", i, &bytes, &len) != 0) len = 0;
        rc = blob_push(&records, bytes, len);
        if (rc == 0) rc = blob_push(&round, NULL, 0);
    }
    if (rc == 0) rc = emit_blob(ctx, "per-building-records", &records);
    if (rc == 0) rc = emit_blob(ctx, "round-parts", &round);
    blob_free(&records);
    blob_free(&round);
    return rc;
}

static const step_read_t v7_round_parts_reads[] = {
    {.name = "lidar-positions"},
    {.name = "lidar-classifications"},
    {.name = "extracted-buildings",   .array = true},
    {.name = "building-local-frames", .array = true},
};

static const step_write_t v7_round_parts_writes[] = {
    {.name = "per-building-records", .kind = AK_ARRAY_INLINE, .visibility = STEP_VIS_PUBLIC, .array = true},
    {.name = "round-parts",          .kind = AK_ARRAY_INLINE, .visibility = STEP_VIS_PUBLIC, .array = true},
};

const step_def_t v7_round_parts_def = {
    .name             = "v7-round-parts",
    .version          = 1,
    .reads            = v7_round_parts_reads,
    .n_reads          = sizeof(v7_round_parts_reads) / sizeof(v7_round_parts_reads[0]),
    .writes           = v7_round_parts_writes,
    .n_writes         = sizeof(v7_round_parts_writes) / sizeof(v7_round_parts_writes[0]),
    .compute_location = STEP_CL_CPU,
    .streaming        = false,
    .exec             = v7_round_parts_exec,
};
