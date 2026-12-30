// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// model-buildings
// Reads:  canonical-location, lidar-positions, lidar-classifications
// Params: { "cell_m":     100  side of the squares that buildings are cut out in,
//           "margin_m":   50   data read around a square, so that its buildings are whole,
//           "max_points": 40000  a building with more laser points gets no model,
//           "min_explained": 0.6  nor does one whose model misses more points than this,
//           "threads":    4,
//           "cell", "split", "model": three pipelines, see below }
// Writes: building-models — the records of building-model-format.h, nearest to the
//             middle of the scene first
//         modelled-flags — U8 per laser point, 1 = a model stands in for it
//             (modelled-points.c)
//
// Buildings take minutes on a first visit, so each model is also sent as a preview
// when it is ready: on modelled-flags the U32 ids of the points it replaces, then on
// building-models its record. The artifacts at the end replace the previews.
//
// Models the buildings of a scene so that another scene that shows the same
// building finds it in the cache (docs/plan/PLAN-BUILDING-MODELS.md).
//
// Nothing that decides what a building is may depend on the scene. So the work
// is done on squares of a fixed grid in the scene CRS:
//
//   cell    location of a square → laser points and outlines, by the acquisition
//           steps every scene uses
//   split   points and outlines → one record per building, by extract-buildings,
//           after adding an outline to each building that has none
//   model   the points of one building → closed-roof-graph, by the v7 steps
//
// A building belongs to the square that holds the middle of its outline. What
// `model` gets is only the laser points of the building, and the outlines that
// touch its own. The hash of that is the identity of the model: no id is needed,
// and new laser points give a new model.
//
// The scene takes the buildings whose middle lies in its disc.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "building-model-format.h"
#include "building-models-steps.h"
#include "missing-outlines.h"
#include "modelled-points.h"
#include "provider.h"
#include "v3/artifact.h"
#include "v3/blob.h"
#include "v3/cached_compute.h"
#include "v3/coords.h"
#include "v3/pipeline.h"
#include "v3/safe_alloc.h"
#include "v3/step.h"
#include "v7-roof-graph-format.h"

// Raise the version of the step together with either of these two.
#define CELL_FORMAT     1u  // raise when the cached list of a square changes
#define MODEL_FORMAT    1u  // raise when the cached record of a building changes
#define RECORD_HEAD     68  // extracted-buildings, before the outline
#define FRAME_BYTES     72
#define TOUCHING_M      1.0 // outlines this close are neighbours
#define STRAY_M         2.0 // a face that reaches this far past the laser points is wrong
#define ON_MODEL_M      0.3 // a laser point this close to the model is explained by it
#define GROUND          2
#define BUILDING        6
#define MAX_THREADS     16

// The laser columns a building is cut out of, then what split adds.
enum { POSITIONS, CLASSES, ANGLES, STRIPS, RETURN_NO, RETURNS, N_COLUMNS, RECORDS = N_COLUMNS, FRAMES, N_INPUTS };
static const char* const INPUT[N_INPUTS] = {
    "lidar-positions", "lidar-classifications", "scan-angles", "point-source-ids",
    "return-numbers", "number-of-returns", "extracted-buildings", "building-local-frames"};
static const size_t COLUMN_BYTES[N_COLUMNS] = {24, 1, 4, 2, 1, 1};

// One building in the cached list of its square.
typedef struct unit {
    double   middle[2];
    double   low_z;
    uint32_t n_points;
    uint32_t pad;
    hash_t   in[N_INPUTS];
} unit_t;

typedef struct job {
    step_context_t* ctx;
    store_t*        store;
    intent_map_t*   im;
    pipeline_t     *cell, *split, *model;
    double cell_m, margin_m, min_explained;
    uint32_t max_points;
    int      threads;
    json_t*  scene;    // canonical-location of the scene
    int      epsg;
} job_t;

// ── Small helpers ─────────────────────────────────────────────────

static int put_copy(store_t* store, const void* bytes, size_t len, hash_t* out) {
    uint8_t* own = (uint8_t*)malloc(len ? len : 1);
    if (!own) return -1;
    if (len) memcpy(own, bytes, len);
    *out = hash_bytes(own, len);
    if (store_put(store, out, own, len) == 0) return 0;
    free(own);
    return -1;
}

static bool cancelled(void) {
    const v3_error_sink_t* sink = v3_error_current();
    return sink && sink->step.code == V3_ERR_CANCELLED;
}

// ── A square: its buildings ───────────────────────────────────────

typedef struct cell_task {
    const job_t* job;
    double x0, y0; // lower left corner
    hash_t location;
} cell_task_t;

static double cell_radius(const job_t* job) { return ceil(job->cell_m * sqrt(0.5) + job->margin_m); }

// canonical-location of the square: that of the scene with another middle and radius.
static int cell_location(const job_t* job, double x0, double y0, hash_t* out) {
    const double x = x0 + 0.5 * job->cell_m, y = y0 + 0.5 * job->cell_m, r = cell_radius(job);
    double lon, lat;
    if (projected_to_wgs84(job->epsg, x, y, &lon, &lat) != 0) return -1;
    json_t* loc = json_copy(job->scene);
    json_object_set_new(loc, "lat", json_real(round(lat * 1e7) / 1e7));
    json_object_set_new(loc, "lon", json_real(round(lon * 1e7) / 1e7));
    json_object_set_new(loc, "radius_m", json_integer((json_int_t)r));
    json_object_set_new(loc, "center_l93_x", json_real(x));
    json_object_set_new(loc, "center_l93_y", json_real(y));
    json_object_set_new(loc, "bbox_l93", json_pack("[f,f,f,f]", x - r, y - r, x + r, y + r));
    if (json_object_get(loc, "center")) json_object_set_new(loc, "center", json_pack("[f,f]", x, y));
    if (json_object_get(loc, "bbox"))
        json_object_set_new(loc, "bbox", json_pack("[f,f,f,f]", x - r, y - r, x + r, y + r));
    char* text = json_dumps(loc, JSON_COMPACT | JSON_SORT_KEYS);
    json_decref(loc);
    const int rc = text ? put_copy(job->store, text, strlen(text), out) : -1;
    free(text);
    return rc;
}

