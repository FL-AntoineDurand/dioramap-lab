// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// New Brunswick, Canada: laser surveys, colour photographs, building outlines and
// parcels of the province (GeoNB), all in its own grid. The greenness of the photographs
// stands in for infrared.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "drivers.h"

#define GEONB "https://geonb.snb.ca/arcgis/rest/services/"

static const provider_credit_t k_credits[] = {
    {"GeoNB, Service New Brunswick, OGL-New Brunswick",
     "https://open.canada.ca/data/en/dataset/3b2d289f-ac63-a822-c5d6-4e7ddd0e875a"},
};

static const provider_class_map_t k_classes[] = {{8, 2}, {11, 2}, {20, 2}};

// The land border from the counties of the province, to about 400 m: there are towns on
// both sides of its rivers. The sea by hand.
static const double k_outline[][2] = {
    {-67.147, 45.212}, {-67.147, 45.211}, {-67.156, 45.211}, {-67.144, 45.194}, {-67.148, 45.178},
    {-67.157, 45.188}, {-67.165, 45.216}, {-67.191, 45.234}, {-67.188, 45.222}, {-67.197, 45.214},
    {-67.185, 45.21},  {-67.181, 45.19},  {-67.192, 45.19},  {-67.201, 45.187}, {-67.162, 45.176},
    {-67.161, 45.169}, {-67.206, 45.173}, {-67.225, 45.165}, {-67.234, 45.172}, {-67.228, 45.174},
    {-67.241, 45.174}, {-67.259, 45.192}, {-67.286, 45.193}, {-67.292, 45.185}, {-67.291, 45.171},
    {-67.303, 45.161}, {-67.294, 45.154}, {-67.296, 45.148}, {-67.32, 45.142},  {-67.321, 45.131},
    {-67.341, 45.125}, {-67.381, 45.152}, {-67.405, 45.16},  {-67.401, 45.178}, {-67.429, 45.193},
    {-67.437, 45.223}, {-67.464, 45.245}, {-67.476, 45.275}, {-67.49, 45.282},  {-67.485, 45.291},
    {-67.476, 45.289}, {-67.46, 45.3},    {-67.452, 45.318}, {-67.457, 45.325}, {-67.429, 45.344},
    {-67.425, 45.357}, {-67.435, 45.365}, {-67.419, 45.377}, {-67.461, 45.422}, {-67.473, 45.423},
    {-67.48, 45.441},  {-67.476, 45.443}, {-67.485, 45.453}, {-67.482, 45.459}, {-67.504, 45.487},
    {-67.49, 45.489},  {-67.485, 45.496}, {-67.464, 45.497}, {-67.471, 45.501}, {-67.464, 45.508},
    {-67.452, 45.499}, {-67.45, 45.51},   {-67.416, 45.501}, {-67.435, 45.528}, {-67.432, 45.54},
    {-67.425, 45.54},  {-67.421, 45.55},  {-67.429, 45.568}, {-67.423, 45.572}, {-67.425, 45.578},
    {-67.457, 45.604}, {-67.493, 45.601}, {-67.488, 45.596}, {-67.499, 45.587}, {-67.608, 45.606},
    {-67.639, 45.625}, {-67.646, 45.613}, {-67.675, 45.631}, {-67.71, 45.681},  {-67.718, 45.679},
    {-67.735, 45.689}, {-67.718, 45.668}, {-67.727, 45.663}, {-67.744, 45.673}, {-67.754, 45.668},
    {-67.769, 45.678}, {-67.804, 45.678}, {-67.818, 45.694}, {-67.803, 45.696}, {-67.81, 45.729},
    {-67.782, 45.731}, {-67.793, 45.751}, {-67.806, 45.755}, {-67.806, 45.794}, {-67.781, 45.818},
    {-67.755, 45.823}, {-67.797, 45.86},  {-67.796, 45.865}, {-67.805, 45.869}, {-67.804, 45.882},
    {-67.786, 45.895}, {-67.768, 45.898}, {-67.765, 45.91},  {-67.751, 45.917}, {-67.778, 45.934},
    {-67.781, 45.944}, {-67.79, 47.068},  {-67.883, 47.104}, {-67.891, 47.127}, {-67.91, 47.147},
    {-67.929, 47.156}, {-67.951, 47.183}, {-67.957, 47.2},   {-67.99, 47.21},   {-68.02, 47.239},
    {-68.074, 47.259}, {-68.082, 47.271}, {-68.136, 47.296}, {-68.152, 47.31},  {-68.155, 47.325},
    {-68.215, 47.34},  {-68.234, 47.355}, {-68.265, 47.352}, {-68.285, 47.36},  {-68.363, 47.355},
    {-68.378, 47.344}, {-68.385, 47.324}, {-68.378, 47.287}, {-68.449, 47.282}, {-68.475, 47.297},
    {-68.517, 47.296}, {-68.55, 47.282},  {-68.58, 47.287},  {-68.598, 47.27},  {-68.594, 47.259},
    {-68.618, 47.243}, {-68.66, 47.236},  {-68.687, 47.244}, {-68.706, 47.238}, {-68.717, 47.241},
    {-68.764, 47.222}, {-68.811, 47.215}, {-68.857, 47.19},  {-68.9, 47.178},   {-68.941, 47.206},
    {-68.961, 47.206}, {-68.98, 47.22},   {-69.041, 47.245}, {-69.051, 47.256}, {-69.047, 47.272},
    {-69.053, 47.298}, {-68.799, 47.349}, {-68.57, 47.427},  {-68.386, 47.551}, {-68.383, 47.917},
    {-68.123, 47.917}, {-68.123, 47.999}, {-67.598, 47.999}, {-67.611, 47.99},  {-67.613, 47.979},
    {-67.596, 47.97},  {-67.608, 47.961}, {-67.602, 47.953}, {-67.608, 47.949}, {-67.608, 47.937},
    {-67.596, 47.932}, {-67.594, 47.925}, {-67.582, 47.928}, {-67.512, 47.914}, {-67.438, 47.88},
    {-67.393, 47.868}, {-67.394, 47.86},  {-67.38, 47.857},  {-67.39, 47.85},   {-67.374, 47.844},
    {-67.357, 47.848}, {-67.364, 47.857}, {-67.352, 47.874}, {-67.343, 47.868}, {-67.337, 47.872},
    {-67.338, 47.887}, {-67.348, 47.896}, {-67.303, 47.886}, {-67.294, 47.889}, {-67.298, 47.899},
    {-67.29, 47.899},  {-67.245, 47.882}, {-67.228, 47.887}, {-67.208, 47.876}, {-67.175, 47.883},
    {-67.168, 47.897}, {-67.141, 47.893}, {-67.133, 47.899}, {-67.133, 47.915}, {-67.105, 47.914},
    {-67.072, 47.922}, {-67.059, 47.936}, {-66.981, 47.894}, {-66.956, 47.892}, {-66.944, 47.903},
    {-66.97, 47.914},  {-66.964, 47.943}, {-66.946, 47.957}, {-66.942, 47.971}, {-66.918, 47.985},
    {-66.84, 48.002},  {-66.802, 47.995}, {-66.798, 47.987}, {-66.746, 47.984}, {-66.74, 47.994},
    {-66.714, 47.995}, {-66.665, 48.013}, {-66.655, 48.006}, {-66.657, 48.002}, {-66.634, 48.004},
    {-66.54, 48.028},  {-66.489, 48.047}, {-66.468, 48.063}, {-66.36, 48.072},  {-66.3, 48.09},
    {-66.06, 48},      {-65.81, 47.98},   {-65.61, 47.75},   {-65.16, 47.9},    {-64.75, 47.9},
    {-64.55, 48.1},    {-64.35, 48.05},   {-64.4, 47.8},     {-64.7, 47.6},     {-64.8, 47.25},
    {-64.65, 46.95},   {-64.55, 46.5},    {-64.44, 46.29},   {-63.75, 46.22},   {-63.7, 46.09},
    {-63.79, 46.03},   {-63.99, 46},      {-64.03, 45.93},   {-64.13, 45.93},   {-64.25, 45.79},
    {-64.33, 45.81},   {-64.47, 45.68},   {-64.64, 45.64},   {-64.86, 45.55},   {-65.41, 45.33},
    {-65.91, 45.1},    {-66.45, 44.99},   {-66.6, 44.95},    {-66.6, 44.45},    {-67, 44.45},
    {-66.96, 44.8},    {-66.978, 44.86},  {-66.972, 44.91},  {-67.008, 44.95},  {-67.03, 45.03},
    {-67.037, 45.07},  {-67.047, 45.068}, {-67.07, 45.079},  {-67.083, 45.077}, {-67.081, 45.085},
    {-67.098, 45.1},   {-67.104, 45.123}, {-67.117, 45.126}, {-67.122, 45.137}, {-67.131, 45.14},
    {-67.141, 45.159}, {-67.14, 45.173},  {-67.145, 45.176}, {-67.138, 45.201},
};

