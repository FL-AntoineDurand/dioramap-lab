// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-roof-outlines — step wrapper. Gives every roof of the graph from
// v7-boundary-topology its outline, see v7-roof-outlines-impl.h for the method.
//
// Reads:
//   lidar-positions
//   bi-directions, lidar-classifications   (optional: without them beams count as
//                                           vertical, and trees as any other point)
//   per-building-records, building-local-frames, grm-owner, round-parts,
//   boundary-topology-roof-graph   (arrays, one item per building)
//   A building without points is a neighbour of which only the outline is known.
//
// Writes:
//   roof-outlines-graph     (array: the graph, with CORNERS and POLYGON_PATHS
//                            of its roofs)

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/blob.h"
#include "v3/safe_alloc.h"
#include "v3/step.h"
#include "v7-perbldg-gather.h"
#include "v7-roof-graph-format.h"
#include "v7-roof-outlines-impl.h"
#include "v7-round-parts-impl.h"

#define REC_HEAD_BYTES 68   // per-building-records, before the outline
#define NEIGHBOUR_M 0.3    // between points laid inside the outline of a neighbour
#define FLAT_SLOPE  0.08    // rise per metre under which a roof has no direction of its own

static size_t pad8(size_t n) { return (n + 7) & ~(size_t)7; }

typedef struct outline { uint32_t plane; double* xy; size_t n; double normal[3], d; } outline_t;

static double slope_of(const rg_plane_record_t* p) { return hypot(p->normal[0], p->normal[1]) / fabs(p->normal[2]); }

// Direction that most sloped roofs of the building follow, up to quarter turns.
static double main_angle(const rg_plane_record_t* planes, uint32_t n) {
    double x = 0.0, y = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        const rg_plane_record_t* p = &planes[i];
        if (!rg_plane_is_roof_candidate(p) || fabs(p->normal[2]) < 0.05 || slope_of(p) < FLAT_SLOPE) continue;
        const double a = 4.0 * atan2(p->normal[1], p->normal[0]);
        x += p->n_pts * cos(a);
        y += p->n_pts * sin(a);
    }
    return x == 0.0 && y == 0.0 ? NAN : atan2(y, x) / 4.0;
}

static int emit(rg_writer_t* w, const outline_t* o, size_t n) {
    uint32_t id = 0;
    if (rg_writer_section_begin(w, RG_SECT_CORNERS, 0) != 0) return -1;
    for (size_t k = 0; k < n; k++)
        for (size_t i = 0; i < o[k].n; i++, id++) {
            // One plane, one source byte, no ridges.
            uint8_t rec[56] = {0};
            const uint32_t one = 1;
            const double x = o[k].xy[2 * i], y = o[k].xy[2 * i + 1];
            const double p[3] = {x, y, -(o[k].normal[0] * x + o[k].normal[1] * y + o[k].d) / o[k].normal[2]};
            memcpy(rec, &id, 4);
            memcpy(rec + 8, p, sizeof(p));
            memcpy(rec + 32, &one, 4);
            memcpy(rec + 40, &o[k].plane, 4);
            if (rg_writer_record(w, rec, sizeof(rec)) != 0) return -1;
        }
    if (rg_writer_section_end(w) != 0) return -1;
    if (rg_writer_section_begin(w, RG_SECT_POLYGON_PATHS, 0) != 0) return -1;
    id = 0;
    for (size_t k = 0; k < n; k++) {
        const uint32_t m = (uint32_t)o[k].n;
        const size_t len = pad8(8 + 4 * (size_t)m);
        uint8_t* rec = (uint8_t*)safe_calloc_array(len, 1);
        if (!rec) return -1;
        memcpy(rec, &o[k].plane, 4);
        memcpy(rec + 4, &m, 4);
        for (uint32_t i = 0; i < m; i++, id++) memcpy(rec + 8 + 4 * (size_t)i, &id, 4);
        const int rc = rg_writer_record(w, rec, len);
        free(rec);
        if (rc != 0) return -1;
    }
    return rg_writer_section_end(w);
}

typedef struct building {
    const uint32_t* gidx;
    const int16_t*  owner;
    uint32_t        n_pts;
} building_t;

