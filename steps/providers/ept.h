// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_EPT_H
#define V3_STEPS_PROVIDER_EPT_H

#include <jansson.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/fetch.h"

// Entwine Point Tiles (https://entwine.io/entwine-point-tile.html): a survey as
// one octree of many small LAZ files. Only octrees in Web Mercator (EPSG:3857)
// are read, the projection of the USGS 3DEP collection.

// Points of the survey at `url` (its ept.json) inside `bbox`, a box in the
// projected CRS `epsg`, as a point container in that CRS (laz_points_pack).
// max_spacing_m > 0 stops at the first level whose points are at most that far
// apart. Returns 0, or -1 with *bad_data telling unreadable data from a failed
// download.
int ept_read(fetch_client_t* client, const char* url, int epsg, const double bbox[4],
             double max_spacing_m, uint8_t** out, size_t* out_len, bool* bad_data);

// Points per square metre the survey holds in `bbox`, from the octree's index.
// 0 where it has none, -1 when the index cannot be read.
double ept_density(fetch_client_t* client, const char* url, int epsg, const double bbox[4]);

// Year a USGS survey was flown, from its name, 0 when the name has none:
// "CO_DRCOG_2_2020", "CA_SanFrancisco_1_B23" (block of 2023),
// "USGS_LPC_IL_4County_Cook_2017_LAS_2019" (delivered in 2019).
int ept_survey_year(const char* name);

// True when the point lies in a GeoJSON Polygon or MultiPolygon.
bool geojson_contains(json_t* geometry, double x, double y);

#endif