// Newest first. Older ones (2011 to 2015, 1 point per m2, heights in CGVD28) are left out.
#define SURVEY(year, layer, field, w, s, e, n)                                                     \
    {                                                                                              \
        .edition = "GeoNB " #year, .url = GEONB "GeoNB_SNB_LidarIndex/MapServer/" #layer,          \
        .name = field, .bounds = {                                                                 \
            w,                                                                                     \
            s,                                                                                     \
            e,                                                                                     \
            n                                                                                      \
        }                                                                                          \
    }
static const provider_tile_index_t k_laser[] = {
    SURVEY(2025, 12, "File_URL", 2493000, 7338000, 2712000, 7475000),
    SURVEY(2024, 11, "File_URL", 2445000, 7433000, 2586000, 7551000),
    SURVEY(2018, 1, "FILE_URL", 2306000, 7275000, 2653000, 7673000),
    SURVEY(2017, 2, "FILE_URL", 2310000, 7343000, 2712000, 7669000),
    SURVEY(2016, 3, "FILE_URL", 2439000, 7433000, 2632000, 7677000),
    SURVEY(2015, 4, "FILE_URL", 2445000, 7433000, 2586000, 7551000),
};

// ---------------------------------------------------------------------------
// Terrain: files of 10 km by 10 km, each in the folder of the survey it was made from.
// tools/providers/ca-nb-terrain.py writes the two tables.
// ---------------------------------------------------------------------------

