// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-close-shape — step wrapper. Reads the per-building roof graph written by
// v7-wall-detect and emits closed-roof-graph, where roofs, walls and floor
// form one closed shape (see v7-close-shape-impl.h):
//
//   - PLANES: upstream planes, plus one per new face. Overhang faces carry
//     RG_PLANE_OVERHANG, the floor is a ground plane with a polygon;
//   - CORNERS, EDGES, POLYGON_PATHS: replaced by those of the closed shape;
//   - POLYGON_HOLES: holes of the faces that have some;
//   - sections that point at the replaced corners and edges are dropped, the
//     others pass through.

#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/safe_alloc.h"
#include "v3/blob.h"
#include "v3/step.h"
#include "v7-close-shape-impl.h"
#include "v7-perbldg-gather.h"
#include "v7-roof-graph-format.h"

typedef struct upstream {
    v7_cs_plane_t*   planes;    size_t n_planes;
    v7_cs_polygon_t* polygons;  size_t n_polygons;
} upstream_t;

static void upstream_free(upstream_t* u) {
    for (size_t i = 0; i < u->n_polygons; i++) free(u->polygons[i].points);
    free(u->polygons);
    free(u->planes);
    memset(u, 0, sizeof(*u));
}

typedef struct corner_point { uint32_t id; double p[3]; } corner_point_t;

static int cmp_corner(const void* a, const void* b) {
    const uint32_t x = ((const corner_point_t*)a)->id, y = ((const corner_point_t*)b)->id;
    return (x > y) - (x < y);
}

static int parse_upstream(const rg_reader_t* r, const double c[3], upstream_t* u) {
    const uint8_t* sect; size_t slen;
    const uint8_t* rec; uint32_t rec_len;
    rg_record_iter_t it;
    uint32_t n = 0, stride = 0;
    if (rg_reader_section(r, RG_SECT_PLANES, &sect, &slen) != 0) return 0;
    if (rg_section_header(sect, slen, &n, &stride) != 0 || stride != sizeof(rg_plane_record_t)) return -1;
    u->planes = (v7_cs_plane_t*)safe_calloc_array((size_t)n + 1, sizeof(*u->planes));
    if (!u->planes) return -1;
    u->n_planes = n;
    for (uint32_t i = 0; i < n; i++) {
        const rg_plane_record_t* P = (const rg_plane_record_t*)(sect + RG_SECTION_HEADER_BYTES + (size_t)i * stride);
        v7_cs_plane_t* q = &u->planes[i];
        q->id = P->id;
        q->type = P->plane_type;
        q->rejected = (P->flags & RG_PLANE_REJECTED) != 0;
        memcpy(q->normal, P->normal, sizeof(q->normal));
        q->d = P->d + P->normal[0] * c[0] + P->normal[1] * c[1] + P->normal[2] * c[2];
    }

    if (rg_reader_section(r, RG_SECT_CORNERS, &sect, &slen) != 0) return 0;
    size_t n_corners = 0, n_paths = 0;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) n_corners++;
    corner_point_t* corners = (corner_point_t*)safe_calloc_array(n_corners + 1, sizeof(*corners));
    if (!corners) return -1;
    n_corners = 0;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        if (rec_len < 32) continue;
        corner_point_t* k = &corners[n_corners++];
        memcpy(&k->id, rec, 4);
        memcpy(k->p, rec + 8, 24);
        for (int a = 0; a < 3; a++) k->p[a] -= c[a];
    }
    qsort(corners, n_corners, sizeof(*corners), cmp_corner);

    int rc = 0;
    if (rg_reader_section(r, RG_SECT_POLYGON_PATHS, &sect, &slen) != 0) goto done;
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) n_paths++;
    u->polygons = (v7_cs_polygon_t*)safe_calloc_array(n_paths + 1, sizeof(*u->polygons));
    if (!u->polygons) { rc = -1; goto done; }
    rg_record_iter_init(&it, sect, slen);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        uint32_t m;
        if (rec_len < 8) continue;
        memcpy(&m, rec + 4, 4);
        if (m < 3 || m > (rec_len - 8) / 4) continue;
        v7_cs_polygon_t* p = &u->polygons[u->n_polygons++];
        memcpy(&p->plane_id, rec, 4);
        p->points = (double*)safe_malloc_array((size_t)m * 3, sizeof(double));
        if (!p->points) { rc = -1; goto done; }
        for (uint32_t i = 0; i < m; i++) {
            corner_point_t key;
            memcpy(&key.id, rec + 8 + 4 * (size_t)i, 4);
            const corner_point_t* k = (const corner_point_t*)bsearch(&key, corners, n_corners, sizeof(key), cmp_corner);
            if (k) memcpy(p->points + 3 * p->n_points++, k->p, sizeof(k->p));
        }
    }