typedef struct record {
    const uint8_t* bytes;
    size_t len;
    uint32_t n_verts, n_pts;
    double lo[2], hi[2];
} record_t;

static void vert(const record_t* r, uint32_t i, double out[2]) {
    memcpy(out, r->bytes + RECORD_HEAD + 24 * (size_t)(i % r->n_verts), 16);
}

static int read_record(const uint8_t* bytes, size_t len, record_t* r) {
    memset(r, 0, sizeof(*r));
    if (len < RECORD_HEAD) return -1;
    r->bytes = bytes;
    r->len = len;
    memcpy(&r->n_verts, bytes + 4, 4);
    memcpy(&r->n_pts, bytes + 8, 4);
    if (r->n_verts < 3 || RECORD_HEAD + 24 * (size_t)r->n_verts + 4 * (size_t)r->n_pts > len) return -1;
    r->lo[0] = r->lo[1] = INFINITY;
    r->hi[0] = r->hi[1] = -INFINITY;
    for (uint32_t i = 0; i < r->n_verts; i++) {
        double p[2];
        vert(r, i, p);
        for (int k = 0; k < 2; k++) {
            r->lo[k] = fmin(r->lo[k], p[k]);
            r->hi[k] = fmax(r->hi[k], p[k]);
        }
    }
    return 0;
}

static double corner_to_ring2(const record_t* a, const record_t* b) {
    double best = INFINITY;
    for (uint32_t i = 0; i < a->n_verts; i++)
        for (uint32_t j = 0; j < b->n_verts; j++) {
            double p[2], s[2], e[2];
            vert(a, i, p);
            vert(b, j, s);
            vert(b, j + 1, e);
            const double dx = e[0] - s[0], dy = e[1] - s[1], len2 = dx * dx + dy * dy;
            double t = len2 > 0.0 ? ((p[0] - s[0]) * dx + (p[1] - s[1]) * dy) / len2 : 0.0;
            t = fmin(1.0, fmax(0.0, t));
            const double ex = p[0] - s[0] - t * dx, ey = p[1] - s[1] - t * dy;
            best = fmin(best, ex * ex + ey * ey);
        }
    return best;
}

static bool touching(const record_t* a, const record_t* b) {
    for (int k = 0; k < 2; k++)
        if (a->lo[k] > b->hi[k] + TOUCHING_M || b->lo[k] > a->hi[k] + TOUCHING_M) return false;
    return fmin(corner_to_ring2(a, b), corner_to_ring2(b, a)) <= TOUCHING_M * TOUCHING_M;
}

static int by_place(const void* a, const void* b) {
    const record_t *p = *(const record_t* const*)a, *q = *(const record_t* const*)b;
    for (int k = 0; k < 2; k++)
        if (p->lo[k] != q->lo[k]) return p->lo[k] < q->lo[k] ? -1 : 1;
    const size_t len = p->n_verts < q->n_verts ? p->n_verts : q->n_verts;
    const int c = memcmp(p->bytes + RECORD_HEAD, q->bytes + RECORD_HEAD, 24 * len);
    return c ? c : (p->n_verts > q->n_verts) - (p->n_verts < q->n_verts);
}

// `blob` as the bytes of an ARRAY_INLINE artifact, in the store.
static int put_array(store_t* store, const blob_t* blob, uint32_t n, uint32_t stride, hash_t* out) {
    uint8_t* own = (uint8_t*)malloc(8 + blob->len);
    if (!own) return -1;
    memcpy(own, &n, 4);
    memcpy(own + 4, &stride, 4);
    if (blob->len) memcpy(own + 8, blob->bytes, blob->len);
    *out = hash_bytes(own, 8 + blob->len);
    if (store_put(store, out, own, 8 + blob->len) == 0) return 0;
    free(own);
    return -1;
}

// A record with the outline of r and no points: which points a neighbour has must
// not matter to the model.
static int push_outline(blob_t* out, const record_t* r) {
    if (r->n_verts > 1000000u) return -1;
    const size_t len = RECORD_HEAD + 24 * (size_t)r->n_verts;
    uint8_t* copy = (uint8_t*)calloc(len, 1);
    if (!copy) return -1;
    memcpy(copy, r->bytes, 8);
    for (uint32_t i = 0; i < r->n_verts; i++) {
        double p[2];
        vert(r, i, p);
        memcpy(copy + RECORD_HEAD + 24 * (size_t)i, p, 16);
    }
    const int rc = blob_push(out, copy, len);
    free(copy);
    return rc;
}