enum { SHEET_M = 10000, WEST = 2300000, NORTH = 7680000 };
// clang-format off
static const char* const k_folders[] = {
    "2017/dem/geotiff/nb_2017_dem_",
    "2018/dem/aoi1/nb_2018_dem_",
    "2016/dem/geotiff/nb_2016_dem_",
    "2015/dem/geotiff/nb_2015_dem_",
    "20172018/dem/geotiff/nb_2017_2018_dem_",
    "20162017/dem/geotiff/nb_2016_2017_dem_",
    "2018/dem/aoi2/nb_2018_dem_",
    "20152018/dem/geotiff/nb_2015_2018_dem_",
    "20152016/dem/geotiff/nb_2015_2016_dem_",
    "2018/dem/aoi5_13/nb_2018_dem_",
    "2018/dem/aoi4/nb_2018_dem_",
    "20152017/dem/geotiff/nb_2015_2017_dem_",
    "2018/dem/aoi3/nb_2018_dem_",
    "20162018/dem/geotiff/nb_2016_2018_dem_",
    "2015_17_18/dem/geotiff/nb_2015_17_18_dem_",
    "2018/dem/aoi6/nb_2018_dem_",
    "2015_16_18/dem/geotiff/nb_2015_16_18_dem_",
    "2016_17_18/dem/geotiff/nb_2016_17_18_dem_",
};
static const char* const k_sheets[] = {
    "..................ccccc...........g.......",
    ".......aaaaa...ffcccccc...........gg......",
    ".....aaaaaaaaafffccccccccc.......ggg......",
    ".....aaaaaaaaaffffffcccccc..ggggggg.......",
    ".....aaaaaaaaaffffffccccccngggggggg.......",
    ".....aaaeeeaaaffffffccfffcggggggg.........",
    "....aaaaemeeeafcccccccccfcggggggg.........",
    "...aaaaaeemmeefffcccccccccggggnnn.........",
    "ppeeaaaaaemmeaaaafccccccccccccccc.........",
    "peeaaa.aaeemeaaaafccccccccccccccc.........",
    ".aa.....aeeeeeaaafcccccccccccccc..........",
    ".........aaeeeaaafcccccccccccccccc........",
    "..........aeeaaaarfiiiiccccccccccc........",
    "..........aaaaaaeehdddiccccccffff.........",
    "..........aaaaeeekhdddiccccccfaaa.........",
    "..........aaaaeeekkhddiccccccfaaaa........",
    "..........aaaaekkkkhddiiiiiicfaaaa........",
    "..........aaaaohkkkhhddddddicfaaaaa.......",
    "..........aaaalhhkhhdddddddicfaaaaa.......",
    "..........aaaaliqhhdiddddddilaaaaaaa......",
    "..........aaaaldddddidddddddlaaaaaaaaaa...",
    "..........aaaaohhhddidddddddlaaaaaaaaaaaaa",
    "..........aaaaebbhddidddddhhoeeeeaaaaaaaaa",
    "..........aaaaebbhddiddddhhbbbbbeaaaaaaa..",
    ".........aaaaaebbhhhqhhhhbbbbbbbeaaaaa....",
    ".........aaaaaebbbbbbbbbbbbbbbbbeaaaaa....",
    ".........aaaaaeebbbbbbbbbbbbbbbbeaaa......",
    ".........aaaaaaebbbbbbbbbbbbbbbbeaa.......",
    "...........aaaaebbbbbbbbbbbbbbbbe.........",
    "............aaaebbbbbbbbbbbbbbb...........",
    "............aaaebbbbbbbbbbbbb.............",
    "............aaaebbbbbbbbbbbb..............",
    "............aaaebbbbbbbbbb................",
    ".............aaebbbbbbb...................",
    "...............bbbb.b.....................",
    "...............bb.b.......................",
    "................bj........................",
    ".................jj.......................",
    "................jjj.......................",
    "...............jjjj.......................",
    "...............j.j........................",
};
// clang-format on

