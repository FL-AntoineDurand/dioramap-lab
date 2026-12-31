// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Vector protocol drivers: WFS and OGC API Features, both to GeoJSON.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/fetch.h"

#include "drivers.h"
#include "gml.h"
#include "upstream.h"

static int get_geojson(step_context_t* ctx, const char* url, const char* label,
                       const char* protocol, const char* layer, fetch_response_t* resp) {
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    if (fetch_get(client, url, resp) != 0) {
        // fetch_get logs fetch_failed and records URL/status/body excerpt
        // as upstream evidence for the failure report (docs/ERRORS.md).
        free(resp->body);
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s query (%s%s%s) failed", label, protocol,
                         layer ? " " : "", layer ? layer : "");
    }
    if (!upstream_is_json_object(resp->body, resp->body_len)) {
        char what[192];
        snprintf(what, sizeof(what), "%s %s", label, protocol);
        int rc = upstream_fail_bad_body(ctx, what, url, resp->body, resp->body_len, "GeoJSON");
        free(resp->body);
        return rc;
    }
    return 0;
}

bool vector_is_dropped(const provider_vector_t* src, json_t* feature) {
    json_t* props = json_object_get(feature, "properties");
    for (const provider_drop_rule_t* d = src->drop; d && d->property; d++) {
        const char* v = json_string_value(json_object_get(props, d->property));
        if (v && strcmp(v, d->value) == 0)
            return true;
    }
    return false;
}

// A collection rebuilt from its features only: the services' own envelope
// carries links and a timestamp, which would give every run a different hash.
static int write_collection(step_context_t* ctx, json_t* features, uint8_t** out, size_t* out_len) {
    json_t* fc = json_pack("{s:s, s:O}", "type", "FeatureCollection", "features", features);
    // 12 significant digits: tenths of a millimetre on projected metres.
    char* txt = fc ? json_dumps(fc, JSON_COMPACT | JSON_REAL_PRECISION(12)) : NULL;
    json_decref(fc);
    if (!txt)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    *out = (uint8_t*)txt;
    *out_len = strlen(txt);
    return 0;
}

int driver_wfs_geojson(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                       const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    // The long name of a CRS is the one that stands for its own order of axes. GeoJSON
    // comes with the easting first either way.
    const char* crs = src->northing_first ? "urn:ogc:def:crs:EPSG::" : "EPSG:";
    const int e = src->northing_first ? 1 : 0;
    char url[2048];
    int n = snprintf(url, sizeof(url),
                     "%s?SERVICE=WFS&VERSION=2.0.0"
                     "&REQUEST=GetFeature&TYPENAMES=%s"
                     "&COUNT=%d&BBOX=%.3f,%.3f,%.3f,%.3f,%s%d"
                     "&SRSNAME=%s%d&OUTPUTFORMAT=application/json",
                     src->url, src->layer, max_count, bbox[e], bbox[1 - e], bbox[2 + e],
                     bbox[3 - e], crs, p->epsg, crs, p->epsg);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    fetch_response_t resp;
    if (get_geojson(ctx, url, src->label, "WFS", src->layer, &resp) != 0)
        return -1;
    if (!src->drop) {
        *out = resp.body;
        *out_len = resp.body_len;
        return 0;
    }
    json_error_t je;
    json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
    json_t* items = json_object_get(doc, "features");
    json_t* kept = json_array();
    int rc;
    if (!json_is_array(items)) {
        rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                    "a GeoJSON FeatureCollection");
    } else {
        size_t i;
        json_t* f;
        json_array_foreach(items, i, f) {
            if (!vector_is_dropped(src, f))
                json_array_append(kept, f);
        }
        rc = write_collection(ctx, kept, out, out_len);
    }
    json_decref(kept);
    json_decref(doc);
    free(resp.body);
    return rc;
}

