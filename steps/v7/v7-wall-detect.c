// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-wall-detect — step wrapper. Consumes the per-bldg roof-graph TLV from
// v7-roof-outlines, the LiDAR positions, the per-bldg grm-owner and the
// per-bldg thresholds. Runs v7_wd_compute per building and emits:
//
//   - wall-detect-roof-graph (per-bldg TLV) — upstream with PLANES (new walls
//     appended), CORNERS (4 per wall appended) and POLYGON_PATHS (outlines of
//     raw wall planes replaced by the built walls). The rest passes through.
//
//   - wd-owner (per-bldg ARRAY_INLINE I16) — grm-owner with the unassigned
//     points found on a wall given to that wall plane.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jansson.h>

#include "v3/artifact.h"
#include "v3/safe_alloc.h"
#include "v3/json_int.h"
#include "v3/blob.h"
#include "v3/step.h"
#include "v7-derive-thresholds.h"
#include "v7-wall-detect-impl.h"
#include "v7-perbldg-gather.h"  // v7_per_bldg_load_frame (#72c Family B)
#include "v7-roof-graph-format.h"

#define BLF_RECORD_BYTES 72

// ── Axis convention ──────────────────────────────────────────────
//
// See v7-boundary-classify.c for the full explanation. v3 stores
// z-up; the impl is hardcoded y-up (matches the bench harness reading
// v2 dumps directly). Swap z-up→y-up at every input parse / per-bldg
// subset, swap y-up→z-up at every TLV / artifact emit.
//
//   v3 (z-up) → v2 (y-up):  (X, Y, Z) → (X,  Z, -Y)
//   v2 (y-up) → v3 (z-up):  (X, Y, Z) → (X, -Z,  Y)

static inline void axis_zup_to_yup_d(double p[3]) {
    const double x = p[0], y = p[1], z = p[2];
    p[0] = x; p[1] = z; p[2] = -y;
}
static inline void axis_yup_to_zup_d(double p[3]) {
    const double x = p[0], y = p[1], z = p[2];
    p[0] = x; p[1] = -z; p[2] = y;
}
static inline void axis_zup_to_yup_f(float p[3]) {
    const float x = p[0], y = p[1], z = p[2];
    p[0] = x; p[1] = z; p[2] = -y;
}

// ── Params ────────────────────────────────────────────────────────

static int parse_params(const char* params_str, v7_wd_params_t* p) {
    v7_wd_params_default(p);
    if (!params_str) return 0;
    json_error_t je;
    json_t* obj = json_loads(params_str, 0, &je);
    if (!obj) return -1;
    int rc = 0;
    if (json_number_or_default(json_object_get(obj, "overhangCapM"), 0.0, 10.0, "overhangCapM", &p->overhang_cap_m) != 0) rc = -1;
    if (json_number_or_default(json_object_get(obj, "defaultOverhangM"), 0.0, 10.0, "defaultOverhangM", &p->default_overhang_m) != 0) rc = -1;
    if (json_number_or_default(json_object_get(obj, "mergeAngleDeg"), 0.0, 180.0, "mergeAngleDeg", &p->merge_angle_deg) != 0) rc = -1;
    if (json_number_or_default(json_object_get(obj, "pointMatchDistM"), 0.0, 10.0, "pointMatchDistM", &p->point_match_dist_m) != 0) rc = -1;
    if (json_number_or_default(json_object_get(obj, "wallTiltMinDeg"), 0.0, 180.0, "wallTiltMinDeg", &p->wall_tilt_min_deg) != 0) rc = -1;
    json_decref(obj);
    return rc;
}

// ── Upstream parse (planes and outlines, building-local y-up) ────

typedef struct upstream {
    v7_wd_input_plane_t* planes;  size_t n_planes;
    v7_wd_input_ring_t*  rings;   size_t n_rings;
    uint32_t next_plane_id, next_corner_id;
} upstream_t;

static void upstream_free(upstream_t* u) {
    if (!u) return;
    free(u->planes);
    if (u->rings) for (size_t i = 0; i < u->n_rings; i++) free(u->rings[i].points);
    free(u->rings);
    memset(u, 0, sizeof(*u));
}

typedef struct corner_point { uint32_t id; double p[3]; } corner_point_t;