static int do_building(const uint8_t* bytes, size_t len, const building_t* b, int first_owner, const v7_ro_beams_t* beams,
                       const v7_ro_scan_t* scan, const v7_ro_disc_t* towers, size_t n_towers, blob_t* out) {
    int rc = -1;
    const double* positions = beams->xyz;
    const size_t n_positions = beams->n;
    rg_reader_t r;
    rg_writer_t w;
    rg_writer_init(&w);
    const uint8_t* sect = NULL;
    size_t slen = 0, n_out = 0, tlv_len = 0;
    uint32_t n = 0, stride = 0;
    size_t room = 64;       // for outlines
    rg_plane_record_t* planes = NULL;
    outline_t* o = NULL;
    double *xy = NULL, *house = NULL;
    v7_ro_scan_t near = *scan;
    uint8_t* tlv = NULL;
    if (rg_reader_open(&r, bytes, len) != 0) goto done;
    if (rg_reader_section(&r, RG_SECT_PLANES, &sect, &slen) == 0) rg_section_header(sect, slen, &n, &stride);
    if (stride != sizeof(*planes)) n = 0;
    planes = (rg_plane_record_t*)safe_calloc_array((size_t)n + 1, sizeof(*planes));
    o = (outline_t*)safe_calloc_array(room, sizeof(*o));
    xy = (double*)safe_malloc_array((size_t)b->n_pts + 1, 2 * sizeof(double));
    house = (double*)safe_malloc_array((size_t)b->n_pts + 1, 2 * sizeof(double));
    if (!planes || !o || !xy || !house) goto done;
    if (n) memcpy(planes, sect + RG_SECTION_HEADER_BYTES, (size_t)n * sizeof(*planes));
    const double angle = main_angle(planes, n);
    near.house = house;
    for (uint32_t k = 0; k < b->n_pts; k++) {
        if (b->owner[k] < 0 || b->gidx[k] >= n_positions) continue;
        bool roof = false;
        for (uint32_t i = 0; i < n && !roof; i++)
            roof = planes[i].id == (uint32_t)b->owner[k] && rg_plane_is_roof_candidate(&planes[i]) && fabs(planes[i].normal[2]) >= 0.05;
        if (!roof) continue;
        house[2 * near.n_house] = positions[3 * (size_t)b->gidx[k]];
        house[2 * near.n_house++ + 1] = positions[3 * (size_t)b->gidx[k] + 1];
    }
    for (uint32_t i = 0; i < n; i++) {
        const rg_plane_record_t* p = &planes[i];
        const bool other = p->plane_type == RG_PLANE_TYPE_OTHER && !(p->flags & RG_PLANE_REJECTED);   // hides the wall behind it
        if (!(other || rg_plane_is_roof_candidate(p)) || fabs(p->normal[2]) < 0.05) continue;
        size_t m = 0;
        for (uint32_t k = 0; k < b->n_pts; k++) {
            if (b->owner[k] < 0 || (uint32_t)b->owner[k] != p->id || b->gidx[k] >= n_positions) continue;
            xy[2 * m] = positions[3 * (size_t)b->gidx[k]];
            xy[2 * m + 1] = positions[3 * (size_t)b->gidx[k] + 1];
            m++;
        }
        const double plane[4] = {p->normal[0], p->normal[1], p->normal[2], p->d};
        const int own = first_owner + (int)p->id;
        // One outline for each separate area of the plane: two roofs can lie on one plane.
        bool first = true;
        while (m) {
            if (n_out == room) {
                outline_t* more = (outline_t*)safe_realloc_array(o, 2 * room, sizeof(*o));
                if (!more) goto done;
                o = more;
                room *= 2;
            }
            outline_t* q = &o[n_out];
            *q = (outline_t){.plane = p->id, .normal = {p->normal[0], p->normal[1], p->normal[2]}, .d = p->d};
            v7_ro_scan_t at;
            if (v7_ro_scan_at_roof(&at, &near, beams, plane, xy, m, own) != 0) goto done;
            const int drawn = v7_ro_outline(xy, m, slope_of(p) < FLAT_SLOPE ? angle : atan2(p->normal[1], p->normal[0]), own,
                                            &at, towers, n_towers, &q->xy, &q->n);
            v7_ro_scan_free(&at);
            if (drawn != 0) goto done;
            if (!q->n) break;
            if (first || v7_ro_is_next_roof(q->xy, q->n, xy, m, scan)) n_out++;
            const size_t left = v7_ro_points_left(q->xy, q->n, xy, m);
            if (o + n_out == q) { free(q->xy); q->xy = NULL; }
            if (left == m) break;
            m = left;
            first = false;
        }
    }
    static const uint32_t REPLACED[] = {RG_SECT_CORNERS, RG_SECT_EDGES, RG_SECT_POLYGON_PATHS, RG_SECT_POLYGON_HOLES};
    if (rg_writer_passthrough_n(&w, &r, REPLACED, sizeof(REPLACED) / sizeof(REPLACED[0])) != 0) goto done;
    if (emit(&w, o, n_out) != 0 || rg_writer_finalize(&w, &tlv, &tlv_len) != 0) goto done;
    rc = blob_push(out, tlv, tlv_len);
done:
    if (o) for (size_t i = 0; i < n_out; i++) free(o[i].xy);
    free(o);
    free(planes);
    free(xy);
    free(house);
    free(tlv);
    rg_writer_free(&w);
    return rc;
}

