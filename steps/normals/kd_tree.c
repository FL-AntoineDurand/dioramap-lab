// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "kd_tree.h"
#include "v3/safe_alloc.h"

#include <stdlib.h>
#include <string.h>

// ----------------------------------------------------------------------------
// Build: median split, recursive. The median is that of a stable sort by the axis of
// each level, applied to the order left by the level above (bench-v2
// lib/geometry/kd-tree.js). Points with the same coordinate are therefore ordered by
// the axis of the level above, then the one above it, then by index. Knowing this
// total order, the median can be selected without sorting, and the tree is the same.
// ----------------------------------------------------------------------------

typedef struct build_ctx {
    const double* positions;
    kd_node_t* nodes;
    int32_t next_node;       // next free slot in nodes[]
} build_ctx_t;

// The coordinate on the axis of the level is kept beside the index, so that most
// comparisons do not go through positions[].
typedef struct build_entry {
    double key;
    int32_t idx;
} build_entry_t;

static inline bool entry_less(const build_entry_t* a, const build_entry_t* b,
                              const double* positions, int depth) {
    if (a->key != b->key) {
        return a->key < b->key;
    }
    const double* pa = &positions[(size_t)a->idx * 3];
    const double* pb = &positions[(size_t)b->idx * 3];
    for (int d = depth - 1; d >= 0 && d >= depth - 2; d--) {
        if (pa[d % 3] != pb[d % 3]) {
            return pa[d % 3] < pb[d % 3];
        }
    }
    return a->idx < b->idx;
}

static inline void entry_swap(build_entry_t* a, build_entry_t* b) {
    const build_entry_t t = *a;
    *a = *b;
    *b = t;
}

// Put the entry of rank `k` at its place, smaller ones before it, larger ones after.
static void select_rank(build_entry_t* e, size_t n, size_t k, const double* positions,
                        int depth) {
    size_t lo = 0, hi = n - 1;
    while (lo < hi) {
        // Median of three as the pivot; e[lo] and e[hi] then stop both scans.
        const size_t mid = lo + (hi - lo) / 2;
        if (entry_less(&e[mid], &e[lo], positions, depth)) entry_swap(&e[mid], &e[lo]);
        if (entry_less(&e[hi], &e[mid], positions, depth)) entry_swap(&e[hi], &e[mid]);
        if (entry_less(&e[mid], &e[lo], positions, depth)) entry_swap(&e[mid], &e[lo]);
        if (hi - lo < 3) {
            return;
        }
        const build_entry_t pivot = e[mid];
        size_t i = lo, j = hi;
        for (;;) {
            do { i++; } while (entry_less(&e[i], &pivot, positions, depth));
            do { j--; } while (entry_less(&pivot, &e[j], positions, depth));
            if (i >= j) {
                break;
            }
            entry_swap(&e[i], &e[j]);
        }
        // e[lo..j] <= pivot <= e[j+1..hi]
        if (k <= j) {
            hi = j;
        } else {
            lo = j + 1;
        }
    }
}

// Frama-C 32+ requires an explicit `assigns` clause on recursive
// functions to interpret the recursive call without warning "Generating
// probably incomplete assigns to interpret the call" + aborting EVA.
// build_node mutates: ctx->next_node, ctx->nodes[] (writes new nodes),
// and reorders the entries[] slice it owns. It does not read or assign
// global state beyond what's reachable through ctx.
/*@ requires \valid(ctx);
    requires n == 0 || \valid(entries + (0 .. n - 1));
    assigns ctx->next_node, ctx->nodes[..], entries[0 .. n - 1]
        \from ctx->next_node, ctx->positions, entries[0 .. n - 1], n, depth;
*/
static int32_t build_node(build_ctx_t* ctx, build_entry_t* entries, size_t n, int depth) {
    if (n == 0) {
        return -1;
    }
    int32_t node_id = ctx->next_node++;
    kd_node_t* node = &ctx->nodes[node_id];
    node->axis = (uint8_t)(depth % 3);

    if (n == 1) {
        node->point_idx = entries[0].idx;
        node->left = -1;
        node->right = -1;
        node->split_val = ctx->positions[(size_t)entries[0].idx * 3 + node->axis];
        return node_id;
    }

    const int axis = node->axis;
    for (size_t i = 0; i < n; i++) {
        entries[i].key = ctx->positions[(size_t)entries[i].idx * 3 + axis];
    }
    size_t mid = n >> 1;
    select_rank(entries, n, mid, ctx->positions, depth);
    node->point_idx = entries[mid].idx;
    node->split_val = entries[mid].key;

    node->left = build_node(ctx, entries, mid, depth + 1);
    node->right = build_node(ctx, entries + mid + 1, n - mid - 1, depth + 1);
    return node_id;
}