done:
    free(corners);
    return rc;
}

// ── Emit ──────────────────────────────────────────────────────────

static int emit_planes(rg_writer_t* w, const rg_reader_t* r, const v7_cs_outputs_t* o, const double c[3]) {
    const uint8_t* sect; size_t slen;
    uint32_t n = 0, stride = 0;
    if (rg_writer_section_begin(w, RG_SECT_PLANES, sizeof(rg_plane_record_t)) != 0) return -1;
    if (rg_reader_section(r, RG_SECT_PLANES, &sect, &slen) == 0) {
        if (rg_section_header(sect, slen, &n, &stride) != 0) return -1;
        for (uint32_t i = 0; i < n; i++)
            if (rg_writer_record(w, sect + RG_SECTION_HEADER_BYTES + (size_t)i * stride, stride) != 0) return -1;
    }
    for (size_t i = 0; i < o->n_faces; i++) {
        const v7_cs_face_t* f = &o->faces[i];
        if (f->source >= 0) continue;
        rg_plane_record_t rec;
        memset(&rec, 0, sizeof(rec));
        rec.id = f->plane_id;
        rec.flags = RG_PLANE_HAS_BASIS | RG_PLANE_HAS_POLYGON;
        if (f->kind == V7_CS_OVERHANG) rec.flags |= RG_PLANE_OVERHANG;
        rec.plane_type = f->kind == V7_CS_WALL ? RG_PLANE_TYPE_WALL
                       : f->kind == V7_CS_FLOOR ? RG_PLANE_TYPE_GROUND : RG_PLANE_TYPE_ROOF;
        rec.tilt_deg = (uint16_t)(acos(fmin(1.0, fabs(f->normal[2]))) * 180.0 / 3.14159265358979323846 + 0.5);
        rec.d = f->d;
        for (int k = 0; k < 3; k++) {
            rec.centroid[k] = f->centroid[k] + c[k];
            rec.normal[k] = f->normal[k];
            rec.d -= f->normal[k] * c[k];
        }
        // e1 is horizontal and along the face, e2 completes a right-handed frame.
        const double *m = f->normal, h = hypot(m[0], m[1]);
        const double e1[3] = {h > 1e-6 ? -m[1] / h : 1.0, h > 1e-6 ? m[0] / h : 0.0, 0.0};
        const double e2[3] = {m[1] * e1[2] - m[2] * e1[1], m[2] * e1[0] - m[0] * e1[2], m[0] * e1[1] - m[1] * e1[0]};
        memcpy(rec.basis_e1, e1, sizeof(e1));
        memcpy(rec.basis_e2, e2, sizeof(e2));
        if (rg_writer_record(w, &rec, sizeof(rec)) != 0) return -1;
    }
    return rg_writer_section_end(w);
}

typedef struct use { uint32_t a, b, plane; } use_t;   // plane uses corner a, or edge a-b with a < b

static int cmp_use(const void* pa, const void* pb) {
    const use_t *x = (const use_t*)pa, *y = (const use_t*)pb;
    if (x->a != y->a) return x->a < y->a ? -1 : 1;
    if (x->b != y->b) return x->b < y->b ? -1 : 1;
    return (x->plane > y->plane) - (x->plane < y->plane);
}

