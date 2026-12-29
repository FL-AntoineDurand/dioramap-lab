// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// v7-rooftop-objects — step wrapper. Reads the closed building shape and the
// laser points, and writes one box per thing that stands on the roof (see
// v7-rooftop-objects-impl.h). The building shape itself is not changed.
//
// rooftop-objects holds one item per building, empty without a model:
//
//   u32 schema (1), u32 number of boxes, then 80 bytes per box:
//     u32 id, u32 kind (0 object, 1 piece of roof, 2 see-through,
//       3 object that the building shape already carries),
//     u32 plane id of the roof below, u32 number of laser points,
//     f64 centre x, y (map coordinates), f64 z_base, f64 z_top,
//     f64 size along `angle`, f64 size across it, f64 angle (radians, from +x),
//     f64 height above the roof at the centre

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"
#include "v3/blob.h"
#include "v3/safe_alloc.h"
#include "v3/step.h"
#include "v7-perbldg-gather.h"
#include "v7-roof-graph-format.h"
#include "v7-rooftop-objects-impl.h"

#define RECORD_BYTES 80

static int parse_params(const char* text, v7_ro_params_t* p) {
    *p = v7_ro_defaults();
    if (!text) return 0;
    json_error_t why;
    json_t* o = json_loads(text, 0, &why);
    if (!o) return -1;
    const json_t* j;
    if ((j = json_object_get(o, "minHeightM")) && json_is_number(j)) p->min_height_m = json_number_value(j);
    if ((j = json_object_get(o, "maxAreaM2")) && json_is_number(j)) p->max_area_m2 = json_number_value(j);
    if ((j = json_object_get(o, "minPoints")) && json_is_integer(j)) {
        const json_int_t v = json_integer_value(j);
        p->min_points = v < 1 ? 1 : v > 1000000 ? 1000000 : (int)v;
    }
    json_decref(o);
    return p->min_height_m > 0.0 && p->max_area_m2 > 0.0 ? 0 : -1;
}

// ── Closed roof graph → faces ─────────────────────────────────────

typedef struct corner { uint32_t id; double p[3]; } corner_t;

typedef struct shape {
    v7_ro_face_t* faces;  size_t n_faces;
    corner_t*     corners; size_t n_corners;
    double*       points;   // of all rings
    uint32_t*     sizes;    // of all rings
} shape_t;

static void shape_free(shape_t* s) {
    free(s->faces);
    free(s->corners);
    free(s->points);
    free(s->sizes);
    memset(s, 0, sizeof(*s));
}

static int cmp_corner(const void* a, const void* b) {
    const uint32_t x = ((const corner_t*)a)->id, y = ((const corner_t*)b)->id;
    return (x > y) - (x < y);
}

typedef struct ring { uint32_t plane_id, n; const uint8_t* ids; } ring_t;

static bool read_ring(const uint8_t* rec, uint32_t len, ring_t* r) {
    if (len < 8) return false;
    memcpy(&r->plane_id, rec, 4);
    memcpy(&r->n, rec + 4, 4);
    r->ids = rec + 8;
    return r->n >= 3 && r->n <= (len - 8) / 4;
}

// Appends a ring to the face that is being built, in building-local coordinates.
static bool push_ring(shape_t* s, const ring_t* r, size_t* n_points, size_t* n_rings) {
    for (uint32_t i = 0; i < r->n; i++) {
        corner_t key;
        memcpy(&key.id, r->ids + 4 * (size_t)i, 4);
        const corner_t* k = (const corner_t*)bsearch(&key, s->corners, s->n_corners, sizeof(key), cmp_corner);
        if (!k) return false;
        memcpy(s->points + 3 * (*n_points + i), k->p, sizeof(k->p));
    }
    *n_points += r->n;
    s->sizes[(*n_rings)++] = r->n;
    return true;
}

