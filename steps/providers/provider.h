// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_H
#define V3_STEPS_PROVIDER_H

// Country providers (docs/plan/PLAN-PROVIDERS.md).
//
// A provider answers, for one country: which services publish the LiDAR
// tiles, the photographs, the terrain model, the building outlines and the
// parcels, in which coordinate system, and whom to credit. It is a constant
// descriptor (fr-ign.c, nl-ahn.c, ...), almost entirely data. The code that
// talks to a service lives in protocol drivers (drivers.h) shared by all
// countries, so that adding a country whose agency speaks WMS, WCS, WFS or
// OGC API Features means writing one descriptor and no new step.
//
// Steps never name a country. They read the scene's provider from
// canonical-location and call its sources. This holds for every pipeline
// (viewer and roof modelling), because they share the acquisition steps.
//
// Coordinates: a scene lives in its provider's projected CRS, in metres,
// x to the east and y to the north. The "_l93" suffix found in artifacts and
// older steps (bbox_l93, center_l93_x) dates from the France-only engine and
// means "scene CRS"; it is Lambert-93 only in France.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v3/step.h"

typedef struct provider provider_t;
typedef struct provider_location provider_location_t;

// ---------------------------------------------------------------------------
// Sources. `fetch` / `find` point to a protocol driver. On failure a driver
// has already called step_fail* and returns -1. Output buffers are malloc'ed
// and owned by the caller.
// ---------------------------------------------------------------------------

// One survey published as sheets of the agency's own grid, each a large file that
// can be read in pieces (cog.h).
typedef struct provider_survey {
    const char* url;   // folder of the sheets, with the slash at its end, or service
    int scale;         // of the grid, for agencies that cut it at several scales
                       // (driver_pmtiles: pixels on the side of a tile)
    double bounds[4];  // of all the sheets, scene CRS (degrees for driver_wms_mosaic
                       // and driver_pmtiles)
    const char* layer; // of a WMS (driver_wms_mosaic)
} provider_survey_t;
// The sheet of a survey that holds the point (x, y): its address and its bounds.
typedef bool (*provider_sheet_fn)(const provider_survey_t* survey, double x, double y, char* url,
                                  size_t url_len, double bounds[4]);

// Aerial photograph as a north-up JPEG covering the bbox. The infrared source
// must be colour-infrared, with near infrared in the red channel, or stand in
// for one (driver_greenness).
typedef struct provider_image {
    int (*fetch)(step_context_t* ctx, const provider_t* p, const struct provider_image* src,
                 const double bbox[4], int size_px, const char* layer, uint8_t** out,
                 size_t* out_len);
    const char* label;      // "IGN orthophoto WMS", for error reports
    const char* url;        // service endpoint, without query
    const char* layer;      // default layer; a step's "layer" param overrides it
    const char* collection; // STAC collection (driver_stac_image)
    int max_px;             // largest side the service accepts; 0 = no known limit
    // Infrared source only: the two photographs are toned differently, so the
    // vegetation index takes its red from this channel of the infrared one
    // (1 green, 2 blue). 0: red of the colour photo.
    int red_channel;
    // Greenness of the colour photo above which a place counts as leaves or grass
    // (driver_greenness).
    double leaf_green;
    bool northing_first; // the CRS is defined with the northing first (WMS 1.3.0)
    // Files on a regular grid (driver_jp2_tiles), as for provider_elevation_t.
    double tile_m;
    double cell_m;
    int first_year;
    // Surveys, the preferred one first (driver_cog_photos, driver_arcgis_image,
    // driver_wms_mosaic, driver_pmtiles).
    // `layer` lists the bands to use, "4,1,2".
    const provider_survey_t* surveys;
    size_t n_surveys;
    provider_sheet_fn sheet;
} provider_image_t;

// Bare-earth terrain heights: size_px × size_px float32 cells, north row
// first. Missing cells carry PROVIDER_NO_DATA_M unless `fill_holes`.
#define PROVIDER_NO_DATA_M (-99999.0f)
typedef struct provider_elevation {
    int (*fetch)(step_context_t* ctx, const provider_t* p, const struct provider_elevation* src,
                 const double bbox[4], int size_px, const char* layer, float** out);
    const char* label;
    const char* url;
    const char* layer; // WMS layer or WCS coverage id
    bool fill_holes;   // the model has holes (under buildings, water): fill them
    // Files on a regular grid (driver_xyz_tiles). `url` then holds {x} and {y},
    // the kilometres of the tile's south-west corner.
    double tile_m;  // side of a tile
    double cell_m;  // side of a cell
    int first_year; // `url` holds {year} too: the oldest one to look for
    // Survey classes that lie on the terrain, before the class map; ends with 0
    // (driver_lidar_ground).
    uint8_t ground[5];
    // As for provider_image_t (driver_cog_terrain).
    const provider_survey_t* surveys;
    size_t n_surveys;
    provider_sheet_fn sheet;
} provider_elevation_t;