static int cmp_corner(const void* a, const void* b) {
    const uint32_t x = ((const corner_point_t*)a)->id, y = ((const corner_point_t*)b)->id;
    return (x > y) - (x < y);
}

static int parse_planes(rg_reader_t* r, upstream_t* u, double cx, double cy, double cz) {
    const uint8_t* sect; size_t slen;
    if (rg_reader_section(r, RG_SECT_PLANES, &sect, &slen) != 0) return 0;
    uint32_t n, stride;
    rg_section_header(sect, slen, &n, &stride);
    if (stride != sizeof(rg_plane_record_t) || n == 0) return 0;
    u->planes = (v7_wd_input_plane_t*)safe_calloc_array(n, sizeof(*u->planes));
    if (!u->planes) return -1;
    u->n_planes = n;
    const uint8_t* base = sect + RG_SECTION_HEADER_BYTES;
    for (uint32_t i = 0; i < n; i++) {
        const rg_plane_record_t* P = (const rg_plane_record_t*)(base + (size_t)i * stride);
        v7_wd_input_plane_t* q = &u->planes[i];
        q->id         = P->id;
        q->rejected   = (P->flags & RG_PLANE_REJECTED) != 0;
        q->tilt_deg   = (double)P->tilt_deg;
        q->plane_type = P->plane_type;
        memcpy(q->normal, P->normal, sizeof(q->normal));
        q->d = P->d + (P->normal[0] * cx + P->normal[1] * cy + P->normal[2] * cz);
        axis_zup_to_yup_d(q->normal);
        if (P->id >= u->next_plane_id) u->next_plane_id = P->id + 1;
    }
    return 0;
}

static int parse_rings(rg_reader_t* r, upstream_t* u, double cx, double cy, double cz) {
    const uint8_t* sect; size_t slen;
    const uint8_t* rec; uint32_t rec_len;
    rg_record_iter_t it;
    if (rg_reader_section(r, RG_SECT_CORNERS, &sect, &slen) != 0) return 0;
    size_t n_corners = 0, n_rings = 0;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) n_corners++;
    corner_point_t* corners = (corner_point_t*)safe_calloc_array(n_corners + 1, sizeof(*corners));
    if (!corners) return -1;
    n_corners = 0;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        if (rec_len < 32) continue;
        corner_point_t* c = &corners[n_corners++];
        memcpy(&c->id, rec, 4);
        memcpy(c->p, rec + 8, 24);
        c->p[0] -= cx; c->p[1] -= cy; c->p[2] -= cz;
        axis_zup_to_yup_d(c->p);
        if (c->id >= u->next_corner_id) u->next_corner_id = c->id + 1;
    }
    qsort(corners, n_corners, sizeof(*corners), cmp_corner);

    int rc = 0;
    if (rg_reader_section(r, RG_SECT_POLYGON_PATHS, &sect, &slen) != 0) goto done;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) n_rings++;
    u->rings = (v7_wd_input_ring_t*)safe_calloc_array(n_rings + 1, sizeof(*u->rings));
    if (!u->rings) { rc = -1; goto done; }
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        if (rec_len < 8) continue;
        uint32_t n; memcpy(&n, rec + 4, 4);
        if (n < 3 || n > (rec_len - 8) / 4) continue;
        v7_wd_input_ring_t* ring = &u->rings[u->n_rings++];
        memcpy(&ring->plane_id, rec, 4);
        ring->points = (double*)safe_malloc_array((size_t)n * 3, sizeof(double));
        if (!ring->points) { rc = -1; goto done; }
        for (uint32_t i = 0; i < n; i++) {
            corner_point_t key; memcpy(&key.id, rec + 8 + 4 * (size_t)i, 4);
            const corner_point_t* c = (const corner_point_t*)bsearch(&key, corners, n_corners, sizeof(key), cmp_corner);
            if (c) memcpy(ring->points + 3 * ring->n_points++, c->p, sizeof(c->p));
        }
    }
done:
    free(corners);
    return rc;
}

static int parse_upstream(const uint8_t* tlv_bytes, size_t tlv_len,
                           double cx, double cy, double cz, upstream_t* u) {
    memset(u, 0, sizeof(*u));
    rg_reader_t r;
    if (rg_reader_open(&r, tlv_bytes, tlv_len) != 0) return -1;
    if (parse_planes(&r, u, cx, cy, cz) != 0) return -1;
    return parse_rings(&r, u, cx, cy, cz);
}