// Everything the model of building `self` may depend on, as artifacts with that
// building first and, without points, the buildings that touch it.
static int put_unit(store_t* store, const record_t* recs, size_t n_recs, size_t self, const uint8_t* frames,
                    const store_handle_t columns[N_COLUMNS], unit_t* u) {
    const record_t* r = &recs[self];
    const uint8_t* idx = r->bytes + RECORD_HEAD + 24 * (size_t)r->n_verts;
    const size_t n_all = columns[POSITIONS].len / COLUMN_BYTES[POSITIONS];
    int rc = -1;
    uint8_t* buf = (uint8_t*)malloc((size_t)r->n_pts * 24 + r->len);
    const record_t** near = (const record_t**)malloc(n_recs * sizeof(*near));
    size_t n_near = 0;
    blob_t rec = {0}, frame = {0};
    if (!buf || !near) goto done;

    for (int c = 0; c < N_COLUMNS; c++) {
        const size_t w = COLUMN_BYTES[c];
        for (uint32_t i = 0; i < r->n_pts; i++) {
            uint32_t g;
            memcpy(&g, idx + 4 * (size_t)i, 4);
            if (g >= n_all) goto done;
            memcpy(buf + w * i, (const uint8_t*)columns[c].bytes + w * g, w);
        }
        if (put_copy(store, buf, w * r->n_pts, &u->in[c]) != 0) goto done;
    }

    memcpy(buf, r->bytes, r->len);
    for (uint32_t i = 0; i < r->n_pts; i++) memcpy(buf + (idx - r->bytes) + 4 * (size_t)i, &i, 4);
    if (r->len > INT32_MAX || blob_push(&rec, buf, r->len) != 0) goto done;
    for (size_t j = 0; j < n_recs; j++)
        if (j != self && touching(r, &recs[j])) near[n_near++] = &recs[j];
    if (n_near) qsort(near, n_near, sizeof(*near), by_place);
    for (size_t j = 0; j < n_near; j++) {
        if (push_outline(&rec, near[j]) != 0) goto done;
    }
    const uint32_t n = (uint32_t)n_near + 1;
    if (blob_reserve(&frame, (size_t)n * FRAME_BYTES) != 0) goto done;
    for (uint32_t j = 0; j < n; j++) memcpy(frame.bytes + (size_t)j * FRAME_BYTES, frames + self * FRAME_BYTES, FRAME_BYTES);
    frame.len = (size_t)n * FRAME_BYTES;
    if (put_array(store, &rec, n, 0, &u->in[RECORDS]) != 0) goto done;
    if (put_array(store, &frame, n, FRAME_BYTES, &u->in[FRAMES]) != 0) goto done;

    for (int k = 0; k < 2; k++) u->middle[k] = 0.5 * (r->lo[k] + r->hi[k]);
    memcpy(&u->low_z, r->bytes + 60, 8);
    u->n_points = r->n_pts;
    rc = 0;
done:
    free(buf);
    free(near);
    blob_free(&rec);
    blob_free(&frame);
    return rc;
}

// The cadastre of the square, with an outline for the buildings it misses.
static int all_outlines(const job_t* job, const cell_task_t* t, const store_handle_t columns[N_COLUMNS],
                        const hash_t* cadastre, hash_t* out) {
    store_handle_t h;
    if (store_lookup(job->store, cadastre, &h) != 0) return -1;
    json_t* doc = json_loadb((const char*)h.bytes, h.len, 0, NULL);
    store_release(job->store, &h);
    const double middle[2] = {t->x0 + 0.5 * job->cell_m, t->y0 + 0.5 * job->cell_m};
    const int added = doc ? missing_outlines_add(doc, (const double*)columns[POSITIONS].bytes,
                                                 (const uint8_t*)columns[CLASSES].bytes, columns[CLASSES].len,
                                                 middle, cell_radius(job))
                          : -1;
    int rc = -1;
    if (added == 0) {
        *out = *cadastre;
        rc = 0;
    } else if (added > 0) {
        char* text = json_dumps(doc, JSON_COMPACT);
        rc = text ? put_copy(job->store, text, strlen(text), out) : -1;
        free(text);
    }
    json_decref(doc);
    return rc;
}

// compute_fn_t: the list of buildings of a square.
static int list_cell(void* vctx, uint8_t** out, size_t* out_len) {
    const cell_task_t* t = (const cell_task_t*)vctx;
    const job_t* job = t->job;
    const nested_artifact_t at = {"canonical-location", t->location};
    const char* want[N_COLUMNS + 1];
    memcpy(want, INPUT, N_COLUMNS * sizeof(*want));
    want[N_COLUMNS] = "cadastre-buildings-geojson";
    hash_t got[N_COLUMNS + 1];
    *out = NULL;
    *out_len = 0;
    if (step_run_nested(job->ctx, job->cell, NESTED_SHARED, &at, 1, want, N_COLUMNS + 1, got) != 0) {
        // A square of sea, or past the border: no buildings.
        const v3_error_sink_t* sink = v3_error_current();
        if (!sink || sink->step.code != V3_ERR_NO_DATA) return -1;
        v3_error_sink_clear(v3_error_current());
        *out = (uint8_t*)calloc(1, sizeof(unit_t));
        return *out ? 0 : -1;
    }

    int rc = -1;
    store_handle_t columns[N_COLUMNS] = {0}, recs_h = {0}, frames_h = {0};
    int opened = 0;
    hash_t cut[2] = {0};
    record_t* recs = NULL;
    unit_t* units = NULL;
    for (; opened < N_COLUMNS; opened++)
        if (store_lookup(job->store, &got[opened], &columns[opened]) != 0) goto done;
    const size_t n_points = columns[POSITIONS].len / COLUMN_BYTES[POSITIONS];
    for (int c = 0; c < N_COLUMNS; c++)
        if (columns[c].len != n_points * COLUMN_BYTES[c]) goto done;

    nested_artifact_t in[3] = {at, {INPUT[POSITIONS], got[POSITIONS]}, {"cadastre-buildings-geojson", {{0}}}};
    if (all_outlines(job, t, columns, &got[N_COLUMNS], &in[2].hash) != 0) goto done;
    const char* const parts[2] = {INPUT[RECORDS], INPUT[FRAMES]};
    if (step_run_nested(job->ctx, job->split, NESTED_PRIVATE, in, 3, parts, 2, cut) != 0) goto done;
    if (store_lookup(job->store, &cut[0], &recs_h) != 0) goto done;
    if (store_lookup(job->store, &cut[1], &frames_h) != 0) goto done;

    uint32_t n = 0;
    if (recs_h.len >= 8) memcpy(&n, recs_h.bytes, 4);
    if (frames_h.len < 8 + (size_t)n * FRAME_BYTES) goto done;
    recs = (record_t*)safe_calloc_array((size_t)n + 1, sizeof(*recs));
    units = (unit_t*)safe_calloc_array((size_t)n + 1, sizeof(*units));
    if (!recs || !units) goto done;
    size_t cursor = 0, n_units = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* bytes;
        size_t len;
        if (blob_next((const uint8_t*)recs_h.bytes + 8, recs_h.len - 8, &cursor, &bytes, &len) != 1 ||
            read_record(bytes, len, &recs[i]) != 0) goto done;
    }
    const double cx = t->x0 + 0.5 * job->cell_m, cy = t->y0 + 0.5 * job->cell_m, r = cell_radius(job);
    for (uint32_t i = 0; i < n; i++) {
        const record_t* b = &recs[i];
        const double x = 0.5 * (b->lo[0] + b->hi[0]), y = 0.5 * (b->lo[1] + b->hi[1]);
        if (x < t->x0 || y < t->y0 || x >= t->x0 + job->cell_m || y >= t->y0 + job->cell_m) continue;
        // Not whole in the data of this square: it stays as points.
        const double fx = fmax(cx - b->lo[0], b->hi[0] - cx), fy = fmax(cy - b->lo[1], b->hi[1] - cy);
        if (hypot(fx, fy) > r) continue;
        if (put_unit(job->store, recs, n, i, (const uint8_t*)frames_h.bytes + 8, columns, &units[n_units++]) != 0) goto done;
    }
    *out = (uint8_t*)units;
    *out_len = n_units * sizeof(unit_t);
    units = NULL;
    rc = 0;
