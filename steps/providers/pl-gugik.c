// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Poland: laser surveys and orthophotos of GUGiK, the Head Office of Geodesy and
// Cartography. The laser tiles are read as COPC copies from the Open LiDAR Data archive,
// which holds about half of the country: the west, the south and the towns.

#include "drivers.h"

#define ARCHIVE "https://open-lidar-data.s3.amazonaws.com/data/PL/GUGiK/Skaning_laserowy_"
#define SERVICES "https://mapy.geoportal.gov.pl/wss/service/PZGIK"
#define YEAR(y, w, s, e, n)                                                                        \
    {                                                                                              \
        .edition = "GUGiK LiDAR " y,                                                               \
        .url = ARCHIVE y "/shp/files_bbox_Skaning_laserowy_" y ".shp", .bounds = {                 \
            w,                                                                                     \
            s,                                                                                     \
            e,                                                                                     \
            n                                                                                      \
        }                                                                                          \
    }

// The files of 2018, a few towns, are in another projection.
static const provider_tile_index_t k_years[] = {
    YEAR("2023", 500000, 136000, 851000, 729000), YEAR("2022", 169000, 197000, 757000, 778000),
    YEAR("2021", 194000, 168000, 606000, 711000), YEAR("2020", 195000, 236000, 647000, 748000),
    YEAR("2019", 196000, 206000, 708000, 724000),
};

static const provider_credit_t k_credits[] = {
    {"GUGiK, geoportal.gov.pl", "https://www.geoportal.gov.pl/"},
    {"Open LiDAR Data (Flai)", "https://registry.opendata.aws/open-lidar-data/"},
};