// ── Emit new wall planes (append to PLANES section) ──────────────
//
// PLANES is fixed-stride 128 B. Wrapper strategy:
//  1. begin section
//  2. memcpy every upstream record verbatim
//  3. synthesize one record per new wall (deriving basis from normal)
//  4. end section
//
// A wall that takes over a raw wall plane keeps that plane's record.

static int emit_planes(rg_writer_t* w,
                        const uint8_t* up_bytes, size_t up_len,
                        const v7_wd_outputs_t* o,
                        double cx, double cy, double cz) {
    rg_reader_t r;
    if (rg_reader_open(&r, up_bytes, up_len) != 0) return -1;
    const uint8_t* sect = NULL; size_t slen = 0;
    uint32_t n_up = 0, stride = sizeof(rg_plane_record_t);
    if (rg_reader_section(&r, RG_SECT_PLANES, &sect, &slen) == 0) {
        rg_section_header(sect, slen, &n_up, &stride);
        if (stride != sizeof(rg_plane_record_t)) n_up = 0;
    }
    if (rg_writer_section_begin(w, RG_SECT_PLANES, sizeof(rg_plane_record_t)) != 0) return -1;
    // Passthrough upstream records.
    if (sect && n_up > 0) {
        const uint8_t* base = sect + RG_SECTION_HEADER_BYTES;
        for (uint32_t i = 0; i < n_up; i++) {
            if (rg_writer_record(w, base + (size_t)i * stride, sizeof(rg_plane_record_t)) != 0) return -1;
        }
    }
    // Append new walls.
    for (size_t i = 0; i < o->n_wall_planes; i++) {
        const v7_wd_wall_plane_t* wp = &o->wall_planes[i];
        if (wp->is_merged) continue;  // merged walls reuse the upstream PLANES record
        rg_plane_record_t rec;
        memset(&rec, 0, sizeof(rec));
        rec.id       = wp->id;
        rec.flags    = RG_PLANE_HAS_BASIS | RG_PLANE_HAS_POLYGON;
        rec.tilt_deg = 90;
        // Impl outputs y-up centroid + normal in building-local. Swap each
        // to z-up, then shift to world for the TLV record.
        double centroid_v3[3] = { wp->centroid[0], wp->centroid[1], wp->centroid[2] };
        double normal_v3[3]   = { wp->normal[0],   wp->normal[1],   wp->normal[2]   };
        axis_yup_to_zup_d(centroid_v3);
        axis_yup_to_zup_d(normal_v3);
        rec.centroid[0] = centroid_v3[0] + cx;
        rec.centroid[1] = centroid_v3[1] + cy;
        rec.centroid[2] = centroid_v3[2] + cz;
        rec.normal[0]   = normal_v3[0];
        rec.normal[1]   = normal_v3[1];
        rec.normal[2]   = normal_v3[2];
        // d is rotation-invariant under axis swap; shift to world using z-up normal.
        rec.d = wp->d - (normal_v3[0] * cx + normal_v3[1] * cy + normal_v3[2] * cz);
        // Wall basis in z-up: e1 = Z (up), e2 = e1 × normal = (-ny, nx, 0).
        rec.basis_e1[0] = 0.0; rec.basis_e1[1] = 0.0; rec.basis_e1[2] = 1.0;
        rec.basis_e2[0] = -normal_v3[1];
        rec.basis_e2[1] =  normal_v3[0];
        rec.basis_e2[2] =  0.0;
        rec.plane_type  = RG_PLANE_TYPE_WALL;  // these are detected walls
        if (rg_writer_record(w, &rec, sizeof(rec)) != 0) return -1;
    }
    return rg_writer_section_end(w);
}

// ── Emit CORNERS (passthrough records verbatim + append wall corners) ──
//
// Variable-stride. The passthrough trick: iterate upstream records via
// rg_record_iter_next, pass each (rec, rec_len) directly to
// rg_writer_record — no field-by-field re-parsing needed.
//
// Wall corners are SIMPLE records: 32-byte header + plane_ids block (1
// entry + 1 source byte + pad to 8) + 8B ridge-block (0 entries) + name
// block (8B prefix + name + pad). No dirs, no com_bisectors, no members.

