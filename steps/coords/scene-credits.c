// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// scene-credits
// Reads:  canonical-location
// Writes: scene-credits — JSON: {"provider":"nl-ahn","country":"Netherlands",
//         "attributions":[{"label":"...","url":"..."}, ...]}
//
// Whom to credit for the open data of this scene, from the country provider.
// A pipeline's own "attributions" (CATALOG) cannot tell: the same pipeline
// serves every country. Viewers show this list when present.

#include <jansson.h>
#include <stdlib.h>
#include <string.h>

#include "v3/artifact.h"

#include "coord-steps.h"
#include "provider.h"

static int exec_fn(step_context_t* ctx) {
    provider_location_t loc;
    if (provider_read_location(ctx, &loc) != 0)
        return -1;
    const provider_t* p = loc.provider;
    json_t* list = json_array();
    for (size_t i = 0; i < p->n_credits; i++)
        json_array_append_new(
            list, json_pack("{s:s, s:s}", "label", p->credits[i].label, "url", p->credits[i].url));
    json_t* doc = json_pack("{s:s, s:s, s:o}", "provider", p->id, "country", p->country,
                            "attributions", list);
    char* txt = doc ? json_dumps(doc, JSON_COMPACT) : NULL;
    json_decref(doc);
    if (!txt)
        return step_fail(ctx, V3_ERR_INTERNAL, "out of memory");
    int rc = step_write_output(ctx, "scene-credits", txt, strlen(txt));
    free(txt);
    return rc;
}

static const step_read_t reads_arr[] = {{.name = "canonical-location"}};
static const step_write_t writes_arr[] = {
    {.name = "scene-credits", .kind = AK_OPAQUE_JSON, .visibility = STEP_VIS_PUBLIC},
};

const step_def_t scene_credits_def = {
    .name = "scene-credits",
    .version = 1,
    .reads = reads_arr,
    .n_reads = 1,
    .writes = writes_arr,
    .n_writes = 1,
    .compute_location = STEP_CL_CPU,
    .streaming = false,
    .exec = exec_fn,
};
