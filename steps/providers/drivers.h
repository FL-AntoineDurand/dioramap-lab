// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_DRIVERS_H
#define V3_STEPS_PROVIDER_DRIVERS_H

// Protocol drivers: how to talk to a kind of service. Descriptors point to
// these; see provider.h for the contract of each source.

#include <jansson.h>

#include "provider.h"

// WMS 1.3.0 GetMap, image/jpeg.
int driver_wms_jpeg(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                    const double bbox[4], int size_px, const char* layer, uint8_t** out,
                    size_t* out_len);

// WMS with a layer for each survey (src->surveys, the preferred one first; bounds are
// west, south, east, north in degrees). The next layer fills in what one does not show.
int driver_wms_mosaic(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len);
// Where a picture shows the colour for "nothing here", and a few pixels around: 1.
// Returns how many pixels, or SIZE_MAX when out of memory. Exposed for unit tests.
size_t mosaic_nothing_mask(const uint8_t* rgba, int w, int h, uint8_t* mask);

// STAC API with a TiTiler service (Planetary Computer): `url` is the root of
// both, `layer` lists the three bands to use. Takes the newest photographs.
int driver_stac_image(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len);

// Large JPEG 2000 files, one per square tile of a regular grid. Only the parts
// that show the scene are read. `layer` lists the three bands to use, "4,1,2".
int driver_jp2_tiles(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const double bbox[4], int size_px, const char* layer, uint8_t** out,
                     size_t* out_len);

// Surveys made of large GeoTIFF files that can be read in pieces, on a grid of the
// agency's own (`sheet`). Each place shows the first survey of the list that has a
// picture of it. `layer` lists the three bands to use, "4,1,2".
int driver_cog_photos(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len);

// Photographs published as map tiles in PMTiles archives (pmtiles.h), one archive per
// survey: `surveys`, the preferred one first. Only the tiles of the scene are read.
int driver_pmtiles(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                   const double bbox[4], int size_px, const char* layer, uint8_t** out,
                   size_t* out_len);

// ArcGIS map service that shows photographs: `url` is its address.
int driver_arcgis_map(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                      const double bbox[4], int size_px, const char* layer, uint8_t** out,
                      size_t* out_len);

// ArcGIS image services (`surveys`, the preferred one first). What a service leaves
// black, it has no picture of: the next one fills it in. `layer` as above.
int driver_arcgis_image(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                        const double bbox[4], int size_px, const char* layer, uint8_t** out,
                        size_t* out_len);

// Copy the pixels whose bands are all 0 from another picture. Returns how many still
// are after that. At most 8 bands.
size_t fill_empty_pixels(uint8_t* pixels, const uint8_t* other, int bands, size_t n);

// For countries without infrared photographs: a picture made from the colour
// one, whose vegetation index says how green a place is. Leaves come out above
// 0.1, as in a real one, when `leaf_green` suits the photographs: measure it
// against the vegetation points of the survey. Needs `red_channel` = 1.
int driver_greenness(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                     const double bbox[4], int size_px, const char* layer, uint8_t** out,
                     size_t* out_len);

// The picture itself, exposed for unit tests. `radius` in pixels.
int greenness_picture(const uint8_t* rgba, int w, int h, int radius, double leaf_green,
                      uint8_t* rgb);

// WMS 1.3.0 GetMap, image/x-bil;bits=32 (raw float32). Values are passed
// through untouched unless the source asks for hole filling.
int driver_wms_bil(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                   const double bbox[4], int size_px, const char* layer, float** out);

// WCS 2.0.1 GetCoverage, float32 GeoTIFF, resampled by the service.
int driver_wcs_geotiff(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                       const double bbox[4], int size_px, const char* layer, float** out);

// Shared tail of the elevation drivers: no-data and holes. Owns `z`.
int finish_elevation(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                     int size_px, float* z, float** out);

// Text files "x y z" in zip archives, or float32 GeoTIFF files, one per square
// tile of a regular grid.
// Resampled here (bilinear). A tile the agency does not publish is a hole.
int driver_xyz_tiles(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                     const double bbox[4], int size_px, const char* layer, float** out);

// The same kind of files as driver_cog_photos, with float32 heights.
int driver_cog_terrain(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                       const double bbox[4], int size_px, const char* layer, float** out);

// Terrain from the point cloud itself, for places without a terrain service:
// the mean height of the points whose class is in the source's `ground` list.
// Reads the tiles only as deep as the cell size needs.
int driver_lidar_ground(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                        const double bbox[4], int size_px, const char* layer, float** out);

