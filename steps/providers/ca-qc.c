// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Quebec, Canada: laser surveys gathered by Natural Resources Canada (CanElevation),
// colour photographs of the province. The terrain comes from the laser points, and
// the greenness of the photographs stands in for infrared. No outlines of buildings
// and no parcels: models of buildings are made from the laser points of class 6,
// where a survey has them.
//
// The points are in UTM, but most files are named after the grid of Quebec, in MTM
// zones. The map service answers in UTM too, although it does not list it.
//
// Montreal, Laval and Longueuil have laser surveys, but no sharp photographs of theirs
// are free, so a scene there fails with "no picture of this place". The layer of Quebec
// City from 2021 is left out: most answers of the server are empty or scrambled
// (December 2026). The photographs of the forest inventory show the city too.
//
// tools/providers/ca-surveys.py writes the tables.

#include "drivers.h"

static const provider_credit_t k_credits[] = {
    {"Natural Resources Canada, CanElevation, OGL-Canada",
     "https://open.canada.ca/data/en/dataset/7069387e-9986-4297-9f55-0288e9676947"},
    {"Gouvernement du Québec, CC BY 4.0",
     "https://www.donneesquebec.ca/recherche/dataset/imagerie-orthorectifiee-du-quebec"},
};

// Some surveys keep chosen points of the ground (8) apart from the rest of it, the
// surface of roads (11), or ground near breaklines (20).
static const provider_class_map_t k_classes[] = {{8, 2}, {11, 2}, {20, 2}};