int kd_build(kd_tree_t* out, const double* positions, size_t n_points) {
    if (!out || (!positions && n_points > 0)) {
        return -1;
    }
    // Frama-C audit finding NORM-1: indices are int32_t but `i` is size_t.
    // For n_points > INT32_MAX the (int32_t)i cast in the index-fill loop
    // wraps to negative and later reads through it go OOB.
    // Cap up-front so the loop is provably safe.
    if (n_points > INT32_MAX) {
        return -1;
    }
    out->positions = positions;
    out->n_points = n_points;
    out->nodes = NULL;
    out->root = -1;
    out->nodes_owned = false;
    if (n_points == 0) {
        return 0;
    }
    out->nodes = safe_calloc_array(n_points, sizeof(kd_node_t));
    if (!out->nodes) {
        return -1;
    }
    out->nodes_owned = true;
    build_entry_t* entries = safe_malloc_array(n_points, sizeof(build_entry_t));
    if (!entries) {
        free(out->nodes);
        out->nodes = NULL;
        out->nodes_owned = false;
        return -1;
    }
    for (size_t i = 0; i < n_points; i++) {
        entries[i].idx = (int32_t)i;
    }
    build_ctx_t ctx = {.positions = positions, .nodes = out->nodes, .next_node = 0};
    out->root = build_node(&ctx, entries, n_points, 0);
    free(entries);
    return out->root >= 0 ? 0 : -1;
}

// ----------------------------------------------------------------------------
// Serialise / deserialise. The node array is a flat POD blob (no pointers),
// so we just memcpy out / point in. The root is always 0 for a non-empty tree
// (build_node writes the root first); no separate root field needs to ride
// along in the artifact.
// ----------------------------------------------------------------------------

int kd_serialize(const kd_tree_t* tree, uint8_t** out_bytes, size_t* out_len) {
    if (!tree || !out_bytes || !out_len) {
        return -1;
    }
    if (tree->n_points == 0 || !tree->nodes) {
        *out_bytes = NULL;
        *out_len = 0;
        return 0;
    }
    size_t bytes = tree->n_points * sizeof(kd_node_t);
    uint8_t* buf = malloc(bytes);
    if (!buf) {
        return -1;
    }
    memcpy(buf, tree->nodes, bytes);
    *out_bytes = buf;
    *out_len = bytes;
    return 0;
}

int kd_deserialize(kd_tree_t* out, const double* positions, size_t n_points,
                   const uint8_t* nodes_bytes, size_t nodes_len) {
    if (!out) {
        return -1;
    }
    out->positions = positions;
    out->n_points = n_points;
    out->nodes = NULL;
    out->root = -1;
    out->nodes_owned = false;
    if (n_points == 0) {
        return (nodes_len == 0) ? 0 : -1;
    }
    if (!nodes_bytes || nodes_len != n_points * sizeof(kd_node_t)) {
        return -1;
    }
    // Zero-copy: ARRAY_INLINE record payloads are 8-byte aligned by the
    // runner (Phase 5.1d format), so a direct typed-pointer cast through
    // the borrowed mmap'd bytes is safe. The cast away from `const` is
    // for symmetry with kd_build's writable nodes pointer; consumers
    // (kd_knn / radiusSearch) never mutate the tree.
    out->nodes = (kd_node_t*)(uintptr_t)nodes_bytes;
    out->nodes_owned = false;
    out->root = 0; // build_node always assigns the root id 0
    return 0;
}