// Sorted, without repeats. Returns the number left.
static size_t tidy_uses(use_t* u, size_t n) {
    qsort(u, n, sizeof(*u), cmp_use);
    size_t m = 0;
    for (size_t i = 0; i < n; i++)
        if (m == 0 || cmp_use(&u[m - 1], &u[i]) != 0) u[m++] = u[i];
    return m;
}

static size_t pad8(size_t n) { return (n + 7) & ~(size_t)7; }

// CORNERS and EDGES, each with the planes that use it.
static int emit_corners_and_edges(rg_writer_t* w, const v7_cs_outputs_t* o, const double c[3]) {
    int rc = -1;
    use_t* at = (use_t*)safe_malloc_array(o->n_indices + 1, sizeof(*at));
    use_t* along = (use_t*)safe_malloc_array(o->n_indices + 1, sizeof(*along));
    const size_t most = 48 + pad8(o->n_faces * 5) + 8;
    uint8_t* rec = (uint8_t*)safe_malloc_array(most, 1);
    if (!at || !along || !rec) goto done;
    size_t n = 0;
    for (size_t f = 0; f < o->n_faces; f++)
        for (uint32_t r = 0; r < o->faces[f].n_rings; r++) {
            const v7_cs_ring_t g = o->rings[o->faces[f].first_ring + r];
            for (uint32_t i = 0; i < g.n; i++, n++) {
                const uint32_t p = o->indices[g.first + i], q = o->indices[g.first + (i + 1) % g.n];
                at[n] = (use_t){p, 0, o->faces[f].plane_id};
                along[n] = (use_t){p < q ? p : q, p < q ? q : p, o->faces[f].plane_id};
            }
        }
    const size_t n_at = tidy_uses(at, n), n_along = tidy_uses(along, n);

    if (rg_writer_section_begin(w, RG_SECT_CORNERS, 0) != 0) goto done;
    for (size_t i = 0; i < n_at;) {
        size_t j = i;
        memset(rec, 0, most);
        while (j < n_at && at[j].a == at[i].a) { memcpy(rec + 40 + 4 * (j - i), &at[j].plane, 4); j++; }
        const uint32_t count = (uint32_t)(j - i);
        double p[3];
        for (int k = 0; k < 3; k++) p[k] = o->points[3 * at[i].a + (size_t)k] + c[k];
        memcpy(rec, &at[i].a, 4);
        memcpy(rec + 8, p, sizeof(p));
        memcpy(rec + 32, &count, 4);
        // Plane ids, one source byte each, then an empty ridge list.
        if (rg_writer_record(w, rec, 40 + pad8((size_t)count * 5) + 8) != 0) goto done;
        i = j;
    }
    if (rg_writer_section_end(w) != 0) goto done;

    if (rg_writer_section_begin(w, RG_SECT_EDGES, 0) != 0) goto done;
    uint32_t id = 0;
    for (size_t i = 0; i < n_along; id++) {
        size_t j = i;
        memset(rec, 0, most);
        while (j < n_along && along[j].a == along[i].a && along[j].b == along[i].b) {
            memcpy(rec + 40 + 4 * (j - i), &along[j].plane, 4);
            j++;
        }
        const uint32_t count = (uint32_t)(j - i);
        const double *p = o->points + 3 * along[i].a, *q = o->points + 3 * along[i].b;
        const double len = sqrt((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]));
        float dir[3];
        const float len_f = (float)len;
        for (int k = 0; k < 3; k++) dir[k] = (float)((q[k] - p[k]) / (len > 0.0 ? len : 1.0));
        memcpy(rec, &id, 4);
        memcpy(rec + 8, &along[i].a, 4);
        memcpy(rec + 12, &along[i].b, 4);
        memcpy(rec + 16, dir, sizeof(dir));
        memcpy(rec + 28, &len_f, 4);
        memcpy(rec + 32, &count, 4);
        if (rg_writer_record(w, rec, 40 + pad8((size_t)count * 4)) != 0) goto done;
        i = j;
    }
    rc = rg_writer_section_end(w);
done:
    free(at);
    free(along);
    free(rec);
    return rc;
}