// The tiles of all years, with what lies between them.
static const double k_outline[][2] = {
    {14.0973, 52.8108}, {14.0927, 52.8516}, {14.1229, 52.9787}, {14.2278, 53.0415},
    {14.2911, 53.1007}, {14.3341, 53.1662}, {14.3663, 53.2697}, {14.3549, 53.3749},
    {14.3248, 53.4478}, {14.2724, 53.5197}, {14.2415, 53.6533}, {14.2379, 53.7668},
    {14.2126, 53.8356}, {14.1682, 53.9026}, {14.1730, 53.9215}, {14.2540, 53.9469},
    {14.4198, 53.9657}, {14.7473, 54.0464}, {14.8521, 54.0600}, {15.2575, 54.1534},
    {15.4408, 54.1784}, {15.7711, 54.2492}, {16.0169, 54.2872}, {16.1289, 54.3225},
    {16.2263, 54.3704}, {16.4300, 54.5260}, {16.5202, 54.5637}, {16.7524, 54.5967},
    {16.8653, 54.6225}, {17.2081, 54.7557}, {17.3315, 54.7754}, {17.4469, 54.7826},
    {17.9982, 54.8546}, {18.3499, 54.8570}, {18.4617, 54.8088}, {18.7558, 54.7058},
    {18.8180, 54.6700}, {18.9440, 54.5643}, {19.0359, 54.5165}, {19.1420, 54.4802},
    {19.2583, 54.4568}, {19.3802, 54.4471}, {19.5029, 54.4516}, {19.6527, 54.4705},
    {19.8523, 54.4242}, {19.9544, 54.3386}, {20.0922, 54.2705}, {20.2001, 54.2393},
    {20.3163, 54.2210}, {20.4963, 54.2189}, {20.6137, 54.2345}, {20.7467, 54.2708},
    {20.8782, 54.2688}, {20.9699, 54.2055}, {21.0709, 54.1604}, {21.2460, 54.1178},
    {21.4523, 54.1056}, {21.5418, 54.0413}, {21.6352, 53.9973}, {21.7413, 53.9648},
    {21.8559, 53.9450}, {22.0346, 53.9406}, {22.2079, 53.9667}, {22.3131, 54.0001},
    {22.4353, 54.0636}, {22.5914, 54.0781}, {22.7062, 54.0983}, {22.8122, 54.1313},
    {22.9044, 54.1752}, {23.0049, 54.1719}, {23.1523, 54.1520}, {23.3854, 54.1496},
    {23.3782, 54.0821}, {23.2691, 54.0083}, {23.1909, 53.9063}, {23.1675, 53.8197},
    {23.1664, 53.7493}, {23.2079, 53.6468}, {23.2974, 53.5557}, {23.4270, 53.4840},
    {23.5682, 53.4409}, {23.5759, 53.3728}, {23.4387, 53.2875}, {23.3616, 53.1927},
    {23.3374, 53.1238}, {23.3360, 53.0534}, {23.3575, 52.9842}, {23.4008, 52.9188},
    {23.5028, 52.8333}, {23.6313, 52.7725}, {23.6389, 52.7044}, {23.5627, 52.6805},
    {23.4702, 52.6688}, {23.3626, 52.6426}, {23.2657, 52.6041}, {23.1831, 52.5548},
    {23.1182, 52.4965}, {23.0732, 52.4317}, {23.0499, 52.3627}, {23.0492, 52.2922},
    {23.0708, 52.2230}, {23.1139, 52.1577}, {23.2221, 52.0679}, {23.2332, 52.0315},
    {23.2195, 51.8858}, {23.2594, 51.7832}, {23.3119, 51.7208}, {23.3829, 51.6659},
    {23.4696, 51.6205}, {23.5675, 51.5866}, {23.5892, 51.5181}, {23.5412, 51.4623},
    {23.5071, 51.3952}, {23.4968, 51.2899}, {23.5174, 51.2207}, {23.5665, 51.1460},
    {23.6028, 51.0601}, {23.6541, 50.9975}, {23.7236, 50.9424}, {23.8086, 50.8969},
    {23.9087, 50.8619}, {23.9698, 50.8180}, {23.9707, 50.7730}, {23.9393, 50.7479},
    {23.8337, 50.7216}, {23.7405, 50.6834}, {23.6274, 50.6063}, {23.5547, 50.5115},
    {23.5319, 50.4426}, {23.5306, 50.3722}, {23.5665, 50.2730}, {23.5643, 50.2499},
    {23.3584, 50.1319}, {23.2293, 50.0345}, {23.0018, 49.8398}, {22.7814, 49.6130},
    {22.7498, 49.5456}, {22.7418, 49.4402}, {22.7695, 49.2529}, {22.8005, 49.1793},
    {22.8554, 49.1107}, {22.8508, 49.0517}, {22.8225, 49.0349}, {22.7738, 49.0365},
    {22.6227, 49.0721}, {22.4620, 49.0823}, {22.4078, 49.0930}, {22.2195, 49.1433},
    {22.0343, 49.2103}, {21.9133, 49.2942}, {21.8229, 49.3328}, {21.6461, 49.3811},
    {21.5398, 49.3939}, {21.3670, 49.3961}, {21.2214, 49.3773}, {21.1146, 49.3449},
    {20.9985, 49.2879}, {20.9082, 49.2895}, {20.7483, 49.3336}, {20.6442, 49.3522},
    {20.5364, 49.3572}, {20.4293, 49.3482}, {20.2456, 49.3022}, {20.1580, 49.2610},
    {20.0748, 49.2012}, {19.9984, 49.2019}, {19.9029, 49.2207}, {19.7078, 49.3365},
    {19.6157, 49.3733}, {19.5142, 49.3976}, {19.3532, 49.4085}, {19.0592, 49.3862},
    {18.9685, 49.3862}, {18.9412, 49.3951}, {18.8631, 49.4658}, {18.8029, 49.5030},
    {18.7403, 49.6006}, {18.6219, 49.6913}, {18.5180, 49.7962}, {18.3910, 49.8626},
    {18.2719, 49.8967}, {18.2018, 49.9355}, {18.0894, 49.9764}, {17.9999, 50.0592},
    {17.9251, 50.1108}, {17.6633, 50.2223}, {17.4216, 50.2639}, {17.2570, 50.2616},
    {17.1509, 50.2428}, {16.9574, 50.1842}, {16.8649, 50.1462}, {16.7527, 50.0842},
    {16.6470, 50.0821}, {16.5905, 50.0989}, {16.5324, 50.1425}, {16.4969, 50.1972},
    {16.4372, 50.2564}, {16.3605, 50.3069}, {16.2111, 50.3693}, {16.1815, 50.3954},
    {16.1350, 50.4727}, {16.0745, 50.5317}, {15.8816, 50.6493}, {15.7617, 50.6978},
    {15.6130, 50.7402}, {15.4659, 50.7659}, {15.3500, 50.7685}, {15.2408, 50.8150},
    {15.1296, 50.8422}, {15.0118, 50.8540}, {14.8039, 50.8491}, {14.8120, 50.9172},
    {14.8708, 50.9863}, {14.9544, 51.1443}, {14.9647, 51.2145}, {14.9530, 51.2846},
    {14.9197, 51.3519}, {14.8659, 51.4138}, {14.6830, 51.5375}, {14.6520, 51.6758},
    {14.5552, 51.8116}, {14.5520, 51.8437}, {14.6395, 51.9549}, {14.6627, 52.0593},
    {14.6345, 52.1705}, {14.5178, 52.3322}, {14.5172, 52.4916}, {14.4932, 52.5605},
    {14.4169, 52.6551}, {14.3260, 52.7230}, {14.2198, 52.7741},
};

