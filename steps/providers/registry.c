// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Provider registry: lookup by id and by place, enabled set, scene location.

#include <jansson.h>
#include <stdio.h>
#include <string.h>

#include "v3/lazperf.h"

#include "provider.h"

// To add a country: write its descriptor file, then list it here. Outlines overlap
// by a few hundred metres at borders: list a new neighbour after the others, so
// that places covered before keep their provider. New Brunswick is the exception: its
// outline follows the rivers that make the border, the one of the United States does not.
static const provider_t* const g_providers[] = {
    &provider_fr_ign,      &provider_nl_ahn,       &provider_de_be,         &provider_de_sn,
    &provider_de_bb,       &provider_de_sl,        &provider_de_by,         &provider_de_rp,
    &provider_ee_maa,      &provider_be_bru,       &provider_be_vlg,        &provider_ch_swisstopo,
    &provider_ca_nb,       &provider_us_3dep_10,   &provider_us_3dep_11,    &provider_us_3dep_12,
    &provider_us_3dep_13,  &provider_us_3dep_14,   &provider_us_3dep_15,    &provider_us_3dep_16,
    &provider_us_3dep_17,  &provider_us_3dep_18,   &provider_us_3dep_19,    &provider_nz_linz,
    &provider_ca_on_15,    &provider_ca_on_16,     &provider_ca_on_17,      &provider_ca_on_18,
    &provider_ca_qc_17,    &provider_ca_qc_18,     &provider_ca_qc_19,      &provider_ca_qc_20,
    &provider_ca_qc_21,    &provider_ca_vancouver, &provider_ca_chilliwack, &provider_ca_edmonton,
    &provider_ca_red_deer, &provider_ca_winnipeg,  &provider_es_navarra,    &provider_es_pnoa_29,
    &provider_es_pnoa_30,  &provider_es_pnoa_31,   &provider_es_canarias,   &provider_pl_gugik,
    &provider_de_nw,
};
#define N_PROVIDERS (sizeof(g_providers) / sizeof(g_providers[0]))

// Written once at start-up, before worker threads exist.
static bool g_disabled[N_PROVIDERS];

const provider_t* const* provider_all(size_t* n) {
    if (n)
        *n = N_PROVIDERS;
    return g_providers;
}

const provider_t* provider_by_id(const char* id) {
    if (!id)
        return NULL;
    for (size_t i = 0; i < N_PROVIDERS; i++)
        if (strcmp(g_providers[i]->id, id) == 0)
            return g_providers[i];
    return NULL;
}

bool ring_contains_point(const double (*ring)[2], size_t n, double lon, double lat) {
    bool in = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const double* a = ring[i];
        const double* b = ring[j];
        if ((a[1] > lat) != (b[1] > lat) &&
            lon < (b[0] - a[0]) * (lat - a[1]) / (b[1] - a[1]) + a[0])
            in = !in;
    }
    return in;
}

static bool outline_contains(const provider_t* p, double lon, double lat) {
    if (p->lon_range[0] < p->lon_range[1] && !(lon >= p->lon_range[0] && lon < p->lon_range[1]))
        return false;
    return ring_contains_point(p->outline, p->n_outline, lon, lat);
}

const provider_t* provider_for_point(double lon, double lat) {
    // A precise outline beats a coarse one: France is described by a plain
    // rectangle that overlaps its neighbours, so it is tried last.
    for (size_t i = 0; i < N_PROVIDERS; i++)
        if (g_providers[i] != &provider_fr_ign && outline_contains(g_providers[i], lon, lat))
            return g_providers[i];
    return outline_contains(&provider_fr_ign, lon, lat) ? &provider_fr_ign : NULL;
}

int provider_enable_only(const char* ids_csv, char* err, size_t err_len) {
    memset(g_disabled, 0, sizeof(g_disabled));
    if (!ids_csv || !*ids_csv)
        return 0;
    bool wanted[N_PROVIDERS] = {false};
    const char* s = ids_csv;
    while (*s) {
        size_t len = strcspn(s, ",");
        if (len > 0) {
            bool known = false;
            for (size_t i = 0; i < N_PROVIDERS; i++) {
                const char* id = g_providers[i]->id;
                if (strncmp(id, s, len) == 0 && (id[len] == '\0' || id[len] == '-'))
                    wanted[i] = known = true;
            }
            if (!known) {
                if (err)
                    snprintf(err, err_len, "unknown provider '%.*s'", (int)len, s);
                return -1;
            }
        }
        s += len;
        if (*s == ',')
            s++;
    }
    for (size_t i = 0; i < N_PROVIDERS; i++)
        g_disabled[i] = !wanted[i];
    return 0;
}

