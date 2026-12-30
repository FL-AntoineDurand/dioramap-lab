// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "v7-plan-cells.h"
#include "v3/safe_alloc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ON_LINE_M 1e-4   // a vertex this close to a line is on it
#define PASS_M    1e-3   // a segment runs through a cell from this length on

static int add_vertex(v7_pc_cells_t* p, double x, double y) {
    if (p->n_verts == p->cap_verts) {
        const int cap = p->cap_verts ? 2 * p->cap_verts : 64;
        double* nx = (double*)safe_realloc_array(p->x, (size_t)cap, sizeof(double));
        if (!nx) return -1;
        p->x = nx;
        double* ny = (double*)safe_realloc_array(p->y, (size_t)cap, sizeof(double));
        if (!ny) return -1;
        p->y = ny;
        p->cap_verts = cap;
    }
    p->x[p->n_verts] = x;
    p->y[p->n_verts] = y;
    return p->n_verts++;
}

static int cell_push(v7_pc_cell_t* c, int v) {
    if (c->n == c->cap) {
        const int cap = c->cap ? 2 * c->cap : 8;
        int* nv = (int*)safe_realloc_array(c->v, (size_t)cap, sizeof(int));
        if (!nv) return -1;
        c->v = nv;
        c->cap = cap;
    }
    c->v[c->n++] = v;
    return 0;
}

static int add_cell(v7_pc_cells_t* p, v7_pc_cell_t c) {
    if (p->n_cells == p->cap_cells) {
        const int cap = p->cap_cells ? 2 * p->cap_cells : 32;
        v7_pc_cell_t* nc = (v7_pc_cell_t*)safe_realloc_array(p->cells, (size_t)cap, sizeof(*nc));
        if (!nc) return -1;
        p->cells = nc;
        p->cap_cells = cap;
    }
    p->cells[p->n_cells++] = c;
    return 0;
}

