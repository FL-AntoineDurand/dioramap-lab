// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "building-model-format.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int bm_next(const uint8_t* bytes, size_t len, size_t* cursor, const uint8_t** record) {
    const size_t at = *cursor;
    if (!bytes || at >= len) return 0;
    bm_header_t h;
    if (len - at < sizeof(h)) return -1;
    memcpy(&h, bytes + at, sizeof(h));
    if (h.version != BM_VERSION || h.len < sizeof(h) || h.len % 8 != 0 || h.len > len - at) return -1;
    const uint64_t need = sizeof(h) + 12 * (uint64_t)h.n_corners + sizeof(bm_ring_t) * (uint64_t)h.n_rings +
                          4 * (uint64_t)h.n_indices;
    if (need > h.len) return -1;
    const uint8_t* rings = bytes + at + sizeof(h) + 12 * (size_t)h.n_corners;
    for (uint32_t i = 0; i < h.n_rings; i++) {
        bm_ring_t g;
        memcpy(&g, rings + i * sizeof(g), sizeof(g));
        if (g.count < 3 || (uint64_t)g.first + g.count > h.n_indices) return -1;
    }
    const uint8_t* idx = rings + h.n_rings * sizeof(bm_ring_t);
    for (uint32_t i = 0; i < h.n_indices; i++) {
        uint32_t k;
        memcpy(&k, idx + 4 * (size_t)i, 4);
        if (k >= h.n_corners) return -1;
    }
    *record = bytes + at;
    *cursor = at + h.len;
    return 1;
}

static const float* corner(const bm_model_t* m, const bm_ring_t* g, uint32_t i) {
    return m->corners + 3 * (size_t)m->indices[g->first + i % g->count];
}

int bm_open(bm_model_t* m, const uint8_t* record) {
    memset(m, 0, sizeof(*m));
    m->head = (const bm_header_t*)(const void*)record;
    if (m->head->status != BM_OK || m->head->n_rings == 0) return -1;
    m->corners = (const float*)(const void*)(record + sizeof(bm_header_t));
    m->rings = (const bm_ring_t*)(const void*)(m->corners + 3 * (size_t)m->head->n_corners);
    m->indices = (const uint32_t*)(const void*)(m->rings + m->head->n_rings);
    m->faces = (bm_face_t*)calloc(m->head->n_rings, sizeof(bm_face_t));
    if (!m->faces) return -1;
    for (int k = 0; k < 3; k++) { m->lo[k] = INFINITY; m->hi[k] = -INFINITY; }
    for (uint32_t r = 0; r < m->head->n_rings; r++) {
        const bm_ring_t* g = &m->rings[r];
        if (g->kind & BM_HOLE) {
            if (m->n_faces) m->faces[m->n_faces - 1].n_rings++;
            continue;
        }
        bm_face_t* f = &m->faces[m->n_faces++];
        f->kind = g->kind;
        f->first_ring = r;
        f->n_rings = 1;
        double c[3] = {0, 0, 0};
        for (int k = 0; k < 3; k++) { f->lo[k] = INFINITY; f->hi[k] = -INFINITY; }
        for (uint32_t i = 0; i < g->count; i++) {
            const float *a = corner(m, g, i), *b = corner(m, g, i + 1);
            f->normal[0] += ((double)a[1] - b[1]) * ((double)a[2] + b[2]);
            f->normal[1] += ((double)a[2] - b[2]) * ((double)a[0] + b[0]);
            f->normal[2] += ((double)a[0] - b[0]) * ((double)a[1] + b[1]);
            for (int k = 0; k < 3; k++) {
                c[k] += (double)a[k] / g->count;
                f->lo[k] = fmin(f->lo[k], a[k]);
                f->hi[k] = fmax(f->hi[k], a[k]);
            }
        }
        const double len = sqrt(f->normal[0] * f->normal[0] + f->normal[1] * f->normal[1] + f->normal[2] * f->normal[2]);
        for (int k = 0; k < 3; k++) {
            f->normal[k] = len > 0.0 ? f->normal[k] / len : 0.0;
            f->d -= f->normal[k] * c[k];
            m->lo[k] = fmin(m->lo[k], f->lo[k]);
            m->hi[k] = fmax(m->hi[k], f->hi[k]);
        }
    }
    return 0;
}

void bm_close(bm_model_t* m) {
    free(m->faces);
    memset(m, 0, sizeof(*m));
}

// Is (p[a], p[b]) inside the face, seen along the third axis? Holes count as edges too.
static bool in_face(const bm_model_t* m, const bm_face_t* f, const double p[3], int a, int b) {
    bool in = false;
    for (uint32_t r = 0; r < f->n_rings; r++) {
        const bm_ring_t* g = &m->rings[f->first_ring + r];
        for (uint32_t i = 0; i < g->count; i++) {
            const float *s = corner(m, g, i), *e = corner(m, g, i + 1);
            if (((double)s[b] > p[b]) != ((double)e[b] > p[b]) &&
                p[a] < (double)s[a] + (p[b] - s[b]) * ((double)e[a] - s[a]) / ((double)e[b] - s[b]))
                in = !in;
        }
    }
    return in;
}

bool bm_on_surface(const bm_model_t* m, const double p[3], double tol) {
    for (size_t i = 0; i < m->n_faces; i++) {
        const bm_face_t* f = &m->faces[i];
        if ((f->kind & BM_KIND_MASK) == BM_FLOOR) continue;
        bool near = true;
        for (int k = 0; k < 3 && near; k++) near = p[k] >= f->lo[k] - tol && p[k] <= f->hi[k] + tol;
        if (!near) continue;
        const double off = f->normal[0] * p[0] + f->normal[1] * p[1] + f->normal[2] * p[2] + f->d;
        if (fabs(off) > tol) continue;
        int drop = 0;
        for (int k = 1; k < 3; k++)
            if (fabs(f->normal[k]) > fabs(f->normal[drop])) drop = k;
        if (in_face(m, f, p, (drop + 1) % 3, (drop + 2) % 3)) return true;
    }
    return false;
}

bool bm_under_roof(const bm_model_t* m, const double p[3], double tol) {
    for (size_t i = 0; i < m->n_faces; i++) {
        const bm_face_t* f = &m->faces[i];
        if (f->kind != BM_ROOF || fabs(f->normal[2]) < 0.05) continue;
        if (p[0] < f->lo[0] || p[0] > f->hi[0] || p[1] < f->lo[1] || p[1] > f->hi[1] || p[2] > f->hi[2] + tol) continue;
        const double z = -(f->normal[0] * p[0] + f->normal[1] * p[1] + f->d) / f->normal[2];
        if ((p[2] - z) * fabs(f->normal[2]) <= tol && in_face(m, f, p, 0, 1)) return true;
    }
    return false;
}
