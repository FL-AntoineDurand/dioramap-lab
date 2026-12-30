// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// United States, without Alaska and Hawaii: laser surveys of the USGS 3D
// Elevation Program, photographs of the National Agriculture Imagery Program,
// building outlines of USA Structures. The first two are in the public domain,
// the third is CC BY 4.0. There is no national map of parcels.
//
// The country spans ten UTM zones, and a scene needs a metric projection of its
// own zone. So there is one descriptor per zone, all alike but for the CRS.

#include "drivers.h"

// Microsoft's copy of the photographs: the image service of the USGS holds the
// same ones, but took 12 to 60 s for a picture, when it answered.
#define NAIP                                                                                       \
    .fetch = driver_stac_image, .url = "https://planetarycomputer.microsoft.com/api",              \
    .collection = "naip", .max_px = 2048

static const provider_credit_t k_credits[] = {
    {"USGS 3D Elevation Program", "https://www.usgs.gov/3d-elevation-program"},
    {"USDA NAIP orthophoto", "https://naip-usdaonline.hub.arcgis.com/"},
    {"USA Structures (FEMA, ORNL)", "https://gis-fema.hub.arcgis.com/pages/usa-structures"},
};

// Surveys number what stands above the ground in different ways: most leave it
// unclassified (1), some call every tall object high vegetation (5), buildings
// included. The roof chain drops planes that are mostly vegetation, so all of it
// becomes 1. Class 20 is ground left out of the terrain model near breaklines.
static const provider_class_map_t k_classes[] = {{3, 1}, {4, 1}, {5, 1}, {20, 2}};

// Border by hand, to about 20 km at the coasts, closer along rivers. Facing New
// Brunswick it runs past the border: the outline of that province is exact, and comes first.
static const double k_outline[][2] = {
    {-124.80, 48.50}, {-123.70, 48.25}, {-123.20, 48.30}, {-123.25, 48.70}, {-123.00, 48.83},
    {-123.32, 49.00}, {-95.15, 49.00},  {-95.15, 49.40},  {-94.60, 48.72},  {-94.25, 48.66},
    {-93.80, 48.53},  {-93.46, 48.59},  {-93.40, 48.607}, {-93.00, 48.62},  {-91.50, 48.07},
    {-89.50, 48.00},  {-88.40, 48.30},  {-84.90, 46.80},  {-84.55, 46.48},  {-84.10, 46.35},
    {-83.60, 46.10},  {-83.50, 45.80},  {-82.50, 45.30},  {-82.40, 43.00},  {-82.50, 42.60},
    {-82.90, 42.35},  {-83.08, 42.31},  {-83.13, 42.00},  {-82.60, 41.68},  {-81.25, 42.20},
    {-79.77, 42.55},  {-78.93, 42.83},  {-78.91, 42.95},  {-79.06, 43.10},  {-79.05, 43.27},
    {-79.20, 43.45},  {-78.70, 43.63},  {-76.80, 43.63},  {-76.40, 44.10},  {-75.80, 44.42},
    {-74.70, 45.00},  {-71.50, 45.01},  {-71.30, 45.30},  {-70.85, 45.25},  {-70.40, 45.75},
    {-70.25, 45.95},  {-70.30, 46.20},  {-70.00, 46.70},  {-69.23, 47.46},  {-68.90, 47.20},
    {-68.30, 47.40},  {-67.70, 47.10},  {-67.70, 45.72},  {-67.40, 45.64},  {-67.36, 45.25},
    {-67.10, 45.30},  {-66.93, 45.00},  {-66.93, 44.85},  {-66.90, 44.60},  {-67.50, 43.80},
    {-69.50, 41.00},  {-73.50, 40.20},  {-74.80, 38.50},  {-75.00, 35.00},  {-78.50, 33.20},
    {-80.50, 31.00},  {-79.70, 27.00},  {-79.90, 25.00},  {-82.00, 24.30},  {-83.50, 24.40},
    {-83.50, 29.00},  {-89.00, 28.70},  {-94.00, 29.00},  {-96.90, 27.40},  {-97.00, 25.95},
    {-97.40, 25.84},  {-98.20, 26.05},  {-99.10, 26.40},  {-99.50, 27.50},  {-100.30, 28.30},
    {-100.66, 29.10}, {-101.40, 29.77}, {-102.30, 29.88}, {-102.70, 29.70}, {-103.15, 28.97},
    {-104.40, 29.56}, {-104.90, 30.60}, {-106.40, 31.74}, {-106.53, 31.78}, {-108.20, 31.78},
    {-108.20, 31.33}, {-111.07, 31.33}, {-114.80, 32.50}, {-114.72, 32.72}, {-117.13, 32.53},
    {-118.50, 32.60}, {-121.00, 34.30}, {-122.90, 37.00}, {-124.60, 40.30}, {-125.00, 43.00},
    {-125.00, 48.40},
};

#define US_ZONE(zone)                                                                              \
    const provider_t provider_us_3dep_##zone = {                                                   \
        .id = "us-3dep-" #zone,                                                                    \
        .country = "United States",                                                                \
        .rev = 1,                                                                                  \
        .epsg = 32600 + (zone), /* WGS 84 / UTM north; heights in NAVD88 */                        \
        .outline = k_outline,                                                                      \
        .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),                                     \
        .lon_range = {(zone) * 6 - 186, (zone) * 6 - 180},                                         \
        .tiles = {.find = driver_ept_index,                                                        \
                  .label = "USGS 3DEP",                                                            \
                  .url = "https://raw.githubusercontent.com/hobu/usgs-lidar/master/boundaries/"    \
                         "resources.geojson"}, /* One picture with four bands: red, green, blue,   \
                                                  near infrared. */                                \
        .ortho_rgb = {NAIP, .label = "NAIP orthophoto", .layer = "1,2,3"},                         \
        .ortho_nir = {NAIP, .label = "NAIP infrared orthophoto", .layer = "4,1,2"},                \
        .terrain = {.fetch = driver_lidar_ground,                                                  \
                    .label = "USGS 3DEP ground",                                                   \
                    .ground = {2, 9, 20},                                                          \
                    .fill_holes = true},                                                           \
        .buildings = {.fetch = driver_arcgis_features,                                             \
                      .label = "USA Structures",                                                   \
                      .url = "https://services2.arcgis.com/FiaPA4ga0iQKduv3/ArcGIS/rest/services/" \
                             "USA_Structures_View/FeatureServer/0",                                \
                      .layer = "BUILD_ID,OCC_CLS,HEIGHT"},                                         \
        .class_map = k_classes,                                                                    \
        .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),                                   \
        .noise_class = 7,                                                                          \
        .credits = k_credits,                                                                      \
        .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),                                     \
    }

US_ZONE(10);
US_ZONE(11);
US_ZONE(12);
US_ZONE(13);
US_ZONE(14);
US_ZONE(15);
US_ZONE(16);
US_ZONE(17);
US_ZONE(18);
US_ZONE(19);
