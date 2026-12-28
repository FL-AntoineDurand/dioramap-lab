// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_FETCHERS_RASTER_FETCH_H
#define V3_STEPS_FETCHERS_RASTER_FETCH_H

// Bodies shared by the photo and elevation fetchers: parse params, choose the
// bbox, ask the scene's country provider, write the artifact.

#include "v3/step.h"

#include "provider.h"

typedef enum fetch_extent {
    EXTENT_SCENE,    // the scene's own bbox
    EXTENT_SURROUND, // centre ± param radius_m (default 600), for context
} fetch_extent_t;

typedef enum ortho_channel { ORTHO_RGB, ORTHO_NIR } ortho_channel_t;

// Params: size_px, layer (provider-specific override), radius_m (surround).
int ortho_fetch_exec(step_context_t* ctx, ortho_channel_t channel, fetch_extent_t extent,
                     int default_size_px, const char* output_artifact);

// Params: grid_size, layer, radius_m (surround). Output: AK_RASTER_F32, i.e.
// u32 cols, u32 rows, u32 n_channels=1, then the cells, north row first.
int elevation_fetch_exec(step_context_t* ctx, fetch_extent_t extent, int default_grid_size,
                         const char* output_artifact);

#endif
