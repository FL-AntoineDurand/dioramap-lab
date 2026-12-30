// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "building-models-steps.h"

int building_models_register_steps(void) {
    return step_register(&model_buildings_def);
}