static int read_shape(const uint8_t* bytes, size_t len, const double c[3], shape_t* s) {
    rg_reader_t r;
    const uint8_t *planes, *corners, *paths, *holes = NULL, *rec;
    size_t planes_len, corners_len, paths_len, holes_len = 0;
    uint32_t n_planes, stride, rec_len;
    rg_record_iter_t it, inner;
    if (rg_reader_open(&r, bytes, len) != 0) return -1;
    if (rg_reader_section(&r, RG_SECT_PLANES, &planes, &planes_len) != 0 ||
        rg_reader_section(&r, RG_SECT_CORNERS, &corners, &corners_len) != 0 ||
        rg_reader_section(&r, RG_SECT_POLYGON_PATHS, &paths, &paths_len) != 0) return 0;
    if (rg_section_header(planes, planes_len, &n_planes, &stride) != 0 || stride != sizeof(rg_plane_record_t)) return -1;
    if (rg_reader_section(&r, RG_SECT_POLYGON_HOLES, &holes, &holes_len) != 0) holes = NULL;

    size_t n = 0, n_points = 0, n_rings = 0, n_paths = 0;
    rg_record_iter_init(&it, corners, corners_len);
    while (rg_record_iter_next(&it, &rec, &rec_len)) n++;
    s->corners = (corner_t*)safe_calloc_array(n + 1, sizeof(corner_t));
    if (!s->corners) return -1;
    rg_record_iter_init(&it, corners, corners_len);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        if (rec_len < 32) continue;
        corner_t* k = &s->corners[s->n_corners++];
        memcpy(&k->id, rec, 4);
        memcpy(k->p, rec + 8, sizeof(k->p));
        for (int a = 0; a < 3; a++) k->p[a] -= c[a];
    }
    qsort(s->corners, s->n_corners, sizeof(corner_t), cmp_corner);

    ring_t g;
    rg_record_iter_init(&it, paths, paths_len);
    while (rg_record_iter_next(&it, &rec, &rec_len))
        if (read_ring(rec, rec_len, &g)) { n_paths++; n_rings++; n_points += g.n; }
    if (holes) {
        rg_record_iter_init(&it, holes, holes_len);
        while (rg_record_iter_next(&it, &rec, &rec_len))
            if (read_ring(rec, rec_len, &g)) { n_rings++; n_points += g.n; }
    }
    // A plane has one outline, so each hole is used once at most.
    s->faces = (v7_ro_face_t*)safe_calloc_array(n_paths + 1, sizeof(v7_ro_face_t));
    s->points = (double*)safe_malloc_array(n_points + 1, 3 * sizeof(double));
    s->sizes = (uint32_t*)safe_malloc_array(n_rings + 1, sizeof(uint32_t));
    if (!s->faces || !s->points || !s->sizes) return -1;
    const size_t most_rings = n_rings, most_points = n_points;
    n_points = n_rings = 0;
    rg_record_iter_init(&it, paths, paths_len);
    while (rg_record_iter_next(&it, &rec, &rec_len)) {
        if (!read_ring(rec, rec_len, &g)) continue;
        const rg_plane_record_t* plane = NULL;
        for (uint32_t i = 0; i < n_planes && !plane; i++) {
            const rg_plane_record_t* q =
                (const rg_plane_record_t*)(planes + RG_SECTION_HEADER_BYTES + (size_t)i * stride);
            if (q->id == g.plane_id) plane = q;
        }
        if (!plane || (plane->flags & RG_PLANE_REJECTED)) continue;
        v7_ro_face_t* f = &s->faces[s->n_faces];
        const size_t first_point = n_points, first_ring = n_rings;
        if (n_rings >= most_rings || n_points + g.n > most_points || !push_ring(s, &g, &n_points, &n_rings)) continue;
        if (holes) {
            rg_record_iter_init(&inner, holes, holes_len);
            while (rg_record_iter_next(&inner, &rec, &rec_len))
                if (read_ring(rec, rec_len, &g) && g.plane_id == plane->id && n_rings < most_rings &&
                    n_points + g.n <= most_points) push_ring(s, &g, &n_points, &n_rings);
        }
        f->plane_id = plane->id;
        f->kind = plane->plane_type == RG_PLANE_TYPE_WALL || plane->plane_type == RG_PLANE_TYPE_GROUND
                      ? V7_RO_OTHER : V7_RO_ROOF;
        memcpy(f->normal, plane->normal, sizeof(f->normal));
        f->d = plane->d + f->normal[0] * c[0] + f->normal[1] * c[1] + f->normal[2] * c[2];
        f->points = s->points + 3 * first_point;
        f->ring_sizes = s->sizes + first_ring;
        f->n_rings = (uint32_t)(n_rings - first_ring);
        s->n_faces++;
    }
    return 0;
}

// ── Boxes → bytes ─────────────────────────────────────────────────

static int push_boxes(blob_t* out, const v7_ro_outputs_t* o, const double c[3]) {
    const size_t len = 8 + o->n_boxes * RECORD_BYTES;
    uint8_t* bytes = (uint8_t*)safe_calloc_array(len, 1);
    if (!bytes) return -1;
    const uint32_t head[2] = {1, (uint32_t)o->n_boxes};
    memcpy(bytes, head, sizeof(head));
    for (size_t i = 0; i < o->n_boxes; i++) {
        const v7_ro_box_t* b = &o->boxes[i];
        const uint32_t u[4] = {(uint32_t)i, (uint32_t)b->kind, b->plane_id, b->n_points};
        const double f[8] = {b->centre[0] + c[0], b->centre[1] + c[1], b->z_base + c[2], b->z_top + c[2],
                             b->size[0], b->size[1], b->angle, b->height};
        memcpy(bytes + 8 + i * RECORD_BYTES, u, sizeof(u));
        memcpy(bytes + 8 + i * RECORD_BYTES + sizeof(u), f, sizeof(f));
    }
    const int rc = blob_push(out, bytes, len);
    free(bytes);
    return rc;
}

