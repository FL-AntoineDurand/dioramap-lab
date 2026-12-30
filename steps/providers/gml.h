// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_PROVIDER_GML_H
#define V3_STEPS_PROVIDER_GML_H

#include <jansson.h>
#include <stddef.h>

// Polygons of a WFS answer in GML 3 (easting first) as an array of GeoJSON
// features. Elements that hold only text become properties, named without their
// namespace. NULL when the text is not a complete feature collection.
json_t* gml_to_features(const char* xml, size_t len);

#endif
