// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// France: IGN LiDAR HD, BD ORTHO, RGE ALTI, cadastre. The reference provider:
// its requests and outputs must not change (docs/plan/PLAN-PROVIDERS.md §1).

#include "drivers.h"

#define IGN_WMS "https://data.geopf.fr/wms-r/wms"
#define IGN_WFS "https://data.geopf.fr/wfs/ows"

// Metropolitan France as a rectangle; more precise neighbours take precedence
// (provider_for_point). IGN's own tile index decides what is really covered.
static const double k_outline[][2] = {{-5.7, 41.2}, {10.0, 41.2}, {10.0, 51.3}, {-5.7, 51.3}};

static const provider_credit_t k_credits[] = {
    {"IGN — LiDAR HD", "https://geoservices.ign.fr/lidarhd"},
    {"IGN — BD ORTHO / IRC", "https://geoservices.ign.fr/bdortho"},
    {"Cadastre", "https://cadastre.gouv.fr/"},
};

const provider_t provider_fr_ign = {
    .id = "fr-ign",
    .country = "France",
    .rev = 0,
    .epsg = 2154,
    .outline = k_outline,
    .n_outline = 4,
    // COPC link in property "url_npl". The former
    // "IGNF_NUAGES-DE-POINTS-LIDAR-HD:dalle" layer (props "url"/"name") was
    // withdrawn by IGN in Nov 2026; its property names are still accepted.
    .tiles = {.find = driver_wfs_tile_index,
              .label = "IGN LiDAR HD",
              .url = IGN_WFS,
              .layer = "IGNF_LIDAR-HD_METADONNEE:metadata",
              .file_property = "url_npl"},
    .ortho_rgb = {.fetch = driver_wms_jpeg,
                  .label = "IGN orthophoto WMS",
                  .url = IGN_WMS,
                  .layer = "ORTHOIMAGERY.ORTHOPHOTOS"},
    .ortho_nir = {.fetch = driver_wms_jpeg,
                  .label = "IGN orthophoto WMS",
                  .url = IGN_WMS,
                  .layer = "ORTHOIMAGERY.ORTHOPHOTOS.IRC"},
    .terrain = {.fetch = driver_wms_bil,
                .label = "IGN elevation WMS",
                .url = IGN_WMS,
                .layer = "ELEVATION.ELEVATIONGRIDCOVERAGE.HIGHRES",
                .fill_holes = false},
    // IGN retired CADASTRALPARCELS.PARCELLAIRE_EXPRESS in 2025; the cadastre
    // now lives under the BDPARCELLAIRE namespace. The old name returned
    // HTTP 400 "Feature type unknown" for every request after the migration.
    .buildings = {.fetch = driver_wfs_geojson,
                  .label = "IGN cadastre buildings",
                  .url = IGN_WFS,
                  .layer = "BDPARCELLAIRE-VECTEUR_WLD_BDD_WGS84G:batiment"},
    .parcels = {.fetch = driver_wfs_geojson,
                .label = "IGN cadastre parcels",
                .url = IGN_WFS,
                .layer = "BDPARCELLAIRE-VECTEUR_WLD_BDD_WGS84G:parcelle"},
    .credits = k_credits,
    .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),
};
