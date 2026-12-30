// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// model-buildings on a made-up village, and
// step_run_nested through them. Only the acquisition and the roof chain are
// replaced: the first by a village of boxes, the second by a step that puts a
// box on a building. Cutting out the buildings is the real extract-buildings.
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "building-model-format.h"
#include "building-models-steps.h"
#include "buildings-steps.h"
#include "missing-outlines.h"
#include "v3/artifact.h"
#include "v3/blob.h"
#include "v3/runner.h"
#include "v7-roof-graph-format.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            g_failed++;                                                                            \
        }                                                                                          \
    } while (0)

// ── The village ───────────────────────────────────────────────────

#define X0 652000.0
#define Y0 6862000.0
#define GROUND_Z 40.0

typedef struct house { double x, y, w, d, h; bool in_cadastre; } house_t;
enum { PLAIN, NO_OUTLINE, NEIGHBOUR, LEFT_ONLY, LARGE, BREAKS, TOO_HIGH, N_HOUSES };
#define BREAKS_H   13.0 // the box step fails on a house this high
#define TOO_HIGH_H 14.0 // and puts the roof of this one 3 m too high
static const house_t HOUSES[N_HOUSES] = {
    [PLAIN] = {150, 150, 10, 8, 6, true},
    [NO_OUTLINE] = {170, 150, 6, 6, 5, false},
    [NEIGHBOUR] = {160.0, 150, 10, 8, 7, true}, // shares a wall with PLAIN
    [LEFT_ONLY] = {103, 150, 8, 8, 6, true},
    [LARGE] = {150, 190, 30, 20, 6, true},
    [BREAKS] = {150, 120, 8, 8, BREAKS_H, true},
    [TOO_HIGH] = {135, 120, 8, 8, TOO_HIGH_H, true},
};
static atomic_int g_villages, g_boxes;

static int write_input_as_location(step_context_t* ctx) {
    size_t n = 0;
    const void* in = step_read(ctx, PIPELINE_INPUT_ARTIFACT, &n);
    return in ? step_write_output(ctx, "canonical-location", in, n) : -1;
}

static bool chimney(double x, double y) { return fabs(x - X0 - 147) < 0.5 && fabs(y - Y0 - 148) < 0.5; }
static bool missed_part(double x, double y) { return fabs(x - X0 - 151.5) < 1.5 && fabs(y - Y0 - 151.5) < 1.5; }

static int write_village(step_context_t* ctx) {
    size_t len = 0;
    const char* text = (const char*)step_read(ctx, "canonical-location", &len);
    json_t* loc = text ? json_loadb(text, len, 0, NULL) : NULL;
    if (!loc) return -1;
    atomic_fetch_add(&g_villages, 1);
    const double cx = json_number_value(json_object_get(loc, "center_l93_x"));
    const double cy = json_number_value(json_object_get(loc, "center_l93_y"));
    const double r = json_number_value(json_object_get(loc, "radius_m"));
    json_decref(loc);

    size_t n = 0, cap = 400 * 400 * 4;
    double* xyz = malloc(cap * 24);
    uint8_t* cls = calloc(cap, 1);
    if (!xyz || !cls) return -1;
    for (int j = 0; j < 800; j++)
        for (int i = 0; i < 800; i++) {
            const double x = X0 + 0.25 + 0.5 * i, y = Y0 + 0.25 + 0.5 * j;
            if (hypot(x - cx, y - cy) > r) continue;
            double z = GROUND_Z;
            for (int k = 0; k < N_HOUSES; k++) {
                const house_t* b = &HOUSES[k];
                if (fabs(x - X0 - b->x) < 0.5 * b->w && fabs(y - Y0 - b->y) < 0.5 * b->d) z = GROUND_Z + b->h;
            }
            // On PLAIN: a chimney of 1 m2, and 9 m2 that the box does not have.
            if (chimney(x, y)) z += 1.5;
            if (missed_part(x, y)) z += 2.0;
            memcpy(xyz + 3 * n, (double[3]){x, y, z}, 24);
            cls[n++] = z > GROUND_Z ? 6 : 2;
        }
    json_t* all = json_array();
    for (int k = 0; k < N_HOUSES; k++) {
        const house_t* b = &HOUSES[k];
        if (!b->in_cadastre) continue;
        const double x0 = X0 + b->x - 0.5 * b->w, x1 = x0 + b->w, y0 = Y0 + b->y - 0.5 * b->d, y1 = y0 + b->d;
        json_array_append_new(all, json_pack("{s:s,s:{},s:{s:s,s:[[[[f,f],[f,f],[f,f],[f,f],[f,f]]]]}}", "type", "Feature",
                                             "properties", "geometry", "type", "MultiPolygon", "coordinates", x0, y0, x1,
                                             y0, x1, y1, x0, y1, x0, y0));
    }
    json_t* doc = json_pack("{s:s,s:o}", "type", "FeatureCollection", "features", all);
    char* outlines = json_dumps(doc, JSON_COMPACT);
    json_decref(doc);
    uint8_t* zeros = calloc(n + 1, 4);
    int rc = !outlines || !zeros;
    rc |= step_write_output(ctx, "lidar-positions", xyz, n * 24);
    rc |= step_write_output(ctx, "lidar-classifications", cls, n);
    rc |= step_write_output(ctx, "scan-angles", zeros, n * 4);
    rc |= step_write_output(ctx, "point-source-ids", zeros, n * 2);
    rc |= step_write_output(ctx, "return-numbers", zeros, n);
    rc |= step_write_output(ctx, "number-of-returns", zeros, n);
    rc |= step_write_output(ctx, "cadastre-buildings-geojson", outlines, strlen(outlines));
    free(outlines);
    free(zeros);
    free(xyz);
    free(cls);
    return rc ? -1 : 0;
}