// 0: never classified. 12: overlapping flight lines, up to 60% of the points, not classified.
static const provider_class_map_t k_classes[] = {{0, 1}, {12, 1}};

// Photos of 10 cm and finer. They cover most of the country, not all of it. The other
// service of GUGiK covers it all, but its terms forbid programs that collect pictures.
static const provider_survey_t k_photos[] = {
    {.layer = "Raster", .bounds = {14.0, 48.9, 24.3, 55.0}},
};

const provider_t provider_pl_gugik = {
    .id = "pl-gugik",
    .country = "Poland",
    .rev = 1,
    .epsg = 2180, // ETRF2000-PL / CS92; heights in EVRF2007-NH
    .outline = k_outline,
    .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),
    .tiles = {.find = driver_archive_tile_index,
              .label = "GUGiK LiDAR",
              .indexes = k_years,
              .n_indexes = sizeof(k_years) / sizeof(k_years[0]),
              .file_property = "fname"},
    .ortho_rgb = {.fetch = driver_wms_mosaic,
                  .label = "GUGiK orthophoto WMS",
                  .url = SERVICES "/ORTO/WMS/HighResolution",
                  .surveys = k_photos,
                  .n_surveys = sizeof(k_photos) / sizeof(k_photos[0]),
                  .max_px = 4096,
                  .northing_first = true},
    // No infrared service: files only, not everywhere. Greenness measured at ten places:
    // at 0.02, 37 to 89% of the points the survey calls high vegetation are green, and 0
    // to 3% of the points on buildings. The lowest is a photo of trees without leaves.
    .ortho_nir = {.fetch = driver_greenness,
                  .label = "GUGiK greenness",
                  .red_channel = 1,
                  .leaf_green = 0.02},
    .terrain = {.fetch = driver_lidar_ground,
                .label = "GUGiK LiDAR ground",
                .ground = {2, 9},
                .fill_holes = true},
    // Land and building register, run by the counties and gathered by GUGiK.
    .buildings = {.fetch = driver_wfs_geojson,
                  .label = "EGiB buildings",
                  .url = SERVICES "/EGIB/WFS/UslugaZbiorcza",
                  .layer = "ms:budynki",
                  .northing_first = true},
    .parcels = {.fetch = driver_wfs_geojson,
                .label = "EGiB parcels",
                .url = SERVICES "/EGIB/WFS/UslugaZbiorcza",
                .layer = "ms:dzialki",
                .northing_first = true},
    .class_map = k_classes,
    .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),
    .noise_class = 7,
    .credits = k_credits,
    .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),
};