static int emit_corners(rg_writer_t* w,
                         const uint8_t* up_bytes, size_t up_len,
                         const v7_wd_outputs_t* o,
                         double cx, double cy, double cz) {
    rg_reader_t r;
    if (rg_reader_open(&r, up_bytes, up_len) != 0) return -1;
    if (rg_writer_section_begin(w, RG_SECT_CORNERS, 0) != 0) return -1;
    const uint8_t* sect = NULL; size_t slen = 0;
    if (rg_reader_section(&r, RG_SECT_CORNERS, &sect, &slen) == 0) {
        rg_record_iter_t it; rg_record_iter_init(&it, sect, slen);
        const uint8_t* rec; uint32_t rec_len;
        while (rg_record_iter_next(&it, &rec, &rec_len)) {
            if (rg_writer_record(w, rec, rec_len) != 0) return -1;
        }
    }
    // Append wall corners. Each is a minimal record:
    //   header(32) + plane_block(8 + 4 + 1 → pad to 8 = 16) + ridge_block(8) + name_block(8 + len + pad)
    for (size_t i = 0; i < o->n_wall_corners; i++) {
        const v7_wd_wall_corner_t* wc = &o->wall_corners[i];
        const size_t name_len = strlen(wc->name);
        const size_t name_blk = (8 + name_len + 7) & ~(size_t)7;
        const size_t plane_blk = 16;   // 8B prefix + 4B id + 1B src + 3B pad → 16
        const size_t ridge_blk = 8;    // 8B prefix, 0 entries
        const size_t rec_len = 32 + plane_blk + ridge_blk + (name_len > 0 ? name_blk : 0);
        uint8_t* rec = (uint8_t*)calloc(rec_len, 1);
        if (!rec) return -1;
        const uint8_t SOURCE_WALL_DETECT = 0;  // no dedicated enum value — wall corners aren't pool-managed
        memcpy(rec + 0, &wc->id, 4);
        rec[4] = SOURCE_WALL_DETECT;
        rec[5] = name_len > 0 ? 0x01u : 0u;   // has_name flag
        // n_merged stays 0; wall corners are atomic.
        // Impl outputs y-up; swap to v3 z-up then shift to world.
        double pv3[3] = { wc->point[0], wc->point[1], wc->point[2] };
        axis_yup_to_zup_d(pv3);
        double pw[3] = { pv3[0] + cx, pv3[1] + cy, pv3[2] + cz };
        memcpy(rec + 8,  &pw[0], 8);
        memcpy(rec + 16, &pw[1], 8);
        memcpy(rec + 24, &pw[2], 8);
        size_t off = 32;
        const uint32_t one = 1, zero = 0;
        memcpy(rec + off, &one,  4);
        memcpy(rec + off + 4, &zero, 4);
        memcpy(rec + off + 8, &wc->plane_id, 4);
        rec[off + 12] = SOURCE_WALL_DETECT;  // source_per_plane
        off = 32 + plane_blk;
        memcpy(rec + off, &zero, 4);  // n_ridge_ids = 0
        memcpy(rec + off + 4, &zero, 4);
        off += ridge_blk;
        if (name_len > 0) {
            const uint32_t nl = (uint32_t)name_len;
            memcpy(rec + off, &nl, 4);
            memcpy(rec + off + 4, &zero, 4);
            memcpy(rec + off + 8, wc->name, name_len);
        }
        int wr = rg_writer_record(w, rec, rec_len);
        free(rec);
        if (wr != 0) return -1;
    }
    return rg_writer_section_end(w);
}

// ── Emit POLYGON_PATHS: upstream without the raw wall outlines, then one
//    path per built wall.

static bool is_raw_wall(const upstream_t* u, uint32_t plane_id, double wall_tilt_min_deg) {
    for (size_t i = 0; i < u->n_planes; i++) {
        const v7_wd_input_plane_t* p = &u->planes[i];
        if (p->id == plane_id)
            return p->plane_type == RG_PLANE_TYPE_WALL ||
                   (p->plane_type == RG_PLANE_TYPE_UNCLASSIFIED && p->tilt_deg >= wall_tilt_min_deg);
    }
    return false;
}