static int v7_rooftop_objects_exec(step_context_t* ctx) {
    v7_ro_params_t params;
    if (parse_params(step_get_params(ctx), &params) != 0) {
        fprintf(stderr, "[v7-rooftop-objects] bad parameters\n");
        return -1;
    }
    const size_t n = step_array_len(ctx, "per-building-records");
    if (step_array_len(ctx, "closed-roof-graph") != n || step_array_len(ctx, "building-local-frames") != n) {
        fprintf(stderr, "[v7-rooftop-objects] count mismatch across per-bldg arrays\n");
        return -1;
    }
    size_t pos_bytes = 0, cls_bytes = 0;
    const double* positions = (const double*)step_read(ctx, "lidar-positions", &pos_bytes);
    const uint8_t* classes = (const uint8_t*)step_read(ctx, "lidar-classifications", &cls_bytes);
    const size_t n_positions = positions ? pos_bytes / (3 * sizeof(double)) : 0;
    if (cls_bytes < n_positions) classes = NULL;
    blob_t out = {0};
    int rc = 0;
    for (size_t i = 0; i < n && rc == 0; i++) {
        const uint32_t* gidx = NULL;
        uint32_t n_pts = 0;
        double c[3];
        const uint8_t* bytes = NULL;
        size_t len = 0;
        if (v7_per_bldg_load_frame(ctx, i, &gidx, &n_pts, &c[0], &c[1], &c[2]) != 0 ||
            step_array_read_bytes(ctx, "closed-roof-graph", i, &bytes, &len) != 0 || !bytes || len < 32) {
            rc = blob_push(&out, NULL, 0);   // no model for this building
            continue;
        }
        shape_t shape = {0};
        v7_ro_outputs_t o = {0};
        double* local = (double*)safe_malloc_array((size_t)n_pts + 1, 3 * sizeof(double));
        uint8_t* cls = (uint8_t*)safe_malloc_array((size_t)n_pts + 1, 1);
        rc = local && cls ? read_shape(bytes, len, c, &shape) : -1;
        size_t m = 0;
        for (uint32_t k = 0; rc == 0 && k < n_pts; k++) {
            if (gidx[k] >= n_positions) continue;
            for (int a = 0; a < 3; a++) local[3 * m + (size_t)a] = positions[3 * (size_t)gidx[k] + (size_t)a] - c[a];
            cls[m++] = classes ? classes[gidx[k]] : 0;
        }
        if (rc == 0) rc = v7_ro_compute(shape.faces, shape.n_faces, local, cls, m, &params, &o);
        if (rc == 0) rc = push_boxes(&out, &o, c);
        if (rc != 0) fprintf(stderr, "[v7-rooftop-objects] bldg %zu failed\n", i);
        v7_ro_outputs_free(&o);
        shape_free(&shape);
        free(local);
        free(cls);
    }
    if (rc == 0) rc = emit_blob(ctx, "rooftop-objects", &out);
    blob_free(&out);
    return rc;
}

// ── Step descriptor ───────────────────────────────────────────────

static const step_read_t v7_rooftop_objects_reads[] = {
    {.name = "lidar-positions"},
    {.name = "lidar-classifications"},
    {.name = "per-building-records",  .array = true},
    {.name = "building-local-frames", .array = true},
    {.name = "closed-roof-graph",     .array = true},
};

static const step_write_t v7_rooftop_objects_writes[] = {
    {.name = "rooftop-objects", .kind = AK_ARRAY_INLINE, .visibility = STEP_VIS_PUBLIC, .array = true},
};

const step_def_t v7_rooftop_objects_def = {
    .name             = "v7-rooftop-objects",
    .version          = 1,
    .reads            = v7_rooftop_objects_reads,
    .n_reads          = sizeof(v7_rooftop_objects_reads) / sizeof(v7_rooftop_objects_reads[0]),
    .writes           = v7_rooftop_objects_writes,
    .n_writes         = sizeof(v7_rooftop_objects_writes) / sizeof(v7_rooftop_objects_writes[0]),
    .compute_location = STEP_CL_CPU,
    .streaming        = false,
    .exec             = v7_rooftop_objects_exec,
};
