// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_MODELLED_POINTS_H
#define V3_MODELLED_POINTS_H

#include <stddef.h>
#include <stdint.h>

// The points on or under the model of one record (building-model-format.h), as
// ids to free. None when the record has no model. Returns -1 when out of memory.
int modelled_points_of(const uint8_t* record, const double* xyz, const uint8_t* cls, size_t n, uint32_t** ids,
                       size_t* n_ids);

// With the points of all models flagged: flags the small loose pieces next to them.
int modelled_points_flag_small(const double* xyz, const uint8_t* cls, size_t n, uint8_t* flags);

#endif