// Outline of building i in plan, x y z per corner, or NULL.
static const double* footprint_of(step_context_t* ctx, size_t i, uint32_t* n) {
    const uint8_t* rec = NULL;
    size_t len = 0;
    if (step_array_read_bytes(ctx, "per-building-records", i, &rec, &len) != 0 || !rec || len < REC_HEAD_BYTES) return NULL;
    memcpy(n, rec + 4, 4);
    if (*n < 3 || (len - REC_HEAD_BYTES) / 24 < *n) return NULL;
    return (const double*)(const void*)(rec + REC_HEAD_BYTES);
}

typedef struct seen { double* xy; int* owner; size_t n, cap; } seen_t;

static int see(seen_t* s, double x, double y, int owner) {
    if (s->n == s->cap) {
        const size_t cap = s->cap ? 2 * s->cap : 4096;
        double* xy = (double*)safe_realloc_array(s->xy, cap, 2 * sizeof(*xy));
        if (xy) s->xy = xy;
        int* own = (int*)safe_realloc_array(s->owner, cap, sizeof(*own));
        if (own) s->owner = own;
        if (!xy || !own) return -1;
        s->cap = cap;
    }
    s->xy[2 * s->n] = x;
    s->xy[2 * s->n + 1] = y;
    s->owner[s->n++] = owner;
    return 0;
}

// A building computed by itself comes with the outlines of its neighbours but
// without their points. Lay points inside such an outline, as far as the scan
// goes: the roof of the building ends there.
static int see_neighbour(seen_t* s, const double* ring, uint32_t n, const double box[4]) {
    double y0 = INFINITY, y1 = -INFINITY;
    for (uint32_t i = 0; i < n; i++) { y0 = fmin(y0, ring[3 * i + 1]); y1 = fmax(y1, ring[3 * i + 1]); }
    y0 = fmax(y0, box[1]);
    y1 = fmin(y1, box[3]);
    for (double y = y0 + 0.5 * NEIGHBOUR_M; y < y1; y += NEIGHBOUR_M)
        for (double x = box[0]; x < box[2]; x += NEIGHBOUR_M) {
            bool in = false;
            for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
                const double *a = ring + 3 * (size_t)i, *b = ring + 3 * (size_t)j;
                if ((a[1] > y) != (b[1] > y) && x < a[0] + (y - a[1]) / (b[1] - a[1]) * (b[0] - a[0])) in = !in;
            }
            if (in && see(s, x, y, -1) != 0) return -1;
        }
    return 0;
}