static int emit_polygon_paths(rg_writer_t* w, const uint8_t* up_bytes, size_t up_len,
                              const upstream_t* u, const v7_wd_params_t* params,
                              const v7_wd_outputs_t* o) {
    rg_reader_t r;
    if (rg_reader_open(&r, up_bytes, up_len) != 0) return -1;
    if (rg_writer_section_begin(w, RG_SECT_POLYGON_PATHS, 0) != 0) return -1;
    const uint8_t* sect = NULL; size_t slen = 0;
    if (rg_reader_section(&r, RG_SECT_POLYGON_PATHS, &sect, &slen) == 0) {
        rg_record_iter_t it; rg_record_iter_init(&it, sect, slen);
        const uint8_t* rec; uint32_t rec_len;
        while (rg_record_iter_next(&it, &rec, &rec_len)) {
            if (rec_len < 8) continue;
            uint32_t plane_id; memcpy(&plane_id, rec, 4);
            if (is_raw_wall(u, plane_id, params->wall_tilt_min_deg)) continue;
            if (rg_writer_record(w, rec, rec_len) != 0) return -1;
        }
    }
    for (size_t i = 0; i < o->n_wall_planes; i++) {
        const v7_wd_wall_plane_t* wp = &o->wall_planes[i];
        uint8_t rec[24];   // 8 B header + 4 corner ids
        const uint32_t n_corners = 4;
        memcpy(rec + 0, &wp->id, 4);
        memcpy(rec + 4, &n_corners, 4);
        memcpy(rec + 8, wp->polygon_corner_ids, 16);
        if (rg_writer_record(w, rec, sizeof(rec)) != 0) return -1;
    }
    return rg_writer_section_end(w);
}

// ── Process one building ──────────────────────────────────────────

static int process_bldg(rg_writer_t* w,
                         const uint8_t* up_bytes, size_t up_len,
                         double cx, double cy, double cz,
                         const v7_wd_shared_edge_t* shared, size_t n_shared,
                         const float* positions_local, size_t n_pts_local,
                         int32_t* owner_local,
                         double pp_dist_threshold,
                         const v7_wd_params_t* params,
                         v7_wd_outputs_t* out) {
    upstream_t up = {0};
    if (parse_upstream(up_bytes, up_len, cx, cy, cz, &up) != 0) {
        upstream_free(&up);
        return -1;
    }
    v7_wd_outputs_init(out);
    static const v7_wd_input_ring_t NO_RINGS[1] = {{0}};
    static const v7_wd_input_plane_t NO_PLANES[1] = {{0}};
    int crc = v7_wd_compute(
        up.planes ? up.planes : NO_PLANES, up.n_planes,
        up.rings ? up.rings : NO_RINGS, up.n_rings, shared, n_shared,
        positions_local, n_pts_local, owner_local, pp_dist_threshold,
        up.next_plane_id, up.next_corner_id, params, out);
    if (crc != 0) {
        upstream_free(&up);
        return -1;
    }
    // Pass through everything EXCEPT PLANES/CORNERS/POLYGON_PATHS.
    rg_reader_t r;
    if (rg_reader_open(&r, up_bytes, up_len) != 0) { upstream_free(&up); return -1; }
    uint32_t skip[] = { RG_SECT_PLANES, RG_SECT_CORNERS, RG_SECT_POLYGON_PATHS };
    if (rg_writer_passthrough_n(w, &r, skip, 3) != 0) { upstream_free(&up); return -1; }
    if (emit_planes      (w, up_bytes, up_len, out, cx, cy, cz) != 0) { upstream_free(&up); return -1; }
    if (emit_corners     (w, up_bytes, up_len, out, cx, cy, cz) != 0) { upstream_free(&up); return -1; }
    if (emit_polygon_paths(w, up_bytes, up_len, &up, params, out) != 0) { upstream_free(&up); return -1; }
    upstream_free(&up);
    return 0;
}

// ── Footprint edges that two buildings share ──────────────────────

#define SHARED_GAP_M    0.3    // between the two outlines
#define SHARED_COS      0.98   // about 11 degrees