// closed-roof-graph with a box on the first building of extracted-buildings.
static int write_box(step_context_t* ctx) {
    size_t len = 0, n_pos = 0;
    const uint8_t* recs = step_read(ctx, "extracted-buildings", &len);
    const double* xyz = step_read(ctx, "lidar-positions", &n_pos);
    if (!recs || !xyz) return -1;
    atomic_fetch_add(&g_boxes, 1);
    size_t cursor = 0, rec_len;
    const uint8_t* rec;
    if (blob_next(recs + 8, len - 8, &cursor, &rec, &rec_len) != 1) return -1;
    double p[4][3], lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY}, top = -INFINITY;
    memcpy(p, rec + 68, sizeof(p));
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 2; k++) {
            lo[k] = fmin(lo[k], p[i][k]);
            hi[k] = fmax(hi[k], p[i][k]);
        }
    for (size_t i = 0; i < n_pos / 24; i++)
        if (xyz[3 * i] > lo[0] && xyz[3 * i] < hi[0] && xyz[3 * i + 1] > lo[1] && xyz[3 * i + 1] < hi[1])
            top = fmax(top, chimney(xyz[3 * i], xyz[3 * i + 1]) || missed_part(xyz[3 * i], xyz[3 * i + 1])
                                ? -INFINITY : xyz[3 * i + 2]);
    if (top == GROUND_Z + BREAKS_H) return step_fail(ctx, V3_ERR_INTERNAL, "this one breaks");
    if (top == GROUND_Z + TOO_HIGH_H) top += 3.0;

    rg_writer_t w;
    rg_writer_init(&w);
    rg_writer_section_begin(&w, RG_SECT_PLANES, sizeof(rg_plane_record_t));
    for (uint32_t f = 0; f < 7; f++) { // the last one is a stray
        rg_plane_record_t pl = {.id = f, .plane_type = f == 0 ? RG_PLANE_TYPE_ROOF : f == 1 ? RG_PLANE_TYPE_GROUND : RG_PLANE_TYPE_WALL};
        rg_writer_record(&w, &pl, sizeof(pl));
    }
    rg_writer_section_end(&w);
    rg_writer_section_begin(&w, RG_SECT_CORNERS, 0);
    for (uint32_t c = 0; c < 9; c++) { // 0-3 below, 4-7 above, counter-clockwise; 8 far away
        uint8_t r[32] = {0};
        const double at[3] = {c == 8 ? hi[0] + 40.0 : (c % 4 == 1 || c % 4 == 2) ? hi[0] : lo[0], c % 4 >= 2 ? hi[1] : lo[1], c < 4 ? GROUND_Z : top};
        memcpy(r, &c, 4);
        memcpy(r + 8, at, 24);
        rg_writer_record(&w, r, sizeof(r));
    }
    rg_writer_section_end(&w);
    static const uint32_t faces[7][4] = {{4, 5, 6, 7}, {3, 2, 1, 0}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {4, 5, 8, 7}};
    rg_writer_section_begin(&w, RG_SECT_POLYGON_PATHS, 0);
    for (uint32_t f = 0; f < 7; f++) {
        uint32_t r[6] = {f, 4};
        memcpy(r + 2, faces[f], 16);
        rg_writer_record(&w, r, sizeof(r));
    }
    rg_writer_section_end(&w);
    uint8_t* tlv = NULL;
    size_t tlv_len = 0;
    blob_t out = {0};
    int rc = rg_writer_finalize(&w, &tlv, &tlv_len);
    rg_writer_free(&w);
    if (rc == 0) rc = blob_push(&out, tlv, tlv_len);
    if (rc == 0) rc = step_write_array_inline(ctx, "closed-roof-graph", out.bytes, out.len, 1, 0);
    free(tlv);
    blob_free(&out);
    return rc;
}