// Border by hand. Ontario and the United States come before in the registry, so
// along them it may go over the border.
static const double k_outline[][2] = {
    {-79.52, 47.55}, {-79.45, 47.10}, {-78.90, 46.40}, {-77.70, 46.10}, {-76.90, 45.85},
    {-76.60, 45.45}, {-75.90, 45.35}, {-75.70, 45.42}, {-75.40, 45.50}, {-74.65, 45.60},
    {-74.45, 45.40}, {-74.45, 45.20}, {-74.75, 44.98}, {-71.40, 44.98}, {-70.80, 45.20},
    {-70.20, 45.90}, {-70.00, 46.65}, {-69.22, 47.44}, {-69.05, 47.42}, {-68.60, 47.42},
    {-68.38, 47.56}, {-68.38, 47.92}, {-67.60, 47.99}, {-67.37, 47.86}, {-66.95, 47.89},
    {-66.70, 48.01}, {-66.35, 48.06}, {-65.70, 47.98}, {-64.20, 47.98}, {-62.40, 47.05},
    {-61.20, 47.10}, {-61.20, 48.00}, {-57.10, 51.35}, {-57.10, 52.00}, {-64.00, 52.00},
    {-64.50, 60.30}, {-78.50, 62.60}, {-79.60, 55.00},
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

// clang-format off
static const provider_tile_index_t k_quebec_17[] = {
    NAMED_IN(2952, "NRCAN/FHIMP_PICAI_RiviereOutaouais_2023", "23_{x3}{y4}f10_dc.", 604000, 5163000, 691000, 5294000),
};
static const provider_tile_index_t k_quebec_18[] = {
    NAMED_IN(2950, "QC/600024_71_Lidar_Estrie_zone_Ouest_2024", "25_{x3}{y4}F08_DC.", 717000, 4985000, 739000, 5071000),
    NAMED_IN(2951, "NRCAN/FHIMP_PICAI_RiviereOutaouais_2024", "24_{x3}{y4}f09_dc.", 278000, 5089000, 328000, 5125000),
    NAMED_IN(2950, "QC/600023_52_CMM_2024", "24_{x3}{y4}f08_dc.", 555000, 5006000, 655000, 5059000),
    NAMED_IN(2951, "QC/600024_70_RiviereBlanche_Pontiac", "24_{x3}{y4}F09_DC.", 317000, 5050000, 485000, 5104000),
    NAMED_IN(2950, "QC/600024_71_Lidar_Estrie_zone_Ouest_2024", "24_{x3}{y4}F08_DC.", 693000, 4984000, 739000, 5070000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_QC_RiviereMaskinonge_2023", "23_{x3}{y4}f08_dc.", 602000, 5145000, 655000, 5190000),
    NAMED_IN(2950, "QC/600023_52_CMM_2023", "23_{x3}{y4}f08_dc.", 554000, 5009000, 647000, 5097000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_Batiscan_SteAnne_UTM18_2022", "22_{x3}{y4}F08_dc.", 679000, 5198000, 731000, 5293000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_PetiteNation_LAssomption_2022", "22_{x3}{y4}f08_dc.", 498000, 5063000, 602000, 5120000),
    NAMED_IN(2951, "NRCAN/FHIMP_PICAI_PetiteNation_LAssomption_2022", "22_{x3}{y4}f09_dc.", 473000, 5053000, 503000, 5119000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_Richelieu_2022", "22_{x3}{y4}f08_dc.", 646000, 4983000, 700000, 5019000),
    NAMED_IN(2951, "QC/600021_46_RiviereGatineauLievre_2022", "22_{x3}{y4}f09_dc.", 354000, 5076000, 433000, 5187000),
    NAMED_IN(2950, "QC/600021_47_RiviereSaintMaurice_2021", "22_{x3}{y4}f08_dc.", 611000, 5154000, 698000, 5253000),
    NAMED_IN(2950, "QC/600021_48_RiviereYamaskaChateauguay_2021", "22_{x3}{y4}f08_dc.", 676000, 5034000, 704000, 5071000),
    NAMED_IN(2951, "QC/600021_46_RiviereGatineauLievre_2021", "21_{x3}{y4}f09_dc.", 372000, 5057000, 487000, 5192000),
    NAMED_IN(2950, "QC/600021_47_RiviereSaintMaurice_2021", "21_{x3}{y4}f08_dc.", 588000, 5154000, 703000, 5297000),
    NAMED_IN(2950, "QC/600021_48_RiviereYamaskaChateauguay_2021", "21_{x3}{y4}f08_dc.", 574000, 4991000, 715000, 5066000),
    // Of the Ottawa river, on both sides: also in ca-on.c.
    NAMED_IN(0, "NRCAN/Riviere_Outaouais_2020", "QC_Outaouais_NAD83SCRS_20200522_UTMZ18_1km_E{x4}_N{y5}", 297000, 4985000, 458000, 5089000),
    NAMED_IN(2951, "VILLE_OTTAWA/Ottawa_Gatineau_2020", "{x3}{y4}", 391000, 4977000, 482000, 5062000),
    NAMED_IN(0, "NRCAN/Riviere_Outaouais_2019", "qc_outaouais_nad83scrs_20191025_utmz18_1km_e{x4}_n{y5}", 296000, 4983000, 549000, 5100000),
    NAMED_IN(0, "NRCAN/Riviere_Outaouais_2019", "QC_Outaouais_NAD83SCRS_20200522_UTMZ18_1km_E{x4}_N{y5}", 377000, 5053000, 458000, 5065000),
    NAMED_IN(2951, "VILLE_OTTAWA/Ottawa_Gatineau_2019", "{x3}{y4}", 391000, 4977000, 482000, 5062000),
};
static const provider_tile_index_t k_quebec_19[] = {
    NAMED_IN(2949, "QC/600024_71_Lidar_Estrie_zone_Est_2025", "25_{x3}{y4}F07_DC.", 260000, 4985000, 284000, 5066000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_Nicolet_Becancour_2024", "24_{x3}{y4}f07_dc.", 264000, 5057000, 337000, 5136000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_Saguenay_Montmorency_2024", "24_{x3}{y4}f07_dc.", 291000, 5211000, 375000, 5374000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_SegmentRiv_NicoletBecancour_2024", "2024####_{x3}{y4}f07_dc.", 264000, 5059000, 333000, 5141000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_QC_SegmentRiv_NicoletBecancour_2024", "2024####_{x3}{y4}f08_dc.", 218000, 5074000, 272000, 5144000),
    NAMED_IN(2949, "QC/600024_71_Lidar_Estrie_zone_Est_2025", "24_{x3}{y4}F07_DC.", 260000, 4985000, 280000, 5069000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_JCartierValcartier_UTM19_2023", "23_{x3}{y4}f07_dc.", 292000, 5189000, 317000, 5220000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_JCartier_PetitSaguenay_StJean_UTM19_2023", "23_{x3}{y4}f07_dc.", 291000, 5186000, 430000, 5351000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_Nicolet_Becancour_2023", "23_{x3}{y4}f07_dc.", 263000, 5057000, 338000, 5138000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_QC_Nicolet_Becancour_2023", "23_{x3}{y4}f08_dc.", 249000, 5062000, 270000, 5091000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_RivieresSaguenay_2023", "23_{x3}{y4}f07_dc.", 328000, 5324000, 368000, 5370000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_QC_SaguenayLacStJeanMontmorency_2023", "23_{x3}{y4}f07_dc.", 268000, 5192000, 375000, 5404000),
    NAMED_IN(2950, "NRCAN/FHIMP_PICAI_QC_SaguenayLacStJeanMontmorency_2023", "23_{x3}{y4}f08_dc.", 248000, 5363000, 282000, 5414000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_Batiscan_SteAnne_UTM19_2022", "22_{x3}{y4}F07_dc.", 269000, 5199000, 318000, 5285000),
    NAMED_IN(2949, "NRCAN/FHIMP_PICAI_JacquesCartier_duGouffre_2022", "22_{x3}{y4}f07_dc.", 289000, 5169000, 402000, 5307000),
    NAMED_IN(2949, "QC/Quebec_Levis_2017", "17_{X2}{Y2}_dc.", 298000, 5156000, 365000, 5225000),
};
static const provider_tile_index_t k_quebec_20[] = {
    NAMED_IN(2947, "NRCAN/FHIMP_PICAI_QC_Cascapedia_2023", "23_{x3}{y4}f05_dc.", 285000, 5335000, 301000, 5351000),
    NAMED_IN(2947, "NRCAN/FHIMP_PICAI_QC_PetiteRiviereCascapedia_2023", "23_{x3}{y4}f05_dc.", 286000, 5336000, 301000, 5359000),
};
static const provider_tile_index_t k_quebec_21[] = {
    NAMED_IN(2945, "QC/600024_51_Bassecotenord_2025", "25_{x3}{y4}f03_dc.", 322000, 5658000, 454000, 5715000),
    NAMED_IN(2945, "QC/600023_49_Bassecotenord_2024", "24_{x3}{y4}F03_DC.", 284000, 5564000, 367000, 5675000),
    NAMED_IN(2945, "QC/600024_51_Bassecotenord_2024", "24_{x3}{y4}F03_DC.", 295000, 5648000, 495000, 5745000),
    NAMED_IN(2945, "QC/600023_49_Bassecotenord_2023", "23_{x3}{y4}F03_DC.", 283000, 5560000, 403000, 5694000),
};
// clang-format on

// ---------------------------------------------------------------------------
// Photographs: a layer for each region and year
// ---------------------------------------------------------------------------

#define PHOTOS(name, w, s, e, n)                                                                   \
    { .bounds = {w, s, e, n}, .layer = name }

// clang-format off
static const provider_survey_t k_photos[] = {
    PHOTOS("Orthomosaique_2026_2026_Partenariat_Laurentides_10cm_RVB", -74.30, 45.48, -74.10, 45.59),
    PHOTOS("Orthomosaique_2026_2026_Partenariat_Centre-du-Quebec_20cm_RVB", -72.84, 45.74, -71.39, 46.38),
    PHOTOS("Orthomosaique_2026_2026_Partenariat_Laurentides_20cm_RVB", -75.11, 45.49, -73.79, 46.35),
    PHOTOS("Orthomosaique_2025_2025_Partenariat_SaguenayLacSaintJean_10cm_RVB", -72.70, 48.06, -70.02, 49.10),
    PHOTOS("Orthomosaique_2025_2025_Partenariat_Centre-du-Quebec_20cm_RVB", -73.02, 45.58, -71.33, 46.60),
    PHOTOS("Orthomosaique_2025_2025_Partenariat_Rouyn-Noranda_20cm_RVB", -79.54, 47.69, -78.18, 48.59),
    PHOTOS("Orthomosaique_2025_2025_Partenariat_SaguenayLacSaintJean_20cm_RVB", -72.97, 47.98, -69.86, 49.24),
    PHOTOS("Orthomosaique_2024_2024_Partenariat_Lanaudiere_20cm_RVB", -74.43, 45.77, -72.91, 46.81),
    PHOTOS("Orthomosaique_2024_2024_Partenariat_Outaouais_20cm_RVB", -76.36, 45.35, -75.33, 45.86),
    PHOTOS("Orthomosaique_2024_2024_Partenariat_ValdOr_20cm_RVB", -78.23, 47.69, -76.91, 48.31),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Charlevoix_20cm_RVB", -71.43, 47.21, -69.65, 48.18),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Estrie_20cm_RVB", -73.18, 44.99, -70.37, 45.99),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Lanaudiere_20cm_RVB", -74.90, 46.23, -73.27, 47.79),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Laurentides_20cm_RVB", -75.78, 46.44, -74.68, 46.61),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Mauricie_20cm_RVB", -75.38, 46.14, -72.04, 48.16),
    PHOTOS("Orthomosaique_2023_2023_Partenariat_Portneuf_20cm_RVB", -72.57, 46.55, -71.40, 47.78),
    PHOTOS("Orthomosaique_2022_2022_Partenariat_Laurentides_20cm_RVB", -75.81, 45.49, -73.79, 47.01),
    PHOTOS("Orthomosaique_2021_2021_Partenariat_RiviereDuLoup_LesBasques_20cm_RVB", -69.74, 47.56, -68.63, 48.32),
    PHOTOS("Orthomosaique_2021_2021_Partenariat_Rouyn-Noranda_20cm_RVB", -79.54, 47.69, -78.18, 48.59),
    PHOTOS("Orthomosaique_2021_2021_Partenariat_Val-Dor_20cm_RVB", -78.32, 47.82, -77.22, 48.35),
    PHOTOS("Orthomosaique_2020_2020_Partenariat_Chaudiere-Appalaches_15cm_RVB", -72.11, 45.75, -69.58, 47.43),
    PHOTOS("Orthomosaique_2020_2020_Partenariat_Centre-du-Quebec_20cm_RVB", -73.02, 45.58, -71.33, 46.60),
    PHOTOS("Orthomosaique_2020_2020_Partenariat_Monteregie_20cm_RVB", -74.66, 44.95, -72.33, 46.13),
    PHOTOS("Orthomosaique_2026_2026_RN_LacRouge_10cm_RVB", -75.50, 49.16, -75.30, 49.35),
    PHOTOS("Orthomosaique_2026_2026_RN_Cote-Nord_15cm_RVB", -67.41, 49.29, -57.07, 51.56),
    PHOTOS("Orthomosaique_2025_2025_RN_Fleuve-St-Laurent_15cm_RVB", -71.23, 46.80, -66.88, 49.05),
    PHOTOS("Orthomosaique_2025_2025_Inv_Ecofor_20cm_RVB", -77.38, 45.75, -63.74, 51.51),
    PHOTOS("Orthomosaique_2024_2024_Inv_Ecofor_20cm_RVB", -77.03, 46.83, -65.17, 52.02),
    PHOTOS("Orthomosaique_2023_2023_Inv_Ecofor_20cm_RVB", -77.06, 48.10, -67.46, 51.69),
    PHOTOS("Orthomosaique_2022_2022_Inv_Ecofor_Cote-Nord_08cm_RVB", -70.24, 48.75, -69.04, 50.52),
    PHOTOS("Orthomosaique_2022_2022_Inv_Ecofor_Cote-Nord_15cm_RVB", -70.03, 50.49, -67.50, 51.32),
    PHOTOS("Orthomosaique_2022_2022_Inv_Ecofor_20cm_RVB", -79.52, 48.69, -69.95, 51.18),
    PHOTOS("Orthomosaique_2021_2021_Inv_Ecofor_20cm_RVB", -74.47, 48.10, -69.71, 51.78),
    PHOTOS("Orthomosaique_2020_2020_Inv_Ecofor_10cm_RVB", -63.02, 49.04, -61.65, 49.76),
    PHOTOS("Orthomosaique_2020_2020_Inv_Ecofor_12cm_RVB", -64.55, 49.20, -62.96, 49.96),
    PHOTOS("Orthomosaique_2020_2020_Inv_Ecofor_20cm_RVB", -75.34, 45.56, -69.83, 50.08),
};
// clang-format on

#define QUEBEC(name, epsg_code, west, east)                                                        \
    const provider_t provider_ca_qc_##name = {                                                     \
        .id = "ca-qc-" #name,                                                                      \
        .country = "Canada",                                                                       \
        .rev = 1,                                                                                  \
        .epsg = epsg_code, /* NAD83(CSRS); heights in CGVD2013 or CGVD28 */                        \
        .outline = k_outline,                                                                      \
        .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),                                     \
        .lon_range = {west, east},                                                                 \
        .tiles = {.find = driver_s3_tiles,                                                         \
                  .label = "CanElevation LiDAR",                                                   \
                  .indexes = k_quebec_##name,                                                      \
                  .n_indexes = sizeof(k_quebec_##name) / sizeof(k_quebec_##name[0]),               \
                  .tile_m = 1000},                                                                 \
        .ortho_rgb = {.fetch = driver_wms_mosaic,                                                  \
                      .label = "Quebec aerial photographs",                                        \
                      .url = "https://servicesmatriciels.mern.gouv.qc.ca/erdas-iws/ogc/wms/"       \
                             "Imagerie",                                                           \
                      .surveys = k_photos,                                                         \
                      .n_surveys = sizeof(k_photos) / sizeof(k_photos[0]),                         \
                      .max_px = 4000},                                                             \
        .ortho_nir = {.fetch = driver_greenness,                                                   \
                      .label = "Quebec greenness",                                                 \
                      .red_channel = 1,                                                            \
                      .leaf_green = 0.04},                                                         \
        .terrain = {.fetch = driver_lidar_ground,                                                  \
                    .label = "CanElevation ground",                                                \
                    .ground = {2, 8, 9, 11},                                                       \
                    .fill_holes = true},                                                           \
        .class_map = k_classes,                                                                    \
        .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),                                   \
        .noise_class = 7,                                                                          \
        .credits = k_credits,                                                                      \
        .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),                                     \
    }

QUEBEC(17, 2958, -80, -78);
QUEBEC(18, 2959, -78, -72);
QUEBEC(19, 2960, -72, -66);
QUEBEC(20, 2961, -66, -60);
QUEBEC(21, 2962, -60, -57);