bool provider_is_enabled(const provider_t* p) {
    for (size_t i = 0; i < N_PROVIDERS; i++)
        if (g_providers[i] == p)
            return !g_disabled[i];
    return false;
}

void provider_enabled_countries(char* out, size_t out_len) {
    if (!out || out_len == 0)
        return;
    out[0] = '\0';
    size_t o = 0;
    for (size_t i = 0; i < N_PROVIDERS; i++) {
        if (g_disabled[i])
            continue;
        // A country with several descriptors is named once.
        bool named = false;
        for (size_t j = 0; j < i && !named; j++)
            named = !g_disabled[j] && strcmp(g_providers[j]->country, g_providers[i]->country) == 0;
        if (named)
            continue;
        int w = snprintf(out + o, out_len - o, "%s%s", o ? ", " : "", g_providers[i]->country);
        if (w < 0 || (size_t)w >= out_len - o)
            return;
        o += (size_t)w;
    }
}

int provider_parse_location(const char* json, size_t len, provider_location_t* out, char* err,
                            size_t err_len) {
    json_error_t je;
    json_t* loc = json_loadb(json, len, 0, &je);
    if (!loc) {
        snprintf(err, err_len, "canonical-location is not valid JSON: %s", je.text);
        return -1;
    }
    int rc = -1;
    // French locations carry no provider: they predate the registry, and
    // adding a field would invalidate every cached French scene.
    json_t* j_id = json_object_get(loc, "provider");
    out->provider = j_id ? provider_by_id(json_string_value(j_id)) : &provider_fr_ign;
    json_t* j_bbox = json_object_get(loc, "bbox_l93");
    json_t* j_cx = json_object_get(loc, "center_l93_x");
    json_t* j_cy = json_object_get(loc, "center_l93_y");
    if (!out->provider) {
        const char* id = json_string_value(j_id);
        snprintf(err, err_len, "canonical-location names an unknown provider '%s'", id ? id : "?");
    } else if (!json_is_array(j_bbox) || json_array_size(j_bbox) != 4) {
        snprintf(err, err_len, "canonical-location has no 4-element bbox_l93");
    } else if (!json_is_number(j_cx) || !json_is_number(j_cy)) {
        snprintf(err, err_len, "canonical-location has no center_l93_x/y");
    } else {
        for (size_t i = 0; i < 4; i++)
            out->bbox[i] = json_number_value(json_array_get(j_bbox, i));
        out->center[0] = json_number_value(j_cx);
        out->center[1] = json_number_value(j_cy);
        out->radius_m = json_number_value(json_object_get(loc, "radius_m"));
        out->lat = json_number_value(json_object_get(loc, "lat"));
        out->lon = json_number_value(json_object_get(loc, "lon"));
        rc = 0;
    }
    json_decref(loc);
    return rc;
}

int provider_read_location(step_context_t* ctx, provider_location_t* out) {
    size_t len = 0;
    const char* bytes = (const char*)step_read(ctx, "canonical-location", &len);
    if (!bytes || len == 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "input artifact canonical-location is missing");
    char err[200];
    if (provider_parse_location(bytes, len, out, err, sizeof(err)) != 0)
        return step_fail(ctx, V3_ERR_INTERNAL, "%s", err);
    return 0;
}

uint64_t provider_drop_classes(const provider_t* p) {
    if (!p || p->noise_class == 0)
        return LAZ_DROP_NONE;
    uint64_t drop = p->noise_class == 7 ? LAZ_DROP_NOISE : LAZ_DROP(p->noise_class);
    for (size_t i = 0; i < sizeof(p->more_noise) && p->more_noise[i] != 0; i++)
        drop |= LAZ_DROP(p->more_noise[i]);
    return drop;
}

void provider_map_classes(const provider_t* p, uint8_t* classes, size_t n) {
    if (!p || p->n_class_map == 0)
        return;
    uint8_t lut[256];
    for (int i = 0; i < 256; i++)
        lut[i] = (uint8_t)i;
    for (size_t i = 0; i < p->n_class_map; i++)
        lut[p->class_map[i].from] = p->class_map[i].to;
    for (size_t i = 0; i < n; i++)
        classes[i] = lut[classes[i]];
}