// Leave out the features whose `property` is `value`.
typedef struct provider_drop_rule {
    const char* property;
    const char* value;
} provider_drop_rule_t;

// One of the files of a source that is published by district.
typedef struct provider_file {
    const char* url;
    const double (*outline)[2]; // lon/lat ring, a kilometre or more around the district
    size_t n_outline;
    // `url` is a zip archive too large to download: the end of the name of the
    // one file to read in it, in lower case. NULL: the whole file at `url`.
    const char* member;
} provider_file_t;

// Polygons (buildings, parcels) as a GeoJSON FeatureCollection in the scene CRS.
typedef struct provider_vector {
    int (*fetch)(step_context_t* ctx, const provider_t* p, const struct provider_vector* src,
                 const double bbox[4], int max_count, uint8_t** out, size_t* out_len);
    const char* label;
    const char* url;
    const char* layer;   // WFS type name; NULL when the URL names the collection
    bool northing_first; // boxes are asked with the northing first (driver_wfs_geojson)
    int epsg;            // when the service knows the scene CRS under another code (driver_wfs_gml)
    int page_size;       // OGC API Features: items per request
    // Words of the error a service answers with where it has nothing (driver_wfs_gml).
    const char* nothing_here;
    const provider_drop_rule_t* drop; // ends with an empty rule; NULL = keep everything
    const provider_file_t* files;     // by district (driver_shapefiles)
    size_t n_files;
} provider_vector_t;

// One survey generation of LiDAR tiles, for drivers that read a static index.
typedef struct provider_tile_index {
    const char* edition; // "AHN6"
    const char* url;     // GeoJSON or shapefile, tile outlines in the scene CRS
    double bounds[4];    // of all its tiles, scene CRS; all 0 when not known
    // For a survey without an index, whose files are named after their place
    // (driver_s3_tiles, driver_archive_tile_index): how the names start, after the folder `url`.
    // {x4} stands for the first four of the six digits of the tile's west side in metres, {y5} for
    // the first five of the seven of its south side, # for any digit. {X2} and {Y2}: only the last
    // two digits of the kilometres; the survey is under 100 km wide. Or the field with the address
    // of a file (driver_arcgis_tile_index).
    const char* name;
    // {bcgs} and {nts}: Canadian map sheets, "092g025_3_4_2" and "083H12SE18SW", with
    // name_epsg 4326.
    int name_epsg;      // CRS of the places in the names; 0: the one of the scene
    bool name_at_north; // the names tell the north-west corner, not the south-west one
    double tile_m;      // side of its tiles, when it is not the usual one of the source
    // Its tiles are cut where the survey before it in the list ends, so that a scene
    // on that line takes the tiles of both.
    bool goes_on;
} provider_tile_index_t;

// COPC tiles covering a bbox. The driver returns `n` JSON objects (malloc'ed
// strings in a malloc'ed array), the elements of copc-tile-urls:
//   {"url","name"}                                       whole file is downloaded
//   {"url","name","edition","range":true,"bbox","version"}  only the byte ranges
//                                                        the bbox needs are read
typedef struct provider_tiles {
    int (*find)(step_context_t* ctx, const provider_t* p, const struct provider_tiles* src,
                const provider_location_t* loc, char*** items, size_t* n);
    const char* label; // "IGN LiDAR HD", names the survey in error reports
    // Query service (WFS driver), or the address of a tile with {x} and {y}, the
    // kilometres of its south-west corner (driver_laz_grid), or the items of a
    // STAC collection (driver_stac_sheets).
    const char* url;
    const char* layer;                    // WFS type name
    const provider_tile_index_t* indexes; // newest first (static index driver)
    size_t n_indexes;
    const char* file_property; // property holding the tile URL
    double tile_m;             // side of a tile (driver_laz_grid, driver_s3_tiles)
} provider_tiles_t;

// ---------------------------------------------------------------------------
// Descriptor
// ---------------------------------------------------------------------------

typedef struct provider_credit {
    const char* label;
    const char* url;
} provider_credit_t;

// LiDAR class code used by a survey → ASPRS code the engine expects.
typedef struct provider_class_map {
    uint8_t from;
    uint8_t to;
} provider_class_map_t;

struct provider {
    const char* id;      // "nl-ahn": ISO country code, then the survey
    const char* country; // "Netherlands"
    // Bump when a change to the descriptor must recompute this provider's
    // scenes (new source, new class map). Other countries keep their caches.
    // Bump the version of canonicalize-location too: its own result is cached.
    int rev;
    int epsg;

    // Territory, as lon/lat rings closed implicitly. The outline is generous
    // (a few hundred metres) at borders and coasts.
    const double (*outline)[2];
    size_t n_outline;
    // Part of the outline this descriptor covers, west <= longitude < east, for a
    // country cut into projection zones. {0, 0}: all of it.
    double lon_range[2];

