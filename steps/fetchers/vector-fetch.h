// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_FETCHERS_VECTOR_FETCH_H
#define V3_STEPS_FETCHERS_VECTOR_FETCH_H

#include "v3/step.h"

typedef enum vector_theme { VECTOR_BUILDINGS, VECTOR_PARCELS } vector_theme_t;

// Body shared by the cadastre fetchers. Param: max_count.
// Output: a GeoJSON FeatureCollection in the scene CRS, empty when the
// country has no such source.
int vector_fetch_exec(step_context_t* ctx, vector_theme_t theme, int default_max_count,
                      const char* output_artifact);

#endif
