// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Registration of the fetcher step family. The steps parse their params and
// call the scene's country provider (steps/providers/); no service is named
// here.

#include "fetchers.h"

int fetchers_register_steps(void) {
    if (step_register(&fetch_ortho_rgb_def) != 0)
        return -1;
    if (step_register(&fetch_ortho_irc_def) != 0)
        return -1;
    if (step_register(&fetch_elevation_def) != 0)
        return -1;
    if (step_register(&fetch_cadastre_parcels_def) != 0)
        return -1;
    if (step_register(&fetch_cadastre_buildings_def) != 0)
        return -1;
    if (step_register(&fetch_ortho_surround_def) != 0)
        return -1;
    if (step_register(&fetch_elevation_surround_def) != 0)
        return -1;
    return 0;
}