// Some services answer with an error where there is nothing.
static bool says_nothing_here(const provider_vector_t* src, const fetch_response_t* resp) {
    if (!src->nothing_here || resp->body_len > 4096)
        return false;
    char* text = strndup((const char*)resp->body, resp->body_len);
    const bool found = text && strstr(text, src->nothing_here);
    free(text);
    return found;
}

int driver_wfs_gml(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                   const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    char url[2048];
    const int epsg = src->epsg ? src->epsg : p->epsg;
    int n =
        snprintf(url, sizeof(url),
                 "%s?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature&TYPENAMES=%s&COUNT=%d"
                 "&SRSNAME=urn:ogc:def:crs:EPSG::%d"
                 "&BBOX=%.3f,%.3f,%.3f,%.3f,urn:ogc:def:crs:EPSG::%d",
                 src->url, src->layer, max_count, epsg, bbox[0], bbox[1], bbox[2], bbox[3], epsg);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    fetch_client_t* client = upstream_client();
    if (!client)
        return step_fail(ctx, V3_ERR_INTERNAL, "HTTP client not initialised");
    fetch_response_t resp;
    if (fetch_get(client, url, &resp) != 0) {
        free(resp.body);
        return step_fail(ctx, V3_ERR_UPSTREAM_HTTP, "%s query (WFS %s) failed", src->label,
                         src->layer);
    }
    json_t* all = says_nothing_here(src, &resp)
                      ? json_array()
                      : gml_to_features((const char*)resp.body, resp.body_len);
    int rc;
    if (!all) {
        rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                    "a GML FeatureCollection");
    } else {
        json_t* kept = json_array();
        size_t i;
        json_t* f;
        json_array_foreach(all, i, f) {
            if (!vector_is_dropped(src, f))
                json_array_append(kept, f);
        }
        rc = write_collection(ctx, kept, out, out_len);
        json_decref(kept);
    }
    json_decref(all);
    free(resp.body);
    return rc;
}

int driver_arcgis_features(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                           const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    char url[2048];
    int n = snprintf(url, sizeof(url),
                     "%s/query?where=1%%3D1&geometry=%.3f,%.3f,%.3f,%.3f"
                     "&geometryType=esriGeometryEnvelope&inSR=%d&outSR=%d"
                     "&spatialRel=esriSpatialRelIntersects&outFields=%s"
                     "&resultRecordCount=%d&f=geojson",
                     src->url, bbox[0], bbox[1], bbox[2], bbox[3], p->epsg, p->epsg, src->layer,
                     max_count);
    if (n < 0 || (size_t)n >= sizeof(url))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(url));
    fetch_response_t resp;
    if (get_geojson(ctx, url, src->label, "ArcGIS features", src->layer, &resp) != 0)
        return -1;
    // Errors come as HTTP 200 and a JSON object too.
    json_error_t je;
    json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
    const bool ok = json_is_array(json_object_get(doc, "features"));
    json_decref(doc);
    if (!ok) {
        const int rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                              "a GeoJSON FeatureCollection");
        free(resp.body);
        return rc;
    }
    *out = resp.body;
    *out_len = resp.body_len;
    return 0;
}

static const char* next_link(json_t* page) {
    size_t i;
    json_t* link;
    json_array_foreach(json_object_get(page, "links"), i, link) {
        const char* rel = json_string_value(json_object_get(link, "rel"));
        if (rel && strcmp(rel, "next") == 0)
            return json_string_value(json_object_get(link, "href"));
    }
    return NULL;
}

