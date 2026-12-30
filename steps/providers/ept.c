// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Entwine Point Tiles: reading part of a survey, and choosing the survey.

#define _POSIX_C_SOURCE 200809L

#include "ept.h"

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/coords.h"
#include "v3/lazperf.h"
#include "v3/store.h"

#include "drivers.h"
#include "upstream.h"

enum { READ_THREADS = 8, MAX_DEPTH = 24, MAX_NODES = 20000 };

// Some recent surveys hold over 100 points per square metre, more than the
// pipelines gain from. Levels stop once a scene has this many, or this many in
// all: a wide scene is seen from further away.
static const double k_enough_per_m2 = 60.0;
static const double k_enough_points = 2.5e6;

static const double k_earth_radius = 6378137.0; // of Web Mercator
static const double k_pi = 3.14159265358979323846;

// ---------------------------------------------------------------------------
// Coordinates
// ---------------------------------------------------------------------------

static void mercator_to_lonlat(double x, double y, double* lon, double* lat) {
    *lon = x / k_earth_radius * 180.0 / k_pi;
    *lat = (2.0 * atan(exp(y / k_earth_radius)) - k_pi / 2.0) * 180.0 / k_pi;
}

static int to_scene_crs(void* ctx, size_t n, double* x, double* y) {
    const int epsg = *(const int*)ctx;
    for (size_t i = 0; i < n; i++) {
        double lon, lat;
        mercator_to_lonlat(x[i], y[i], &lon, &lat);
        if (wgs84_to_projected(epsg, lon, lat, &x[i], &y[i]) != 0)
            return -1;
    }
    return 0;
}