// Outlines (holes = false) or holes, as plane id, count, corner ids.
static int emit_rings(rg_writer_t* w, const v7_cs_outputs_t* o, uint32_t section, bool holes) {
    if (rg_writer_section_begin(w, section, 0) != 0) return -1;
    for (size_t f = 0; f < o->n_faces; f++) {
        const v7_cs_face_t* face = &o->faces[f];
        for (uint32_t r = holes ? 1 : 0; r < (holes ? face->n_rings : 1); r++) {
            const v7_cs_ring_t g = o->rings[face->first_ring + r];
            const size_t len = pad8(8 + 4 * (size_t)g.n);
            uint8_t* rec = (uint8_t*)safe_calloc_array(len, 1);
            if (!rec) return -1;
            memcpy(rec, &face->plane_id, 4);
            memcpy(rec + 4, &g.n, 4);
            memcpy(rec + 8, o->indices + g.first, 4 * (size_t)g.n);
            const int rc = rg_writer_record(w, rec, len);
            free(rec);
            if (rc != 0) return -1;
        }
    }
    return rg_writer_section_end(w);
}

static int close_building(step_context_t* ctx, const uint8_t* bytes, size_t len, const double c[3],
                          const double* points, const int* planes_of, size_t n_points,
                          const v7_rp_part_t* parts, size_t n_parts, blob_t* out) {
    static const uint32_t REPLACED[] = {
        RG_SECT_PLANES, RG_SECT_CORNERS, RG_SECT_EDGES, RG_SECT_POLYGON_PATHS, RG_SECT_POLYGON_HOLES,
        RG_SECT_PERIMETER_TAGS, RG_SECT_NEW_ADJACENCIES, RG_SECT_DOF_TAGS};
    int rc = -1;
    rg_reader_t r;
    upstream_t up = {0};
    v7_cs_outputs_t o = {0};
    rg_writer_t w;
    rg_writer_init(&w);
    uint8_t *tlv = NULL, *empty = NULL;
    size_t tlv_len = 0;
    if (!bytes) {    // no flat roof at all: an empty graph for the round parts to go into
        if (rg_writer_finalize(&w, &empty, &len) != 0) goto done;
        rg_writer_free(&w);
        rg_writer_init(&w);
        bytes = empty;
    }
    if (rg_reader_open(&r, bytes, len) != 0) goto done;
    if (parse_upstream(&r, c, &up) != 0) goto done;
    if (v7_cs_compute_round(up.planes, up.n_planes, up.polygons, up.n_polygons, points, planes_of, n_points, parts, n_parts,
                            step_runner_pool(ctx), &o) != 0)
        goto done;
    if (rg_writer_passthrough_n(&w, &r, REPLACED, sizeof(REPLACED) / sizeof(REPLACED[0])) != 0) goto done;
    if (emit_planes(&w, &r, &o, c) != 0) goto done;
    if (emit_corners_and_edges(&w, &o, c) != 0) goto done;
    if (emit_rings(&w, &o, RG_SECT_POLYGON_PATHS, false) != 0) goto done;
    if (emit_rings(&w, &o, RG_SECT_POLYGON_HOLES, true) != 0) goto done;
    if (rg_writer_finalize(&w, &tlv, &tlv_len) != 0) goto done;
    rc = blob_push(out, tlv, tlv_len);
done:
    free(tlv);
    free(empty);
    rg_writer_free(&w);
    v7_cs_outputs_free(&o);
    upstream_free(&up);
    return rc;
}

// ── Exec ──────────────────────────────────────────────────────────

