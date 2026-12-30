// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "building-models-steps.h"

int building_models_register_steps(void) {
    if (step_register(&model_buildings_def) != 0) return -1;
    return step_register(&flag_modelled_points_def);
}
