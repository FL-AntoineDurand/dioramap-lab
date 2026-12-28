// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Country providers: choice by place, enabled set, scene location, tile
// index selection, terrain rasters. No network.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3/coords.h"

#include "drivers.h"
#include "provider.h"
#include "raster.h"

static void check(int cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        exit(1);
    }
}

static void expect_place(double lat, double lon, const char* id, const char* what) {
    const provider_t* p = provider_for_point(lon, lat);
    check(id ? p && strcmp(p->id, id) == 0 : p == NULL, what);
}

static void test_places(void) {
    expect_place(48.8530, 2.3499, "fr-ign", "Paris");
    expect_place(42.6977, 9.4509, "fr-ign", "Bastia");
    expect_place(48.3904, -4.4861, "fr-ign", "Brest");
    expect_place(51.0344, 2.3768, "fr-ign", "Dunkirk");
    expect_place(48.5734, 7.7521, "fr-ign", "Strasbourg");
    expect_place(52.0114, 4.3603, "nl-ahn", "Delft");
    expect_place(53.2194, 6.5665, "nl-ahn", "Groningen");
    expect_place(50.8514, 5.6910, "nl-ahn", "Maastricht, inside the French rectangle");
    expect_place(51.4425, 3.5736, "nl-ahn", "Vlissingen");
    expect_place(53.0833, 4.8000, "nl-ahn", "Texel");
    expect_place(52.5200, 13.4050, NULL, "Berlin");
    expect_place(40.4168, -3.7038, NULL, "Madrid");
}

static void test_descriptors(void) {
    size_t n;
    const provider_t* const* all = provider_all(&n);
    for (size_t i = 0; i < n; i++) {
        const provider_t* p = all[i];
        check(provider_by_id(p->id) == p, "ids are unique");
        check(p->epsg > 0 && p->n_outline >= 3 && p->n_credits > 0, "descriptor is complete");
        check(p->tiles.find && p->ortho_rgb.fetch && p->ortho_nir.fetch && p->terrain.fetch,
              "sources every pipeline needs");
        // The scene CRS is projected and metric at the middle of the outline.
        double lon = 0, lat = 0, x, y, x2, y2;
        for (size_t k = 0; k < p->n_outline; k++) {
            lon += p->outline[k][0] / (double)p->n_outline;
            lat += p->outline[k][1] / (double)p->n_outline;
        }
        check(wgs84_to_projected(p->epsg, lon, lat, &x, &y) == 0, "projects");
        check(wgs84_to_projected(p->epsg, lon, lat + 0.001, &x2, &y2) == 0, "projects");
        check(fabs(y2 - y - 111.2) < 1.0 && fabs(x2 - x) < 15, "metres, north up");
    }
    check(provider_by_id("xx-none") == NULL && provider_by_id(NULL) == NULL, "unknown id");
}

static void test_enable(void) {
    char err[128] = {0}, names[128];
    check(provider_enable_only("fr-ign", err, sizeof(err)) == 0, "enable one");
    check(provider_is_enabled(&provider_fr_ign), "France on");
    check(!provider_is_enabled(&provider_nl_ahn), "Netherlands off");
    expect_place(52.0114, 4.3603, "nl-ahn", "the choice does not depend on the enabled set");
    provider_enabled_countries(names, sizeof(names));
    check(strcmp(names, "France") == 0, names);
    check(provider_enable_only("fr-ign,atlantis", err, sizeof(err)) == -1, "unknown id refused");
    check(strstr(err, "atlantis") != NULL, err);
    check(provider_enable_only(NULL, err, sizeof(err)) == 0, "all");
    provider_enabled_countries(names, sizeof(names));
    check(strcmp(names, "France, Netherlands") == 0, names);
}