// WFS 2.0.0 GetFeature, GeoJSON output. Passed through untouched when the
// source has no drop rule.
int driver_wfs_geojson(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                       const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// The same for services that only write GML 3. Always rebuilt as GeoJSON.
int driver_wfs_gml(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                   const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// OGC API Features: `url` is the collection's /items endpoint. Follows "next"
// links and applies the drop rules.
int driver_ogc_features(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                        const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// ArcGIS feature service: `url` is the layer, `layer` the fields to return.
int driver_arcgis_features(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                           const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// Identify service of geo.admin.ch (Switzerland): `url` is its address, `layer`
// the layer to ask.
int driver_geoadmin_identify(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                             const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// LiDAR tile index served by a WFS, one feature per tile.
int driver_wfs_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                          const provider_location_t* loc, char*** items, size_t* n);

// LiDAR tile indexes published as whole GeoJSON files, one per survey
// generation. Uses the newest generation among those that cover the most of
// the scene, and never mixes two of them. Tiles are read by byte range.
int driver_geojson_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** items, size_t* n);

// Shapefiles, zipped or not, one per district (`files`). A file is downloaded
// once, and kept for the next scenes. Its attributes are left out.
int driver_shapefiles(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                      const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// True when one of the source's drop rules matches.
bool vector_is_dropped(const provider_vector_t* src, json_t* feature);

// COPC copies in the Open LiDAR Data archive (https://github.com/flai-ai/
// open-lidar-data), which holds surveys of many countries in one layout. Same
// choice between generations as above. `file_property` is "fname". A survey
// without an index is listed by the names of its files (`name`).
int driver_archive_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** items, size_t* n);

// Surveys on OpenTopography: a zipped dBASE table lists the files of each one, with
// their bounds and their address in the field `file_property`. Same choice between
// surveys as above. The files are plain LAZ, downloaded whole.
int driver_opentopo_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                          const provider_location_t* loc, char*** items, size_t* n);

// Surveys whose files are listed by an ArcGIS service, one layer per survey (the `url`
// of the index) with a polygon for each file and its address in the field `name`. Same
// choice between surveys as above. The files are plain LAZ, downloaded whole.
int driver_arcgis_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                             const provider_location_t* loc, char*** items, size_t* n);

// Folders of an S3 bucket whose files are named after their place
// (provider_tile_index_t.name): the bucket itself lists the names.
int driver_s3_tiles(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                    const provider_location_t* loc, char*** out_items, size_t* out_n);

// Does a file name start like `pattern`? Gives the south-west corner it names, in metres. `near`: a
// place of the survey, for names that leave out the first digits.
bool tile_name_corner(const char* pattern, const char* name, const double near[2], double* x,
                      double* y);
// The start that all the names of the tiles at west side `x` have in common.
bool tile_name_prefix(const char* pattern, double x, char* out, size_t out_len);
// The tiles under `bbox` in one page of a bucket's listing, as elements of
// copc-tile-urls. `last`: where the next page starts, "" at the end. Exposed for unit tests.
int s3_page_select(const char* xml, const provider_tile_index_t* ix, double tile_m,
                   const double bbox[4], char*** items, size_t* n, char* last, size_t last_len);

// Surveys published as Entwine Point Tiles (ept.h). `url` lists them as GeoJSON,
// with the outline, the name and the address of each. Takes the newest that
// covers the most of the scene and has points there.
int driver_ept_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                     const provider_location_t* loc, char*** items, size_t* n);

// Plain LAZ files in the scene CRS, one per square tile of a regular grid, alone
// or in a zip archive. A tile the agency does not publish is left out. Such a
// file has no index: it is downloaded whole, and kept for the next scene.
int driver_laz_grid(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                    const provider_location_t* loc, char*** items, size_t* n);

// Sheets of 1 km listed by a STAC collection, whose ids end in "_<east>-<north>",
// the kilometres of the south-west corner. Takes the newest of each sheet: a COPC
// file, or a zipped LAS file, which is downloaded whole.
int driver_stac_sheets(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                       const provider_location_t* loc, char*** items, size_t* n);

// Exposed for unit tests: adds the sheets of one answer to `best`, an object that
// holds the newest item by sheet. Returns -1 when it is not a list of sheets.
int stac_sheets_select(json_t* page, const double bbox[4], json_t* best);

// Polygons of a shapefile whose bounds touch the bbox, in file order. `*hits`
// is malloc'ed. Returns -1 when the bytes are not a polygon shapefile.
typedef struct shapefile_hit {
    uint32_t row;
    size_t at; // where the shape starts in the file
    double bounds[4];
} shapefile_hit_t;
// The type of a shape: a polygon, or one whose points have heights (15) or
// measures (25) too. These come after the rest, and are not read.
static inline bool shape_is_polygon(uint32_t type) {
    return type == 5 || type == 15 || type == 25;
}
int shapefile_find(const uint8_t* shp, size_t len, const double bbox[4], shapefile_hit_t** hits,
                   size_t* n);

// The polygons of a deflated shapefile (`size` bytes once unpacked) whose bounds
// touch `box`, as a malloc'ed shapefile. Never holds the whole file in memory.
// Returns 0, or -1 when it is damaged.
int shapefile_cut(const uint8_t* packed, size_t len, uint64_t size, const double box[4],
                  uint8_t** out, size_t* out_len);

// The shape at `at` as a GeoJSON geometry, or NULL when it is not a sound polygon.
json_t* shapefile_polygon(const uint8_t* shp, size_t len, size_t at);

// Where a text field is in a dBASE file, from the first bytes of the file.
typedef struct dbf_field {
    uint32_t n_rows, first_row, row_len; // rows start at first_row + i * row_len
    uint32_t offset, width;              // inside a row
} dbf_field_t;
int dbf_find_field(const uint8_t* dbf, size_t len, const char* name, dbf_field_t* out);

// Rows of such a table of files whose bounds touch the bbox. `each` gets the bounds
// and the address, and returns -1 to stop. Returns -1 when it did, or when the bytes
// are not such a table.
int dbf_files_in(const uint8_t* dbf, size_t len, const char* file_property, const double bbox[4],
                 int (*each)(void* user, const double bounds[4], const char* url), void* user);

// Tiles of one parsed index that intersect the bbox, as copc-tile-urls
// elements sorted by name, and the share of the bbox they cover (0..1).
// Exposed for unit tests. Returns -1 when the document is not an index.
int tile_index_select(const char* json, size_t len, const char* file_property, const char* edition,
                      const double bbox[4], char*** items, size_t* n, double* coverage);

#endif
