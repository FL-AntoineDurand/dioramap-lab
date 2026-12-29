// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// GML 3 polygons to GeoJSON, for services that do not write GeoJSON. Reads the
// tags in order and knows only what simple features need: it is not a general
// XML parser.

#define _POSIX_C_SOURCE 200809L

#include "gml.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct tag {
    const char* name; // without the namespace
    size_t name_len;
    bool closes;   // </x>
    bool is_empty; // <x/>
} tag_t;

static bool is(const tag_t* t, const char* name) {
    return strlen(name) == t->name_len && memcmp(t->name, name, t->name_len) == 0;
}

// The next tag from *at. Leaves *at behind it, and `text` at what stood before.
// Returns false at the end, or on a tag that is cut off.
static bool next_tag(const char** at, const char* end, tag_t* t, const char** text,
                     size_t* text_len) {
    const char* s = *at;
    for (;;) {
        const char* lt = memchr(s, '<', (size_t)(end - s));
        if (!lt || lt + 1 >= end)
            return false;
        *text = *at;
        *text_len = (size_t)(lt - *at);
        // Comments, declarations and CDATA are skipped.
        const char* close = lt[1] == '!' && end - lt > 3 && lt[2] == '-'   ? "-->"
                            : lt[1] == '!' && end - lt > 3 && lt[2] == '[' ? "]]>"
                                                                           : NULL;
        const char* gt = lt;
        if (close) {
            for (gt = lt + 3; gt + 3 <= end && memcmp(gt, close, 3) != 0; gt++) {
            }
            if (gt + 3 > end)
                return false;
            *at = s = gt + 3;
            continue;
        }
        char quote = 0;
        for (gt = lt + 1; gt < end && (quote || *gt != '>'); gt++) {
            if (quote ? *gt == quote : (*gt == '"' || *gt == '\''))
                quote = quote ? 0 : *gt;
        }
        if (gt >= end)
            return false;
        *at = gt + 1;
        if (lt[1] == '?' || lt[1] == '!') {
            s = *at;
            continue;
        }
        t->closes = lt[1] == '/';
        t->is_empty = gt[-1] == '/';
        const char* n = lt + 1 + (t->closes ? 1 : 0);
        const char* e = n;
        while (e < gt && *e != ' ' && *e != '\t' && *e != '\n' && *e != '\r' && *e != '/') {
            if (*e == ':')
                n = e + 1;
            e++;
        }
        t->name = n;
        t->name_len = (size_t)(e - n);
        return true;
    }
}

// Text with the five predefined entities resolved. NULL when it is not UTF-8.
static json_t* text_value(const char* s, size_t len) {
    static const struct {
        const char* from;
        char to;
    } k_entities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    char* out = malloc(len + 1);
    if (!out)
        return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        bool found = false;
        for (size_t k = 0; s[i] == '&' && k < 5; k++) {
            const size_t n = strlen(k_entities[k].from);
            if (n <= len - i && memcmp(s + i, k_entities[k].from, n) == 0) {
                out[o++] = k_entities[k].to;
                i += n;
                found = true;
                break;
            }
        }
        if (!found)
            out[o++] = s[i++];
    }
    json_t* v = json_stringn(out, o);
    free(out);
    return v;
}

// Append the "x y x y ..." of one element to a ring. A curve is a ring in
// several pieces, each starting where the last one ended.
static bool append_positions(json_t* ring, const char* s, size_t len) {
    char* copy = strndup(s, len);
    if (!copy)
        return false;
    bool ok = true;
    char* at = copy;
    for (;;) {
        char* e;
        const double x = strtod(at, &e);
        if (e == at)
            break;
        at = e;
        const double y = strtod(at, &e);
        if (e == at || !isfinite(x) || !isfinite(y)) {
            ok = false;
            break;
        }
        at = e;
        const json_t* last = json_array_get(ring, json_array_size(ring) - 1);
        if (last && json_number_value(json_array_get(last, 0)) == x &&
            json_number_value(json_array_get(last, 1)) == y)
            continue;
        json_array_append_new(ring, json_pack("[f,f]", x, y));
    }
    at += strspn(at, " \t\r\n");
    ok = ok && *at == '\0';
    free(copy);
    return ok;
}

// One feature, from behind the tag that opens it to the tag that closes it.
static json_t* read_feature(const char** at, const char* end, const tag_t* self) {
    json_t* props = json_object();
    json_t* polygons = json_array();
    json_t* polygon = NULL; // borrowed from `polygons`
    json_t* ring = NULL;    // borrowed from `polygon`
    tag_t open = {0};       // the last tag, when it opened an element
    bool ok = false, bad = false;
    int depth = 1;
    tag_t t;
    const char* text;
    size_t text_len;
    while (!bad && next_tag(at, end, &t, &text, &text_len)) {
        if (!t.closes) {
            if (is(&t, "Polygon") || is(&t, "PolygonPatch")) {
                polygon = json_array();
                json_array_append_new(polygons, polygon);
            } else if (polygon && (is(&t, "exterior") || is(&t, "interior"))) {
                ring = json_array();
                json_array_append_new(polygon, ring);
            }
            if (!t.is_empty)
                depth++;
            open = t.is_empty ? (tag_t){0} : t;
            continue;
        }
        if (--depth == 0) {
            ok = t.name_len == self->name_len && memcmp(t.name, self->name, t.name_len) == 0;
            break;
        }
        const bool leaf =
            open.name && t.name_len == open.name_len && memcmp(t.name, open.name, t.name_len) == 0;
        if (leaf && ring && (is(&t, "posList") || is(&t, "pos"))) {
            bad = !append_positions(ring, text, text_len);
        } else if (leaf && !polygon && t.name_len < 64) {
            char key[64];
            memcpy(key, t.name, t.name_len);
            key[t.name_len] = '\0';
            json_t* v = text_value(text, text_len);
            if (v)
                json_object_set_new(props, key, v);
        }
        if (is(&t, "exterior") || is(&t, "interior"))
            ring = NULL;
        else if (is(&t, "Polygon") || is(&t, "PolygonPatch"))
            polygon = NULL;
        open = (tag_t){0};
    }
    json_t* f = NULL;
    if (ok) {
        const size_t n = json_array_size(polygons);
        json_t* geometry =
            n == 0 ? json_null()
                   : json_pack("{s:s, s:O}", "type", n == 1 ? "Polygon" : "MultiPolygon",
                               "coordinates", n == 1 ? json_array_get(polygons, 0) : polygons);
        f = json_pack("{s:s, s:O, s:o}", "type", "Feature", "properties", props, "geometry",
                      geometry);
    }
    json_decref(props);
    json_decref(polygons);
    return f;
}

json_t* gml_to_features(const char* xml, size_t len) {
    const char* at = xml;
    const char* end = xml + len;
    json_t* out = json_array();
    bool in_collection = false, in_member = false, complete = false;
    tag_t t;
    const char* text;
    size_t text_len;
    while (next_tag(&at, end, &t, &text, &text_len)) {
        if (is(&t, "FeatureCollection")) {
            in_collection = !t.closes;
            complete = t.closes || t.is_empty;
        } else if (!in_collection) {
            break;
        } else if (is(&t, "member") || is(&t, "featureMember") || is(&t, "featureMembers")) {
            in_member = !t.closes;
        } else if (in_member && !t.closes && !t.is_empty) {
            json_t* f = read_feature(&at, end, &t);
            if (!f) {
                complete = false;
                break;
            }
            json_array_append_new(out, f);
        }
    }
    if (!complete) {
        json_decref(out);
        return NULL;
    }
    return out;
}