static const step_read_t input_reads[] = {{.name = PIPELINE_INPUT_ARTIFACT}};
static const step_write_t location_writes[] = {{.name = "canonical-location", .kind = AK_OPAQUE_JSON}};
static const step_def_t LOCATION = {.name = "fake-location", .version = 1, .reads = input_reads, .n_reads = 1,
                                    .writes = location_writes, .n_writes = 1, .exec = write_input_as_location};
static const step_read_t village_reads[] = {{.name = "canonical-location"}};
static const step_write_t village_writes[] = {
    {.name = "lidar-positions", .kind = AK_POINT_COLUMN}, {.name = "lidar-classifications", .kind = AK_POINT_COLUMN},
    {.name = "scan-angles", .kind = AK_POINT_COLUMN},     {.name = "point-source-ids", .kind = AK_POINT_COLUMN},
    {.name = "return-numbers", .kind = AK_POINT_COLUMN},  {.name = "number-of-returns", .kind = AK_POINT_COLUMN},
    {.name = "cadastre-buildings-geojson", .kind = AK_OPAQUE_JSON}};
static const step_def_t VILLAGE = {.name = "fake-village", .version = 1, .reads = village_reads, .n_reads = 1,
                                   .writes = village_writes, .n_writes = 7, .exec = write_village};
static const step_read_t box_reads[] = {{.name = "extracted-buildings"}, {.name = "lidar-positions"}};
static const step_write_t box_writes[] = {{.name = "closed-roof-graph", .kind = AK_ARRAY_INLINE, .array = true}};
static step_def_t g_box = {.name = "fake-box", .version = 1, .reads = box_reads, .n_reads = 2,
                           .writes = box_writes, .n_writes = 1, .exec = write_box};

// ── Running a scene ───────────────────────────────────────────────

typedef struct scene {
    bool ok;
    hash_t models, flags, positions;
    _Alignas(8) uint8_t preview[16384]; // records sent before the end, back to back
    size_t preview_len;
    size_t n_preview;
    uint32_t preview_seq, ids[20000];
    size_t n_ids;             // points sent before the end
    bool in_order;            // the points of a building come before its record
} scene_t;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void on_artifact(void* ctx, const char* run, const char* name, const hash_t* h) {
    (void)run;
    scene_t* s = ctx;
    pthread_mutex_lock(&g_lock);
    if (!strcmp(name, "building-models")) s->models = *h;
    if (!strcmp(name, "modelled-flags")) s->flags = *h;
    if (!strcmp(name, "lidar-positions")) s->positions = *h;
    pthread_mutex_unlock(&g_lock);
}

