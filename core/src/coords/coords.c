// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Thin PROJ wrapper. We use PROJ's context-per-thread API (`PJ_CONTEXT`)
// plus per-thread transformer handles cached via pthread_key_t so each
// thread does its proj_create_crs_to_crs once per CRS and re-uses it.
//
// PROJ's transformer handles are NOT thread-safe — two threads must not
// share a PJ*. The per-thread cache solves that without locking.

#include "v3/coords.h"

#include <math.h>
#include <proj.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

// One CRS's pair of transformers. A process sees a handful of countries, so a
// small per-thread table is enough; when full, the oldest entry is replaced.
typedef struct crs_pair {
    int epsg; // 0 = free slot
    PJ* fwd;  // WGS84 → projected
    PJ* inv;  // projected → WGS84
} crs_pair_t;

enum { MAX_CRS = 8 };

typedef struct thread_ctx {
    PJ_CONTEXT* ctx;
    crs_pair_t crs[MAX_CRS];
    unsigned next_slot;
} thread_ctx_t;

static pthread_key_t g_key;
static pthread_once_t g_key_once = PTHREAD_ONCE_INIT;

static void clear_pair(crs_pair_t* p) {
    if (p->fwd)
        proj_destroy(p->fwd);
    if (p->inv)
        proj_destroy(p->inv);
    p->epsg = 0;
    p->fwd = p->inv = NULL;
}

static void destroy_thread_ctx(void* p) {
    thread_ctx_t* tc = p;
    if (!tc)
        return;
    for (int i = 0; i < MAX_CRS; i++)
        clear_pair(&tc->crs[i]);
    if (tc->ctx)
        proj_context_destroy(tc->ctx);
    free(tc);
}

static int g_key_ok = 0;

static void init_key(void) {
    // Frama-C audit finding COORD-1: pthread_key_create can fail (EAGAIN
    // when PTHREAD_KEYS_MAX is exceeded, ENOMEM). If it does, `g_key`
    // stays undefined and pthread_getspecific(g_key) is UB. Record the
    // outcome so get_thread_ctx can bail safely.
    g_key_ok = (pthread_key_create(&g_key, destroy_thread_ctx) == 0);
}

static thread_ctx_t* get_thread_ctx(void) {
    pthread_once(&g_key_once, init_key);
    if (!g_key_ok) {
        return NULL; // COORD-1: pthread_key_create failed during init.
    }
    thread_ctx_t* tc = pthread_getspecific(g_key);
    if (tc)
        return tc;
    tc = calloc(1, sizeof(*tc));
    if (!tc)
        return NULL;
    tc->ctx = proj_context_create();
    if (!tc->ctx) {
        free(tc);
        return NULL;
    }
    // COORD-2: pthread_setspecific can fail (ENOMEM, EINVAL). If it does,
    // we'd leak `tc` and its PROJ context on the next
    // call (because the next get_thread_ctx would see no TLS value and
    // allocate again). Clean up immediately and signal failure.
    if (pthread_setspecific(g_key, tc) != 0) {
        destroy_thread_ctx(tc);
        return NULL;
    }
    return tc;
}

static PJ* make_transform(PJ_CONTEXT* ctx, const char* from, const char* to) {
    // PROJ's from-definition API takes EPSG codes directly.
    PJ* pj = proj_create_crs_to_crs(ctx, from, to, NULL);
    if (!pj)
        return NULL;
    // Normalize axis order so we always feed (lon, lat) and get (east, north)
    // regardless of CRS definition quirks.
    PJ* normed = proj_normalize_for_visualization(ctx, pj);
    if (!normed)
        return pj;
    proj_destroy(pj);
    return normed;
}

static const crs_pair_t* get_crs(int epsg) {
    thread_ctx_t* tc = epsg > 0 ? get_thread_ctx() : NULL;
    if (!tc)
        return NULL;
    for (int i = 0; i < MAX_CRS; i++)
        if (tc->crs[i].epsg == epsg)
            return &tc->crs[i];
    char code[24];
    snprintf(code, sizeof(code), "EPSG:%d", epsg);
    crs_pair_t* p = &tc->crs[tc->next_slot++ % MAX_CRS];
    clear_pair(p);
    p->fwd = make_transform(tc->ctx, "EPSG:4326", code);
    p->inv = make_transform(tc->ctx, code, "EPSG:4326");
    if (!p->fwd || !p->inv) {
        clear_pair(p);
        return NULL;
    }
    p->epsg = epsg;
    return p;
}

static int transform(PJ* pj, double a, double b, double* out_a, double* out_b) {
    PJ_COORD out = proj_trans(pj, PJ_FWD, proj_coord(a, b, 0, 0));
    if (out.xy.x == HUGE_VAL || out.xy.y == HUGE_VAL)
        return -1;
    *out_a = out.xy.x;
    *out_b = out.xy.y;
    return 0;
}

int wgs84_to_projected(int epsg, double lon_deg, double lat_deg, double* out_x, double* out_y) {
    const crs_pair_t* crs = get_crs(epsg);
    return crs ? transform(crs->fwd, lon_deg, lat_deg, out_x, out_y) : -1;
}

int projected_to_wgs84(int epsg, double x, double y, double* out_lon_deg, double* out_lat_deg) {
    const crs_pair_t* crs = get_crs(epsg);
    return crs ? transform(crs->inv, x, y, out_lon_deg, out_lat_deg) : -1;
}

int wgs84_to_l93(double lon_deg, double lat_deg, double* out_x, double* out_y) {
    return wgs84_to_projected(2154, lon_deg, lat_deg, out_x, out_y);
}

int l93_to_wgs84(double x, double y, double* out_lon_deg, double* out_lat_deg) {
    return projected_to_wgs84(2154, x, y, out_lon_deg, out_lat_deg);
}
