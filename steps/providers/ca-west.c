// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Cities of western Canada: Vancouver with Burnaby, Chilliwack, Edmonton, Red Deer and
// Winnipeg. Laser surveys gathered by Natural Resources Canada (CanElevation), colour
// photographs of the cities, copied as map tiles by the project Data for Canada. The
// terrain comes from the laser points, and the greenness of the photographs stands in
// for infrared. No outlines of buildings and no parcels.
//
// The cities publish their photographs as whole files of many gigabytes; the archives
// of Data for Canada can be read in pieces.

#include "drivers.h"

#define LASER_CREDIT                                                                               \
    {                                                                                              \
        "Natural Resources Canada, CanElevation, OGL-Canada",                                      \
            "https://open.canada.ca/data/en/dataset/7069387e-9986-4297-9f55-0288e9676947"          \
    }

static const provider_class_map_t k_classes[] = {{8, 2}, {11, 2}, {20, 2}};
// In the surveys of Alberta, vegetation is every tall object, buildings included. The
// roof chain drops planes that are mostly vegetation, so all of it becomes 1.
static const provider_class_map_t k_classes_alberta[] = {{3, 1}, {4, 1},  {5, 1},
                                                         {8, 2}, {11, 2}, {20, 2}};

// ---------------------------------------------------------------------------
// Territory: where there are photographs, to about 500 m
// ---------------------------------------------------------------------------

static const double k_vancouver[][2] = {
    {-123.107, 49.300}, {-122.882, 49.307}, {-122.882, 49.225}, {-122.899, 49.225},
    {-122.899, 49.210}, {-122.921, 49.210}, {-122.921, 49.196}, {-122.943, 49.196},
    {-122.943, 49.182}, {-122.964, 49.182}, {-122.964, 49.171}, {-123.008, 49.171},
    {-123.008, 49.182}, {-123.030, 49.182}, {-123.030, 49.192}, {-123.157, 49.192},
    {-123.157, 49.203}, {-123.212, 49.210}, {-123.212, 49.221}, {-123.234, 49.221},
    {-123.245, 49.239}, {-123.267, 49.239}, {-123.267, 49.282}, {-123.256, 49.282},
    {-123.256, 49.293}, {-123.217, 49.293}, {-123.217, 49.282}, {-123.157, 49.282},
    {-123.157, 49.293}, {-123.168, 49.293}, {-123.168, 49.318}, {-123.118, 49.318},
};
static const double k_chilliwack[][2] = {
    {-122.157, 49.034},
    {-122.151, 49.239},
    {-121.707, 49.232},
    {-121.712, 49.031},
};
static const double k_edmonton[][2] = {
    {-113.698, 53.334}, {-113.698, 53.390}, {-113.659, 53.390}, {-113.659, 53.400},
    {-113.698, 53.400}, {-113.698, 53.508}, {-113.719, 53.508}, {-113.719, 53.599},
    {-113.626, 53.612}, {-113.593, 53.638}, {-113.571, 53.638}, {-113.571, 53.651},
    {-113.445, 53.651}, {-113.445, 53.719}, {-113.291, 53.719}, {-113.291, 53.677},
    {-113.269, 53.677}, {-113.280, 53.635}, {-113.313, 53.635}, {-113.291, 53.632},
    {-113.291, 53.566}, {-113.351, 53.566}, {-113.351, 53.560}, {-113.373, 53.560},
    {-113.373, 53.547}, {-113.395, 53.547}, {-113.384, 53.544}, {-113.384, 53.524},
    {-113.340, 53.517}, {-113.340, 53.357}, {-113.401, 53.360}, {-113.401, 53.380},
    {-113.428, 53.380}, {-113.428, 53.367}, {-113.472, 53.360}, {-113.472, 53.393},
    {-113.500, 53.393}, {-113.511, 53.387}, {-113.511, 53.373}, {-113.522, 53.373},
    {-113.522, 53.360}, {-113.533, 53.360}, {-113.533, 53.341}, {-113.544, 53.334},
};
static const double k_red_deer[][2] = {
    {-113.945, 52.184},
    {-113.945, 52.359},
    {-113.698, 52.359},
    {-113.703, 52.184},
};
static const double k_winnipeg[][2] = {
    {-97.355, 49.810}, {-97.355, 49.842}, {-97.344, 49.842}, {-97.344, 49.873}, {-97.355, 49.873},
    {-97.355, 49.888}, {-97.350, 49.902}, {-97.333, 49.905}, {-97.333, 49.937}, {-97.240, 49.937},
    {-97.234, 49.979}, {-97.169, 49.983}, {-97.169, 50.001}, {-97.125, 50.001}, {-97.125, 49.987},
    {-97.097, 49.983}, {-97.064, 49.962}, {-97.042, 49.962}, {-97.037, 49.951}, {-97.015, 49.951},
    {-97.009, 49.937}, {-96.987, 49.937}, {-96.987, 49.919}, {-96.949, 49.912}, {-96.954, 49.877},
    {-96.971, 49.880}, {-96.971, 49.866}, {-97.020, 49.866}, {-97.020, 49.795}, {-97.031, 49.795},
    {-97.031, 49.771}, {-97.070, 49.760}, {-97.070, 49.746}, {-97.092, 49.746}, {-97.119, 49.728},
    {-97.158, 49.732}, {-97.174, 49.717}, {-97.196, 49.717}, {-97.196, 49.707}, {-97.229, 49.707},
    {-97.224, 49.803},
};