static void on_chunk(void* ctx, const char* run, const char* name, uint32_t seq, bool final, const void* bytes,
                     size_t len, const hash_t* hash) {
    (void)run;
    scene_t* s = ctx;
    CHECK(!final && !hash);
    if (!strcmp(name, "modelled-flags")) {
        CHECK(seq == s->preview_seq++);
        if (s->n_ids + len / 4 <= 20000) memcpy(s->ids + s->n_ids, bytes, len);
        s->n_ids += len / 4;
    } else {
        CHECK(!strcmp(name, "building-models") && seq == s->n_preview);
        if (seq + 1 != s->preview_seq) s->in_order = false;
        CHECK(s->preview_len + len <= sizeof(s->preview));
        if (s->preview_len + len <= sizeof(s->preview)) memcpy(s->preview + s->preview_len, bytes, len);
        s->preview_len += len;
        s->n_preview++;
    }
}

typedef struct world { char root[64]; store_t* store; intent_map_t* im; runner_t* runner; } world_t;

static world_t open_world(void) {
    world_t w = {.root = "/tmp/building_models_test_XXXXXX"};
    if (!mkdtemp(w.root)) exit(1);
    char log[128];
    snprintf(log, sizeof(log), "%s/intent.log", w.root);
    w.store = store_open(&(store_config_t){.root_dir = w.root, .hot_budget_bytes = 1u << 28});
    w.im = intent_map_open(log);
    w.runner = runner_new(&(runner_config_t){.store = w.store, .intent_map = w.im});
    return w;
}

static void close_world(world_t* w) {
    runner_free(w->runner);
    intent_map_close(w->im);
    store_close(w->store);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", w->root);
    (void)!system(cmd);
}

static const char* const MODEL_PARAMS =
    "{\"max_points\":%d,\"cell\":{\"name\":\"c\",\"steps\":[{\"step\":\"fake-village\"}]},"
    "\"split\":{\"name\":\"s\",\"steps\":[{\"step\":\"extract-buildings\",\"params\":{\"min_points\":20,\"buffer_m\":1.0}}]},"
    "\"model\":{\"name\":\"m\",\"steps\":[{\"step\":\"%s\"}]}}";

// The scene with its centre at X0 + x, Y0 + y.
static scene_t run_scene(world_t* w, double x, double y, double r, const char* model_step) {
    char params[1024], input[512];
    snprintf(params, sizeof(params), MODEL_PARAMS, 1500, model_step);
    const double cx = X0 + x, cy = Y0 + y;
    snprintf(input, sizeof(input),
             "{\"lat\":48.86,\"lon\":2.35,\"radius_m\":%g,\"center_l93_x\":%.3f,\"center_l93_y\":%.3f,"
             "\"bbox_l93\":[%.3f,%.3f,%.3f,%.3f]}", r, cx, cy, cx - r, cy - r, cx + r, cy + r);
    pipeline_t* p = pipeline_new("scene");
    CHECK(pipeline_add_step(p, "fake-location", NULL) == 0);
    CHECK(pipeline_add_step(p, "fake-village", NULL) == 0);
    CHECK(pipeline_add_step(p, "model-buildings", params) == 0);
    const char* want[] = {"building-models", "modelled-flags", "lidar-positions"};
    scene_t s = {.in_order = true};
    const runner_callbacks_t cb = {.ctx = &s, .on_artifact_ready = on_artifact, .on_stream_chunk = on_chunk};
    s.ok = runner_run(w->runner, p, input, strlen(input), want, 3, &cb) == 0;
    pipeline_free(p);
    return s;
}

// The record of house k, or NULL. The bytes stay valid until the store closes.
static const uint8_t* find(world_t* w, const scene_t* s, int k, size_t* n_records) {
    store_handle_t h;
    if (store_lookup(w->store, &s->models, &h) != 0) return NULL;
    size_t cursor = 0;
    const uint8_t *rec, *hit = NULL;
    int more;
    if (n_records) *n_records = 0;
    while ((more = bm_next(h.bytes, h.len, &cursor, &rec)) == 1) {
        const bm_header_t* b = (const bm_header_t*)(const void*)rec;
        if (n_records) ++*n_records;
        if (hypot(b->origin[0] - X0 - HOUSES[k].x, b->origin[1] - Y0 - HOUSES[k].y) < 1.0) hit = rec;
    }
    CHECK(more == 0);
    return hit; // left pinned
}

