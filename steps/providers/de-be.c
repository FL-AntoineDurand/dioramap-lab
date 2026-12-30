// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Germany, Berlin: city survey of late 2025, summer 2025 true orthophotos,
// terrain, and the ALKIS cadastre. In Germany every state publishes its own
// data, so each state is a provider. Licence: dl-de/zero-2-0 (no condition).
//
// The city serves its point cloud as plain LAZ; the COPC copy is in the Open
// LiDAR Data archive.

#include "drivers.h"

#define GDI "https://gdi.berlin.de/"

static const provider_tile_index_t k_indexes[] = {
    {.edition = "Berlin ALS 2025",
     .url = "https://open-lidar-data.s3.amazonaws.com/data/DE/Berlin/ALS_2025/"
            "shp/files_bbox_ALS_2025.shp"},
};

static const provider_drop_rule_t k_not_a_roof[] = {
    {"bezeich", "AX_Bauteil"},             // part of a building that is listed as well
    {"bezofl", "Unter der Erdoberfläche"}, // underground
    {NULL, NULL},
};

// The survey calls everything above the ground high vegetation (5), buildings
// too. Class 1 says what is really known: not ground, not sorted any further.
static const provider_class_map_t k_classes[] = {{5, 1}};

static const provider_credit_t k_credits[] = {
    {"Geoportal Berlin (dl-de/zero-2-0)", "https://gdi.berlin.de/"},
    {"Open LiDAR Data (Flai)", "https://registry.opendata.aws/open-lidar-data/"},
};

// State border from ALKIS (dl-de/zero-2-0), grown by 200 m and simplified to
// 150 m.
static const double k_outline[][2] = {
    {13.087, 52.413}, {13.086, 52.421}, {13.098, 52.427}, {13.105, 52.427}, {13.110, 52.430},
    {13.110, 52.433}, {13.120, 52.439}, {13.106, 52.451}, {13.110, 52.458}, {13.108, 52.466},
    {13.115, 52.478}, {13.126, 52.481}, {13.164, 52.509}, {13.142, 52.518}, {13.119, 52.515},
    {13.115, 52.517}, {13.117, 52.531}, {13.128, 52.557}, {13.131, 52.558}, {13.137, 52.554},
    {13.143, 52.554}, {13.143, 52.561}, {13.151, 52.574}, {13.149, 52.581}, {13.130, 52.579},
    {13.125, 52.583}, {13.127, 52.589}, {13.142, 52.591}, {13.155, 52.599}, {13.165, 52.601},
    {13.205, 52.589}, {13.215, 52.590}, {13.216, 52.592}, {13.206, 52.598}, {13.199, 52.607},
    {13.214, 52.621}, {13.218, 52.629}, {13.262, 52.629}, {13.260, 52.642}, {13.281, 52.643},
    {13.282, 52.651}, {13.279, 52.653}, {13.282, 52.662}, {13.308, 52.661}, {13.313, 52.658},
    {13.304, 52.653}, {13.312, 52.644}, {13.309, 52.637}, {13.313, 52.630}, {13.337, 52.625},
    {13.357, 52.625}, {13.373, 52.630}, {13.377, 52.636}, {13.386, 52.639}, {13.393, 52.649},
    {13.399, 52.650}, {13.409, 52.645}, {13.414, 52.645}, {13.424, 52.638}, {13.431, 52.639},
    {13.431, 52.645}, {13.437, 52.647}, {13.439, 52.651}, {13.448, 52.652}, {13.459, 52.650},
    {13.468, 52.653}, {13.471, 52.655}, {13.461, 52.656}, {13.448, 52.663}, {13.458, 52.670},
    {13.465, 52.669}, {13.474, 52.676}, {13.479, 52.677}, {13.483, 52.675}, {13.479, 52.670},
    {13.488, 52.673}, {13.491, 52.671}, {13.488, 52.660}, {13.493, 52.656}, {13.513, 52.648},
    {13.520, 52.649}, {13.526, 52.645}, {13.521, 52.629}, {13.509, 52.625}, {13.500, 52.607},
    {13.510, 52.594}, {13.528, 52.594}, {13.548, 52.589}, {13.563, 52.582}, {13.571, 52.575},
    {13.576, 52.576}, {13.584, 52.572}, {13.590, 52.551}, {13.639, 52.544}, {13.640, 52.540},
    {13.635, 52.536}, {13.628, 52.536}, {13.628, 52.532}, {13.660, 52.531}, {13.661, 52.525},
    {13.644, 52.517}, {13.635, 52.510}, {13.628, 52.495}, {13.633, 52.493}, {13.618, 52.480},
    {13.618, 52.473}, {13.622, 52.472}, {13.624, 52.475}, {13.643, 52.481}, {13.669, 52.476},
    {13.685, 52.468}, {13.697, 52.466}, {13.700, 52.462}, {13.696, 52.469}, {13.702, 52.470},
    {13.718, 52.464}, {13.731, 52.452}, {13.758, 52.448}, {13.759, 52.440}, {13.764, 52.438},
    {13.760, 52.434}, {13.752, 52.436}, {13.753, 52.440}, {13.747, 52.437}, {13.743, 52.431},
    {13.744, 52.426}, {13.739, 52.425}, {13.733, 52.416}, {13.742, 52.408}, {13.737, 52.401},
    {13.724, 52.397}, {13.716, 52.397}, {13.693, 52.384}, {13.701, 52.383}, {13.704, 52.377},
    {13.696, 52.367}, {13.687, 52.366}, {13.680, 52.368}, {13.673, 52.365}, {13.669, 52.357},
    {13.660, 52.351}, {13.654, 52.339}, {13.648, 52.336}, {13.641, 52.339}, {13.633, 52.347},
    {13.636, 52.361}, {13.644, 52.367}, {13.639, 52.370}, {13.640, 52.375}, {13.632, 52.375},
    {13.627, 52.379}, {13.604, 52.372}, {13.603, 52.379}, {13.594, 52.385}, {13.591, 52.391},
    {13.564, 52.386}, {13.535, 52.387}, {13.532, 52.391}, {13.533, 52.397}, {13.529, 52.396},
    {13.516, 52.400}, {13.479, 52.394}, {13.463, 52.419}, {13.421, 52.409}, {13.430, 52.386},
    {13.421, 52.374}, {13.387, 52.376}, {13.385, 52.387}, {13.369, 52.387}, {13.369, 52.393},
    {13.349, 52.402}, {13.340, 52.408}, {13.312, 52.397}, {13.294, 52.413}, {13.273, 52.403},
    {13.258, 52.405}, {13.249, 52.403}, {13.244, 52.419}, {13.225, 52.419}, {13.198, 52.414},
    {13.162, 52.402}, {13.162, 52.398}, {13.174, 52.399}, {13.175, 52.395}, {13.170, 52.393},
    {13.158, 52.392}, {13.142, 52.395}, {13.134, 52.391}, {13.136, 52.386}, {13.131, 52.385},
    {13.124, 52.390}, {13.133, 52.396}, {13.123, 52.395}, {13.104, 52.408}, {13.092, 52.409},
};