// ---------------------------------------------------------------------------
// Laser surveys, the preferred one first
// ---------------------------------------------------------------------------

#define SURVEY(id, names, names_epsg, side, on, w, s, e, n)                                        \
    {                                                                                              \
        .edition = id,                                                                             \
        .url = "https://canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com/"            \
               "pointclouds_nuagespoints/" id "/",                                                 \
        .bounds = {w, s, e, n}, .name = names, .name_epsg = names_epsg, .tile_m = side,            \
        .goes_on = on                                                                              \
    }

// clang-format off
static const provider_tile_index_t k_laser_vancouver[] = {
    SURVEY("BC/Lower_Mainland_2016", "bc_{bcgs}_", 4326, 0, false, 477000, 5426000, 622000, 5487000),
};
static const provider_tile_index_t k_laser_chilliwack[] = {
    SURVEY("NRCAN/FHIMP_PICAI_BC_South_West_UTM10_2023", "BC_SouthernBCSW_20230813_NAD83_CSRS_UTM10_1km_E{x4}_N{y5}", 0, 0, false, 518000, 5427000, 623000, 5616000),
    SURVEY("BC/Lower_Mainland_2016", "bc_{bcgs}_", 4326, 0, false, 477000, 5426000, 622000, 5487000),
};
static const provider_tile_index_t k_laser_edmonton[] = {
    // The middle of the city, then what is around it.
    SURVEY("AB/Edmonton", "pc_{nts}_", 4326, 0, false, 309000, 5894000, 387000, 5978000),
    SURVEY("NRCAN/Edmonton_2018", "AB_Edmonton2018_########_NAD83CSRS_UTMZ12_1km_E{x4}_N{y5}", 0, 0, true, 309000, 5894000, 387000, 5978000),
};
static const provider_tile_index_t k_laser_red_deer[] = {
    SURVEY("NRCAN/Red_Deer_2019", "AB_ExistingLiDAR2026_20190417_NAD83CSRS_UTMZ12_1Km_E{x4}_N{y5}", 0, 0, false, 300000, 5787000, 316000, 5805000),
    SURVEY("AB/Red_Deer", "pc_{nts}_", 4326, 0, false, 290000, 5770000, 330000, 5815000),
};
static const provider_tile_index_t k_laser_winnipeg[] = {
    SURVEY("MB/Red_River_2020", "{x6}_{y7}_CGVD2013", 0, 5000, false, 589000, 5428000, 655000, 5579000),
    SURVEY("NRCAN/FHIMP_PICAI_MB_SouthEast_Manitoba_2024", "MB_Manitoba2024_20240526_NAD83CSRS_UTM14_1km_E{x4}_N{y5}", 0, 0, true, 439000, 5442000, 722000, 5629000),
};
// clang-format on

// ---------------------------------------------------------------------------
// Photographs
// ---------------------------------------------------------------------------

#define PHOTOS(file, tile_px, w, s, e, n)                                                          \
    {                                                                                              \
        .url = "https://data.source.coop/dataforcanada/d4c-datapkg-orthoimagery/processed/" file   \
               "_v0.1.0-beta.pmtiles",                                                             \
        .scale = tile_px, .bounds = {                                                              \
            w,                                                                                     \
            s,                                                                                     \
            e,                                                                                     \
            n                                                                                      \
        }                                                                                          \
    }