static uint32_t status_of(world_t* w, const scene_t* s, int k) {
    const uint8_t* rec = find(w, s, k, NULL);
    return rec ? ((const bm_header_t*)(const void*)rec)->status : UINT32_MAX;
}

// ── Tests ─────────────────────────────────────────────────────────

static void test_scene_and_overlap(void) {
    world_t w = open_world();
    atomic_store(&g_boxes, 0);
    const scene_t a = run_scene(&w, 140, 150, 60, "fake-box");
    CHECK(a.ok);
    size_t n = 0;
    find(&w, &a, PLAIN, &n);
    CHECK(n == N_HOUSES);
    CHECK(status_of(&w, &a, PLAIN) == BM_OK);
    CHECK(((const bm_header_t*)(const void*)find(&w, &a, PLAIN, NULL))->n_rings == 6); // without the stray
    CHECK(status_of(&w, &a, NEIGHBOUR) == BM_OK);
    CHECK(status_of(&w, &a, NO_OUTLINE) == BM_OK); // unknown to the cadastre
    CHECK(status_of(&w, &a, LEFT_ONLY) == BM_OK);
    CHECK(status_of(&w, &a, LARGE) == BM_TOO_LARGE);
    CHECK(status_of(&w, &a, BREAKS) == BM_FAILED);  // and the scene is still there
    CHECK(status_of(&w, &a, TOO_HIGH) == BM_POOR);
    CHECK(atomic_load(&g_boxes) == N_HOUSES - 1);

    // A scene 30 m further models nothing again and gets the same bytes.
    const scene_t b = run_scene(&w, 170, 155, 45, "fake-box");
    CHECK(b.ok);
    CHECK(atomic_load(&g_boxes) == N_HOUSES - 1);
    CHECK(find(&w, &b, LEFT_ONLY, &n) == NULL);
    CHECK(n == 4 || n == 5 || n == 6);
    for (int k = 0; k < N_HOUSES; k++) {
        const uint8_t *p = find(&w, &a, k, NULL), *q = find(&w, &b, k, NULL);
        const bool inside = hypot(HOUSES[k].x - 170, HOUSES[k].y - 155) < 44;
        CHECK((q != NULL) == inside);
        if (p && q) CHECK(memcmp(p, q, *(const uint32_t*)(const void*)p) == 0);
    }

    // The same scene in an empty cache: same bytes, whatever came first.
    world_t w2 = open_world();
    const scene_t alone = run_scene(&w2, 170, 155, 45, "fake-box");
    CHECK(alone.ok && hash_eq(&alone.models, &b.models) && hash_eq(&alone.flags, &b.flags));
    close_world(&w2);
    close_world(&w);
}

static void test_flags(void) {
    world_t w = open_world();
    const scene_t s = run_scene(&w, 140, 150, 60, "fake-box");
    store_handle_t f, p;
    CHECK(store_lookup(w.store, &s.flags, &f) == 0 && store_lookup(w.store, &s.positions, &p) == 0);
    CHECK(f.len * 24 == p.len);
    size_t wrong = 0, flagged = 0;
    for (size_t i = 0; i < f.len; i++) {
        double q[3];
        memcpy(q, p.bytes + 24 * i, 24);
        bool expect = false;
        for (int k = 0; k < N_HOUSES; k++) {
            const house_t* b = &HOUSES[k];
            if (k == LARGE || k == BREAKS || k == TOO_HIGH) continue; // no model, so the points stay
            expect |= fabs(q[0] - X0 - b->x) < 0.5 * b->w && fabs(q[1] - Y0 - b->y) < 0.5 * b->d;
        }
        if (missed_part(q[0], q[1])) expect = false;
        wrong += (f.bytes[i] != 0) != expect;
        flagged += f.bytes[i] != 0;
    }
    CHECK(wrong == 0);
    CHECK(flagged > 500);
    store_release(w.store, &f);
    store_release(w.store, &p);
    close_world(&w);
}