int driver_ogc_features(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                        const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    const int page = src->page_size > 0 && src->page_size < max_count ? src->page_size : max_count;
    char first[2048];
    int n = snprintf(first, sizeof(first),
                     "%s?f=json&limit=%d&bbox=%.3f,%.3f,%.3f,%.3f"
                     "&bbox-crs=http://www.opengis.net/def/crs/EPSG/0/%d"
                     "&crs=http://www.opengis.net/def/crs/EPSG/0/%d",
                     src->url, page, bbox[0], bbox[1], bbox[2], bbox[3], p->epsg, p->epsg);
    if (n < 0 || (size_t)n >= sizeof(first))
        return step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                         sizeof(first));

    json_t* features = json_array();
    char* url = strdup(first);
    int rc = features && url ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    // The page bound stops a service whose "next" links loop.
    for (int k = 0; rc == 0 && url && k < 200 && (int)json_array_size(features) < max_count; k++) {
        fetch_response_t resp;
        if (get_geojson(ctx, url, src->label, "OGC API Features", src->layer, &resp) != 0) {
            rc = -1;
            break;
        }
        json_error_t je;
        json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
        json_t* items = json_object_get(doc, "features");
        if (!json_is_array(items)) {
            rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                        "a GeoJSON FeatureCollection");
        } else {
            size_t i;
            json_t* f;
            json_array_foreach(items, i, f) {
                if ((int)json_array_size(features) >= max_count)
                    break;
                if (!vector_is_dropped(src, f))
                    json_array_append(features, f);
            }
        }
        const char* next = rc == 0 ? next_link(doc) : NULL;
        // Only follow links back to the service we were configured with.
        if (next && strncmp(next, src->url, strlen(src->url)) != 0)
            rc = step_fail(ctx, V3_ERR_UPSTREAM_FORMAT,
                           "%s: next page is on another service: %.200s", src->label, next);
        char* next_url = rc == 0 && next ? strdup(next) : NULL;
        free(url);
        url = next_url;
        json_decref(doc);
        free(resp.body);
    }
    free(url);
    if (rc == 0)
        rc = write_collection(ctx, features, out, out_len);
    json_decref(features);
    return rc;
}

int driver_geoadmin_identify(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                             const double bbox[4], int max_count, uint8_t** out, size_t* out_len) {
    enum { PAGE = 200 }; // the most the service gives
    json_t* features = json_array();
    int rc = features ? 0 : step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    for (size_t got = PAGE, at = 0;
         rc == 0 && got == PAGE && (int)json_array_size(features) < max_count; at += PAGE) {
        char url[1024];
        const int n =
            snprintf(url, sizeof(url),
                     "%s?geometryType=esriGeometryEnvelope&geometry=%.3f,%.3f,%.3f,%.3f&sr=%d"
                     "&imageDisplay=0,0,0&mapExtent=0,0,0,0&tolerance=0&layers=all:%s"
                     "&returnGeometry=true&geometryFormat=geojson&limit=%d&offset=%zu",
                     src->url, bbox[0], bbox[1], bbox[2], bbox[3], p->epsg, src->layer, PAGE, at);
        if (n < 0 || (size_t)n >= sizeof(url)) {
            rc = step_fail(ctx, V3_ERR_INTERNAL, "request URL does not fit in %zu bytes",
                           sizeof(url));
            break;
        }
        fetch_response_t resp;
        if (get_geojson(ctx, url, src->label, "identify", src->layer, &resp) != 0) {
            rc = -1;
            break;
        }
        json_error_t je;
        json_t* doc = json_loadb((const char*)resp.body, resp.body_len, 0, &je);
        json_t* results = json_object_get(doc, "results");
        got = json_array_size(results);
        if (!json_is_array(results))
            rc = upstream_fail_bad_body(ctx, src->label, url, resp.body, resp.body_len,
                                        "a list of results");
        size_t i;
        json_t* f;
        json_array_foreach(results, i, f) {
            json_t* geometry = json_object_get(f, "geometry");
            if (!json_is_object(geometry) || (int)json_array_size(features) >= max_count)
                continue;
            json_array_append_new(
                features, json_pack("{s:s, s:O?, s:O}", "type", "Feature", "properties",
                                    json_object_get(f, "properties"), "geometry", geometry));
        }
        json_decref(doc);
        free(resp.body);
    }
    if (rc == 0)
        rc = write_collection(ctx, features, out, out_len);
    json_decref(features);
    return rc;
}