done:
    for (int c = 0; c < opened; c++) store_release(job->store, &columns[c]);
    if (recs_h.bytes) store_release(job->store, &recs_h);
    if (frames_h.bytes) store_release(job->store, &frames_h);
    free(recs);
    free(units);
    return rc;
}

static hash_t cell_identity(const cell_task_t* t) {
    const nested_artifact_t at = {"canonical-location", t->location};
    struct { uint32_t format, pad; double x0, y0, side; hash_t cell, split; } key = {
        CELL_FORMAT, 0, t->x0, t->y0, t->job->cell_m, step_nested_identity(t->job->cell, &at, 1),
        step_nested_identity(t->job->split, NULL, 0)};
    return hash_namespaced("building-cell", &key, sizeof(key));
}

// ── A building: its model ─────────────────────────────────────────

typedef struct packer {
    float*     corners;
    uint32_t*  ids; // corner id in the graph, ascending
    size_t     n_corners;
    bm_ring_t* rings;
    size_t     n_rings;
    uint32_t*  indices;
    size_t     n_indices;
} packer_t;

typedef struct ring_ref { uint32_t face, hole, n; const uint8_t* ids; } ring_ref_t;

static int by_face(const void* a, const void* b) {
    const ring_ref_t *p = (const ring_ref_t*)a, *q = (const ring_ref_t*)b;
    if (p->face != q->face) return p->face < q->face ? -1 : 1;
    if (p->hole != q->hole) return p->hole < q->hole ? -1 : 1;
    return p->ids < q->ids ? -1 : p->ids > q->ids;
}

static size_t count_records(const rg_reader_t* g, uint32_t section) {
    const uint8_t *sect, *rec;
    size_t len, n = 0;
    uint32_t rec_len;
    rg_record_iter_t it;
    if (rg_reader_section(g, section, &sect, &len) != 0) return 0;
    rg_record_iter_init(&it, sect, len);
    while (rg_record_iter_next(&it, &rec, &rec_len) == 1) n++;
    return n;
}

static size_t find_corner(const packer_t* p, uint32_t id) {
    size_t lo = 0, hi = p->n_corners;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (p->ids[mid] < id) lo = mid + 1; else hi = mid;
    }
    return lo < p->n_corners && p->ids[lo] == id ? lo : SIZE_MAX;
}

static uint32_t kind_of(const rg_plane_record_t* p) {
    if (p->plane_type == RG_PLANE_TYPE_WALL) return BM_WALL;
    if (p->plane_type == RG_PLANE_TYPE_GROUND) return BM_FLOOR;
    return BM_ROOF | (p->flags & RG_PLANE_OVERHANG ? BM_OVERHANG : 0u);
}

// Do all corners of the ring lie in or near the box around the laser points?
static bool within_points(const packer_t* p, const uint32_t* ring, uint32_t n, const double lo[3], const double hi[3]) {
    for (uint32_t k = 0; k < n; k++)
        for (int d = 0; d < 3; d++) {
            const double c = p->corners[3 * ring[k] + d];
            if (c < lo[d] - STRAY_M || c > hi[d] + STRAY_M) return false;
        }
    return true;
}