// Each building is sent when it is ready, and what is sent agrees with the end.
static void test_previews(void) {
    world_t w = open_world();
    scene_t s = run_scene(&w, 140, 150, 60, "fake-box");
    CHECK(s.ok && s.in_order);
    CHECK(s.n_preview == 4); // PLAIN, NO_OUTLINE, NEIGHBOUR, LEFT_ONLY; the others have no model
    size_t cursor = 0, last = 0, n = 0;
    const uint8_t* rec;
    while (bm_next(s.preview, s.preview_len, &cursor, &rec) == 1) {
        for (int k = 0; k < N_HOUSES; k++) {
            const double* o = ((const bm_header_t*)(const void*)rec)->origin;
            if (hypot(o[0] - X0 - HOUSES[k].x, o[1] - Y0 - HOUSES[k].y) >= 1.0) continue;
            const uint8_t* end = find(&w, &s, k, NULL);
            CHECK(end && memcmp(rec, end, cursor - last) == 0);
            n++;
        }
        last = cursor;
    }
    CHECK(n == s.n_preview);
    store_handle_t f;
    CHECK(store_lookup(w.store, &s.flags, &f) == 0);
    size_t missing = 0, flagged = 0, sent = 0;
    uint8_t* seen = calloc(f.len + 1, 1); // a point can be on two models
    for (size_t i = 0; i < f.len; i++) flagged += f.bytes[i];
    for (size_t i = 0; i < s.n_ids; i++) {
        if (s.ids[i] >= f.len || !f.bytes[s.ids[i]]) { missing++; continue; }
        sent += !seen[s.ids[i]];
        seen[s.ids[i]] = 1;
    }
    free(seen);
    CHECK(missing == 0);
    // At the end the chimney of 1 m2 goes too.
    CHECK(s.n_ids < 20000 && sent > 500 && sent < flagged && flagged - sent < 10);
    store_release(w.store, &f);

    // Another scene: the buildings are known, and still sent one by one.
    scene_t b = run_scene(&w, 141, 150, 60, "fake-box");
    CHECK(b.ok && b.n_preview == 4);
    // The same scene: the whole result at once.
    scene_t c = run_scene(&w, 140, 150, 60, "fake-box");
    CHECK(c.ok && c.n_preview == 0 && hash_eq(&c.models, &s.models));
    close_world(&w);
}

static void test_nearest_first(void) {
    world_t w = open_world();
    scene_t s = run_scene(&w, 140, 150, 60, "fake-box");
    store_handle_t h;
    CHECK(store_lookup(w.store, &s.models, &h) == 0);
    size_t cursor = 0;
    const uint8_t* rec;
    double before = 0;
    while (bm_next(h.bytes, h.len, &cursor, &rec) == 1) {
        const double* o = ((const bm_header_t*)(const void*)rec)->origin;
        const double d = hypot(o[0] - X0 - 140, o[1] - Y0 - 150);
        CHECK(d >= before - 1.0); // the origin is not quite the middle of the outline
        before = d;
    }
    store_release(w.store, &h);
    close_world(&w);
}

static void test_reruns(void) {
    world_t w = open_world();
    const scene_t a = run_scene(&w, 140, 150, 60, "fake-box");
    // Same scene again: nothing runs.
    atomic_store(&g_boxes, 0);
    atomic_store(&g_villages, 0);
    const scene_t b = run_scene(&w, 140, 150, 60, "fake-box");
    CHECK(b.ok && hash_eq(&a.models, &b.models));
    CHECK(atomic_load(&g_boxes) == 0 && atomic_load(&g_villages) == 0);

    // A new version of a step inside the params models every building again.
    g_box.version = 2;
    CHECK(run_scene(&w, 140, 150, 60, "fake-box").ok);
    CHECK(atomic_load(&g_boxes) == N_HOUSES - 1);
    CHECK(atomic_load(&g_villages) == 0);
    g_box.version = 1;

    // The bytes of the cache are gone but its index is not: all is made again.
    atomic_store(&g_boxes, 0);
    store_evict_to(w.store, 0);
    const scene_t c = run_scene(&w, 142, 150, 60, "fake-box");
    CHECK(c.ok);
    CHECK(status_of(&w, &c, PLAIN) == BM_OK);

    // A pipeline that cannot give a roof graph is an error of the scene's params,
    // not a reason to stop: the buildings stay as points.
    const scene_t d = run_scene(&w, 140, 150, 60, "fake-village");
    CHECK(d.ok && status_of(&w, &d, PLAIN) == BM_FAILED);
    close_world(&w);
}