// Web Mercator box around `bbox`. *metres: length of one Mercator metre on the
// ground there.
static int mercator_box(int epsg, const double bbox[4], double out[4], double* metres) {
    out[0] = out[1] = HUGE_VAL;
    out[2] = out[3] = -HUGE_VAL;
    for (int i = 0; i <= 4; i++) {
        for (int j = 0; j <= 4; j++) {
            double lon, lat;
            if (projected_to_wgs84(epsg, bbox[0] + (bbox[2] - bbox[0]) * i / 4,
                                   bbox[1] + (bbox[3] - bbox[1]) * j / 4, &lon, &lat) != 0)
                return -1;
            const double phi = lat * k_pi / 180.0;
            const double x = lon * k_pi / 180.0 * k_earth_radius;
            const double y = log(tan(k_pi / 4 + phi / 2)) * k_earth_radius;
            out[0] = fmin(out[0], x);
            out[1] = fmin(out[1], y);
            out[2] = fmax(out[2], x);
            out[3] = fmax(out[3], y);
            if (i == 2 && j == 2)
                *metres = cos(phi);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Octree index
// ---------------------------------------------------------------------------

typedef struct node {
    int d, x, y, z;
    double in_box; // points of the node inside the box, assuming an even spread
} node_t;

typedef struct octree {
    fetch_client_t* client;
    const char* url; // .../ept.json
    int dir_len;     // of the URL's directory, with the slash
    double box[4];   // wanted, Web Mercator
    double corner[2];
    double side;    // of the root cube
    double spacing; // of the root's points, on the ground
    int depth;      // deepest level wanted
    node_t* nodes;
    size_t n, cap;
    bool bad_data;
} octree_t;

static json_t* get_json(octree_t* t, const char* url) {
    fetch_response_t resp;
    if (fetch_get(t->client, url, &resp) != 0) {
        free(resp.body);
        return NULL;
    }
    json_error_t je;
    json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
    free(resp.body);
    if (!json_is_object(doc)) {
        json_decref(doc);
        t->bad_data = true;
        return NULL;
    }
    return doc;
}

// Collect the nodes under (d, x, y, z) that touch the box. `index` is the part
// of the octree's index that lists the node.
static int walk(octree_t* t, json_t* index, int d, int x, int y, int z) {
    const double side = ldexp(t->side, -d);
    const double w =
        fmin(t->corner[0] + (x + 1) * side, t->box[2]) - fmax(t->corner[0] + x * side, t->box[0]);
    const double h =
        fmin(t->corner[1] + (y + 1) * side, t->box[3]) - fmax(t->corner[1] + y * side, t->box[1]);
    if (d > t->depth || w <= 0 || h <= 0)
        return 0;
    char key[64];
    snprintf(key, sizeof(key), "%d-%d-%d-%d", d, x, y, z);
    json_t* j_count = json_object_get(index, key);
    json_t* sub = NULL;
    if (json_is_integer(j_count) && json_integer_value(j_count) < 0) {
        // Listed in a file of its own.
        char url[1024];
        const int m =
            snprintf(url, sizeof(url), "%.*sept-hierarchy/%s.json", t->dir_len, t->url, key);
        if (m < 0 || (size_t)m >= sizeof(url) || !(sub = get_json(t, url)))
            return -1;
        index = sub;
        j_count = json_object_get(index, key);
    }
    const json_int_t count = json_integer_value(j_count);
    int rc = 0;
    if (count > 0) {
        if (t->n == t->cap) {
            const size_t cap = t->cap ? t->cap * 2 : 64;
            node_t* grown = t->n < MAX_NODES ? realloc(t->nodes, cap * sizeof(*grown)) : NULL;
            if (!grown) {
                json_decref(sub);
                return -1;
            }
            t->nodes = grown;
            t->cap = cap;
        }
        t->nodes[t->n++] = (node_t){d, x, y, z, (double)count * (w * h) / (side * side)};
        for (int k = 0; rc == 0 && k < 8; k++)
            rc = walk(t, index, d + 1, 2 * x + (k & 1), 2 * y + (k >> 1 & 1), 2 * z + (k >> 2));
    }
    json_decref(sub);
    return rc;
}

// Fill `t` with the nodes a scene needs. The caller frees t->nodes.
static int find_nodes(octree_t* t, int epsg, const double bbox[4], double max_spacing_m) {
    const char* slash = strrchr(t->url, '/');
    double metres = 1.0;
    if (!slash || mercator_box(epsg, bbox, t->box, &metres) != 0)
        return -1;
    t->dir_len = (int)(slash + 1 - t->url);
    json_t* ept = get_json(t, t->url);
    if (!ept)
        return -1;
    json_t* b = json_object_get(ept, "bounds");
    const char* type = json_string_value(json_object_get(ept, "dataType"));
    const char* crs = json_string_value(json_object_get(json_object_get(ept, "srs"), "horizontal"));
    const double span = json_number_value(json_object_get(ept, "span"));
    const bool usable = json_array_size(b) == 6 && type && strcmp(type, "laszip") == 0 && crs &&
                        strcmp(crs, "3857") == 0 && span > 0;
    if (usable) {
        t->corner[0] = json_number_value(json_array_get(b, 0));
        t->corner[1] = json_number_value(json_array_get(b, 1));
        t->side = json_number_value(json_array_get(b, 3)) - t->corner[0];
        t->spacing = t->side / span * metres;
    }
    json_decref(ept);
    if (!usable || !(t->side > 0)) {
        t->bad_data = true;
        return -1;
    }
    t->depth = 0;
    while (t->depth < MAX_DEPTH &&
           (max_spacing_m <= 0 || ldexp(t->spacing, -t->depth) > max_spacing_m))
        t->depth++;
    char root[1024];
    const int m =
        snprintf(root, sizeof(root), "%.*sept-hierarchy/0-0-0-0.json", t->dir_len, t->url);
    json_t* index = m > 0 && (size_t)m < sizeof(root) ? get_json(t, root) : NULL;
    if (!index)
        return -1;
    const int rc = walk(t, index, 0, 0, 0, 0);
    json_decref(index);
    return rc;
}

static double box_area(const double b[4]) {
    return (b[2] - b[0]) * (b[3] - b[1]);
}

// Drop the levels a scene gains nothing from.
static void keep_enough(octree_t* t, double area_m2) {
    double per_level[MAX_DEPTH + 1] = {0};
    for (size_t i = 0; i < t->n; i++)
        per_level[t->nodes[i].d] += t->nodes[i].in_box;
    int last = 0;
    double total = per_level[0];
    while (last < MAX_DEPTH && total < fmin(k_enough_per_m2 * area_m2, k_enough_points))
        total += per_level[++last];
    size_t kept = 0;
    for (size_t i = 0; i < t->n; i++)
        if (t->nodes[i].d <= last)
            t->nodes[kept++] = t->nodes[i];
    t->n = kept;
}

double ept_density(fetch_client_t* client, const char* url, int epsg, const double bbox[4]) {
    octree_t t = {.client = client, .url = url};
    double points = 0;
    const int rc = find_nodes(&t, epsg, bbox, 0);
    for (size_t i = 0; i < t.n; i++)
        points += t.nodes[i].in_box;
    free(t.nodes);
    // The box in Mercator is a little larger than the scene's; the count and
    // the area it is divided by are both those of the larger one.
    return rc == 0 ? points / box_area(bbox) : -1;
}

// ---------------------------------------------------------------------------
// Points
// ---------------------------------------------------------------------------

typedef struct download {
    const octree_t* tree;
    fetch_response_t* files; // one per node
    pthread_mutex_t lock;
    size_t next;
    bool failed;
} download_t;

static void* download_nodes(void* vd) {
    download_t* d = vd;
    const octree_t* t = d->tree;
    for (;;) {
        pthread_mutex_lock(&d->lock);
        const size_t i = d->failed ? t->n : d->next;
        if (i < t->n)
            d->next++;
        pthread_mutex_unlock(&d->lock);
        if (i >= t->n)
            return NULL;
        const node_t* k = &t->nodes[i];
        char url[1024];
        const int m = snprintf(url, sizeof(url), "%.*sept-data/%d-%d-%d-%d.laz", t->dir_len, t->url,
                               k->d, k->x, k->y, k->z);
        if (m < 0 || (size_t)m >= sizeof(url) || fetch_get(t->client, url, &d->files[i]) != 0) {
            pthread_mutex_lock(&d->lock);
            d->failed = true;
            pthread_mutex_unlock(&d->lock);
        }
    }
}

int ept_read(fetch_client_t* client, const char* url, int epsg, const double bbox[4],
             double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_data) {
    octree_t t = {.client = client, .url = url};
    *bad_data = false;
    int rc = find_nodes(&t, epsg, bbox, max_spacing_m);
    if (rc != 0) {
        *bad_data = t.bad_data;
        free(t.nodes);
        return -1;
    }
    if (max_spacing_m <= 0)
        keep_enough(&t, box_area(bbox));

    download_t d = {.tree = &t, .files = calloc(t.n + 1, sizeof(fetch_response_t))};
    laz_points_t* points = laz_points_new(bbox);
    if (!d.files || !points) {
        rc = -1;
    } else {
        pthread_mutex_init(&d.lock, NULL);
        pthread_t threads[READ_THREADS];
        int n_threads = 0;
        while (n_threads < READ_THREADS - 1 &&
               pthread_create(&threads[n_threads], NULL, download_nodes, &d) == 0)
            n_threads++;
        download_nodes(&d);
        for (int i = 0; i < n_threads; i++)
            pthread_join(threads[i], NULL);
        pthread_mutex_destroy(&d.lock);
        rc = d.failed ? -1 : 0;
    }
    for (size_t i = 0; d.files && i < t.n; i++) {
        if (rc == 0 && laz_points_add(points, d.files[i].body, d.files[i].body_len, bbox,
                                      to_scene_crs, &epsg) != 0) {
            *bad_data = true;
            rc = -1;
        }
        free(d.files[i].body);
    }
    free(d.files);
    free(t.nodes);
    if (rc == 0) {
        laz_points_fix_overlap_classes(points);
        rc = laz_points_pack(points, out, out_len);
    }
    laz_points_free(points);
    return rc;
}

// ---------------------------------------------------------------------------
// Choosing a survey
// ---------------------------------------------------------------------------

int ept_survey_year(const char* name) {
    char s[256];
    snprintf(s, sizeof(s), "%s", name);
    char* delivered = strstr(s, "_LAS_");
    if (delivered)
        *delivered = '\0';
    int year = 0;
    for (const char* p = s; *p; p++) {
        if (p != s && isalnum((unsigned char)p[-1]))
            continue;
        size_t w = 0;
        while (isalnum((unsigned char)p[w]))
            w++;
        if (w == 4 && strspn(p, "0123456789") >= 4 && atoi(p) >= 1990 && atoi(p) < 2100)
            year = atoi(p);
        else if (w == 3 && isupper((unsigned char)p[0]) && isdigit((unsigned char)p[1]) &&
                 isdigit((unsigned char)p[2]) && atoi(p + 1) >= 15)
            year = 2000 + atoi(p + 1);
    }
    return year;
}

static bool ring_contains(json_t* ring, double x, double y) {
    bool in = false;
    const size_t n = json_array_size(ring);
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        json_t* a = json_array_get(ring, i);
        json_t* b = json_array_get(ring, j);
        const double ax = json_number_value(json_array_get(a, 0));
        const double ay = json_number_value(json_array_get(a, 1));
        const double bx = json_number_value(json_array_get(b, 0));
        const double by = json_number_value(json_array_get(b, 1));
        if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax)
            in = !in;
    }
    return in;
}

bool geojson_contains(json_t* geometry, double x, double y) {
    const char* type = json_string_value(json_object_get(geometry, "type"));
    json_t* coords = json_object_get(geometry, "coordinates");
    if (!type || !coords)
        return false;
    const bool multi = strcmp(type, "MultiPolygon") == 0;
    if (!multi && strcmp(type, "Polygon") != 0)
        return false;
    // A hole flips the answer back.
    bool in = false;
    for (size_t i = 0; i < (multi ? json_array_size(coords) : 1); i++) {
        json_t* polygon = multi ? json_array_get(coords, i) : coords;
        size_t k;
        json_t* ring;
        json_array_foreach(polygon, k, ring) {
            if (ring_contains(ring, x, y))
                in = !in;
        }
    }
    return in;
}

typedef struct candidate {
    const char* name;
    const char* url;
    int corners; // of the scene inside the survey, centre included
    int year;
} candidate_t;

// Most of the scene first, then the newest.
static int cmp_candidate(const void* va, const void* vb) {
    const candidate_t *a = va, *b = vb;
    if (a->corners != b->corners)
        return b->corners - a->corners;
    if (a->year != b->year)
        return b->year - a->year;
    return strcmp(a->name, b->name);
}

int driver_ept_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                     const provider_location_t* loc, char*** out_items, size_t* out_n) {
    enum { MAX_CANDIDATES = 32 };
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    store_t* store = step_runner_store(ctx);

    // The list grows as surveys are added. Keep it for a day.
    char key[1024], day[16];
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(day, sizeof(day), "%Y-%m-%d", &tm);
    snprintf(key, sizeof(key), "%s#%s", src->url, day);
    hash_t blob;
    store_handle_t h;
    if (fetch_and_cache_as(client, store, step_runner_intent_map(ctx), src->url, key, &blob) != 0)
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s survey list download failed", src->label);
    if (store_lookup(store, &blob, &h) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "cached survey list vanished from the store");
    json_error_t je;
    json_t* doc = json_loadb((const char*)h.bytes, h.len, 0, &je);
    store_release(store, &h);
    json_t* features = json_object_get(doc, "features");
    if (!json_is_array(features)) {
        json_decref(doc);
        fetch_cache_forget(step_runner_intent_map(ctx), key);
        return step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                         "%s survey list is not a GeoJSON FeatureCollection", src->label);
    }

    double at[5][2] = {{loc->center[0], loc->center[1]}};
    for (int i = 0; i < 4; i++) {
        at[i + 1][0] = loc->bbox[i & 1 ? 2 : 0];
        at[i + 1][1] = loc->bbox[i & 2 ? 3 : 1];
    }
    int rc = 0;
    for (int i = 0; i < 5 && rc == 0; i++) {
        double lon, lat;
        rc = projected_to_wgs84(p->epsg, at[i][0], at[i][1], &lon, &lat);
        at[i][0] = lon;
        at[i][1] = lat;
    }
    if (rc != 0) {
        json_decref(doc);
        return step_fail(ctx, V3_ERR_INTERNAL, "cannot locate the scene in WGS84");
    }

    candidate_t found[MAX_CANDIDATES];
    size_t n = 0;
    size_t i;
    json_t* f;
    json_array_foreach(features, i, f) {
        json_t* props = json_object_get(f, "properties");
        candidate_t c = {.name = json_string_value(json_object_get(props, "name")),
                         .url = json_string_value(json_object_get(props, "url"))};
        for (int k = 0; k < 5; k++)
            c.corners += geojson_contains(json_object_get(f, "geometry"), at[k][0], at[k][1]);
        if (c.corners == 0 || !c.name || !c.url || n == MAX_CANDIDATES)
            continue;
        c.year = ept_survey_year(c.name);
        found[n++] = c;
    }
    qsort(found, n, sizeof(found[0]), cmp_candidate);

    // The outlines are coarse: ask the survey itself whether it has points here.
    enum { MIN_PER_M2 = 1 };
    const candidate_t* best = NULL;
    double best_density = 0;
    size_t unreadable = 0;
    for (size_t k = 0; k < n && best_density < MIN_PER_M2; k++) {
        const double density = ept_density(client, found[k].url, p->epsg, loc->bbox);
        if (density < 0)
            unreadable++;
        if (density > best_density) {
            best = &found[k];
            best_density = density;
        }
    }
    if (!best) {
        json_decref(doc);
        if (unreadable > 0)
            return step_fail(ctx, V3_ERR_UPSTREAM_HTTP,
                             "%s: the surveys of this place cannot be read", src->label);
        char detail[96];
        snprintf(detail, sizeof(detail), "{\"lat\":%.6f,\"lon\":%.6f}", loc->lat, loc->lon);
        return step_fail_detail(ctx, V3_ERR_NO_DATA, detail,
                                "no %s survey is published at lat=%.5f lon=%.5f", src->label,
                                loc->lat, loc->lon);
    }
    json_t* it =
        json_pack("{s:s, s:s, s:s, s:b, s:s, s:i, s:[f,f,f,f], s:i}", "url", best->url, "name",
                  best->name, "edition", best->name, "range", 1, "format", "ept", "epsg", p->epsg,
                  "bbox", loc->bbox[0], loc->bbox[1], loc->bbox[2], loc->bbox[3], "version", 1);
    json_decref(doc);
    char* txt = it ? json_dumps(it, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
    json_decref(it);
    char** items = txt ? malloc(sizeof(char*)) : NULL;
    if (!items) {
        free(txt);
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    }
    items[0] = txt;
    *out_items = items;
    *out_n = 1;
    return 0;
}
