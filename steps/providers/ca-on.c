// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Ontario, Canada: laser surveys gathered by Natural Resources Canada (CanElevation),
// photographs in four bands of the province. Both under an Open Government Licence.
// The terrain comes from the laser points. There are no outlines of buildings and no
// parcels: models of buildings are made from the laser points of class 6, where a survey
// has them.
//
// The province spans four UTM zones, and a scene needs the projection its laser
// tiles are in. The files of Ottawa are named after the local grid, MTM zone 9.
//
// tools/providers/ca-surveys.py writes the tables of surveys.

#include "drivers.h"

static const provider_credit_t k_credits[] = {
    {"Natural Resources Canada, CanElevation, OGL-Canada",
     "https://open.canada.ca/data/en/dataset/7069387e-9986-4297-9f55-0288e9676947"},
    {"King's Printer for Ontario, OGL-Ontario",
     "https://data.ontario.ca/dataset/open-ontario-imagery"},
};

// Some surveys keep the surface of roads (11), or ground near breaklines (20), apart
// from the ground.
static const provider_class_map_t k_classes[] = {{11, 2}, {20, 2}};

// Border by hand. Along the United States, which come first in the registry, and in
// the lakes it only has to stay outside the province.
static const double k_ontario[][2] = {
    {-95.16, 49.30},  {-95.16, 52.84},  {-88.99, 56.90},  {-82.20, 55.40},  {-79.50, 51.60},
    {-79.52, 47.55},  {-79.45, 47.10},  {-78.70, 46.33},  {-77.70, 46.20},  {-77.30, 46.03},
    {-76.90, 45.91},  {-76.75, 45.70},  {-76.65, 45.55},  {-76.35, 45.50},  {-76.08, 45.53},
    {-75.97, 45.50},  {-75.91, 45.46},  {-75.86, 45.405}, {-75.76, 45.415}, {-75.725, 45.425},
    {-75.70, 45.445}, {-75.66, 45.462}, {-75.53, 45.492}, {-75.40, 45.53},  {-75.30, 45.56},
    {-75.00, 45.61},  {-74.65, 45.65},  {-74.38, 45.57},  {-74.45, 45.30},  {-74.35, 45.20},
    {-74.70, 44.98},  {-75.30, 44.70},  {-76.30, 44.10},  {-76.50, 43.90},  {-78.70, 43.50},
    {-79.00, 43.20},  {-78.85, 42.85},  {-80.50, 42.30},  {-82.40, 41.60},  {-83.15, 41.90},
    {-83.15, 42.30},  {-82.42, 42.90},  {-82.42, 43.10},  {-82.30, 45.20},  {-83.60, 45.90},
    {-84.20, 46.42},  {-84.40, 46.497}, {-84.60, 46.46},  {-84.90, 46.95},  {-88.30, 48.20},
    {-89.60, 47.98},  {-91.50, 48.00},  {-93.00, 48.45},  {-93.80, 48.45},  {-94.70, 48.65},
};

// ---------------------------------------------------------------------------
// Laser surveys, newest first
// ---------------------------------------------------------------------------

#define NAMED_IN(epsg_code, id, names, w, s, e, n)                                                 \
    {                                                                                              \
        .edition = id,                                                                             \
        .url = "https://canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com/"            \
               "pointclouds_nuagespoints/" id "/",                                                 \
        .bounds = {w, s, e, n}, .name = names, .name_epsg = epsg_code                              \
    }
#define SURVEY(...) NAMED_IN(0, __VA_ARGS__)

