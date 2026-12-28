// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_DRIVERS_H
#define V3_STEPS_PROVIDER_DRIVERS_H

// Protocol drivers: how to talk to a kind of service. Descriptors point to
// these; see provider.h for the contract of each source.

#include "provider.h"

// WMS 1.3.0 GetMap, image/jpeg.
int driver_wms_jpeg(step_context_t* ctx, const provider_t* p, const provider_image_t* src,
                    const double bbox[4], int size_px, const char* layer, uint8_t** out,
                    size_t* out_len);

// WMS 1.3.0 GetMap, image/x-bil;bits=32 (raw float32). Values are passed
// through untouched unless the source asks for hole filling.
int driver_wms_bil(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                   const double bbox[4], int size_px, const char* layer, float** out);

// WCS 2.0.1 GetCoverage, float32 GeoTIFF, resampled by the service.
int driver_wcs_geotiff(step_context_t* ctx, const provider_t* p, const provider_elevation_t* src,
                       const double bbox[4], int size_px, const char* layer, float** out);

// WFS 2.0.0 GetFeature, GeoJSON output, passed through.
int driver_wfs_geojson(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                       const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// OGC API Features: `url` is the collection's /items endpoint. Follows "next"
// links and drops features by status.
int driver_ogc_features(step_context_t* ctx, const provider_t* p, const provider_vector_t* src,
                        const double bbox[4], int max_count, uint8_t** out, size_t* out_len);

// LiDAR tile index served by a WFS, one feature per tile.
int driver_wfs_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                          const provider_location_t* loc, char*** items, size_t* n);

// LiDAR tile indexes published as whole GeoJSON files, one per survey
// generation. Uses the newest generation among those that cover the most of
// the scene, and never mixes two of them. Tiles are read by byte range.
int driver_geojson_tile_index(step_context_t* ctx, const provider_t* p, const provider_tiles_t* src,
                              const provider_location_t* loc, char*** items, size_t* n);

// Tiles of one parsed index that intersect the bbox, as copc-tile-urls
// elements sorted by name, and the share of the bbox they cover (0..1).
// Exposed for unit tests. Returns -1 when the document is not an index.
int tile_index_select(const char* json, size_t len, const char* file_property, const char* edition,
                      const double bbox[4], char*** items, size_t* n, double* coverage);

#endif