const provider_t provider_de_be = {
    .id = "de-be",
    .country = "Germany (Berlin)",
    .rev = 2,
    .epsg = 25833, // ETRS89 / UTM 33N; heights in DHHN2016
    .outline = k_outline,
    .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),
    .tiles = {.find = driver_archive_tile_index,
              .label = "Berlin LiDAR",
              .indexes = k_indexes,
              .n_indexes = sizeof(k_indexes) / sizeof(k_indexes[0]),
              .file_property = "fname"},
    .ortho_rgb = {.fetch = driver_wms_jpeg,
                  .label = "Berlin orthophoto WMS",
                  .url = GDI "services/wms/truedop_2025_sommer",
                  .layer = "truedop_2025_sommer_rgb"},
    .ortho_nir = {.fetch = driver_wms_jpeg,
                  .label = "Berlin infrared orthophoto WMS",
                  .url = GDI "services/wms/truedop_2025_sommer",
                  .layer = "truedop_2025_sommer_cir"},
    .terrain = {.fetch = driver_xyz_tiles,
                .label = "Berlin terrain model",
                .url = GDI "data/dgm1/atom/DGM1_{x}_{y}.zip",
                .tile_m = 2000,
                .cell_m = 1,
                .fill_holes = true},
    .buildings = {.fetch = driver_wfs_geojson,
                  .label = "Berlin ALKIS buildings",
                  .url = GDI "services/wfs/alkis_gebaeude",
                  .layer = "alkis_gebaeude:gebaeude",
                  .drop = k_not_a_roof},
    .parcels = {.fetch = driver_wfs_geojson,
                .label = "Berlin ALKIS parcels",
                .url = GDI "services/wfs/alkis_flurstuecke",
                .layer = "alkis_flurstuecke:flurstuecke"},
    .class_map = k_classes,
    .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),
    .noise_class = 7, // up to 70 m above and 120 m below the ground
    .credits = k_credits,
    .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),
};