static void test_location(void) {
    char err[200];
    provider_location_t loc;
    const char* fr = "{\"lat\":48.5,\"lon\":-2.5,\"radius_m\":75,\"center_l93_x\":300010.0,"
                     "\"center_l93_y\":6840010.0,\"bbox_l93\":[1,2,3,4]}";
    check(provider_parse_location(fr, strlen(fr), &loc, err, sizeof(err)) == 0, "French location");
    check(loc.provider == &provider_fr_ign && loc.bbox[2] == 3 && loc.radius_m == 75, "fields");
    const char* nl = "{\"provider\":\"nl-ahn\",\"center_l93_x\":1,\"center_l93_y\":2,"
                     "\"bbox_l93\":[1,2,3,4]}";
    check(provider_parse_location(nl, strlen(nl), &loc, err, sizeof(err)) == 0, "Dutch location");
    check(loc.provider == &provider_nl_ahn, "Dutch provider");
    const char* bad[] = {"{", "{}", "{\"provider\":\"zz\",\"bbox_l93\":[1,2,3,4]}",
                         "{\"bbox_l93\":[1,2,3],\"center_l93_x\":1,\"center_l93_y\":2}"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        check(provider_parse_location(bad[i], strlen(bad[i]), &loc, err, sizeof(err)) == -1,
              bad[i]);
}

static void test_classes(void) {
    uint8_t c[] = {1, 2, 6, 26, 9};
    provider_map_classes(&provider_fr_ign, c, 5);
    check(c[3] == 26, "French classes are left alone");
    provider_map_classes(&provider_nl_ahn, c, 5);
    check(c[0] == 1 && c[1] == 2 && c[2] == 6 && c[3] == 17 && c[4] == 9, "AHN 26 is a bridge");
}

#define TILE(name, x, y)                                                                           \
    "{\"type\":\"Feature\",\"properties\":{\"file\":\"https://h/" name "\",\"sha256\":\"s-" name   \
    "\"},\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[[[" #x "001," #y "000],[" #x          \
    "999," #y "000],[" #x "999," #y "999],[" #x "001," #y "999],[" #x "001," #y "000]]]}}"

static void test_tile_index(void) {
    const char* index = "{\"type\":\"FeatureCollection\",\"features\":[" TILE(
        "b.laz", 85, 447) "," TILE("a.laz", 84, 447) "," TILE("c.laz", 90, 447) "]}";
    char** items;
    size_t n;
    double cov;
    const double inside[4] = {84425, 447425, 84575, 447575};
    check(tile_index_select(index, strlen(index), "file", "E9", inside, &items, &n, &cov) == 0,
          "parses");
    check(n == 1 && cov == 1.0, "one tile covers the scene");
    check(strcmp(items[0], "{\"url\":\"https://h/a.laz\",\"name\":\"a.laz\",\"edition\":\"E9\","
                           "\"range\":true,\"bbox\":[84425.0,447425.0,84575.0,447575.0],"
                           "\"version\":\"s-a.laz\"}") == 0,
          items[0]);
    free(items[0]);
    free(items);

    const double corner[4] = {84925, 447925, 85075, 448075};
    check(tile_index_select(index, strlen(index), "file", "E9", corner, &items, &n, &cov) == 0,
          "parses");
    check(n == 2 && strstr(items[0], "a.laz") && strstr(items[1], "b.laz"), "sorted by name");
    check(cov > 0.4 && cov < 0.6, "the north half of the scene is not covered");
    free(items[0]);
    free(items[1]);
    free(items);

    const double nowhere[4] = {10, 10, 20, 20};
    check(tile_index_select(index, strlen(index), "file", "E9", nowhere, &items, &n, &cov) == 0 &&
              n == 0 && cov == 0,
          "no tile");
    free(items);
    check(tile_index_select("<html>", 6, "file", "E9", inside, &items, &n, &cov) == -1, "not JSON");
}

static void test_fill_holes(void) {
    enum { W = 8, H = 4 };
    float z[W * H];
    for (int i = 0; i < W * H; i++)
        z[i] = (float)(i % W); // slope to the east
    z[0] = NAN;
    z[1] = 3.4028235e38f;
    z[10] = -9999.0f;
    z[11] = -INFINITY;
    check(raster_normalise_no_data(z, W * H) == W * H - 4, "four cells without data");
    check(z[0] == PROVIDER_NO_DATA_M && z[11] == PROVIDER_NO_DATA_M, "one sentinel");
    check(raster_fill_holes(z, W, H) == 0, "fills");
    check(z[2] == 2 && z[12] == 4, "known heights are untouched");
    check(fabsf(z[10] - 2) < 0.5f && fabsf(z[11] - 3) < 0.5f, "holes follow the slope");
    for (int i = 0; i < W * H; i++)
        z[i] = PROVIDER_NO_DATA_M;
    check(raster_fill_holes(z, W, H) == -1, "nothing to fill from");
}

// 3 × 2 float32, one strip per row, as a hand-built little-endian TIFF.
static size_t make_tiff(uint8_t* out, uint16_t bits) {
    const uint32_t entries[][4] = {
        {256, 4, 1, 3},   {257, 4, 1, 2}, {258, 3, 1, bits}, {259, 3, 1, 1},   {262, 3, 1, 1},
        {273, 4, 2, 200}, {277, 3, 1, 1}, {278, 4, 1, 1},    {279, 4, 2, 208}, {339, 3, 1, 3},
    };
    const uint16_t n = sizeof(entries) / sizeof(entries[0]);
    memset(out, 0, 256);
    memcpy(out, "II*\0\x08\0\0\0", 8);
    memcpy(out + 8, &n, 2);
    for (size_t i = 0; i < n; i++) {
        const uint16_t tag = (uint16_t)entries[i][0], type = (uint16_t)entries[i][1];
        memcpy(out + 10 + i * 12, &tag, 2);
        memcpy(out + 12 + i * 12, &type, 2);
        memcpy(out + 14 + i * 12, &entries[i][2], 8);
    }
    const uint32_t offsets[2] = {216, 228}, counts[2] = {12, 12};
    const float z[6] = {1, 2, 3, 4, 5, 6.5f};
    memcpy(out + 200, offsets, 8);
    memcpy(out + 208, counts, 8);
    memcpy(out + 216, z, 24);
    return 240;
}

static void test_geotiff(void) {
    uint8_t tif[256];
    char err[160] = {0};
    size_t len = make_tiff(tif, 32);
    float* z = geotiff_decode_f32(tif, len, 3, 2, err, sizeof(err));
    check(z != NULL, err);
    check(z[0] == 1 && z[2] == 3 && z[3] == 4 && z[5] == 6.5f, "values, first row first");
    free(z);
    check(!geotiff_decode_f32(tif, len, 4, 2, err, sizeof(err)), "another size is refused");
    check(!geotiff_decode_f32(tif, len - 8, 3, 2, err, sizeof(err)), "truncated file is refused");
    len = make_tiff(tif, 16);
    check(!geotiff_decode_f32(tif, len, 3, 2, err, sizeof(err)), "16-bit file is refused");
    check(!geotiff_decode_f32((const uint8_t*)"<xml/>", 6, 3, 2, err, sizeof(err)), "XML");
}

int main(void) {
    test_places();
    test_descriptors();
    test_enable();
    test_location();
    test_classes();
    test_tile_index();
    test_fill_holes();
    test_geotiff();
    printf("OK\n");
    return 0;
}