static int v7_close_shape_exec(step_context_t* ctx) {
    const size_t n = step_array_len(ctx, "per-building-records");
    if (step_array_len(ctx, "grm-owner") != n || step_array_len(ctx, "wall-detect-roof-graph") != n || step_array_len(ctx, "building-local-frames") != n ||
        step_array_len(ctx, "round-parts") != n) {
        fprintf(stderr, "[v7-close-shape] count mismatch across per-bldg arrays\n");
        return -1;
    }
    size_t pos_bytes = 0;
    const double* positions = (const double*)step_read(ctx, "lidar-positions", &pos_bytes);
    const size_t n_positions = positions ? pos_bytes / (3 * sizeof(double)) : 0;
    blob_t out = {0};
    int rc = 0;
    for (size_t i = 0; i < n && rc == 0; i++) {
        const uint32_t* gidx = NULL;
        uint32_t n_pts = 0;
        double c[3];
        const uint8_t* bytes = NULL;
        size_t len = 0;
        const uint8_t *round = NULL, *from = NULL;
        size_t round_len = 0;
        if (step_array_read_bytes(ctx, "round-parts", i, &round, &round_len) != 0) round_len = 0;
        const size_t n_parts = v7_rp_record_parts(round, round_len, &from);
        if (step_array_read_bytes(ctx, "wall-detect-roof-graph", i, &bytes, &len) != 0 || len < 32) bytes = NULL;
        if (v7_per_bldg_load_frame(ctx, i, &gidx, &n_pts, &c[0], &c[1], &c[2]) != 0 || (!bytes && !n_parts)) {
            rc = blob_push(&out, NULL, 0);   // no model for this building
            continue;
        }
        const uint8_t* owner_bytes = NULL;
        size_t owner_len = 0;
        const int16_t* owner = NULL;   // plane of each point
        if (step_array_read_bytes(ctx, "grm-owner", i, &owner_bytes, &owner_len) == 0 && owner_len >= n_pts * sizeof(int16_t))
            owner = (const int16_t*)(const void*)owner_bytes;
        size_t n_local = 0;
        double* local = (double*)safe_malloc_array(3 * (size_t)n_pts + 1, sizeof(double));
        int* planes_of = (int*)safe_malloc_array((size_t)n_pts + 1, sizeof(int));
        v7_rp_part_t* parts = (v7_rp_part_t*)safe_malloc_array(n_parts + 1, sizeof(*parts));
        if (!local || !planes_of || !parts) { free(local); free(planes_of); free(parts); rc = -1; break; }
        if (n_parts) memcpy(parts, from, n_parts * sizeof(*parts));
        for (uint32_t k = 0; k < n_pts; k++) {
            if (gidx[k] >= n_positions) continue;
            for (int a = 0; a < 3; a++) local[3 * n_local + (size_t)a] = positions[3 * (size_t)gidx[k] + (size_t)a] - c[a];
            planes_of[n_local++] = owner ? owner[k] : -1;
        }
        rc = close_building(ctx, bytes, len, c, local, planes_of, n_local, parts, n_parts, &out);
        free(local);
        free(parts);
        free(planes_of);
        if (rc != 0) fprintf(stderr, "[v7-close-shape] bldg %zu failed\n", i);
    }
    if (rc == 0) rc = emit_blob(ctx, "closed-roof-graph", &out);
    blob_free(&out);
    return rc;
}

// ── Step descriptor ───────────────────────────────────────────────

static const step_read_t v7_close_shape_reads[] = {
    {.name = "lidar-positions"},
    {.name = "per-building-records",   .array = true},
    {.name = "building-local-frames",  .array = true},
    {.name = "grm-owner",              .array = true},
    {.name = "wall-detect-roof-graph", .array = true},
    {.name = "round-parts",            .array = true},
};

static const step_write_t v7_close_shape_writes[] = {
    {.name = "closed-roof-graph", .kind = AK_ARRAY_INLINE, .visibility = STEP_VIS_PUBLIC, .array = true},
};

const step_def_t v7_close_shape_def = {
    .name             = "v7-close-shape",
    .version          = 12,  // v12: a corner costs more; v11: planes typed OTHER are no part of the shape, no roof is run on into the ground; v10: a roof does not go past the line where another one takes over; v9: walls are no longer checked for cut corners (v8), v7-roof-outlines draws none; v7: round parts
    .reads            = v7_close_shape_reads,
    .n_reads          = sizeof(v7_close_shape_reads) / sizeof(v7_close_shape_reads[0]),
    .writes           = v7_close_shape_writes,
    .n_writes         = sizeof(v7_close_shape_writes) / sizeof(v7_close_shape_writes[0]),
    .compute_location = STEP_CL_CPU,
    .streaming        = false,
    .exec             = v7_close_shape_exec,
};