void kd_lay_out(kd_tree_t* t, double* positions, int32_t* original) {
    for (size_t i = 0; i < t->n_points; i++) {
        const int32_t p = t->nodes[i].point_idx;
        original[i] = p;
        memcpy(&positions[i * 3], &t->positions[(size_t)p * 3], 3 * sizeof(double));
        t->nodes[i].point_idx = (int32_t)i;
    }
    t->positions = positions;
}

void kd_free(kd_tree_t* t) {
    if (!t) {
        return;
    }
    if (t->nodes_owned) {
        free(t->nodes);
    }
    t->nodes = NULL;
    t->positions = NULL;
    t->n_points = 0;
    t->root = -1;
    t->nodes_owned = false;
}

// ----------------------------------------------------------------------------
// kNN: descend toward query, maintain a fixed-size max-heap of best (k smallest
// dist_sq) candidates. After a full descent we have the k nearest. Match the
// bench-v2 traversal exactly: visit the near subtree first, then prune the far
// subtree by squared split distance.
// ----------------------------------------------------------------------------

// Max-heap of size up to k. Heap root = worst-so-far. We replace root when we
// find a better candidate. Indexed via 0-based array indexing:
// parent(i) = (i-1)/2;  children = 2i+1, 2i+2.
static void heap_sift_down(kd_neighbor_t* heap, int n, int i) {
    for (;;) {
        int l = 2 * i + 1;
        int r = 2 * i + 2;
        int worst = i;
        if (l < n && heap[l].dist_sq > heap[worst].dist_sq) {
            worst = l;
        }
        if (r < n && heap[r].dist_sq > heap[worst].dist_sq) {
            worst = r;
        }
        if (worst == i) {
            return;
        }
        kd_neighbor_t tmp = heap[i];
        heap[i] = heap[worst];
        heap[worst] = tmp;
        i = worst;
    }
}

static void heap_sift_up(kd_neighbor_t* heap, int i) {
    while (i > 0) {
        int parent = (i - 1) / 2;
        if (heap[parent].dist_sq >= heap[i].dist_sq) {
            return;
        }
        kd_neighbor_t tmp = heap[i];
        heap[i] = heap[parent];
        heap[parent] = tmp;
        i = parent;
    }
}

typedef struct knn_state {
    const kd_tree_t* tree;
    double qx, qy, qz;
    int k;
    kd_neighbor_t* heap; // size at most k
    int heap_n;
    double worst_dist_sq; // heap[0].dist_sq when heap is full, else +inf
} knn_state_t;

static void knn_consider(knn_state_t* s, int32_t point_idx, double dist_sq) {
    if (s->heap_n < s->k) {
        s->heap[s->heap_n].idx = point_idx;
        s->heap[s->heap_n].dist_sq = dist_sq;
        s->heap_n++;
        heap_sift_up(s->heap, s->heap_n - 1);
        if (s->heap_n == s->k) {
            s->worst_dist_sq = s->heap[0].dist_sq;
        }
    } else if (dist_sq < s->worst_dist_sq) {
        s->heap[0].idx = point_idx;
        s->heap[0].dist_sq = dist_sq;
        heap_sift_down(s->heap, s->heap_n, 0);
        s->worst_dist_sq = s->heap[0].dist_sq;
    }
}

// Near side first, then the far side if it can still hold a better candidate: that
// is decided when the near side is finished. The far sides wait on a stack. A level
// halves the points, and there are at most INT32_MAX of them.
enum { KD_MAX_DEPTH = 32 };

static void knn_search(knn_state_t* s) {
    struct {
        int32_t node;
        double diff_sq;
    } stack[KD_MAX_DEPTH];
    int top = 0;
    const kd_node_t* const nodes = s->tree->nodes;
    const double* const positions = s->tree->positions;
    const double q[3] = {s->qx, s->qy, s->qz};
    int32_t id = s->tree->root;
    for (;;) {
        while (id >= 0) {
            const kd_node_t* node = &nodes[id];
            const double* p = &positions[(size_t)node->point_idx * 3];
            const double dx = p[0] - q[0];
            const double dy = p[1] - q[1];
            const double dz = p[2] - q[2];
            knn_consider(s, node->point_idx, dx * dx + dy * dy + dz * dz);
            const double diff = q[node->axis] - node->split_val;
            const int32_t far = diff < 0 ? node->right : node->left;
            id = diff < 0 ? node->left : node->right;
            if (far >= 0) {
                stack[top].node = far;
                stack[top].diff_sq = diff * diff;
                top++;
            }
        }
        do {
            if (top == 0) {
                return;
            }
            top--;
        } while (s->heap_n >= s->k && !(stack[top].diff_sq < s->worst_dist_sq));
        id = stack[top].node;
    }
}