// clang-format off
static const provider_tile_index_t k_zone_15[] = {
    SURVEY("ON/Kenora_2025", "1km15{x4}{y5}", 378000, 5503000, 404000, 5533000),
    SURVEY("ON/Rainy_River_2025", "1km15{x4}{y5}", 374000, 5373000, 477000, 5444000),
    SURVEY("ON/Atikokan_2024", "1km15{x4}{y5}", 587000, 5391000, 623000, 5416000),
    SURVEY("ON/Dryden_2024", "1km15{x4}{y5}", 465000, 5491000, 543000, 5540000),
    SURVEY("ON/Ignace_2024", "1km15{x4}{y5}", 591000, 5468000, 601000, 5479000),
    SURVEY("ON/SiouxLookout_2024", "1km15{x4}{y5}", 533000, 5535000, 592000, 5577000),
};
static const provider_tile_index_t k_zone_16[] = {
    SURVEY("ON/Sault_SteMarie_UTM16_2024", "1km16{x4}{y5}", 667000, 5111000, 732000, 5220000),
    SURVEY("ON/ThunderBay_UTM16_2024", "1km16{x4}{y5}", 266000, 5319000, 392000, 5414000),
};
static const provider_tile_index_t k_zone_17[] = {
    SURVEY("ON/Central_East_2025", "1km17{x4}{y5}", 653000, 4854000, 769000, 4944000),
    SURVEY("ON/Lower_Thames_2025", "1km17{x4}{y5}", 368000, 4658000, 482000, 4757000),
    SURVEY("ON/Northeastern_Ontario_2025", "1km17{x4}{y5}", 494000, 5202000, 612000, 5428000),
    SURVEY("ON/Parry_Sound_2025", "1km17{x4}{y5}", 553000, 5006000, 582000, 5029000),
    SURVEY("ON/Upper_Thames_Grand_River_2025", "1km17{x4}{y5}", 475000, 4741000, 597000, 4898000),
    SURVEY("ON/Chapleau_2024", "1km17{x4}{y5}", 298000, 5280000, 330000, 5315000),
    SURVEY("ON/Manitoulin_2024", "1km17{x4}{y5}", 305000, 5026000, 480000, 5109000),
    SURVEY("ON/NE_Ontario_2024", "1km17{x4}{y5}", 581000, 5202000, 595000, 5269000),
    SURVEY("ON/Sault_SteMarie_UTM17_2024", "1km17{x4}{y5}", 268000, 5105000, 348000, 5206000),
    SURVEY("ON/Sudbury_UTM17_2024", "1km17{x4}{y5}", 436000, 5122000, 490000, 5128000),
    SURVEY("ON/Timmins_UTM17_2024", "1km17{x4}{y5}", 446000, 5346000, 514000, 5396000),
    SURVEY("ON/Huron_GeorgianBay_spring_2023", "1km17{x4}{y5}", 477000, 4868000, 607000, 4980000),
    SURVEY("ON/KawarthaLakes_spring_2023", "1km17{x4}{y5}", 641000, 4877000, 706000, 4973000),
    SURVEY("ON/ON_Bruce_Peninsula_UTM17_2023", "1km17{x4}{y5}", 438000, 4966000, 494000, 5022000),
    SURVEY("ON/ON_Muskoka_UTM17_2023", "1km17{x4}{y5}", 604000, 4957000, 693000, 5045000),
    SURVEY("ON/ON_Sault_Ste_Marie_UTM17_2023", "1km17{x4}{y5}", 340000, 5096000, 438000, 5156000),
    SURVEY("ON/ON_Sudbury_UTM17_2023", "1km17{x4}{y5}", 436000, 5115000, 535000, 5193000),
    SURVEY("TRCA/GTA_2023", "ON_TRCA2023_20230511_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 568000, 4791000, 664000, 4918000),
    SURVEY("ON/Georgian_Bay_2022", "1km17{x4}{y5}", 544000, 4864000, 646000, 4980000),
    SURVEY("ON/Lake_Huron_2022", "1km17{x4}{y5}", 439000, 4817000, 551000, 4969000),
    SURVEY("ON/Lake_Simcoe_OMAFRA_2022", "1km17{x4}{y5}", 598000, 4877000, 666000, 4952000),
    SURVEY("ON/Sarnia_Lake_Huron_OMAFRA_2022", "1km17{x4}{y5}", 382000, 4746000, 488000, 4833000),
    SURVEY("NRCAN/Hamilton_Niagara_2021_2", "ON_Niagara_20210525_NAD83CSRS_UTM17N_1km_E{x3}_N{y4}", 565000, 4743000, 671000, 4812000),
    SURVEY("ON/ON_Huron_Shores_UTM17_2021", "1km17{x4}{y5}", 295000, 5116000, 341000, 5137000),
    SURVEY("ON/ON_Muskoka_UTM17_2021", "1km17{x4}{y5}", 569000, 4956000, 662000, 5017000),
    SURVEY("NRCAN/Lake_Nipissing_2020_2", "ON_LAKE_NIPISSING_20190619_NAD83CSRS_UTMZ17_1KM_E{x4}_N{y5}", 492000, 5083000, 686000, 5158000),
    SURVEY("NRCAN/York_2019", "ON_York2019_20190###_NAD83CSRS_UTM17_1km_E{x4}_N{y5}", 578000, 4827000, 663000, 4880000),
    SURVEY("ON/Haliburton_2019", "1km17{x4}{y5}", 669000, 4956000, 722000, 5016000),
    SURVEY("ON/Lake_Simcoe_2019", "1km17{x4}{y5}", 597000, 4866000, 648000, 4914000),
    SURVEY("NRCAN/HALTON", "ON_Halton_20180###_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 569000, 4791000, 612000, 4832000),
    SURVEY("ON/Lake_Erie_2018", "1km17{x4}{y5}", 477000, 4769000, 579000, 4863000),
    SURVEY("ON/ON_Muskoka_UTM17_2018", "1km17{x4}{y5}", 593000, 4958000, 669000, 5044000),
    SURVEY("NRCAN/MILTON", "ON_Milton_201#####_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 562000, 4828000, 587000, 4860000),
    SURVEY("ON/2017-LakeErie", "1km17{x4}{y5}", 323000, 4615000, 579000, 4812000),
    SURVEY("ON/Lake_Erie_Fall_2017", "1km17{x4}{y5}", 479000, 4721000, 623000, 4898000),
    SURVEY("NRCAN/PEEL", "ON_Peel_2016050#_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 566000, 4832000, 594000, 4869000),
    SURVEY("ON/2016-17-Peterborough", "1km17{x4}{y5}", 670000, 4859000, 769000, 4978000),
    SURVEY("NRCAN/BRAMPTON", "ON_Brampton_20151108_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 589000, 4832000, 602000, 4845000),
    SURVEY("NRCAN/GTA2015", "ON_GTA2015_201504##_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 578000, 4811000, 664000, 4873000),
    SURVEY("NRCAN/GTA2014", "ON_GTA2014_20140###_NAD83CSRS_UTMZ17_1km_E{x4}_N{y5}", 584000, 4839000, 657000, 4880000),
};
static const provider_tile_index_t k_zone_18[] = {
    SURVEY("ON/Cataraqui_2024", "1km18{x4}{y5}", 385000, 4920000, 421000, 4948000),
    SURVEY("NRCAN/FHIMP_PICAI_Quinte_Belleville_UTM18_2022", "ON_Belleville_20221024_NAD83CSRS_UTM18_1km_E{x4}_N{y5}", 250000, 4856000, 363000, 4998000),
    SURVEY("SNCA/Eastern_Ontario_2022", "1km18{x4}{y5}", 333000, 4879000, 546000, 5032000),
    SURVEY("SNCA/Eastern_Ontario_Part1_2021", "1km18{x4}{y5}", 313000, 4883000, 450000, 5027000),
    SURVEY("SNCA/Eastern_Ontario_Part2_2021", "1km18{x4}{y5}", 466000, 4983000, 552000, 5050000),
    SURVEY("NRCAN/Riviere_Outaouais_2020", "QC_Outaouais_NAD83SCRS_20200522_UTMZ18_1km_E{x4}_N{y5}", 297000, 4985000, 458000, 5089000),
    NAMED_IN(2951, "VILLE_OTTAWA/Ottawa_Gatineau_2020", "{x3}{y4}", 391000, 4977000, 482000, 5062000),
    SURVEY("NRCAN/Riviere_Outaouais_2019", "qc_outaouais_nad83scrs_20191025_utmz18_1km_e{x4}_n{y5}", 296000, 4983000, 549000, 5100000),
    SURVEY("NRCAN/Riviere_Outaouais_2019", "QC_Outaouais_NAD83SCRS_20200522_UTMZ18_1km_E{x4}_N{y5}", 377000, 5053000, 458000, 5065000),
    NAMED_IN(2951, "VILLE_OTTAWA/Ottawa_Gatineau_2019", "{x3}{y4}", 391000, 4977000, 482000, 5062000),
};
// clang-format on

// ---------------------------------------------------------------------------
// Photographs: one service for each five years, together the whole province
// ---------------------------------------------------------------------------

#define IMAGERY(years, north)                                                                      \
    {                                                                                              \
        .url = "https://ws.geoservices.lrc.gov.on.ca/arcgis5/rest/services/AerialImagery/"         \
               "GEO_Imagery_Data_Service_" years "/ImageServer",                                   \
        .bounds = {                                                                                \
            0,                                                                                     \
            4600000,                                                                               \
            1000000,                                                                               \
            north                                                                                  \
        }                                                                                          \
    }

static const provider_survey_t k_photos[] = {
    IMAGERY("2023to2027", 5135000), // the south only, and nothing west of 84 W
    IMAGERY("2018to2022", 6400000),
    IMAGERY("2013to2017", 6400000),
};

#define PHOTOS(first)                                                                              \
    .fetch = driver_arcgis_image, .surveys = k_photos + (first),                                   \
    .n_surveys = sizeof(k_photos) / sizeof(k_photos[0]) - (first), .max_px = 4096

#define ONTARIO(name, epsg_code, west, east, photos, table)                                        \
    const provider_t provider_ca_on_##name = {                                                     \
        .id = "ca-on-" #name,                                                                      \
        .country = "Canada",                                                                       \
        .rev = 1,                                                                                  \
        .epsg = epsg_code, /* NAD83(CSRS); heights in CGVD2013 or CGVD28 */                        \
        .outline = k_ontario,                                                                      \
        .n_outline = sizeof(k_ontario) / sizeof(k_ontario[0]),                                     \
        .lon_range = {west, east},                                                                 \
        .tiles = {.find = driver_s3_tiles,                                                         \
                  .label = "CanElevation LiDAR",                                                   \
                  .indexes = table,                                                                \
                  .n_indexes = sizeof(table) / sizeof(table[0]),                                   \
                  .tile_m = 1000},                                                                 \
        .ortho_rgb = {PHOTOS(photos), .label = "Ontario aerial photographs", .layer = "1,2,3"},    \
        .ortho_nir = {PHOTOS(photos), .label = "Ontario infrared photographs", .layer = "4,1,2"},  \
        .terrain = {.fetch = driver_lidar_ground,                                                  \
                    .label = "CanElevation ground",                                                \
                    .ground = {2, 9, 11},                                                          \
                    .fill_holes = true},                                                           \
        .class_map = k_classes,                                                                    \
        .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),                                   \
        .noise_class = 7,                                                                          \
        .credits = k_credits,                                                                      \
        .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),                                     \
    }

// Limits as the surveys draw them, up to 30 km from those of the zones.
ONTARIO(15, 3159, -96, -90.2, 1, k_zone_15); // UTM
ONTARIO(16, 3160, -90.2, -84, 1, k_zone_16);
ONTARIO(17, 2958, -84, -77.6, 0, k_zone_17);
ONTARIO(18, 2959, -77.6, -74, 0, k_zone_18);