int v7_pc_init(v7_pc_cells_t* p, double x0, double y0, double x1, double y1) {
    memset(p, 0, sizeof(*p));
    const double xy[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    v7_pc_cell_t c = {0};
    for (int i = 0; i < 4; i++) {
        const int v = add_vertex(p, xy[i][0], xy[i][1]);
        if (v < 0 || cell_push(&c, v) != 0) { free(c.v); return -1; }
    }
    if (add_cell(p, c) != 0) { free(c.v); return -1; }
    return 0;
}

void v7_pc_free(v7_pc_cells_t* p) {
    if (!p) return;
    for (int i = 0; i < p->n_cells; i++) free(p->cells[i].v);
    free(p->cells);
    free(p->x);
    free(p->y);
    memset(p, 0, sizeof(*p));
}

typedef struct cut { int v0, v1, mid, next; } cut_t;   // v0 < v1; next: another cut from v0, or -1

// The new vertex on the edge a-b, or -1.
static int find_cut(const cut_t* cuts, const int* first, int a, int b) {
    const int lo = a < b ? a : b, hi = a < b ? b : a;
    for (int k = first[lo]; k >= 0; k = cuts[k].next)
        if (cuts[k].v1 == hi) return cuts[k].mid;
    return -1;
}

// Put vertex v after position `at` of the cell.
static int cell_insert(v7_pc_cell_t* c, int at, int v) {
    if (cell_push(c, v) != 0) return -1;
    memmove(c->v + at + 2, c->v + at + 1, (size_t)(c->n - at - 2) * sizeof(int));
    c->v[at + 1] = v;
    return 0;
}

// `only`: the cells to cut, or NULL for all.
static int cut_cells(v7_pc_cells_t* p, v7_pc_line_t line, const bool* only) {
    const int n_verts = p->n_verts, n_cells = p->n_cells;
    int rc = -1;
    size_t n_cuts = 0, cap_cuts = 0;
    cut_t* cuts = NULL;     // one new vertex per cut edge
    double* side = (double*)safe_malloc_array((size_t)n_verts, sizeof(double));
    int* first = (int*)safe_malloc_array((size_t)n_verts, sizeof(int));     // per vertex: its last cut
    if (!side || !first) goto done;
    for (int v = 0; v < n_verts; v++) {
        const double s = line.a * p->x[v] + line.b * p->y[v] - line.c;
        side[v] = fabs(s) < ON_LINE_M ? 0.0 : s;
        first[v] = -1;
    }
    for (int ci = 0; ci < n_cells; ci++) {
        if (only && !only[ci]) continue;
        const v7_pc_cell_t c = p->cells[ci];
        int pos = 0, neg = 0;
        for (int i = 0; i < c.n; i++) { pos += side[c.v[i]] > 0; neg += side[c.v[i]] < 0; }
        if (!pos || !neg) continue;
        v7_pc_cell_t part[2] = {{.tag = c.tag}, {.tag = c.tag}};
        bool ok = true;
        for (int i = 0; i < c.n && ok; i++) {
            const int a = c.v[i], b = c.v[(i + 1) % c.n];
            if (side[a] >= 0) ok = ok && cell_push(&part[0], a) == 0;
            if (side[a] <= 0) ok = ok && cell_push(&part[1], a) == 0;
            if (side[a] * side[b] >= 0) continue;
            const int lo = a < b ? a : b, hi = a < b ? b : a;
            int mid = find_cut(cuts, first, lo, hi);
            if (mid < 0) {
                const double t = side[lo] / (side[lo] - side[hi]);
                mid = add_vertex(p, p->x[lo] + t * (p->x[hi] - p->x[lo]), p->y[lo] + t * (p->y[hi] - p->y[lo]));
                if (n_cuts == cap_cuts) {
                    const size_t cap = cap_cuts ? 2 * cap_cuts : 64;
                    cut_t* nc = (cut_t*)safe_realloc_array(cuts, cap, sizeof(*nc));
                    if (nc) { cuts = nc; cap_cuts = cap; }
                }
                ok = ok && mid >= 0 && n_cuts < cap_cuts;
                if (ok) {
                    cuts[n_cuts] = (cut_t){lo, hi, mid, first[lo]};
                    first[lo] = (int)n_cuts++;
                }
            }
            ok = ok && cell_push(&part[0], mid) == 0 && cell_push(&part[1], mid) == 0;
        }
        if (!ok || add_cell(p, part[1]) != 0) { free(part[0].v); free(part[1].v); goto done; }
        free(p->cells[ci].v);
        p->cells[ci] = part[0];
    }
    for (int ci = 0; ci < n_cells && only; ci++) {
        v7_pc_cell_t* c = &p->cells[ci];
        for (int i = 0; i < c->n && !only[ci]; i++) {
            const int a = c->v[i], b = c->v[(i + 1) % c->n];
            const int mid = a < n_verts && b < n_verts ? find_cut(cuts, first, a, b) : -1;
            if (mid >= 0 && cell_insert(c, i++, mid) != 0) goto done;
        }
    }
    rc = 0;
done:
    free(cuts);
    free(first);
    free(side);
    return rc;
}

int v7_pc_cut(v7_pc_cells_t* p, v7_pc_line_t line) { return cut_cells(p, line, NULL); }

int v7_pc_cut_cell(v7_pc_cells_t* p, int cell, v7_pc_line_t line) {
    bool* only = (bool*)safe_calloc_array((size_t)p->n_cells, sizeof(bool));
    if (!only) return -1;
    only[cell] = true;
    const int rc = cut_cells(p, line, only);
    free(only);
    return rc;
}

int v7_pc_cut_along(v7_pc_cells_t* p, double x0, double y0, double x1, double y1) {
    const double dx = x1 - x0, dy = y1 - y0, len = hypot(dx, dy);
    if (len < PASS_M) return 0;
    bool* only = (bool*)safe_calloc_array((size_t)p->n_cells, sizeof(bool));
    if (!only) return -1;
    for (int ci = 0; ci < p->n_cells; ci++) {
        const v7_pc_cell_t* c = &p->cells[ci];
        double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
        for (int i = 0; i < c->n; i++) {
            const double x = p->x[c->v[i]], y = p->y[c->v[i]];
            lo[0] = x < lo[0] ? x : lo[0]; hi[0] = x > hi[0] ? x : hi[0];
            lo[1] = y < lo[1] ? y : lo[1]; hi[1] = y > hi[1] ? y : hi[1];
        }
        if (lo[0] > fmax(x0, x1) || hi[0] < fmin(x0, x1) || lo[1] > fmax(y0, y1) || hi[1] < fmin(y0, y1)) continue;
        double from = 0.0, to = len;      // the part of the segment inside the cell
        for (int i = 0; i < c->n && to - from >= PASS_M; i++) {
            const int a = c->v[i], b = c->v[(i + 1) % c->n];
            const double ex = p->x[b] - p->x[a], ey = p->y[b] - p->y[a], el = hypot(ex, ey);
            if (el <= 0.0) continue;
            const double in = (ex * (y0 - p->y[a]) - ey * (x0 - p->x[a])) / el - ON_LINE_M;   // distance inside at the start
            const double rate = (ex * dy - ey * dx) / (el * len);
            if (fabs(rate) < 1e-12) { if (in <= 0.0) to = -1.0; continue; }
            const double at = -in / rate;
            if (rate > 0.0) from = fmax(from, at); else to = fmin(to, at);
        }
        only[ci] = to - from >= PASS_M;
    }
    const v7_pc_line_t line = {dy / len, -dx / len, (dy * x0 - dx * y0) / len};
    const int rc = cut_cells(p, line, only);
    free(only);
    return rc;
}

static int cmp_edge(const void* pa, const void* pb) {
    const v7_pc_edge_t *a = (const v7_pc_edge_t*)pa, *b = (const v7_pc_edge_t*)pb;
    if (a->v0 != b->v0) return a->v0 < b->v0 ? -1 : 1;
    if (a->v1 != b->v1) return a->v1 < b->v1 ? -1 : 1;
    return 0;
}

int v7_pc_edges(const v7_pc_cells_t* p, v7_pc_edge_t** out, int* n_out) {
    size_t n = 0;
    for (int i = 0; i < p->n_cells; i++) n += (size_t)p->cells[i].n;
    v7_pc_edge_t* e = (v7_pc_edge_t*)safe_malloc_array(n + 1, sizeof(*e));
    if (!e) return -1;
    n = 0;
    for (int i = 0; i < p->n_cells; i++) {
        const v7_pc_cell_t* c = &p->cells[i];
        for (int k = 0; k < c->n; k++) {
            const int a = c->v[k], b = c->v[(k + 1) % c->n];
            e[n++] = a < b ? (v7_pc_edge_t){a, b, i, -1} : (v7_pc_edge_t){b, a, -1, i};
        }
    }
    qsort(e, n, sizeof(*e), cmp_edge);
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (m && cmp_edge(&e[m - 1], &e[i]) == 0) {
            if (e[i].left >= 0) e[m - 1].left = e[i].left;
            if (e[i].right >= 0) e[m - 1].right = e[i].right;
        } else {
            e[m++] = e[i];
        }
    }
    *out = e;
    *n_out = (int)m;
    return 0;
}

int v7_pc_split_edge(v7_pc_cells_t* p, const v7_pc_edge_t* e, double x, double y) {
    const int v = add_vertex(p, x, y);
    if (v < 0) return -1;
    for (int s = 0; s < 2; s++) {
        const int ci = s ? e->right : e->left;
        if (ci < 0) continue;
        const int from = s ? e->v1 : e->v0;
        v7_pc_cell_t* c = &p->cells[ci];
        int at = 0;
        while (at < c->n && c->v[at] != from) at++;
        if (at == c->n || cell_insert(c, at, v) != 0) return -1;
    }
    return v;
}

double v7_pc_cell_area(const v7_pc_cells_t* p, int cell) {
    const v7_pc_cell_t* c = &p->cells[cell];
    double a = 0.0;
    for (int i = 0; i < c->n; i++) {
        const int u = c->v[i], w = c->v[(i + 1) % c->n];
        a += p->x[u] * p->y[w] - p->x[w] * p->y[u];
    }
    return 0.5 * a;
}
