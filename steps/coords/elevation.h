// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_STEPS_COORDS_ELEVATION_H
#define V3_STEPS_COORDS_ELEVATION_H

#include <stdbool.h>
#include <stddef.h>

// Is cell (col, row) of the terrain grid a height? Cells without data hold -99999,
// but where the IGN service enlarges its grid, at a shore, it blends them with the
// heights next to them, into anything in between: -80000, but also -470 or -3. The
// blend fades out within two pixels of the service, up to six cells here, of a
// value that no land has (the lowest, by the Dead Sea, is at -430 m).
static inline bool elevation_is_known(const float* z, size_t cols, size_t rows, size_t col,
                                      size_t row) {
    enum { REACH = 6 };
    const float no_data = -99998.0f, lowest = -500.0f;
    if (!(z[row * cols + col] >= lowest))
        return false;
    for (size_t r = row < REACH ? 0 : row - REACH; r < rows && r <= row + REACH; r++)
        for (size_t c = col < REACH ? 0 : col - REACH; c < cols && c <= col + REACH; c++)
            if (z[r * cols + c] > no_data && z[r * cols + c] < lowest)
                return false;
    return true;
}

#endif