// Open ring of x, y, z triples (z unused) of building `bi`, or NULL.
static const double* footprint_of(step_context_t* ctx, size_t bi, uint32_t* n) {
    const uint8_t* rec = NULL; size_t len = 0;
    *n = 0;
    if (step_array_read_bytes(ctx, "per-building-records", bi, &rec, &len) != 0 || !rec || len < 68) return NULL;
    memcpy(n, rec + 4, 4);
    return 68 + (size_t)*n * 24 <= len ? (const double*)(const void*)(rec + 68) : NULL;
}

// Adds the stretches of edge a-b that run along an edge of `ring`.
static int add_shared(const double a[2], const double b[2], const double* ring, uint32_t n,
                      double cx, double cy, v7_wd_shared_edge_t** out, size_t* n_out) {
    const double len = hypot(b[0] - a[0], b[1] - a[1]);
    if (len < 0.1) return 0;
    const double tx = (b[0] - a[0]) / len, ty = (b[1] - a[1]) / len;
    for (uint32_t i = 0; i < n; i++) {
        double p[2], q[2];
        memcpy(p, ring + 3 * (size_t)i, sizeof(p));
        memcpy(q, ring + 3 * (size_t)((i + 1) % n), sizeof(q));
        const double other = hypot(q[0] - p[0], q[1] - p[1]);
        if (other < 0.1 || fabs((q[0] - p[0]) * tx + (q[1] - p[1]) * ty) < SHARED_COS * other) continue;
        const double t0 = (p[0] - a[0]) * tx + (p[1] - a[1]) * ty, t1 = (q[0] - a[0]) * tx + (q[1] - a[1]) * ty;
        const double lo = fmax(0.0, fmin(t0, t1)), hi = fmin(len, fmax(t0, t1));
        if (hi - lo < 0.1) continue;
        const double k = (0.5 * (lo + hi) - t0) / (t1 - t0);    // the middle of the stretch, on p-q
        const double gap = (p[0] + k * (q[0] - p[0]) - a[0]) * ty - (p[1] + k * (q[1] - p[1]) - a[1]) * tx;
        if (fabs(gap) > SHARED_GAP_M) continue;
        v7_wd_shared_edge_t* nb = (v7_wd_shared_edge_t*)safe_realloc_array(*out, *n_out + 1, sizeof(*nb));
        if (!nb) return -1;
        *out = nb;
        // Building-local, y up: z runs against the northing.
        nb[(*n_out)++] = (v7_wd_shared_edge_t){
            .ax = a[0] + lo * tx - cx, .az = -(a[1] + lo * ty - cy),
            .bx = a[0] + hi * tx - cx, .bz = -(a[1] + hi * ty - cy)};
    }
    return 0;
}

static int find_shared(step_context_t* ctx, size_t bi, size_t n_buildings, double cx, double cy,
                       v7_wd_shared_edge_t** out, size_t* n_out) {
    uint32_t n = 0, m = 0;
    const double* own = footprint_of(ctx, bi, &n);
    *n_out = 0;
    for (size_t bj = 0; own && bj < n_buildings; bj++) {
        const double* ring = bj == bi ? NULL : footprint_of(ctx, bj, &m);
        for (uint32_t i = 0; ring && i < n; i++) {
            double a[2], b[2];
            memcpy(a, own + 3 * (size_t)i, sizeof(a));
            memcpy(b, own + 3 * (size_t)((i + 1) % n), sizeof(b));
            if (add_shared(a, b, ring, m, cx, cy, out, n_out) != 0) return -1;
        }
    }
    return 0;
}

// ── Exec ──────────────────────────────────────────────────────────