// The faces of the roof graph as a record. *out stays NULL when there are none.
// Two nearly parallel edges can meet tens of metres away: such a face is left out.
static int pack_graph(const uint8_t* tlv, size_t len, const store_handle_t* xyz, const unit_t* u, uint8_t** out, size_t* out_len) {
    rg_reader_t g;
    if (len < RG_FILE_HEADER_BYTES || rg_reader_open(&g, tlv, len) != 0) return 0;
    const uint8_t *planes, *sect, *rec;
    size_t planes_len, sect_len;
    uint32_t n_planes, stride, rec_len;
    if (rg_reader_section(&g, RG_SECT_PLANES, &planes, &planes_len) != 0) return 0;
    rg_section_header(planes, planes_len, &n_planes, &stride);
    if (stride != sizeof(rg_plane_record_t)) return 0;

    double lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    const double from[3] = {u->middle[0], u->middle[1], u->low_z};
    for (size_t i = 0; i + 24 <= xyz->len; i += 24) {
        double q[3];
        memcpy(q, xyz->bytes + i, 24);
        for (int d = 0; d < 3; d++) {
            lo[d] = fmin(lo[d], q[d] - from[d]);
            hi[d] = fmax(hi[d], q[d] - from[d]);
        }
    }

    int rc = -1;
    packer_t p = {0};
    const size_t cap_corners = count_records(&g, RG_SECT_CORNERS);
    const size_t cap_rings = count_records(&g, RG_SECT_POLYGON_PATHS) + count_records(&g, RG_SECT_POLYGON_HOLES);
    ring_ref_t* refs = (ring_ref_t*)safe_calloc_array(cap_rings + 1, sizeof(*refs));
    p.corners = (float*)safe_calloc_array(cap_corners + 1, 3 * sizeof(float));
    p.ids = (uint32_t*)safe_calloc_array(cap_corners + 1, sizeof(uint32_t));
    p.rings = (bm_ring_t*)safe_calloc_array(cap_rings + 1, sizeof(bm_ring_t));
    if (!refs || !p.corners || !p.ids || !p.rings) goto done;

    rg_record_iter_t it;
    if (rg_reader_section(&g, RG_SECT_CORNERS, &sect, &sect_len) == 0) {
        rg_record_iter_init(&it, sect, sect_len);
        while (p.n_corners < cap_corners && rg_record_iter_next(&it, &rec, &rec_len) == 1) {
            if (rec_len < 32) goto done;
            double at[3];
            memcpy(&p.ids[p.n_corners], rec, 4);
            memcpy(at, rec + 8, 24);
            if (p.n_corners && p.ids[p.n_corners] <= p.ids[p.n_corners - 1]) goto done;
            p.corners[3 * p.n_corners] = (float)(at[0] - u->middle[0]);
            p.corners[3 * p.n_corners + 1] = (float)(at[1] - u->middle[1]);
            p.corners[3 * p.n_corners + 2] = (float)(at[2] - u->low_z);
            p.n_corners++;
        }
    }
    size_t n_refs = 0, cap_indices = 0;
    for (uint32_t hole = 0; hole < 2; hole++) {
        if (rg_reader_section(&g, hole ? RG_SECT_POLYGON_HOLES : RG_SECT_POLYGON_PATHS, &sect, &sect_len) != 0) continue;
        rg_record_iter_init(&it, sect, sect_len);
        while (n_refs < cap_rings && rg_record_iter_next(&it, &rec, &rec_len) == 1) {
            ring_ref_t* q = &refs[n_refs++];
            if (rec_len < 8) goto done;
            memcpy(&q->face, rec, 4);
            memcpy(&q->n, rec + 4, 4);
            q->hole = hole;
            q->ids = rec + 8;
            if (q->n < 3 || q->n > (rec_len - 8) / 4) goto done;
            cap_indices += q->n;
        }
    }
    qsort(refs, n_refs, sizeof(*refs), by_face);
    p.indices = (uint32_t*)safe_calloc_array(cap_indices + 1, sizeof(uint32_t));
    if (!p.indices) goto done;
    uint32_t outline_of = UINT32_MAX; // face the holes may follow
    for (size_t i = 0; i < n_refs; i++) {
        uint32_t kind = 0;
        for (uint32_t k = 0; k < n_planes && !kind; k++) {
            rg_plane_record_t pl;
            memcpy(&pl, planes + RG_SECTION_HEADER_BYTES + k * sizeof(pl), sizeof(pl));
            if (pl.id == refs[i].face && !(pl.flags & RG_PLANE_REJECTED)) kind = kind_of(&pl);
        }
        if (!kind || (refs[i].hole && outline_of != refs[i].face)) continue;
        const uint32_t first = (uint32_t)p.n_indices;
        for (uint32_t k = 0; k < refs[i].n; k++) {
            uint32_t id;
            memcpy(&id, refs[i].ids + 4 * (size_t)k, 4);
            const size_t c = find_corner(&p, id);
            if (c == SIZE_MAX) goto done;
            p.indices[p.n_indices++] = (uint32_t)c;
        }
        if (!refs[i].hole && !within_points(&p, p.indices + first, refs[i].n, lo, hi)) {
            p.n_indices = first;
            continue;
        }
        p.rings[p.n_rings++] = (bm_ring_t){refs[i].face, kind | (refs[i].hole ? BM_HOLE : 0u), first, refs[i].n};
        if (!refs[i].hole) outline_of = refs[i].face;
    }
    rc = 0;
    if (p.n_rings == 0) goto done;

    const size_t a = 12 * p.n_corners, b = sizeof(bm_ring_t) * p.n_rings, c = 4 * p.n_indices;
    const size_t total = blob_align_up_8(sizeof(bm_header_t) + a + b + c);
    uint8_t* bytes = (uint8_t*)calloc(total, 1);
    if (!bytes) { rc = -1; goto done; }
    const bm_header_t h = {.len = (uint32_t)total, .version = BM_VERSION, .status = BM_OK, .n_points = u->n_points,
                           .n_corners = (uint32_t)p.n_corners, .n_rings = (uint32_t)p.n_rings,
                           .n_indices = (uint32_t)p.n_indices,
                           .origin = {u->middle[0], u->middle[1], u->low_z}};
    memcpy(bytes, &h, sizeof(h));
    memcpy(bytes + sizeof(h), p.corners, a);
    memcpy(bytes + sizeof(h) + a, p.rings, b);
    memcpy(bytes + sizeof(h) + a + b, p.indices, c);
    *out = bytes;
    *out_len = total;
done:
    free(refs);
    free(p.corners);
    free(p.ids);
    free(p.rings);
    free(p.indices);
    return rc;
}