static const provider_survey_t k_terrain[] = {
    {.url = "https://geonb.snb.ca/downloads2/elevation/",
     .bounds = {WEST, NORTH - SHEET_M*(double)(sizeof(k_sheets) / sizeof(k_sheets[0])),
                WEST + SHEET_M * 42.0, NORTH}},
};

static bool terrain_sheet(const provider_survey_t* survey, double x, double y, char* url,
                          size_t url_len, double bounds[4]) {
    // A point on the line between two sheets belongs to the one north or east of it.
    const int col = (int)floor((x - WEST) / SHEET_M), row = (int)ceil((NORTH - y) / SHEET_M) - 1;
    if (row < 0 || row >= (int)(sizeof(k_sheets) / sizeof(k_sheets[0])) || col < 0 ||
        col >= (int)strlen(k_sheets[row]) || k_sheets[row][col] == '.')
        return false;
    bounds[0] = WEST + col * SHEET_M;
    bounds[1] = NORTH - (row + 1) * SHEET_M;
    bounds[2] = bounds[0] + SHEET_M;
    bounds[3] = bounds[1] + SHEET_M;
    const int n = snprintf(url, url_len, "%s%s%.0f_%.0f.tif", survey->url,
                           k_folders[k_sheets[row][col] - 'a'], bounds[0], bounds[1]);
    return n > 0 && (size_t)n < url_len;
}

const provider_t provider_ca_nb = {
    .id = "ca-nb",
    .country = "Canada",
    .rev = 1,
    .epsg = 2953, // NAD83(CSRS) / New Brunswick Stereographic; heights in CGVD2013
    .outline = k_outline,
    .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),
    .tiles = {.find = driver_arcgis_tile_index,
              .label = "GeoNB LiDAR",
              .indexes = k_laser,
              .n_indexes = sizeof(k_laser) / sizeof(k_laser[0])},
    .ortho_rgb = {.fetch = driver_arcgis_map,
                  .label = "GeoNB aerial photographs",
                  .url = GEONB "GeoNB_Basemap_Imagery/MapServer",
                  .max_px = 4096},
    .ortho_nir = {.fetch = driver_greenness,
                  .label = "GeoNB greenness",
                  .red_channel = 1,
                  .leaf_green = 0.04},
    .terrain = {.fetch = driver_cog_terrain,
                .label = "GeoNB 1 m terrain model",
                .surveys = k_terrain,
                .n_surveys = sizeof(k_terrain) / sizeof(k_terrain[0]),
                .sheet = terrain_sheet,
                .fill_holes = true},
    .buildings = {.fetch = driver_arcgis_features,
                  .label = "GeoNB building outlines",
                  .url = GEONB "GeoNB_SNB_Buildings/MapServer/0",
                  .layer = "BuildingID"},
    .parcels = {.fetch = driver_arcgis_features,
                .label = "GeoNB parcels",
                .url = GEONB "GeoNB_SNB_Parcels/MapServer/0",
                .layer = "PID"},
    .class_map = k_classes,
    .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),
    .noise_class = 7,
    .credits = k_credits,
    .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),
};