static int v7_wall_detect_exec(step_context_t* ctx) {
    v7_wd_params_t params;
    if (parse_params(step_get_params(ctx), &params) != 0) return -1;

    // Tile-wide positions (F64×3·N — same convention as GRM).
    size_t pos_bytes = 0;
    const double* positions = (const double*)step_read(ctx, "lidar-positions", &pos_bytes);
    if (!positions || pos_bytes % (3 * sizeof(double)) != 0) {
        fprintf(stderr, "[v7-wall-detect] missing/malformed lidar-positions\n");
        return -1;
    }
    const size_t total_points = pos_bytes / (3 * sizeof(double));

    const size_t n_buildings = step_array_len(ctx, "per-building-records");
    if (step_array_len(ctx, "building-local-frames")         != n_buildings ||
        step_array_len(ctx, "roof-outlines-graph")            != n_buildings ||
        step_array_len(ctx, "grm-owner")                       != n_buildings ||
        step_array_len(ctx, "bldg-thresholds")                 != n_buildings) {
        fprintf(stderr, "[v7-wall-detect] count mismatch across per-bldg arrays\n");
        return -1;
    }

    blob_t b_roof = {0}, b_owner = {0};
    int rc = 0;
    float*  local_pos = NULL;  size_t local_pos_cap = 0;
    int32_t* local_owner32 = NULL; size_t local_owner_cap = 0;
    v7_wd_shared_edge_t* shared = NULL;
    uint32_t wall_runs_total = 0;

    for (size_t bi = 0; bi < n_buildings; bi++) {
        // Per-bldg record + local-frame parse (task #72c Family B helper).
        const uint32_t* gidx = NULL;
        uint32_t n_pts = 0;
        double cx, cy, cz;
        if (v7_per_bldg_load_frame(ctx, bi, &gidx, &n_pts, &cx, &cy, &cz) != 0) goto skip_bldg;

        const uint8_t* up_bytes = NULL; size_t up_len = 0;
        if (step_array_read_bytes(ctx, "roof-outlines-graph", bi, &up_bytes, &up_len) != 0
            || !up_bytes || up_len < 32) goto skip_bldg;

        const uint8_t* own_bytes = NULL; size_t own_len = 0;
        if (step_array_read_bytes(ctx, "grm-owner", bi, &own_bytes, &own_len) != 0
            || !own_bytes || own_len != (size_t)n_pts * sizeof(int16_t)) goto skip_bldg;
        const int16_t* own16 = (const int16_t*)own_bytes;

        const uint8_t* th_bytes = NULL; size_t th_len = 0;
        if (step_array_read_bytes(ctx, "bldg-thresholds", bi, &th_bytes, &th_len) != 0
            || !th_bytes || th_len < V7_BLDG_THRESHOLDS_BYTES) goto skip_bldg;
        v7_bldg_thresholds_t th; memcpy(&th, th_bytes, sizeof(th));
        const double pp_dist_threshold = th.dist_threshold_grm;

        // Grow local buffers.
        if ((size_t)n_pts * 3 > local_pos_cap) {
            float* nb = (float*)safe_realloc_array(local_pos, (size_t)n_pts * 3, sizeof(float));
            if (!nb) { rc = -1; break; }
            local_pos = nb; local_pos_cap = (size_t)n_pts * 3;
        }
        if ((size_t)n_pts > local_owner_cap) {
            int32_t* nb = (int32_t*)safe_realloc_array(local_owner32, (size_t)n_pts, sizeof(int32_t));
            if (!nb) { rc = -1; break; }
            local_owner32 = nb; local_owner_cap = (size_t)n_pts;
        }

        // Subset tile positions to per-bldg, shift positions to local,
        // then swap z-up → y-up so the impl sees the bench-equivalent frame.
        for (uint32_t i = 0; i < n_pts; i++) {
            const uint32_t g = gidx[i];
            if ((size_t)g >= total_points) {
                local_pos[3 * i + 0] = local_pos[3 * i + 1] = local_pos[3 * i + 2] = 0.0f;
            } else {
                local_pos[3 * i + 0] = (float)(positions[3 * g + 0] - cx);
                local_pos[3 * i + 1] = (float)(positions[3 * g + 1] - cy);
                local_pos[3 * i + 2] = (float)(positions[3 * g + 2] - cz);
                axis_zup_to_yup_f(&local_pos[3 * i]);
            }
            local_owner32[i] = (int32_t)own16[i];
        }

        size_t n_shared = 0;
        if (find_shared(ctx, bi, n_buildings, cx, cy, &shared, &n_shared) != 0) { rc = -1; break; }

        rg_writer_t w; rg_writer_init(&w);
        v7_wd_outputs_t out;
        int prc = process_bldg(&w, up_bytes, up_len, cx, cy, cz, shared, n_shared,
                                local_pos, (size_t)n_pts,
                                local_owner32, pp_dist_threshold,
                                &params, &out);
        if (prc != 0) {
            rg_writer_free(&w);
            v7_wd_outputs_free(&out);
            goto skip_bldg;
        }
        wall_runs_total += out.n_walls_created + out.n_walls_merged;
        // Sanity: every wall plane id must fit in I16 (we keep owner as I16).
        for (size_t i = 0; i < out.n_wall_planes; i++) {
            if (out.wall_planes[i].id > 32767u) {
                fprintf(stderr, "[v7-wall-detect] bldg %zu wall plane id %u exceeds INT16_MAX — bump owner stride to I32\n",
                        bi, out.wall_planes[i].id);
                rg_writer_free(&w);
                v7_wd_outputs_free(&out);
                rc = -1;
                break;
            }
        }
        if (rc != 0) break;

        uint8_t* tlv_bytes = NULL; size_t tlv_len = 0;
        if (rg_writer_finalize(&w, &tlv_bytes, &tlv_len) != 0) {
            rg_writer_free(&w);
            v7_wd_outputs_free(&out);
            goto skip_bldg;
        }
        rg_writer_free(&w);
        if (blob_push(&b_roof, tlv_bytes, tlv_len) != 0) {
            free(tlv_bytes); v7_wd_outputs_free(&out); rc = -1; break;
        }
        free(tlv_bytes);

        // Emit per-bldg owner (I16 narrowed from local_owner32).
        int16_t* owner16 = (int16_t*)safe_malloc_array((size_t)n_pts, sizeof(int16_t));
        if (!owner16) { v7_wd_outputs_free(&out); rc = -1; break; }
        for (uint32_t i = 0; i < n_pts; i++) owner16[i] = (int16_t)local_owner32[i];
        if (blob_push(&b_owner, owner16, (size_t)n_pts * sizeof(int16_t)) != 0) {
            free(owner16); v7_wd_outputs_free(&out); rc = -1; break;
        }
        free(owner16);
        v7_wd_outputs_free(&out);
        continue;
skip_bldg:
        blob_push(&b_roof,  NULL, 0);
        blob_push(&b_owner, NULL, 0);
    }

    free(local_pos); free(local_owner32); free(shared);

    if (rc == 0) {
        if (emit_blob(ctx, "wall-detect-roof-graph", &b_roof) != 0) rc = -1;
        if (rc == 0 && emit_blob(ctx, "wd-owner", &b_owner) != 0) rc = -1;
    }
    if (getenv("DERIV_LOG")) {
        fprintf(stderr, "[DERIV] step=v7-wall-detect total_walls=%u\n", wall_runs_total);
    }
    blob_free(&b_roof); blob_free(&b_owner);
    return rc;
}

