// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Plan cells: a rectangle cut by straight lines into convex cells that share
// their vertices. Because every line crosses the whole rectangle and a vertex
// is created once per cut edge, neighbouring cells always share exact edges.

#ifndef V3_STEPS_V7_PLAN_CELLS_H
#define V3_STEPS_V7_PLAN_CELLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct v7_pc_line { double a, b, c; } v7_pc_line_t;   // a*x + b*y = c, (a, b) unit

typedef struct v7_pc_cell {
    int* v;        // vertex indices, counter-clockwise
    int  n, cap;
    int  tag;      // free for the caller; both halves of a cut cell keep it
} v7_pc_cell_t;

typedef struct v7_pc_cells {
    double* x;
    double* y;
    int n_verts, cap_verts;
    v7_pc_cell_t* cells;
    int n_cells, cap_cells;
} v7_pc_cells_t;

// One undirected edge. `left` has the edge as v0→v1, `right` as v1→v0; -1 is
// the outside of the rectangle.
typedef struct v7_pc_edge { int v0, v1, left, right; } v7_pc_edge_t;

int  v7_pc_init(v7_pc_cells_t* p, double x0, double y0, double x1, double y1);
void v7_pc_free(v7_pc_cells_t* p);
int  v7_pc_cut(v7_pc_cells_t* p, v7_pc_line_t line);

// Cut only one cell, or only the cells that the segment (x0, y0)-(x1, y1) runs
// through. The cut goes right through each of them. The cells beside them get
// the new vertices too, so shared edges stay exact.
int  v7_pc_cut_cell(v7_pc_cells_t* p, int cell, v7_pc_line_t line);
int  v7_pc_cut_along(v7_pc_cells_t* p, double x0, double y0, double x1, double y1);

// All edges of the cells. Caller frees *out.
int  v7_pc_edges(const v7_pc_cells_t* p, v7_pc_edge_t** out, int* n_out);

// Put a new vertex on edge e, in the cells on both sides. Returns its index or -1.
int  v7_pc_split_edge(v7_pc_cells_t* p, const v7_pc_edge_t* e, double x, double y);

double v7_pc_cell_area(const v7_pc_cells_t* p, int cell);

#ifdef __cplusplus
}
#endif
#endif