    provider_tiles_t tiles;
    provider_image_t ortho_rgb;
    provider_image_t ortho_nir;
    provider_elevation_t terrain;
    provider_vector_t buildings; // fetch == NULL → no such data, empty collection
    provider_vector_t parcels;

    const provider_class_map_t* class_map;
    size_t n_class_map;
    // Class of points to leave out of the scene, before the class map: birds,
    // echoes from below the ground. 7 also leaves out 18, the standard's class
    // for noise high above the ground. 0 keeps every point.
    uint8_t noise_class;
    uint8_t more_noise[6]; // other such classes, all below 64; ends with 0

    const provider_credit_t* credits;
    size_t n_credits;
};

// ---------------------------------------------------------------------------
// Registry (registry.c)
// ---------------------------------------------------------------------------

// All compiled-in providers, in selection order.
const provider_t* const* provider_all(size_t* n);

const provider_t* provider_by_id(const char* id);

// Is the point inside a ring closed implicitly?
bool ring_contains_point(const double (*ring)[2], size_t n, double lon, double lat);

// The provider whose territory contains the point, or NULL. Does not look at
// the enabled set, so a place always resolves to the same provider and cached
// scenes stay valid when the operator changes that set.
const provider_t* provider_for_point(double lon, double lat);

// Restrict the engine to a comma-separated list of provider ids, or of their
// beginnings: "de" stands for every German state, "us" for every zone of the
// United States. NULL or ""
// enables all of them (the default). Returns -1 and fills `err` when an id is
// unknown. Call at start-up, before any step runs.
int provider_enable_only(const char* ids_csv, char* err, size_t err_len);
bool provider_is_enabled(const provider_t* p);

// "France, Netherlands": enabled countries, for messages.
void provider_enabled_countries(char* out, size_t out_len);

// ---------------------------------------------------------------------------
// Scene location, as read by steps
// ---------------------------------------------------------------------------

struct provider_location {
    const provider_t* provider;
    double lat, lon;
    double center[2]; // scene CRS
    double radius_m;
    double bbox[4]; // xmin, ymin, xmax, ymax, scene CRS
};

// Parse the canonical-location artifact. Calls step_fail and returns -1 when
// it is missing or malformed.
int provider_read_location(step_context_t* ctx, provider_location_t* out);

// Same, from bytes (unit tests). Returns 0, or -1 with a message in `err`.
int provider_parse_location(const char* json, size_t len, provider_location_t* out, char* err,
                            size_t err_len);

// Recode `n` LiDAR classes in place according to the provider's class map.
// noise_class and more_noise, as the drop_classes of laz_extract_*.
uint64_t provider_drop_classes(const provider_t* p);
void provider_map_classes(const provider_t* p, uint8_t* classes, size_t n);

extern const provider_t provider_fr_ign;
extern const provider_t provider_nl_ahn;
extern const provider_t provider_de_be;
extern const provider_t provider_de_bb;
extern const provider_t provider_de_sn;
extern const provider_t provider_de_sl;
extern const provider_t provider_de_by;
extern const provider_t provider_de_rp;
extern const provider_t provider_de_nw;
extern const provider_t provider_ch_swisstopo;
extern const provider_t provider_be_bru;
extern const provider_t provider_be_vlg;
extern const provider_t provider_ee_maa;
extern const provider_t provider_es_navarra, provider_es_pnoa_29, provider_es_pnoa_30,
    provider_es_pnoa_31, provider_es_canarias, provider_pl_gugik;
extern const provider_t provider_nz_linz;
extern const provider_t provider_ca_on_15; // UTM zone
extern const provider_t provider_ca_on_16;
extern const provider_t provider_ca_on_17;
extern const provider_t provider_ca_on_18;
extern const provider_t provider_ca_qc_17; // UTM zone
extern const provider_t provider_ca_qc_18;
extern const provider_t provider_ca_qc_19;
extern const provider_t provider_ca_qc_20;
extern const provider_t provider_ca_qc_21;
extern const provider_t provider_ca_nb;
extern const provider_t provider_ca_vancouver, provider_ca_chilliwack, provider_ca_edmonton,
    provider_ca_red_deer, provider_ca_winnipeg;
extern const provider_t provider_us_3dep_10; // UTM zone
extern const provider_t provider_us_3dep_11;
extern const provider_t provider_us_3dep_12;
extern const provider_t provider_us_3dep_13;
extern const provider_t provider_us_3dep_14;
extern const provider_t provider_us_3dep_15;
extern const provider_t provider_us_3dep_16;
extern const provider_t provider_us_3dep_17;
extern const provider_t provider_us_3dep_18;
extern const provider_t provider_us_3dep_19;

#endif