// ── Step descriptor ───────────────────────────────────────────────

static const step_read_t v7_wall_detect_reads[] = {
    {.name = "lidar-positions"},
    {.name = "per-building-records",           .array = true},
    {.name = "building-local-frames",          .array = true},
    {.name = "roof-outlines-graph",            .array = true},
    {.name = "grm-owner",                       .array = true},
    {.name = "bldg-thresholds",                 .array = true},
};

static const step_write_t v7_wall_detect_writes[] = {
    {.name = "wall-detect-roof-graph", .kind = AK_ARRAY_INLINE,
     .visibility = STEP_VIS_PUBLIC, .array = true},
    {.name = "wd-owner",               .kind = AK_ARRAY_INLINE,
     .visibility = STEP_VIS_PUBLIC, .array = true},
};

const step_def_t v7_wall_detect_def = {
    .name             = "v7-wall-detect",
    .version          = 9,  // v9: a line of points under an eave is no wall when the view goes on beside it (hedges, cars); v8: a quarter of the eaves has to agree on an overhang guessed for the house; v7: planes typed OTHER carry no walls; v6: outlines from v7-roof-outlines; v5: a wall that two buildings share has no overhang; v4: only ground seen under an eave moves its wall in; v3: walls built from the roof outlines
    .reads            = v7_wall_detect_reads,
    .n_reads          = sizeof(v7_wall_detect_reads) / sizeof(v7_wall_detect_reads[0]),
    .writes           = v7_wall_detect_writes,
    .n_writes         = sizeof(v7_wall_detect_writes) / sizeof(v7_wall_detect_writes[0]),
    .compute_location = STEP_CL_CPU,
    .streaming        = false,
    .exec             = v7_wall_detect_exec,
};