// clang-format off
static const provider_survey_t k_photos_vancouver[] = {
    PHOTOS("ca-bc_vancouver-2022A00055915022_d4c-datapkg-orthoimagery_2022_075mm", 512, -123.266, 49.195, -123.012, 49.317),
    PHOTOS("ca-bc_burnaby-2020A00055915025_d4c-datapkg-orthoimagery_2020_075mm", 512, -123.028, 49.171, -122.883, 49.307),
};
static const provider_survey_t k_photos_chilliwack[] = {
    PHOTOS("ca-bc_chilliwack-2025A00055909020_d4c-datapkg-orthoimagery_2025_100mm", 256, -122.152, 49.033, -121.708, 49.236),
};
static const provider_survey_t k_photos_edmonton[] = {
    PHOTOS("ca-ab_edmonton-2025A00054811061_d4c-datapkg-orthoimagery_2025_075mm", 512, -113.715, 53.334, -113.270, 53.719),
};
static const provider_survey_t k_photos_red_deer[] = {
    PHOTOS("ca-ab_red-deer-2025A00054808011_d4c-datapkg-orthoimagery_2025_075mm", 512, -113.941, 52.186, -113.702, 52.357),
};
static const provider_survey_t k_photos_winnipeg[] = {
    PHOTOS("ca-mb_winnipeg-2024A00054611040_d4c-datapkg-orthoimagery_2024_075mm", 512, -97.353, 49.708, -96.954, 50.000),
};
// clang-format on

static const provider_credit_t k_credits_vancouver[] = {
    LASER_CREDIT,
    {"City of Vancouver, OGL-Vancouver", "https://opendata.vancouver.ca/pages/licence/"},
    {"City of Burnaby, OGL-Burnaby", "https://data.burnaby.ca/pages/open-government-licence"},
};
static const provider_credit_t k_credits_chilliwack[] = {
    LASER_CREDIT,
    {"City of Chilliwack, Open Data License",
     "https://opendata.chilliwack.com/Chilliwack_Open_Data_License/"
     "Open_Data_License-City_of_Chilliwack.pdf"},
};
static const provider_credit_t k_credits_edmonton[] = {
    LASER_CREDIT,
    {"City of Edmonton, Open Data Terms of Use",
     "https://www.edmonton.ca/sites/default/files/public-files/assets/"
     "Web-version2.1-OpenDataAgreement.pdf"},
};
static const provider_credit_t k_credits_red_deer[] = {
    LASER_CREDIT,
    {"The City of Red Deer, OGL-Red Deer", "https://data.reddeer.ca/About"},
};
static const provider_credit_t k_credits_winnipeg[] = {
    LASER_CREDIT,
    {"City of Winnipeg, OGL-Winnipeg", "https://data.winnipeg.ca/open-data-licence"},
};

#define CITY(name, id_text, label_text, epsg_code, classes)                                        \
    const provider_t provider_ca_##name = {                                                        \
        .id = "ca-" id_text,                                                                       \
        .country = "Canada",                                                                       \
        .rev = 1,                                                                                  \
        .epsg = epsg_code, /* NAD83(CSRS) / UTM; heights in CGVD2013 or CGVD28 */                  \
        .outline = k_##name,                                                                       \
        .n_outline = sizeof(k_##name) / sizeof(k_##name[0]),                                       \
        .tiles = {.find = driver_s3_tiles,                                                         \
                  .label = "CanElevation LiDAR",                                                   \
                  .indexes = k_laser_##name,                                                       \
                  .n_indexes = sizeof(k_laser_##name) / sizeof(k_laser_##name[0]),                 \
                  .tile_m = 1000},                                                                 \
        .ortho_rgb = {.fetch = driver_pmtiles,                                                     \
                      .label = label_text " aerial photographs",                                   \
                      .surveys = k_photos_##name,                                                  \
                      .n_surveys = sizeof(k_photos_##name) / sizeof(k_photos_##name[0])},          \
        .ortho_nir = {.fetch = driver_greenness,                                                   \
                      .label = label_text " greenness",                                            \
                      .red_channel = 1,                                                            \
                      .leaf_green = 0.04},                                                         \
        .terrain = {.fetch = driver_lidar_ground,                                                  \
                    .label = "CanElevation ground",                                                \
                    .ground = {2, 8, 9, 11},                                                       \
                    .fill_holes = true},                                                           \
        .class_map = classes,                                                                      \
        .n_class_map = sizeof(classes) / sizeof(classes[0]),                                       \
        .noise_class = 7,                                                                          \
        .credits = k_credits_##name,                                                               \
        .n_credits = sizeof(k_credits_##name) / sizeof(k_credits_##name[0]),                       \
    }

CITY(vancouver, "vancouver", "Vancouver", 3157, k_classes);
CITY(chilliwack, "chilliwack", "Chilliwack", 3157, k_classes);
CITY(edmonton, "edmonton", "Edmonton", 2956, k_classes_alberta);
CITY(red_deer, "red-deer", "Red Deer", 2956, k_classes_alberta);
CITY(winnipeg, "winnipeg", "Winnipeg", 3158, k_classes);
