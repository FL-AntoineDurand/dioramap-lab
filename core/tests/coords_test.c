// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Sanity check for WGS84 ↔ Lambert-93 conversions. Uses well-known points
// with reference values cross-checked against IGN's calculation service.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "v3/coords.h"

static void check(int cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        exit(1);
    }
}

static int near(double a, double b, double tol) {
    return fabs(a - b) <= tol;
}

int main(void) {
    // Paris, Arc de Triomphe. L93 reference per PROJ 9.4 with the GRS80
    // datum: ≈ (648252.6, 6863984.0). Test tolerance ±1 m.
    double x, y;
    check(wgs84_to_l93(2.2945, 48.8738, &x, &y) == 0, "wgs84_to_l93");
    check(near(x, 648252.6, 1.0), "arc x");
    check(near(y, 6863984.0, 1.0), "arc y");

    // Roundtrip.
    double lon, lat;
    check(l93_to_wgs84(x, y, &lon, &lat) == 0, "l93_to_wgs84");
    check(near(lon, 2.2945, 1e-5), "roundtrip lon");
    check(near(lat, 48.8738, 1e-5), "roundtrip lat");

    // Amersfoort / RD New: the Onze Lieve Vrouwetoren in Amersfoort is the
    // origin of the Dutch grid, (155000, 463000) by definition.
    check(wgs84_to_projected(28992, 5.38720621, 52.15517440, &x, &y) == 0, "RD");
    check(near(x, 155000.0, 1.0), "Amersfoort x");
    check(near(y, 463000.0, 1.0), "Amersfoort y");
    check(projected_to_wgs84(28992, x, y, &lon, &lat) == 0, "RD inverse");
    check(near(lon, 5.38720621, 1e-6) && near(lat, 52.15517440, 1e-6), "RD roundtrip");
    // A CRS declared north-first (EPSG:2180, Poland) still gives (east, north).
    check(wgs84_to_projected(2180, 19.0, 52.0, &x, &y) == 0, "Poland");
    check(near(x, 500000.0, 1.0) && y > 400000.0 && y < 500000.0, "Poland is (east, north)");
    check(wgs84_to_projected(999999, 5.0, 52.0, &x, &y) == -1, "unknown CRS");
    // More CRSs than the per-thread table holds: entries are replaced.
    for (int zone = 28; zone <= 38; zone++)
        check(wgs84_to_projected(25800 + zone, zone * 6 - 183, 50, &x, &y) == 0 &&
                  near(x, 500000.0, 0.01), "UTM central meridian");
    check(wgs84_to_l93(2.2945, 48.8738, &x, &y) == 0 && near(x, 648252.6, 1.0), "L93 again");

    printf("OK\n");
    return 0;
}
