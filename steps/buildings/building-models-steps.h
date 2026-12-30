// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_BUILDING_MODELS_H
#define V3_STEPS_BUILDING_MODELS_H

#include "v3/step.h"

// Building models for the viewer. Apart from buildings-steps.h because they need
// the v7 roof steps.
extern const step_def_t model_buildings_def;
extern const step_def_t flag_modelled_points_def;

int building_models_register_steps(void);

#endif