int kd_knn(const kd_tree_t* t, const double query[3], int k, kd_neighbor_t* out,
           int* out_count) {
    if (!t || !query || k <= 0 || !out || !out_count) {
        return -1;
    }
    if (t->root < 0 || t->n_points == 0) {
        *out_count = 0;
        return 0;
    }
    knn_state_t s = {
        .tree = t,
        .qx = query[0],
        .qy = query[1],
        .qz = query[2],
        .k = k,
        .heap = out,
        .heap_n = 0,
        .worst_dist_sq = 1e308,
    };
    knn_search(&s);
    // Stable, like the merge sort that glibc's qsort uses, and much faster on so few.
    for (int i = 1; i < s.heap_n; i++) {
        const kd_neighbor_t v = out[i];
        int j = i;
        for (; j > 0 && out[j - 1].dist_sq > v.dist_sq; j--)
            out[j] = out[j - 1];
        out[j] = v;
    }
    *out_count = s.heap_n;
    return 0;
}

// ---------------------------------------------------------------------------
// kd_radius_search — pre-order DFS, near-side first. Visit order matches
// bench-v2 lib/geometry/kd-tree.js radiusSearch byte-for-byte (consumed by
// grow-refit-merge's diffusion-limited grow + spatial-coherence majority
// vote, where the neighbour iteration order is load-bearing).
// ---------------------------------------------------------------------------

typedef struct radius_state {
    const kd_tree_t* tree;
    double qx, qy, qz;
    double radius_sq;
    kd_neighbor_t* out;
    int cap;
    int n;        // number written so far (≤ cap)
    int total;    // total in-radius matches (may exceed cap)
} radius_state_t;

static void radius_search(radius_state_t* s) {
    int32_t stack[KD_MAX_DEPTH]; // far sides to visit once the near side is done
    int top = 0;
    const kd_node_t* const nodes = s->tree->nodes;
    const double* const positions = s->tree->positions;
    const double q[3] = {s->qx, s->qy, s->qz};
    int32_t id = s->tree->root;
    for (;;) {
        while (id >= 0) {
            const kd_node_t* node = &nodes[id];
            const double* p = &positions[(size_t)node->point_idx * 3];
            const double dx = p[0] - q[0];
            const double dy = p[1] - q[1];
            const double dz = p[2] - q[2];
            const double dist_sq = dx * dx + dy * dy + dz * dz;
            if (dist_sq <= s->radius_sq) {
                if (s->n < s->cap) {
                    s->out[s->n].idx = node->point_idx;
                    s->out[s->n].dist_sq = dist_sq;
                    s->n++;
                }
                s->total++;
            }
            const double diff = q[node->axis] - node->split_val;
            const int32_t far = diff < 0 ? node->right : node->left;
            id = diff < 0 ? node->left : node->right;
            if (far >= 0 && diff * diff <= s->radius_sq) {
                stack[top++] = far;
            }
        }
        if (top == 0) {
            return;
        }
        id = stack[--top];
    }
}

int kd_radius_search(const kd_tree_t* t, const double query[3], double radius,
                     kd_neighbor_t* out, int cap, int* out_count) {
    if (!t || !query || !out_count) {
        return -1;
    }
    if (t->root < 0 || t->n_points == 0 || radius < 0) {
        *out_count = 0;
        return 0;
    }
    radius_state_t s = {
        .tree = t,
        .qx = query[0], .qy = query[1], .qz = query[2],
        .radius_sq = radius * radius,
        .out = out, .cap = cap, .n = 0, .total = 0,
    };
    radius_search(&s);
    *out_count = s.total;   // caller may detect cap overflow when total > cap
    return 0;
}