static int v7_roof_outlines_exec(step_context_t* ctx) {
    const size_t n = step_array_len(ctx, "per-building-records");
    if (step_array_len(ctx, "building-local-frames") != n || step_array_len(ctx, "grm-owner") != n ||
        step_array_len(ctx, "round-parts") != n || step_array_len(ctx, "boundary-topology-roof-graph") != n) {
        fprintf(stderr, "[v7-roof-outlines] count mismatch across per-bldg arrays\n");
        return -1;
    }
    size_t pos_bytes = 0;
    const double* positions = (const double*)step_read(ctx, "lidar-positions", &pos_bytes);
    const size_t n_positions = positions ? pos_bytes / (3 * sizeof(double)) : 0;
    size_t dir_bytes = 0, cls_bytes = 0;
    v7_ro_beams_t beams = {.xyz = positions, .n = n_positions};
    beams.dir = (const float*)step_read(ctx, "bi-directions", &dir_bytes);
    beams.cls = (const uint8_t*)step_read(ctx, "lidar-classifications", &cls_bytes);
    if (dir_bytes < n_positions * 3 * sizeof(float)) beams.dir = NULL;
    if (cls_bytes < n_positions) beams.cls = NULL;
    int rc = -1;
    blob_t out = {0};
    v7_ro_scan_t scan = {0};
    seen_t all = {0};       // x, y and roof of every point of the scan, -1 for something else
    double box[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY};
    building_t* b = (building_t*)safe_calloc_array(n + 1, sizeof(*b));
    if (!b) goto done;
    for (size_t i = 0; i < n_positions; i++) {
        const double x = positions[3 * i], y = positions[3 * i + 1];
        if (see(&all, x, y, -1) != 0) goto done;
        box[0] = fmin(box[0], x); box[1] = fmin(box[1], y);
        box[2] = fmax(box[2], x); box[3] = fmax(box[3], y);
    }
    // Roof k of building i is number i * MAX_ROOFS + k.
    enum { MAX_ROOFS = 32768 };
    for (size_t i = 0; i < n; i++) {
        double c[3];
        const uint8_t* own = NULL;
        size_t len = 0;
        if (v7_per_bldg_load_frame(ctx, i, &b[i].gidx, &b[i].n_pts, &c[0], &c[1], &c[2]) != 0 ||
            step_array_read_bytes(ctx, "grm-owner", i, &own, &len) != 0 || len < b[i].n_pts * sizeof(int16_t)) {
            b[i].n_pts = 0;
            continue;
        }
        b[i].owner = (const int16_t*)(const void*)own;
        for (uint32_t k = 0; k < b[i].n_pts; k++)
            if (b[i].owner[k] >= 0 && b[i].gidx[k] < n_positions) all.owner[b[i].gidx[k]] = (int)i * MAX_ROOFS + b[i].owner[k];
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t n_ring = 0;
        const double* ring = b[i].n_pts ? NULL : footprint_of(ctx, i, &n_ring);
        if (ring && see_neighbour(&all, ring, n_ring, box) != 0) goto done;
    }
    if (v7_ro_scan_init(&scan, all.xy, all.owner, all.n) != 0) goto done;
    rc = 0;
    for (size_t i = 0; i < n && rc == 0; i++) {
        const uint8_t *bytes = NULL, *round = NULL, *from = NULL, *frame = NULL;
        size_t len = 0, round_len = 0, frame_len = 0;
        double c[3];
        if (step_array_read_bytes(ctx, "boundary-topology-roof-graph", i, &bytes, &len) != 0 || !bytes || len < 32 || !b[i].n_pts) {
            rc = blob_push(&out, NULL, 0);
            continue;
        }
        if (step_array_read_bytes(ctx, "round-parts", i, &round, &round_len) != 0) round_len = 0;
        size_t n_towers = v7_rp_record_parts(round, round_len, &from);
        if (step_array_read_bytes(ctx, "building-local-frames", i, &frame, &frame_len) != 0 || !frame || frame_len < sizeof(c)) n_towers = 0;
        else memcpy(c, frame, sizeof(c));
        v7_ro_disc_t* towers = (v7_ro_disc_t*)safe_malloc_array(n_towers + 1, sizeof(*towers));
        if (!towers) { rc = -1; break; }
        for (size_t k = 0; k < n_towers; k++) {
            v7_rp_part_t p;
            memcpy(&p, from + k * sizeof(p), sizeof(p));
            towers[k] = (v7_ro_disc_t){p.cx + c[0], p.cy + c[1], p.radius};
        }
        rc = do_building(bytes, len, &b[i], (int)i * MAX_ROOFS, &beams, &scan, towers, n_towers, &out);
        free(towers);
        if (rc != 0) fprintf(stderr, "[v7-roof-outlines] bldg %zu failed\n", i);
    }
    if (rc == 0) rc = emit_blob(ctx, "roof-outlines-graph", &out);
done:
    v7_ro_scan_free(&scan);
    blob_free(&out);
    free(all.xy);
    free(all.owner);
    free(b);
    return rc;
}

static const step_read_t v7_roof_outlines_reads[] = {
    {.name = "lidar-positions"},
    {.name = "bi-directions"},
    {.name = "lidar-classifications"},
    {.name = "per-building-records",         .array = true},
    {.name = "building-local-frames",        .array = true},
    {.name = "grm-owner",                    .array = true},
    {.name = "round-parts",                  .array = true},
    {.name = "boundary-topology-roof-graph", .array = true},
};

static const step_write_t v7_roof_outlines_writes[] = {
    {.name = "roof-outlines-graph", .kind = AK_ARRAY_INLINE, .visibility = STEP_VIS_PUBLIC, .array = true},
};

const step_def_t v7_roof_outlines_def = {
    .name             = "v7-roof-outlines",
    .version          = 5,  // v5: every separate area of a plane gets an outline, and the wheel no longer rolls to and fro between two points; v4: sees the scan along the laser beams, trees over a roof do not end it; v3: planes typed OTHER get an outline too, so that walls can stand on them
    .reads            = v7_roof_outlines_reads,
    .n_reads          = sizeof(v7_roof_outlines_reads) / sizeof(v7_roof_outlines_reads[0]),
    .writes           = v7_roof_outlines_writes,
    .n_writes         = sizeof(v7_roof_outlines_writes) / sizeof(v7_roof_outlines_writes[0]),
    .compute_location = STEP_CL_CPU,
    .streaming        = false,
    .exec             = v7_roof_outlines_exec,
};