static void test_private_run_leaves_nothing(void) {
    world_t w = open_world();
    CHECK(run_scene(&w, 140, 150, 60, "fake-box").ok);
    // The outlines cut out in each square, and the box of each building, are only
    // read inside. The box of PLAIN is the same bytes each time it is made.
    store_stats_t before, after;
    store_get_stats(w.store, &before);
    atomic_store(&g_boxes, 0);
    g_box.version = 3;
    CHECK(run_scene(&w, 140, 150, 60, "fake-box").ok);
    g_box.version = 1;
    CHECK(atomic_load(&g_boxes) == N_HOUSES - 1);
    store_get_stats(w.store, &after);
    // Same models, so the only new entries are the manifest of each new result.
    CHECK(after.total_bytes - before.total_bytes < 4096);
    close_world(&w);
}

static void test_format(void) {
    uint8_t buf[128] = {0};
    size_t cursor = 0;
    const uint8_t* rec;
    CHECK(bm_next(buf, 0, &cursor, &rec) == 0);
    CHECK(bm_next(buf, 63, &cursor, &rec) == -1);
    CHECK(bm_next(buf, 128, &cursor, &rec) == -1); // length 0
    bm_header_t h = {.len = 64, .version = BM_VERSION, .status = BM_NO_MODEL};
    memcpy(buf, &h, 64);
    CHECK(bm_next(buf, 64, &cursor, &rec) == 1 && cursor == 64);
    CHECK(bm_next(buf, 64, &cursor, &rec) == 0);
    h.n_corners = 0x40000000u; // more than the record holds
    memcpy(buf, &h, 64);
    cursor = 0;
    CHECK(bm_next(buf, 64, &cursor, &rec) == -1);
    bm_model_t m;
    h.n_corners = 0;
    memcpy(buf, &h, 64);
    CHECK(bm_open(&m, buf) != 0);
}

// Outlines added for a w x d block of class 6 cells, with one 10 x 10 outline at 0,0.
static int added(double x, double y, double w, double d, double radius) {
    json_t* doc = json_pack("{s:s,s:[{s:s,s:{s:s,s:[[[f,f],[f,f],[f,f],[f,f],[f,f]]]}}]}", "type", "FeatureCollection",
                            "features", "type", "Feature", "geometry", "type", "Polygon", "coordinates", 0.0, 0.0, 10.0,
                            0.0, 10.0, 10.0, 0.0, 10.0, 0.0, 0.0);
    size_t n = 0;
    static double xyz[3 * 100000];
    static uint8_t cls[100000];
    for (double b = y + 0.25; b < y + d; b += 0.5)
        for (double a = x + 0.25; a < x + w; a += 0.5) {
            memcpy(xyz + 3 * n, (double[3]){a, b, 5}, 24);
            cls[n++] = 6;
        }
    const int k = missing_outlines_add(doc, xyz, cls, n, (double[2]){0, 0}, radius);
    if (k == 1) CHECK(json_array_size(json_object_get(doc, "features")) == 2);
    json_decref(doc);
    return k;
}

static void test_missing_outlines(void) {
    CHECK(added(20, 20, 8, 8, 100) == 1);
    CHECK(added(1, 1, 8, 8, 100) == 0);    // has an outline
    CHECK(added(20, 20, 3, 3, 100) == 0);  // too small
    CHECK(added(20, 20, 1, 40, 100) == 0); // too thin: a wall, a hedge
    CHECK(added(20, 20, 8, 8, 35) == 0);   // goes on past the edge of the data
}

int main(void) {
    step_registry_reset();
    CHECK(buildings_register_steps() == 0);
    CHECK(building_models_register_steps() == 0);
    CHECK(step_register(&LOCATION) == 0);
    CHECK(step_register(&VILLAGE) == 0);
    CHECK(step_register(&g_box) == 0);
    test_format();
    test_missing_outlines();
    test_scene_and_overlap();
    test_flags();
    test_previews();
    test_nearest_first();
    test_reruns();
    test_private_run_leaves_nothing();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