// Share of the points of the building that lie on its model, or under it: the
// laser also comes in through windows. Only points in the outline count.
static float explained(const uint8_t* record, const store_handle_t* xyz, const store_handle_t* cls,
                       const store_handle_t* recs) {
    record_t own;
    size_t cursor = 0, len;
    const uint8_t* bytes;
    bm_model_t m;
    if (blob_next((const uint8_t*)recs->bytes + 8, recs->len - 8, &cursor, &bytes, &len) != 1 ||
        read_record(bytes, len, &own) != 0 || bm_open(&m, record) != 0) return 0.0f;
    const double* p = (const double*)xyz->bytes;
    const uint8_t* c = (const uint8_t*)cls->bytes;
    size_t classed = 0, all = 0, good = 0;
    for (size_t i = 0; i < cls->len; i++) classed += c[i] == BUILDING;
    for (size_t i = 0; i < cls->len; i++) {
        // Where the survey does not tell buildings apart, everything above ground counts.
        if (classed ? c[i] != BUILDING : c[i] == GROUND) continue;
        const double q[3] = {p[3 * i] - m.head->origin[0], p[3 * i + 1] - m.head->origin[1], p[3 * i + 2] - m.head->origin[2]};
        bool in = false;
        for (uint32_t k = 0; k < own.n_verts; k++) {
            double a[2], b[2];
            vert(&own, k, a);
            vert(&own, k + 1, b);
            if ((a[1] > p[3 * i + 1]) != (b[1] > p[3 * i + 1]) &&
                p[3 * i] < a[0] + (p[3 * i + 1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) in = !in;
        }
        if (!in) continue;
        all++;
        good += bm_on_surface(&m, q, ON_MODEL_M);
    }
    bm_close(&m);
    return all ? (float)good / (float)all : 0.0f;
}

static int empty_record(const unit_t* u, uint32_t status, float share, uint8_t** out, size_t* out_len) {
    bm_header_t* h = (bm_header_t*)calloc(1, sizeof(*h));
    if (!h) return -1;
    *h = (bm_header_t){.len = sizeof(*h), .version = BM_VERSION, .status = status, .n_points = u->n_points,
                       .explained = share, .origin = {u->middle[0], u->middle[1], u->low_z}};
    *out = (uint8_t*)h;
    *out_len = sizeof(*h);
    return 0;
}

typedef struct model_task { const job_t* job; const unit_t* unit; bool inputs_gone; } model_task_t;

static void unit_inputs(const unit_t* u, nested_artifact_t in[N_INPUTS]) {
    for (int k = 0; k < N_INPUTS; k++) in[k] = (nested_artifact_t){INPUT[k], u->in[k]};
}

// compute_fn_t: the record of one building.
static int model_unit(void* vctx, uint8_t** out, size_t* out_len) {
    model_task_t* t = (model_task_t*)vctx;
    const job_t* job = t->job;
    *out = NULL;
    *out_len = 0;
    for (int k = 0; k < N_INPUTS; k++)
        if (!store_contains(job->store, &t->unit->in[k])) { t->inputs_gone = true; return -1; }
    nested_artifact_t in[N_INPUTS];
    unit_inputs(t->unit, in);
    const char* const want = "closed-roof-graph";
    hash_t graph;
    if (step_run_nested(job->ctx, job->model, NESTED_PRIVATE, in, N_INPUTS, &want, 1, &graph) != 0) {
        if (cancelled()) return -1;
        // One building must not cost the scene. It stays as points.
        const v3_error_sink_t* sink = v3_error_current();
        fprintf(stderr, "[model-buildings] building at %.1f %.1f: %s\n", t->unit->middle[0], t->unit->middle[1],
                sink ? sink->step.message : "failed");
        v3_error_sink_clear(v3_error_current());
        return empty_record(t->unit, BM_FAILED, 0.0f, out, out_len);
    }
    int rc = -1;
    store_handle_t h[4] = {0};
    const hash_t from[4] = {graph, t->unit->in[POSITIONS], t->unit->in[CLASSES], t->unit->in[RECORDS]};
    int opened = 0;
    for (; opened < 4; opened++)
        if (store_lookup(job->store, &from[opened], &h[opened]) != 0) goto done;
    size_t cursor = 0, len = 0;
    const uint8_t* tlv = NULL;
    if (h[0].len >= 8 && blob_next((const uint8_t*)h[0].bytes + 8, h[0].len - 8, &cursor, &tlv, &len) == 1 &&
        pack_graph(tlv, len, &h[1], t->unit, out, out_len) != 0) goto done;
    if (!*out) {
        rc = empty_record(t->unit, BM_NO_MODEL, 0.0f, out, out_len);
        goto done;
    }
    const float share = explained(*out, &h[1], &h[2], &h[3]);
    ((bm_header_t*)(void*)*out)->explained = share;
    rc = 0;
done:
    for (int k = 0; k < opened; k++) store_release(job->store, &h[k]);
    if (rc != 0) { free(*out); *out = NULL; }
    return rc;
}

static hash_t unit_identity(const job_t* job, const unit_t* u) {
    nested_artifact_t in[N_INPUTS];
    unit_inputs(u, in);
    struct { uint32_t format, pad; hash_t model; } key = {MODEL_FORMAT, 0, step_nested_identity(job->model, in, N_INPUTS)};
    return hash_namespaced("building-model", &key, sizeof(key));
}

// cached_compute, except that an entry whose bytes were evicted is made again.
// Copies the bytes: the store may drop them at any time.
static int cached_bytes(const job_t* job, const hash_t* id, compute_fn_t fn, void* arg, uint8_t** out, size_t* len) {
    for (int attempt = 0; attempt < 2; attempt++) {
        hash_t content;
        store_handle_t h;
        if (cached_compute(job->im, job->store, id, fn, arg, &content) != 0) return -1;
        if (store_lookup(job->store, &content, &h) == 0) {
            *out = (uint8_t*)malloc(h.len ? h.len : 1);
            *len = h.len;
            if (*out && h.len) memcpy(*out, h.bytes, h.len);
            store_release(job->store, &h);
            return *out ? 0 : -1;
        }
        intent_map_invalidate(job->im, id);
    }
    return -1;
}

// ── The scene ─────────────────────────────────────────────────────

typedef struct place { // one square, then its buildings in the scene
    cell_task_t task;
    unit_t* units;
    size_t  n_units;
} place_t;

typedef struct building {
    size_t cell, unit;
    double from_middle; // of the scene, m
    uint8_t* record;
    size_t len;
    uint32_t* points;   // the laser points of the scene that the model stands for
    size_t n_points;
} building_t;

typedef struct crew {
    const job_t* job;
    int (*work)(struct crew* c, size_t i);
    size_t n;
    atomic_size_t next;
    atomic_bool failed;
    pthread_mutex_t lock;  // guards error
    v3_error_code_t code;
    char message[V3_ERROR_MSG_MAX];
    place_t* cells;
    building_t* buildings;
    const double* xyz;     // laser points of the scene
    const uint8_t* cls;
    size_t n_points;
} crew_t;

static void* crew_member(void* arg) {
    crew_t* c = (crew_t*)arg;
    v3_error_sink_t sink = {0};
    v3_error_sink_t* before = v3_error_bind(&sink);
    size_t i;
    while (!atomic_load(&c->failed) && (i = atomic_fetch_add(&c->next, 1)) < c->n) {
        v3_error_sink_clear(&sink);
        if (c->work(c, i) == 0) continue;
        pthread_mutex_lock(&c->lock);
        if (!atomic_exchange(&c->failed, true)) {
            c->code = sink.step.code != V3_ERR_NONE ? sink.step.code
                      : sink.upstream.code != V3_ERR_NONE ? sink.upstream.code : V3_ERR_INTERNAL;
            const char* why = sink.step.code != V3_ERR_NONE ? sink.step.message
                              : sink.upstream.code != V3_ERR_NONE ? sink.upstream.message : "building models failed";
            snprintf(c->message, sizeof(c->message), "%s", why);
        }
        pthread_mutex_unlock(&c->lock);
    }
    v3_error_sink_clear(&sink);
    v3_error_bind(before);
    return NULL;
}

// Runs work(0 .. n-1) on the threads of the job.
static int run_crew(crew_t* c, size_t n, int (*work)(crew_t*, size_t)) {
    pthread_t threads[MAX_THREADS];
    int started = 0;
    c->n = n;
    c->work = work;
    atomic_store(&c->next, 0);
    while (started + 1 < c->job->threads && (size_t)started + 1 < n &&
           pthread_create(&threads[started], NULL, crew_member, c) == 0) started++;
    crew_member(c);
    for (int k = 0; k < started; k++) pthread_join(threads[k], NULL);
    return atomic_load(&c->failed) ? step_fail(c->job->ctx, c->code, "%s", c->message) : 0;
}

static int read_cell(place_t* p) {
    const hash_t id = cell_identity(&p->task);
    uint8_t* bytes = NULL;
    size_t len = 0;
    if (cached_bytes(p->task.job, &id, list_cell, &p->task, &bytes, &len) != 0) return -1;
    free(p->units);
    p->units = (unit_t*)(void*)bytes;
    p->n_units = len / sizeof(unit_t);
    return 0;
}

static int work_cell(crew_t* c, size_t i) { return read_cell(&c->cells[i]); }

static int make_record(crew_t* c, building_t* b) {
    const job_t* job = c->job;
    unit_t u = c->cells[b->cell].units[b->unit];
    if (u.n_points > job->max_points) return empty_record(&u, BM_TOO_LARGE, 0.0f, &b->record, &b->len);
    const hash_t id = unit_identity(job, &u);
    model_task_t t = {job, &u, false};
    int rc = cached_bytes(job, &id, model_unit, &t, &b->record, &b->len);
    if (rc != 0 && t.inputs_gone) {
        // The points of the building were evicted, but not the list that names
        // them. Make the list again, on the side: others are reading this one.
        place_t again = {.task = c->cells[b->cell].task};
        const hash_t cell = cell_identity(&again.task);
        intent_map_invalidate(job->im, &cell);
        t.inputs_gone = false;
        rc = read_cell(&again);
        if (rc == 0 && (b->unit >= again.n_units || memcmp(&again.units[b->unit], &u, sizeof(u)) != 0)) rc = -1;
        if (rc == 0) rc = cached_bytes(job, &id, model_unit, &t, &b->record, &b->len);
        free(again.units);
    }
    if (rc != 0) return -1;
    // Not part of the cached record, so that the limit can change without a new model.
    const bm_header_t* h = (const bm_header_t*)(const void*)b->record;
    if (h->status == BM_OK && h->explained < job->min_explained) {
        const float share = h->explained;
        free(b->record);
        return empty_record(&u, BM_POOR, share, &b->record, &b->len);
    }
    return 0;
}

static int work_building(crew_t* c, size_t i) {
    building_t* b = &c->buildings[i];
    if (make_record(c, b) != 0 ||
        modelled_points_of(b->record, c->xyz, c->cls, c->n_points, &b->points, &b->n_points) != 0) return -1;
    if (((const bm_header_t*)(const void*)b->record)->status != BM_OK) return 0;
    // For who is watching: the building at once, and which points it replaces.
    pthread_mutex_lock(&c->lock);
    int rc = step_send_preview(c->job->ctx, "modelled-flags", b->points, b->n_points * sizeof(uint32_t));
    if (rc == 0) rc = step_send_preview(c->job->ctx, "building-models", b->record, b->len);
    pthread_mutex_unlock(&c->lock);
    return rc;
}

static int nearest_first(const void* a, const void* b) {
    const building_t *p = (const building_t*)a, *q = (const building_t*)b;
    if (p->from_middle != q->from_middle) return p->from_middle < q->from_middle ? -1 : 1;
    if (p->cell != q->cell) return p->cell < q->cell ? -1 : 1;
    return (p->unit > q->unit) - (p->unit < q->unit);
}

static pipeline_t* load_pipeline(step_context_t* ctx, json_t* params, const char* key) {
    char* text = json_dumps(json_object_get(params, key), JSON_COMPACT | JSON_SORT_KEYS);
    char err[256] = "missing";
    pipeline_t* p = text ? pipeline_load_json_string(text, strlen(text), err, sizeof(err)) : NULL;
    free(text);
    if (!p) step_fail(ctx, V3_ERR_INTERNAL, "param %s is not a pipeline: %s", key, err);
    return p;
}

static double number(json_t* params, const char* key, double lo, double hi, double fallback) {
    const json_t* j = json_object_get(params, key);
    const double v = json_is_number(j) ? json_number_value(j) : fallback;
    return v >= lo && v <= hi ? v : fallback;
}

static int exec_fn(step_context_t* ctx) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0) return -1;
    size_t scene_len = 0, xyz_len = 0, n_points = 0;
    const char* scene = (const char*)step_read(ctx, "canonical-location", &scene_len);
    const double* xyz = (const double*)step_read(ctx, "lidar-positions", &xyz_len);
    const uint8_t* cls = (const uint8_t*)step_read(ctx, "lidar-classifications", &n_points);
    if (xyz_len != n_points * 3 * sizeof(double))
        return step_fail(ctx, V3_ERR_INTERNAL, "%zu points but %zu classes", xyz_len / (3 * sizeof(double)), n_points);
    const char* text = step_get_params(ctx);
    json_t* params = text ? json_loads(text, 0, NULL) : NULL;
    job_t job = {.ctx = ctx, .store = step_runner_store(ctx), .im = step_runner_intent_map(ctx),
                 .cell_m = number(params, "cell_m", 20, 1000, 100), .margin_m = number(params, "margin_m", 0, 500, 50),
                 .min_explained = number(params, "min_explained", 0, 1, 0.6),
                 .max_points = (uint32_t)number(params, "max_points", 0, 1e8, 40000),
                 .threads = (int)number(params, "threads", 1, MAX_THREADS, 4), .epsg = loc.provider->epsg};
    int rc = -1;
    crew_t crew = {.job = &job, .xyz = xyz, .cls = cls, .n_points = n_points};
    uint8_t* flags = NULL;
    size_t n_cells = 0, n_buildings = 0;
    blob_t out = {0};
    if (pthread_mutex_init(&crew.lock, NULL) != 0) { json_decref(params); return -1; }
    job.scene = scene ? json_loadb(scene, scene_len, 0, NULL) : NULL;
    if (!job.scene || !(job.cell = load_pipeline(ctx, params, "cell")) ||
        !(job.split = load_pipeline(ctx, params, "split")) || !(job.model = load_pipeline(ctx, params, "model"))) goto done;

    // Squares that the disc of the scene reaches.
    const double s = job.cell_m, r = loc.radius_m;
    const double i0 = floor((loc.center[0] - r) / s), i1 = floor((loc.center[0] + r) / s);
    const double j0 = floor((loc.center[1] - r) / s), j1 = floor((loc.center[1] + r) / s);
    crew.cells = (place_t*)safe_calloc_array((size_t)((i1 - i0 + 1) * (j1 - j0 + 1)), sizeof(place_t));
    if (!crew.cells) goto done;
    for (double j = j0; j <= j1; j++)
        for (double i = i0; i <= i1; i++) {
            const double dx = fmax(fmax(i * s - loc.center[0], loc.center[0] - (i + 1) * s), 0.0);
            const double dy = fmax(fmax(j * s - loc.center[1], loc.center[1] - (j + 1) * s), 0.0);
            if (dx * dx + dy * dy > r * r) continue;
            cell_task_t* t = &crew.cells[n_cells++].task;
            *t = (cell_task_t){.job = &job, .x0 = i * s, .y0 = j * s};
            if (cell_location(&job, t->x0, t->y0, &t->location) != 0) goto done;
        }
    if (run_crew(&crew, n_cells, work_cell) != 0) goto done;

    size_t cap = 0;
    for (size_t i = 0; i < n_cells; i++) cap += crew.cells[i].n_units;
    crew.buildings = (building_t*)safe_calloc_array(cap + 1, sizeof(building_t));
    if (!crew.buildings) goto done;
    for (size_t i = 0; i < n_cells; i++)
        for (size_t k = 0; k < crew.cells[i].n_units; k++) {
            const double* m = crew.cells[i].units[k].middle;
            const double d = hypot(m[0] - loc.center[0], m[1] - loc.center[1]);
            if (d <= r) crew.buildings[n_buildings++] = (building_t){.cell = i, .unit = k, .from_middle = d};
        }
    qsort(crew.buildings, n_buildings, sizeof(building_t), nearest_first);
    if (run_crew(&crew, n_buildings, work_building) != 0) goto done;

    size_t total = 0;
    for (size_t i = 0; i < n_buildings; i++) total += crew.buildings[i].len;
    if (blob_reserve(&out, total) != 0) goto done;
    for (size_t i = 0; i < n_buildings; i++) {
        memcpy(out.bytes + out.len, crew.buildings[i].record, crew.buildings[i].len);
        out.len += crew.buildings[i].len;
    }
    flags = (uint8_t*)calloc(n_points + 1, 1);
    if (!flags) goto done;
    for (size_t i = 0; i < n_buildings; i++)
        for (size_t k = 0; k < crew.buildings[i].n_points; k++) flags[crew.buildings[i].points[k]] = 1;
    if (modelled_points_flag_small(xyz, cls, n_points, flags) != 0) goto done;
    rc = step_write_output(ctx, "building-models", out.bytes, out.len);
    if (rc == 0) rc = step_write_output(ctx, "modelled-flags", flags, n_points);
done:
    free(flags);
    blob_free(&out);
    for (size_t i = 0; i < n_buildings; i++) {
        free(crew.buildings[i].record);
        free(crew.buildings[i].points);
    }
    for (size_t i = 0; i < n_cells; i++) free(crew.cells[i].units);
    free(crew.buildings);
    free(crew.cells);
    pthread_mutex_destroy(&crew.lock);
    pipeline_free(job.cell);
    pipeline_free(job.split);
    pipeline_free(job.model);
    json_decref(job.scene);
    json_decref(params);
    return rc;
}

static const step_read_t reads_arr[] = {
    {.name = "canonical-location"}, {.name = "lidar-positions"}, {.name = "lidar-classifications"}};
static const step_write_t writes_arr[] = {
    {.name = "building-models", .kind = AK_POLYGONS_3D, .visibility = STEP_VIS_PUBLIC},
    {.name = "modelled-flags", .kind = AK_POINT_COLUMN, .visibility = STEP_VIS_PUBLIC},
};

const step_def_t model_buildings_def = {
    .name = "model-buildings",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 3,
    .writes = writes_arr,
    .n_writes = 2,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
    .nested = true,
};
