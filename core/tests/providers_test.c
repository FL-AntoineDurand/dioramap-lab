// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Country providers: choice by place, enabled set, scene location, tile
// index selection, terrain rasters. No network.

#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tiffio.h>
#include <unistd.h>
#include <zlib.h>

#include <webp/encode.h>

#include "v3/coords.h"
#include "v3/lazperf.h"

#include "cog.h"
#include "drivers.h"
#include "ept.h"
#include "gml.h"
#include "jp2-tiles.h"
#include "jpeg_decode.h"
#include "pmtiles.h"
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
    expect_place(52.5200, 13.4050, "de-be", "Berlin");
    expect_place(52.4390, 13.2230, "de-be", "Berlin-Zehlendorf");
    expect_place(52.3906, 13.0645, "de-bb", "Potsdam, next to Berlin");
    expect_place(51.7597, 14.3336, "de-bb", "Cottbus");
    expect_place(53.3165, 13.8625, "de-bb", "Prenzlau");
    expect_place(51.6164, 13.0861, "de-sn", "on the border with Brandenburg, inside both outlines");
    expect_place(51.0519, 13.7416, "de-sn", "Dresden");
    expect_place(51.3397, 12.3731, "de-sn", "Leipzig");
    expect_place(51.4825, 11.9700, NULL, "Halle, next to Saxony");
    expect_place(49.9988, 8.2738, "de-rp", "Mainz");
    expect_place(49.7597, 6.6440, "de-rp", "Trier, inside the French rectangle");
    expect_place(50.3643, 7.6060, "de-rp", "Koblenz");
    expect_place(50.9413, 6.9583, "de-nw", "Cologne");
    expect_place(51.9625, 7.6257, "de-nw", "Münster");
    expect_place(50.7753, 6.0839, "de-nw", "Aachen");
    expect_place(52.0302, 8.5325, "de-nw", "Bielefeld");
    expect_place(50.0782, 8.2398, "fr-ign", "Wiesbaden, across the Rhine from Mainz");
    expect_place(46.9466, 7.4443, "ch-swisstopo", "Bern");
    expect_place(46.2010, 6.1486, "ch-swisstopo", "Geneva, inside the French rectangle");
    expect_place(47.5565, 7.5925, "ch-swisstopo", "Basel, inside the French rectangle");
    expect_place(47.1393, 9.5228, "ch-swisstopo", "Vaduz, Liechtenstein");
    expect_place(46.0037, 8.9511, "ch-swisstopo", "Lugano");
    expect_place(45.8992, 6.1294, "fr-ign", "Annecy");
    expect_place(47.5900, 7.5600, "fr-ign", "Saint-Louis, next to Basel");
    expect_place(46.1935, 6.2350, "fr-ign", "Annemasse, next to Geneva");
    expect_place(47.5437, 9.6835, "de-by", "Lindau, across the lake from Switzerland");
    expect_place(49.2354, 6.9960, "de-sl", "Saarbruecken, inside the French rectangle");
    expect_place(49.4736, 6.3697, "de-sl", "Perl");
    expect_place(49.1886, 6.9003, "fr-ign", "Forbach, next to Saarbruecken");
    expect_place(49.2190, 6.9210, "fr-ign", "Schoeneck, across the street from Saarbruecken");
    expect_place(48.1386, 11.5736, "de-by", "Munich");
    expect_place(49.9760, 9.1420, "de-by", "Aschaffenburg");
    expect_place(50.3135, 11.9128, "de-by", "Hof");
    expect_place(47.4420, 11.2620, "de-by", "Mittenwald");
    expect_place(48.4600, 10.0080, NULL, "Dornstadt, west of Bavaria");
    expect_place(47.8095, 13.0550, NULL, "Salzburg");
    expect_place(50.4950, 12.1380, "de-sn", "Plauen, next to Bavaria");
    expect_place(59.4372, 24.7453, "ee-maa", "Tallinn");
    expect_place(58.3806, 26.7224, "ee-maa", "Tartu");
    expect_place(57.8050, 23.2450, "ee-maa", "Ruhnu, an island far from the coast");
    expect_place(57.7700, 26.0000, NULL, "Valka, across the Latvian border");
    expect_place(51.0545, 3.7224, "be-vlg", "Ghent, inside the French rectangle");
    expect_place(50.8467, 4.3525, "be-bru", "Brussels");
    expect_place(51.2320, 2.9130, "be-vlg", "Ostend");
    expect_place(50.7570, 5.7800, "be-vlg", "Voeren, apart from the rest of Flanders");
    expect_place(51.4420, 4.9290, "nl-ahn", "Baarle-Nassau");
    expect_place(53.5511, 9.9937, NULL, "Hamburg");
    expect_place(40.4168, -3.7038, "es-pnoa-30", "Madrid");
    expect_place(41.6561, -0.8773, "es-pnoa-30", "Zaragoza");
    expect_place(41.3874, 2.1686, "es-pnoa-31", "Barcelona");
    expect_place(39.5696, 2.6502, "es-pnoa-31", "Palma, across the sea");
    expect_place(42.8782, -8.5448, "es-pnoa-29", "Santiago de Compostela");
    expect_place(35.8894, -5.3165, "es-pnoa-30", "Ceuta");
    expect_place(35.2923, -2.9381, "es-pnoa-30", "Melilla");
    expect_place(28.4682, -16.2546, "es-canarias", "Santa Cruz de Tenerife");
    check(provider_by_id("es-canarias")->buildings.epsg == 32628, "the cadastre's code there");
    expect_place(43.3390, -1.7890, "es-pnoa-30", "Irun");
    expect_place(50.0617, 19.9373, "pl-gugik", "Kraków");
    expect_place(54.3486, 18.6532, "pl-gugik", "Gdańsk");
    expect_place(51.1520, 15.0050, "pl-gugik", "Zgorzelec, across the river from Görlitz");
    expect_place(51.1528, 14.9870, "de-sn", "Görlitz");
    expect_place(42.8170, -1.6440, "es-navarra", "Pamplona");
    expect_place(42.4668, -2.4455, "es-pnoa-30", "Logroño, beside Navarra");
    expect_place(43.3560, -1.7740, "fr-ign", "Hendaye, across the river");
    expect_place(42.4317, 1.9283, "es-pnoa-31", "Puigcerdà");
    expect_place(42.4330, 1.9440, "fr-ign", "Bourg-Madame, across the border");
    expect_place(42.4640, 1.9800, "fr-ign", "Llívia, inside France");
    expect_place(42.4640, 2.8630, "fr-ign", "Le Perthus, up to the border");
    expect_place(42.8950, -0.0960, "fr-ign", "Cauterets, in the Pyrenees");
    expect_place(38.7223, -9.1393, NULL, "Lisbon");
    expect_place(40.7484, -73.9857, "us-3dep-18", "New York");
    expect_place(25.7780, -80.1330, "us-3dep-17", "Miami Beach");
    expect_place(41.8790, -87.6360, "us-3dep-16", "Chicago");
    expect_place(39.7393, -104.9848, "us-3dep-13", "Denver");
    expect_place(34.0553, -118.2498, "us-3dep-11", "Los Angeles");
    expect_place(47.6205, -122.3493, "us-3dep-10", "Seattle");
    expect_place(44.3100, -69.7795, "us-3dep-19", "Augusta, Maine");
    expect_place(39.0, -96.0001, "us-3dep-14", "Kansas, just west of a zone border");
    expect_place(39.0, -96.0, "us-3dep-15", "Kansas, on the zone border");
    expect_place(42.3314, -83.0458, "us-3dep-17", "Detroit");
    expect_place(42.3000, -83.0300, "ca-on-17", "Windsor, across the river from Detroit");
    expect_place(32.7157, -117.1611, "us-3dep-11", "San Diego");
    expect_place(32.5149, -117.0382, NULL, "Tijuana");
    expect_place(43.6532, -79.3832, "ca-on-17", "Toronto");
    expect_place(45.4236, -75.7009, "ca-on-18", "Ottawa");
    expect_place(45.4765, -75.7013, "ca-qc-18", "Gatineau, across the river");
    expect_place(43.0962, -79.0377, "us-3dep-17", "Niagara Falls, New York");
    expect_place(43.0896, -79.0849, "ca-on-17", "Niagara Falls, Ontario");
    expect_place(48.6110, -93.4000, "ca-on-15", "Fort Frances");
    expect_place(48.6000, -93.4100, "us-3dep-15", "International Falls");
    expect_place(46.5110, -84.3350, "ca-on-16", "Sault Ste. Marie, Ontario");
    expect_place(44.1628, -77.6500, "ca-on-17", "surveys of zone 17 go beyond it");
    expect_place(46.8123, -71.2050, "ca-qc-19", "Quebec City");
    expect_place(48.2360, -79.0200, "ca-qc-17", "Rouyn-Noranda");
    expect_place(48.1230, -65.8300, "ca-qc-20", "Carleton");
    expect_place(48.0060, -66.6730, "ca-nb", "Campbellton");
    expect_place(47.3690, -68.3230, "ca-nb", "Edmundston");
    expect_place(47.3560, -68.3300, "us-3dep-19", "Madawaska, across the river");
    expect_place(45.2730, -66.0620, "ca-nb", "Saint John");
    expect_place(46.0880, -64.7780, "ca-nb", "Moncton");
    expect_place(44.7000, -66.8000, "ca-nb", "Grand Manan");
    expect_place(45.1900, -67.2780, "us-3dep-19", "Calais, Maine");
    expect_place(45.1950, -67.2770, "ca-nb", "St. Stephen, across the bridge");
    expect_place(46.1300, -67.8400, "us-3dep-19", "Houlton, Maine");
    expect_place(46.1510, -67.6000, "ca-nb", "Woodstock");
    expect_place(44.8600, -66.9850, "us-3dep-19", "Lubec, Maine");
    expect_place(44.8800, -66.9500, "ca-nb", "Campobello Island");
    expect_place(45.8300, -64.2100, NULL, "Amherst, Nova Scotia");
    expect_place(49.2827, -123.1207, "ca-vancouver", "Vancouver");
    expect_place(49.2488, -122.9805, "ca-vancouver", "Burnaby");
    expect_place(49.1666, -123.1336, NULL, "Richmond, no free photographs");
    expect_place(49.1680, -121.9510, "ca-chilliwack", "Chilliwack");
    expect_place(53.5444, -113.4909, "ca-edmonton", "Edmonton");
    expect_place(52.2690, -113.8110, "ca-red-deer", "Red Deer");
    expect_place(49.8951, -97.1384, "ca-winnipeg", "Winnipeg");
    expect_place(51.0447, -114.0719, NULL, "Calgary");
    expect_place(45.0050, -74.7300, "ca-on-18", "Cornwall Island");
    expect_place(44.9950, -71.8000, "us-3dep-19", "Vermont");
    expect_place(-36.8485, 174.7633, "nz-linz", "Auckland");
    expect_place(-41.2865, 174.7762, "nz-linz", "Wellington");
    expect_place(-34.4270, 172.6810, "nz-linz", "Cape Reinga");
    expect_place(-37.6890, 178.5480, "nz-linz", "East Cape");
    expect_place(-46.9000, 168.1300, "nz-linz", "Oban, Stewart Island");
    expect_place(-45.4160, 166.8000, "nz-linz", "Doubtful Sound");
    expect_place(-33.8688, 151.2093, NULL, "Sydney");
    expect_place(61.2181, -149.9003, NULL, "Anchorage, left out");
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
        if (p->lon_range[0] < p->lon_range[1])
            lon = (p->lon_range[0] + p->lon_range[1]) / 2;
        check(wgs84_to_projected(p->epsg, lon, lat, &x, &y) == 0, "projects");
        check(wgs84_to_projected(p->epsg, lon, lat + 0.001, &x2, &y2) == 0, "projects");
        check(fabs(y2 - y - 111.2) < 1.0 && fabs(x2 - x) < 15, "metres, north up");
    }
    check(provider_by_id("xx-none") == NULL && provider_by_id(NULL) == NULL, "unknown id");
}

static void test_enable(void) {
    char err[128] = {0}, names[512];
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
    check(strcmp(names,
                 "France, Netherlands, Germany (Berlin), "
                 "Germany (Saxony), Germany (Brandenburg), Germany (Saarland), "
                 "Germany (Bavaria), Germany (Rhineland-Palatinate), Estonia, "
                 "Belgium (Brussels), "
                 "Belgium (Flanders), Switzerland, Canada, United States, New Zealand, Spain, "
                 "Poland, Germany (North Rhine-Westphalia)") == 0,
          names);
    check(provider_enable_only("us,de-be", err, sizeof(err)) == 0, "a whole country");
    check(provider_is_enabled(&provider_us_3dep_10) && provider_is_enabled(&provider_us_3dep_19),
          "every zone of the country");
    check(!provider_is_enabled(&provider_de_sn), "but not another German state");
    check(provider_enable_only("u", err, sizeof(err)) == -1, "not half a word");
    check(provider_enable_only(NULL, err, sizeof(err)) == 0, "all again");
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
    check(provider_drop_classes(&provider_fr_ign) == LAZ_DROP_NONE &&
              provider_drop_classes(&provider_nl_ahn) == LAZ_DROP_NONE,
          "France and the Netherlands keep every point");
    check(provider_drop_classes(&provider_de_be) == LAZ_DROP_NOISE, "Berlin marks noise");
    check(provider_drop_classes(&provider_de_sl) == LAZ_DROP(30), "another code for noise");
    check(provider_drop_classes(&provider_es_navarra) ==
              (LAZ_DROP_NOISE | LAZ_DROP(10) | LAZ_DROP(11) | LAZ_DROP(17) | LAZ_DROP(27) |
               LAZ_DROP(28)),
          "Navarra has several");
    check(c[0] == 1 && c[1] == 2 && c[2] == 6 && c[3] == 17 && c[4] == 9, "AHN 26 is a bridge");
    uint8_t b[] = {1, 2, 5, 9};
    provider_map_classes(&provider_de_be, b, 4);
    check(b[0] == 1 && b[1] == 2 && b[2] == 1 && b[3] == 9, "Berlin 5 is not only vegetation");
    uint8_t w[] = {3, 26};
    provider_map_classes(&provider_ch_swisstopo, w, 2);
    check(w[0] == 3 && w[1] == 6, "Swiss walls are building");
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

static void put32(uint8_t* p, uint32_t v, bool big_endian) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (big_endian ? 24 - 8 * i : 8 * i));
}

// Header, then one record per tile: a null shape, then two squares.
static size_t make_shapefile(uint8_t* out) {
    memset(out, 0, 512);
    put32(out, 9994, true);
    put32(out + 32, 5, false);
    size_t o = 100;
    put32(out + o, 1, true);
    put32(out + o + 4, 2, true);
    o += 8 + 4;
    for (int i = 0; i < 2; i++) {
        const double b[4] = {1000.0 * i, 0, 1000.0 * i + 1000, 1000};
        put32(out + o, 2 + (uint32_t)i, true);
        put32(out + o + 4, 18, true);
        put32(out + o + 8, 5, false);
        memcpy(out + o + 12, b, sizeof(b));
        o += 8 + 36;
    }
    return o;
}

// The record of a polygon with `n` rings of `len[k]` points each.
static size_t make_polygon(uint8_t* out, const double* xy, const uint32_t* len, uint32_t n) {
    uint32_t total = 0;
    put32(out, 5, false);
    memset(out + 4, 0, 32);
    put32(out + 36, n, false);
    for (uint32_t k = 0; k < n; k++) {
        put32(out + 44 + 4 * (size_t)k, total, false);
        total += len[k];
    }
    put32(out + 40, total, false);
    memcpy(out + 44 + 4 * (size_t)n, xy, (size_t)total * 16);
    return 44 + 4 * (size_t)n + (size_t)total * 16;
}

static void test_shapefile_polygon(void) {
    // Two houses, clockwise, then the courtyard of the first one.
    static const double k_rings[] = {0,  0, 0,  9, 9, 9, 9, 0, 0, 0, 20, 0, 20, 5,
                                     25, 0, 20, 0, 3, 3, 6, 3, 6, 6, 3,  6, 3,  3};
    static const uint32_t k_len[] = {5, 4, 5};
    uint8_t rec[512];
    size_t len = make_polygon(rec + 8, k_rings, k_len, 3) + 8;
    json_t* g = shapefile_polygon(rec, len, 8);
    char* txt = json_dumps(g, JSON_COMPACT | JSON_REAL_PRECISION(12));
    check(txt && strcmp(txt, "{\"type\":\"MultiPolygon\",\"coordinates\":[[[[0.0,0.0],[0.0,9.0],"
                             "[9.0,9.0],[9.0,0.0],[0.0,0.0]],[[3.0,3.0],[6.0,3.0],[6.0,6.0],"
                             "[3.0,6.0],[3.0,3.0]]],[[[20.0,0.0],[20.0,5.0],[25.0,0.0],"
                             "[20.0,0.0]]]]}") == 0,
          "the hole goes to the house around it");
    free(txt);
    json_decref(g);
    for (size_t cut = 0; cut < len; cut++)
        check(!shapefile_polygon(rec, cut, 8), "truncated record");
    put32(rec + 8 + 44 + 4, 99, false);
    check(!shapefile_polygon(rec, len, 8), "a ring that starts after the last point");

    len = make_polygon(rec, k_rings, k_len, 1);
    g = shapefile_polygon(rec, len, 0);
    check(g && strcmp(json_string_value(json_object_get(g, "type")), "Polygon") == 0, "one ring");
    json_decref(g);
    put32(rec, 0, false);
    check(!shapefile_polygon(rec, len, 0), "null shape");
}

// Every place of a provider lies in a file of a source published by district.
static void test_district_files(void) {
    static const double k_places[][2] = {
        {48.1386, 11.5736}, {47.5437, 9.6835},  {48.5742, 13.4648},
        {49.0197, 12.0975}, {49.9450, 11.5790}, {49.4580, 11.0757},
        {49.9760, 9.1420},  {50.3135, 11.9128}, {47.4420, 11.2620}};
    const provider_vector_t* src = &provider_de_by.buildings;
    for (size_t i = 0; i < sizeof(k_places) / sizeof(k_places[0]); i++) {
        size_t n = 0;
        for (size_t k = 0; k < src->n_files; k++)
            n += ring_contains_point(src->files[k].outline, src->files[k].n_outline, k_places[i][1],
                                     k_places[i][0]);
        check(n >= 1 && n <= 2, "one district, or two near their border");
    }
}

static void test_shapefile(void) {
    uint8_t shp[512];
    const size_t len = make_shapefile(shp);
    shapefile_hit_t* hits;
    size_t n;
    const double inside[4] = {1400, 400, 1500, 500}, both[4] = {900, 400, 1100, 500};
    check(shapefile_find(shp, len, inside, &hits, &n) == 0 && n == 1, "one tile");
    check(hits[0].row == 2 && hits[0].bounds[2] == 2000, "rows count null shapes");
    free(hits);
    check(shapefile_find(shp, len, both, &hits, &n) == 0 && n == 2 && hits[0].row == 1, "two");
    free(hits);
    check(shapefile_find(shp, len - 10, inside, &hits, &n) == -1, "truncated file is refused");
    check(shapefile_find((const uint8_t*)"<xml/>", 6, inside, &hits, &n) == -1, "XML");

    uint8_t dbf[97] = {0};
    put32(dbf + 4, 3, false);
    dbf[8] = 97;
    dbf[10] = 1 + 4 + 20;
    memcpy(dbf + 32, "id", 2);
    dbf[32 + 16] = 4;
    memcpy(dbf + 64, "fname", 5);
    dbf[64 + 16] = 20;
    dbf[96] = 0x0D;
    dbf_field_t f;
    check(dbf_find_field(dbf, sizeof(dbf), "fname", &f) == 0, "finds the field");
    check(f.n_rows == 3 && f.first_row == 97 && f.row_len == 25 && f.offset == 5 && f.width == 20,
          "field position");
    check(dbf_find_field(dbf, sizeof(dbf), "nope", &f) == -1, "no such field");
    check(dbf_find_field(dbf, 10, "fname", &f) == -1, "truncated header");
}

// Raw deflate, as in a zip archive.
static size_t deflated(const uint8_t* in, size_t len, uint8_t* out, size_t cap) {
    z_stream z = {.next_in = (z_const Bytef*)(uintptr_t)in, .avail_in = (uInt)len};
    check(deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK, "deflate");
    z.next_out = out;
    z.avail_out = (uInt)cap;
    check(deflate(&z, Z_FINISH) == Z_STREAM_END, "deflates");
    deflateEnd(&z);
    return cap - z.avail_out;
}

static void test_shapefile_cut(void) {
    uint8_t shp[512], packed[600];
    const size_t len = make_shapefile(shp);
    size_t n = deflated(shp, len, packed, sizeof(packed));
    const double second[4] = {1400, 400, 1500, 500}, none[4] = {5000, 0, 6000, 1};
    uint8_t* out;
    size_t out_len;
    check(shapefile_cut(packed, n, len, second, &out, &out_len) == 0, "cuts");
    check(out_len == 100 + 44 && memcmp(out + 100, shp + len - 44, 44) == 0, "one shape is left");
    shapefile_hit_t* hits;
    size_t n_hits;
    check(shapefile_find(out, out_len, second, &hits, &n_hits) == 0 && n_hits == 1,
          "the result is a shapefile");
    free(hits);
    free(out);
    check(shapefile_cut(packed, n, len, none, &out, &out_len) == 0 && out_len == 100, "no shape");
    free(out);
    check(shapefile_cut(packed, n - 5, len, second, &out, &out_len) == -1, "cut archive");
    check(shapefile_cut(packed, n, len + 1, second, &out, &out_len) == -1, "another length");
    n = deflated(shp, len - 10, packed, sizeof(packed));
    check(shapefile_cut(packed, n, len - 10, second, &out, &out_len) == -1, "half a record");
    n = deflated((const uint8_t*)"<xml/>", 6, packed, sizeof(packed));
    check(shapefile_cut(packed, n, 6, second, &out, &out_len) == -1, "XML");

    // Longer than the pieces it is unpacked in: 60 000 squares of 1 m in a row.
    enum { MANY = 60000, REC = 44 };
    const size_t big_len = 100 + (size_t)MANY * REC;
    uint8_t* big = calloc(1, big_len);
    uint8_t* big_packed = malloc(big_len);
    check(big && big_packed, "memory");
    memcpy(big, shp, 100);
    put32(big + 32, 15, false); // with heights
    for (uint32_t i = 0; i < MANY; i++) {
        uint8_t* rec = big + 100 + (size_t)i * REC;
        const double b[4] = {i, 0, i + 1.0, 1};
        put32(rec, i + 1, true);
        put32(rec + 4, 18, true);
        put32(rec + 8, 15, false);
        memcpy(rec + 12, b, sizeof(b));
    }
    n = deflated(big, big_len, big_packed, big_len);
    const double far[4] = {41000.5, 0, 41002.5, 1};
    check(shapefile_cut(big_packed, n, big_len, far, &out, &out_len) == 0, "large file");
    check(out_len == 100 + 3 * REC &&
              memcmp(out + 100, big + 100 + (size_t)41000 * REC, 3 * REC) == 0,
          "three neighbours");
    check(shapefile_find(out, out_len, far, &hits, &n_hits) == 0 && n_hits == 3, "with heights");
    free(hits);
    free(out);
    free(big);
    free(big_packed);
}

#define SHEET(id, date, file)                                                                      \
    "{\"id\":\"" id "\",\"properties\":{\"datetime\":\"" date                                      \
    "\"},\"assets\":{\"a\":{\"href\":\"https://h/" file "\"}}}"

static void test_stac_sheets(void) {
    json_error_t je;
    json_t* page = json_loads(
        "{\"features\":[" SHEET("s_2019_2600-1199", "2019-01-01T00:00:00Z", "old.las.zip") "," SHEET(
            "s_2024_2600-1199", "2024-01-01T00:00:00Z",
            "new.copc.laz") "," SHEET("s_2021_2600-1199", "2021-01-01T00:00:00Z",
                                      "mid.las.zip") "," SHEET("s_2025_2600-1199",
                                                               "2025-01-01T00:00:00Z",
                                                               "picture.tif") "," SHEET("s_2020_"
                                                                                        "2601-1199",
                                                                                        "2020-01-"
                                                                                        "01T00:00:"
                                                                                        "00Z",
                                                                                        "east.las."
                                                                                        "zip") "," SHEET("s_2020_2602-1199",
                                                                                                         "2020-01-01T00:00:00Z",
                                                                                                         "far.las.zip") "," SHEET("nonsense",
                                                                                                                                  "2020-01-01T00:00:00Z",
                                                                                                                                  "x.las.zip") ",{}]}",
        0, &je);
    json_t* best = json_object();
    const double b[4] = {2600900, 1199400, 2601050, 1199550};
    check(page && stac_sheets_select(page, b, best) == 0, "a page of sheets");
    check(json_object_size(best) == 2 && json_object_get(best, "2601-1199"), "the two it touches");
    check(strcmp(json_string_value(json_object_get(json_object_get(best, "2600-1199"), "id")),
                 "s_2024_2600-1199") == 0,
          "the newest that has points");
    json_decref(page);
    page = json_pack("{s:s}", "code", "500");
    check(stac_sheets_select(page, b, best) == -1, "an error message is not a page");
    json_decref(page);
    json_decref(best);
}

// The vegetation index that later steps read from the picture.
static double index_at(const uint8_t* rgb, size_t i) {
    return (rgb[3 * i] - rgb[3 * i + 1]) / (double)(rgb[3 * i] + rgb[3 * i + 1]);
}

static void test_greenness(void) {
    enum { SIDE = 8, N = SIDE * SIDE };
    static const struct {
        uint8_t c[3];
        bool leaf;
        const char* what;
    } k_colours[] = {
        {{70, 100, 50}, true, "grass"},    {{60, 75, 50}, true, "a tree"},
        {{150, 90, 70}, false, "tiles"},   {{120, 120, 120}, false, "asphalt"},
        {{40, 90, 85}, false, "a lake"},   {{85, 115, 95}, false, "a river"},
        {{26, 28, 33}, false, "a shadow"}, {{255, 255, 255}, false, "white"},
        {{0, 0, 0}, false, "black"},
    };
    uint8_t in[4 * N], out[3 * N];
    for (size_t k = 0; k < sizeof(k_colours) / sizeof(k_colours[0]); k++) {
        for (size_t i = 0; i < N; i++) {
            memcpy(in + 4 * i, k_colours[k].c, 3);
            in[4 * i + 3] = 255;
        }
        check(greenness_picture(in, SIDE, SIDE, 2, 0.04, out) == 0, "picture");
        for (size_t i = 0; i < N; i++)
            check((index_at(out, i) > 0.1) == k_colours[k].leaf, k_colours[k].what);
    }
    // One green pixel does not make a lawn, but it does without averaging.
    for (size_t i = 0; i < N; i++)
        memset(in + 4 * i, 120, 3);
    memcpy(in + 4 * 27, k_colours[0].c, 3);
    check(greenness_picture(in, SIDE, SIDE, 2, 0.04, out) == 0 && index_at(out, 27) < 0.1, "grain");
    check(greenness_picture(in, SIDE, SIDE, 0, 0.04, out) == 0 && index_at(out, 27) > 0.1 &&
              index_at(out, 28) < 0.1,
          "no averaging");
}

static void test_drop_rules(void) {
    const char* const cases[] = {
        "{\"properties\":{\"bezeich\":\"AX_Gebaeude\",\"bezofl\":\"\"}}",
        "{\"properties\":{\"bezeich\":\"AX_Bauteil\"}}",
        "{\"properties\":{\"bezeich\":\"AX_Gebaeude\",\"bezofl\":\"Unter der Erdoberfläche\"}}",
        "{\"properties\":{\"bezeich\":null}}",
    };
    const bool dropped[] = {false, true, true, false};
    for (size_t i = 0; i < 4; i++) {
        json_t* f = json_loads(cases[i], 0, NULL);
        check(f && vector_is_dropped(&provider_de_be.buildings, f) == dropped[i], cases[i]);
        check(!vector_is_dropped(&provider_de_be.parcels, f), "no rule, nothing dropped");
        json_decref(f);
    }
}

// "0.5 0.5 10\r\n1.5 0.5 20\r\n0.5 1.5 -3.25\r\n" as grid.xyz, by Python's zipfile.
static const uint8_t k_zip_deflated[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x21, 0x00, 0x8a, 0x1e,
    0x48, 0x4e, 0x1c, 0x00, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x67, 0x72,
    0x69, 0x64, 0x2e, 0x78, 0x79, 0x7a, 0x33, 0xd0, 0x33, 0x55, 0x30, 0x00, 0x62, 0x43, 0x03, 0x5e,
    0x2e, 0x43, 0x28, 0xdb, 0x08, 0xc8, 0x06, 0x8b, 0x01, 0xb1, 0xae, 0xb1, 0x9e, 0x91, 0x29, 0x2f,
    0x17, 0x00, 0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0x21, 0x00, 0x8a, 0x1e, 0x48, 0x4e, 0x1c, 0x00, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x67, 0x72, 0x69, 0x64, 0x2e, 0x78, 0x79, 0x7a, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x36, 0x00, 0x00, 0x00, 0x42, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t k_zip_stored[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x8a, 0x1e,
    0x48, 0x4e, 0x27, 0x00, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x67, 0x72,
    0x69, 0x64, 0x2e, 0x78, 0x79, 0x7a, 0x30, 0x2e, 0x35, 0x20, 0x30, 0x2e, 0x35, 0x20, 0x31, 0x30,
    0x0d, 0x0a, 0x31, 0x2e, 0x35, 0x20, 0x30, 0x2e, 0x35, 0x20, 0x32, 0x30, 0x0d, 0x0a, 0x30, 0x2e,
    0x35, 0x20, 0x31, 0x2e, 0x35, 0x20, 0x2d, 0x33, 0x2e, 0x32, 0x35, 0x0d, 0x0a, 0x50, 0x4b, 0x01,
    0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x8a, 0x1e, 0x48,
    0x4e, 0x27, 0x00, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x67, 0x72, 0x69, 0x64, 0x2e,
    0x78, 0x79, 0x7a, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x36,
    0x00, 0x00, 0x00, 0x4d, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// a.xml, with an extra field and a comment, then T.LAZ.
static const uint8_t k_zip_two[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0xd4, 0x1c,
    0xd1, 0x01, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x05, 0x00, 0x06, 0x00, 0x61, 0x2e,
    0x78, 0x6d, 0x6c, 0x01, 0x00, 0x02, 0x00, 0x61, 0x62, 0x3c, 0x61, 0x2f, 0x3e, 0x50, 0x4b, 0x03,
    0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x29, 0x8e, 0xba, 0x27, 0x06,
    0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x54, 0x2e, 0x4c, 0x41, 0x5a,
    0x70, 0x6f, 0x69, 0x6e, 0x74, 0x73, 0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0xd4, 0x1c, 0xd1, 0x01, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00,
    0x00, 0x00, 0x05, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x61, 0x2e, 0x78, 0x6d, 0x6c, 0x01, 0x00, 0x02, 0x00, 0x61, 0x62, 0x63,
    0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00,
    0x29, 0x8e, 0xba, 0x27, 0x06, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x2d, 0x00, 0x00, 0x00, 0x54, 0x2e,
    0x4c, 0x41, 0x5a, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x6d,
    0x00, 0x00, 0x00, 0x56, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void test_xyz(void) {
    size_t len = 0;
    char* a = zip_read_file(k_zip_stored, sizeof(k_zip_stored), "", 1000, &len);
    check(a && len == 39, "stored file");
    free(a);
    a = zip_read_file(k_zip_deflated, sizeof(k_zip_deflated), "", 1000, &len);
    check(a && len == 39, "deflated file");
    size_t dummy;
    check(!zip_read_file(k_zip_deflated, sizeof(k_zip_deflated), "", 10, &dummy), "size limit");
    for (size_t cut = 0; cut < sizeof(k_zip_deflated); cut++)
        check(!zip_read_file(k_zip_deflated, cut, "", 1000, &dummy),
              "truncated archive is refused");

    // By name: a decoy before the file, as agencies add metadata.
    check(zip_read_file(k_zip_deflated, sizeof(k_zip_deflated), ".laz", 1000, &dummy) == NULL,
          "no such file in the archive");
    char* grid = zip_read_file(k_zip_deflated, sizeof(k_zip_deflated), ".xyz", 1000, &dummy);
    check(grid != NULL, "file found by its ending");
    free(grid);
    grid = zip_read_file(k_zip_two, sizeof(k_zip_two), ".laz", 1000, &dummy);
    check(grid && dummy == 6 && memcmp(grid, "points", 6) == 0, "second file, capital letters");
    free(grid);

    char url[32];
    check(tile_url("t_33{x}-{y}.zip", 368, 5807, url, sizeof(url)) &&
              strcmp(url, "t_33368-5807.zip") == 0,
          url);
    check(!tile_url("a-long-address/{x}/{y}/tile.zip", 368, 5807, url, 20), "too long");

    float z[4];
    check(xyz_to_grid(a, len, 0, 0, 1, 2, z) == 3, "three points");
    check(z[2] == 10 && z[3] == 20 && z[0] == -3.25f && z[1] == PROVIDER_NO_DATA_M,
          "north row first, the missing cell is a hole");
    const char* k_unknown = "0.5 0.5 -9999.00\n1.5 0.5 7\n";
    check(xyz_to_grid(k_unknown, strlen(k_unknown), 0, 0, 1, 2, z) == 2, "both are points");
    check(z[2] == PROVIDER_NO_DATA_M && z[3] == 7, "-9999 means no height");
    check(xyz_to_grid("<html>\nnope", 11, 0, 0, 1, 2, z) == 0, "not a grid");
    xyz_to_grid(a, len, 0, 0, 1, 2, z);
    free(a);
    check(fabsf(grid_sample(z, 0, 0, 1, 2, 1.0, 0.5) - 15) < 1e-4f, "half way");
    check(fabsf(grid_sample(z, 0, 0, 1, 2, 0.01, 0.01) - 10) < 1e-4f, "flat up to the edge");
    check(grid_sample(z, 0, 0, 1, 2, 1.5, 1.5) == PROVIDER_NO_DATA_M, "hole");
}

static void test_gml(void) {
    const char* k_two =
        "<?xml version=\"1.0\"?><!-- a > b --><wfs:FeatureCollection a=\"x>y\">"
        "<wfs:boundedBy><gml:Envelope/></wfs:boundedBy>"
        "<wfs:member><Haus gml:id=\"1\"><art>A &amp; B &#x2014;</art><geometrie>"
        "<gml:MultiSurface><gml:surfaceMember><gml:Polygon><gml:exterior><gml:LinearRing>"
        "<gml:posList>0 0 9 0 9 9.5 0 0</gml:posList></gml:LinearRing></gml:exterior>"
        "<gml:interior><gml:LinearRing><gml:posList>1 1 2 1 2 2 1 1</gml:posList>"
        "</gml:LinearRing></gml:interior></gml:Polygon></gml:surfaceMember></gml:MultiSurface>"
        "</geometrie><leer/><nr>12</nr></Haus></wfs:member>"
        "<wfs:member><Haus><g><gml:Polygon><gml:exterior><gml:Ring>"
        "<gml:posList>0 0 1 0</gml:posList><gml:posList>1 0 1 1 0 0</gml:posList>"
        "</gml:Ring></gml:exterior></gml:Polygon><gml:Polygon><gml:exterior><gml:LinearRing>"
        "<gml:posList>5 5 6 5 6 6 5 5</gml:posList></gml:LinearRing></gml:exterior>"
        "</gml:Polygon></g></Haus></wfs:member></wfs:FeatureCollection>";
    json_t* f = gml_to_features(k_two, strlen(k_two));
    char* txt = json_dumps(f, JSON_COMPACT | JSON_REAL_PRECISION(12));
    check(txt && strcmp(txt,
                        "[{\"type\":\"Feature\",\"properties\":{\"art\":\"A & B &#x2014;\",\"nr\":"
                        "\"12\"},\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[[[0.0,0.0],"
                        "[9.0,0.0],[9.0,9.5],[0.0,0.0]],[[1.0,1.0],[2.0,1.0],[2.0,2.0],[1.0,"
                        "1.0]]]}},{\"type\":\"Feature\",\"properties\":{},\"geometry\":{\"type\":"
                        "\"MultiPolygon\",\"coordinates\":[[[[0.0,0.0],[1.0,0.0],[1.0,1.0],[0.0,"
                        "0.0]]],[[[5.0,5.0],[6.0,5.0],[6.0,6.0],[5.0,5.0]]]]}}]") == 0,
          txt ? txt : "GML is read");
    free(txt);
    json_decref(f);
    const char* k_none = "<wfs:FeatureCollection></wfs:FeatureCollection>";
    f = gml_to_features(k_none, strlen(k_none));
    check(f && json_array_size(f) == 0, "an empty collection");
    json_decref(f);
    // A copy of the exact size, so that the sanitizer sees a read past the end.
    for (size_t len = 0; len < strlen(k_two); len++) {
        char* part = malloc(len + 1);
        memcpy(part, k_two, len);
        char* exact = realloc(part, len ? len : 1);
        check(gml_to_features(exact, len) == NULL, "a cut answer is refused");
        free(exact);
    }
    const char* k_bad[] = {"<ows:ExceptionReport><x/></ows:ExceptionReport>", "", "{}"};
    for (size_t i = 0; i < 3; i++)
        check(gml_to_features(k_bad[i], strlen(k_bad[i])) == NULL, k_bad[i]);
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

// ---------------------------------------------------------------------------
// Tiled GeoTIFF files read in pieces
// ---------------------------------------------------------------------------

typedef struct file_bytes {
    uint8_t* bytes;
    size_t len;
    size_t asked; // bytes read so far
    bool broken;  // answers nothing any more
    pthread_mutex_t lock;
} file_bytes_t;

static int read_file_bytes(void* user, uint64_t at, size_t len, uint8_t* to) {
    file_bytes_t* f = user;
    pthread_mutex_lock(&f->lock);
    const bool ok = !f->broken && at + len <= f->len;
    f->asked += len;
    pthread_mutex_unlock(&f->lock);
    if (ok)
        memcpy(to, f->bytes + at, len);
    return ok ? 0 : -1;
}

// Four bands, the last one alpha, or float32 heights. The value of a cell tells its
// place, in cells of the full picture, whose north-west corner is (1000, 2000).
// A smaller copy of the picture follows it. Cells are 0.5 m wide.
static file_bytes_t make_cog(int side, bool heights) {
    enum { TILE = 64 };
    static const TIFFFieldInfo k_geo[] = {
        {33550, -1, -1, TIFF_DOUBLE, FIELD_CUSTOM, true, true, (char*)"ModelPixelScale"},
        {33922, -1, -1, TIFF_DOUBLE, FIELD_CUSTOM, true, true, (char*)"ModelTiepoint"},
    };
    char path[] = "/tmp/dioramap-cog-XXXXXX";
    const int fd = mkstemp(path);
    check(fd >= 0, "temporary file");
    close(fd);
    TIFF* tif = TIFFOpen(path, "w");
    check(tif != NULL, "open for writing");
    TIFFMergeFieldInfo(tif, k_geo, 2);
    const int bands = heights ? 1 : 4;
    for (int step = 1; step <= 2; step++) {
        TIFFSetField(tif, TIFFTAG_SUBFILETYPE, step == 1 ? 0 : FILETYPE_REDUCEDIMAGE);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, side / step);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, side / step);
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, TILE);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, TILE);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, bands);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, heights ? 32 : 8);
        TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, heights ? SAMPLEFORMAT_IEEEFP : SAMPLEFORMAT_UINT);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, heights ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB);
        const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
        if (!heights)
            TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &alpha);
        const double cell[3] = {0.5, 0.5, 0}, tie[6] = {0, 0, 0, 1000, 2000, 0};
        if (step == 1) {
            TIFFSetField(tif, 33550, 3, cell);
            TIFFSetField(tif, 33922, 6, tie);
        }
        for (int ty = 0; ty * TILE < side / step; ty++)
            for (int tx = 0; tx * TILE < side / step; tx++) {
                uint8_t px[TILE * TILE * 4];
                for (int i = 0; i < TILE * TILE; i++) {
                    const int col = (tx * TILE + i % TILE) * step;
                    const int row = (ty * TILE + i / TILE) * step;
                    const float z = row == 0 ? -9999.0f : (float)(col + 1000 * row);
                    const uint8_t rgba[4] = {(uint8_t)col, (uint8_t)row, (uint8_t)step,
                                             col < 32 ? 0 : 255};
                    if (heights)
                        memcpy(px + 4 * i, &z, 4);
                    else
                        memcpy(px + 4 * i, rgba, 4);
                }
                check(TIFFWriteEncodedTile(
                          tif,
                          TIFFComputeTile(tif, (uint32_t)(tx * TILE), (uint32_t)(ty * TILE), 0, 0),
                          px, sizeof(px)) > 0,
                      "write a tile");
            }
        check(TIFFWriteDirectory(tif) == 1, "write a picture");
    }
    TIFFClose(tif);
    FILE* in = fopen(path, "rb");
    file_bytes_t f = {0};
    pthread_mutex_init(&f.lock, NULL);
    fseek(in, 0, SEEK_END);
    f.len = (size_t)ftell(in);
    rewind(in);
    f.bytes = malloc(f.len);
    check(f.bytes && fread(f.bytes, 1, f.len, in) == f.len, "read back");
    fclose(in);
    unlink(path);
    return f;
}

static void test_cog(void) {
    char err[160];
    cog_window_t w;
    file_bytes_t f = make_cog(256, false);
    // Cells 100 to 140 east, 60 to 80 south.
    const double box[4] = {1050, 1960, 1070, 1970};
    check(cog_decode_window(read_file_bytes, &f, f.len, box, 0.5, &w, err, sizeof(err)) == COG_OK,
          err);
    check(w.u8 && !w.f32 && w.bands == 4 && w.has_alpha && w.cell_m == 0.5, "kind of window");
    check(w.x0 <= 1050 && w.x0 + w.w * 0.5 >= 1070 && w.y0 >= 1970 && w.y0 - w.h * 0.5 <= 1960,
          "covers the box");
    const int pick[3] = {2, 0, 1};
    uint8_t px[3];
    check(cog_sample_u8(&w, 1000 + 120.5 * 0.5, 2000 - 70.5 * 0.5, pick, 3, px) && px[0] == 1 &&
              px[1] == 120 && px[2] == 70,
          "the centre of a cell, bands in the order asked");
    check(cog_sample_u8(&w, 1000 + 121 * 0.5, 2000 - 70.5 * 0.5, pick, 3, px) && px[1] == 121,
          "between two cells");
    check(!cog_sample_u8(&w, 900, 1965, pick, 3, px), "outside the window");
    cog_window_free(&w);
    check(cog_decode_window(read_file_bytes, &f, f.len, box, 1.2, &w, err, sizeof(err)) == COG_OK &&
              w.cell_m == 1 && cog_sample_u8(&w, 1000 + 120.5, 2000 - 35.5, pick, 3, px) == false &&
              cog_sample_u8(&w, 1000 + 60.5, 2000 - 35.5, pick, 3, px) && px[0] == 2 &&
              px[1] == 120 && px[2] == 70,
          "the smaller copy");
    cog_window_free(&w);
    // Cells without a picture, and the edge beside them.
    const double west[4] = {990, 1960, 1020, 1970};
    check(cog_decode_window(read_file_bytes, &f, f.len, west, 0.5, &w, err, sizeof(err)) == COG_OK,
          err);
    check(!cog_sample_u8(&w, 1010, 1965, pick, 3, px), "alpha says that nothing is there");
    check(cog_sample_u8(&w, 1000 + 32.1 * 0.5, 1965, pick, 3, px) && px[1] == 32,
          "empty cells do not bleed");
    cog_window_free(&w);
    const double away[4] = {5000, 1960, 5010, 1970};
    check(cog_decode_window(read_file_bytes, &f, f.len, away, 0.5, &w, err, sizeof(err)) ==
              COG_OUTSIDE,
          "elsewhere");
    f.broken = true;
    check(cog_decode_window(read_file_bytes, &f, f.len, box, 0.5, &w, err, sizeof(err)) == COG_HTTP,
          "a failed download is not a bad file");
    f.broken = false;
    // Any damage ends in an error or in pixels, never in a crash.
    for (size_t cut = 0; cut < f.len; cut += 97) {
        if (cog_decode_window(read_file_bytes, &f, cut, box, 0.5, &w, err, sizeof(err)) == COG_OK)
            cog_window_free(&w);
        const uint8_t old = f.bytes[cut];
        f.bytes[cut] = (uint8_t)(old ^ 0x5a);
        if (cog_decode_window(read_file_bytes, &f, f.len, box, 0.5, &w, err, sizeof(err)) == COG_OK)
            cog_window_free(&w);
        f.bytes[cut] = old;
    }
    free(f.bytes);

    f = make_cog(256, true);
    const double north[4] = {1050, 1990, 1070, 2010};
    check(cog_decode_window(read_file_bytes, &f, f.len, north, 0.5, &w, err, sizeof(err)) ==
                  COG_OK &&
              w.f32 && !w.u8,
          err);
    check(fabsf(cog_sample_f32(&w, 1000 + 120.5 * 0.5, 2000 - 5.5 * 0.5) - 5120) < 0.1f, "height");
    check(fabsf(cog_sample_f32(&w, 1000 + 120.5 * 0.5, 2000 - 1.1 * 0.5) - 1120) < 0.1f,
          "no-data does not bleed");
    check(cog_sample_f32(&w, 1060, 2005) == PROVIDER_NO_DATA_M, "north of the file");
    cog_window_free(&w);
    free(f.bytes);
}

// ---------------------------------------------------------------------------
// Tables of files of OpenTopography
// ---------------------------------------------------------------------------

typedef struct seen_files {
    int n;
    char last[64];
    double bounds[4];
} seen_files_t;

static int see_file(void* user, const double bounds[4], const char* url) {
    seen_files_t* s = user;
    s->n++;
    snprintf(s->last, sizeof(s->last), "%s", url);
    memcpy(s->bounds, bounds, sizeof(s->bounds));
    return 0;
}

static void test_opentopo_table(void) {
    // Five fields: four numbers of 8 characters, and an address of 12.
    enum { N_FIELDS = 5, HEAD = 32 + 32 * N_FIELDS + 1, ROW = 1 + 4 * 8 + 12 };
    static const char* const names[N_FIELDS] = {"MinX", "MinY", "MaxX", "MaxY", "URL"};
    static const char k_rows[3][ROW + 1] = {
        "      0.0     0.0    10.0    10.0http://a.laz",
        "     10.0     0.0    20.0    10.0http://b.laz",
        "                                 http://c.laz",
    };
    uint8_t dbf[HEAD + 3 * ROW] = {3};
    dbf[4] = 3;
    dbf[8] = HEAD;
    dbf[10] = ROW;
    for (int i = 0; i < N_FIELDS; i++) {
        memcpy(dbf + 32 + 32 * i, names[i], strlen(names[i]));
        dbf[32 + 32 * i + 16] = i < 4 ? 8 : 12;
    }
    dbf[HEAD - 1] = 0x0d;
    for (int i = 0; i < 3; i++)
        memcpy(dbf + HEAD + i * ROW, k_rows[i], ROW);
    const double box[4] = {12, 2, 14, 4}, both[4] = {8, 2, 14, 4}, away[4] = {50, 2, 60, 4};
    seen_files_t s = {0};
    check(dbf_files_in(dbf, sizeof(dbf), "URL", box, see_file, &s) == 0 && s.n == 1 &&
              strcmp(s.last, "http://b.laz") == 0 && s.bounds[2] == 20,
          "the file under the box");
    s.n = 0;
    check(dbf_files_in(dbf, sizeof(dbf), "URL", both, see_file, &s) == 0 && s.n == 2, "two files");
    s.n = 0;
    check(dbf_files_in(dbf, sizeof(dbf), "URL", away, see_file, &s) == 0 && s.n == 0, "no file");
    check(dbf_files_in(dbf, sizeof(dbf), "Path", box, see_file, &s) == -1, "no such field");
    check(dbf_files_in(dbf, sizeof(dbf) - 1, "URL", box, see_file, &s) == -1, "cut short");
}

static void test_nb_grid(void) {
    const provider_t* p = provider_by_id("ca-nb");
    const provider_survey_t s = {.url = "x/"};
    char url[80];
    double b[4];
    check(p->terrain.sheet(&s, 2633500, 7455500, url, sizeof(url), b) &&
              strcmp(url, "x/2017/dem/geotiff/nb_2017_dem_2630000_7450000.tif") == 0,
          "terrain of Moncton");
    check(b[0] == 2630000 && b[1] == 7450000 && b[2] == 2640000 && b[3] == 7460000, "its bounds");
    // A scene is walked from sheet to sheet: from a line, on to the next one.
    check(p->terrain.sheet(&s, 2480000, 7440000, url, sizeof(url), b) && b[0] == 2480000 &&
              b[1] == 7440000,
          "a line between sheets belongs to the one north and east");
    check(!p->terrain.sheet(&s, 2305000, 7675000, url, sizeof(url), b), "no sheet there");
    check(!p->terrain.sheet(&s, 2305000, 7680001, url, sizeof(url), b), "north of the grid");
    check(!p->terrain.sheet(&s, 2720001, 7455500, url, sizeof(url), b), "east of the grid");
    check(!p->terrain.sheet(&s, 2305000, 7270000, url, sizeof(url), b), "south of the grid");
}

static void test_nz_grid(void) {
    const provider_t* p = provider_by_id("nz-linz");
    const provider_survey_t s = {.url = "x/", .scale = 1000};
    const provider_survey_t coarse = {.url = "x/", .scale = 5000};
    char url[64];
    double b[4];
    // The centre of Auckland, in a file of 2024.
    check(p->ortho_rgb.sheet(&s, 1757209, 5920483, url, sizeof(url), b) &&
              strcmp(url, "x/BA32_1000_3603.tiff") == 0,
          "sheet of Auckland");
    check(b[0] == 1756960 && b[1] == 5920080 && b[2] == 1757440 && b[3] == 5920800, "its bounds");
    check(p->ortho_rgb.sheet(&coarse, 1757209, 5920483, url, sizeof(url), b) &&
              strcmp(url, "x/BA32_5000_0801.tiff") == 0,
          "at another scale");
    check(p->ortho_rgb.sheet(&s, 1756000, 5910000, url, sizeof(url), b) &&
              strcmp(url, "x/BA32_1000_5001.tiff") == 0,
          "the south edge of a sheet belongs to it");
    check(p->terrain.sheet(&s, 1406262, 4916899, url, sizeof(url), b) &&
              strcmp(url, "x/CE17.tiff") == 0,
          "Dunedin: no row I nor O");
    check(!p->terrain.sheet(&s, 1406262, 9916899, url, sizeof(url), b), "off the grid");
    check(!p->ortho_rgb.sheet(&s, 1757209, 5920483, url, 10, b), "address too long");
}

static void test_tile_names(void) {
    const double near[2] = {260000, 5198000};
    double x = 0, y = 0;
    char start[64];
    check(tile_name_corner("1km17{x4}{y5}", "1km175440493302022LHURON.copc.laz", near, &x, &y) &&
              x == 544000 && y == 4933000,
          "hundreds of metres");
    check(tile_name_corner("{x3}{y4}", "3675031.copc.laz", near, &x, &y) && x == 367000 &&
              y == 5031000,
          "kilometres");
    check(tile_name_corner("ON_2019####_E{x4}_N{y5}", "ON_20190809_E5790_N48700_CLASS", near, &x,
                           &y) &&
              x == 579000 && y == 4870000,
          "any date");
    check(!tile_name_corner("ON_2019####_E{x4}_N{y5}", "ON_201908x9_E5790_N48700", near, &x, &y),
          "not a date");
    check(!tile_name_corner("1km17{x4}{y5}", "1km185440493302022L", near, &x, &y), "another zone");
    check(!tile_name_corner("1km17{x4}{y5}", "1km175440493", near, &x, &y), "name cut short");
    check(!tile_name_corner("1km17{x4}", "1km1754404933", near, &x, &y), "half a place");
    check(!tile_name_corner("{x9}{y4}", "3675031", near, &x, &y), "bad pattern");

    // Quebec City: only the last two digits of the kilometres.
    check(tile_name_corner("17_{X2}{Y2}_dc.", "17_5086_dc.copc.laz", near, &x, &y) && x == 250000 &&
              y == 5186000,
          "digits that start again");
    check(tile_name_corner("17_{X2}{Y2}_dc.", "17_1503_dc.copc.laz", near, &x, &y) && x == 215000 &&
              y == 5203000,
          "on the other side of the hundred");
    check(!tile_name_corner("17_{X4}{Y2}_dc.", "17_150303_dc.", near, &x, &y), "too many of them");

    // Map sheets, in degrees.
    check(tile_name_corner("bc_{bcgs}_", "bc_092g005_3_2_3_xyes_8_utm10_20170714.copc.laz", near,
                           &x, &y) &&
              fabs(x + 123.15) < 1e-9 && fabs(y - 49.0625) < 1e-9,
          "a sheet of British Columbia");
    check(tile_name_corner("bc_{bcgs}_", "bc_082l100_1_1_4_xyes", near, &x, &y) &&
              fabs(x + 118.175) < 1e-9 && fabs(y - 50.9125) < 1e-9,
          "sheet 100");
    check(!tile_name_corner("bc_{bcgs}_", "bc_082l000_1_1_4_x", near, &x, &y), "no sheet 0");
    check(!tile_name_corner("bc_{bcgs}_", "bc_082l101_1_1_4_x", near, &x, &y), "nor 101");
    check(!tile_name_corner("bc_{bcgs}_", "bc_082l010_1_5_4_x", near, &x, &y), "four quarters");
    check(!tile_name_corner("bc_{bcgs}_", "bc_082q010_1_1_4_x", near, &x, &y), "no letter q");
    check(!tile_name_corner("bc_{bcgs}_", "bc_082l", near, &x, &y), "sheet cut short");
    check(tile_name_corner("pc_{nts}_", "pc_083A05SW48SW_20171016.copc.laz", near, &x, &y) &&
              fabs(x + 113.78125) < 1e-9 && fabs(y - 52.3541666667) < 1e-9,
          "a national sheet");
    check(!tile_name_corner("pc_{nts}_", "pc_083A17SW48SW_", near, &x, &y), "16 sheets");
    check(!tile_name_corner("pc_{nts}_", "pc_083A05SW49SW_", near, &x, &y), "48 blocks");
    check(!tile_name_corner("pc_{nts}_", "pc_083A05SW48S", near, &x, &y), "block cut short");
    check(tile_name_prefix("pc_{nts}_", -113.8, start, sizeof(start)) && strcmp(start, "pc_") == 0,
          "sheets have no column");

    check(tile_name_prefix("17_{X2}{Y2}_dc.", 207000, start, sizeof(start)) &&
              strcmp(start, "17_07") == 0,
          "a column of short names");
    check(tile_name_prefix("1km17{x4}{y5}", 544000, start, sizeof(start)) &&
              strcmp(start, "1km175440") == 0,
          "a column of tiles");
    check(tile_name_prefix("{x4}_{y5}", 63000, start, sizeof(start)) && strcmp(start, "0630_") == 0,
          "zero in front");
    check(tile_name_prefix("ON_2019####_E{x4}_N{y5}", 579000, start, sizeof(start)) &&
              strcmp(start, "ON_2019") == 0,
          "up to the date");
    check(!tile_name_prefix("1km17{x4}{y5}", 544000, start, 9), "no room");
    check(!tile_name_prefix("{x4}", -1000, start, sizeof(start)), "west of the grid");

#define S3_FILE(key) "<Contents><Key>" key "</Key><ETag>&quot;e1&quot;</ETag></Contents>"
    const provider_tile_index_t ix = {
        .edition = "A", .url = "https://b.example/pc/A/", .name = "{x3}{y4}"};
    const double box[4] = {367200, 5031800, 367400, 5032100};
    char** items = NULL;
    size_t n = 0;
    char last[64];
    check(s3_page_select("<ListBucketResult><IsTruncated>true</IsTruncated>" S3_FILE(
                             "pc/A/3675031.copc.laz") S3_FILE("pc/A/3675032.copc.laz")
                             S3_FILE("pc/A/3675033.copc.laz") S3_FILE("pc/A/3675031.txt")
                                 S3_FILE("pc/B/3675031.copc.laz") "</ListBucketResult>",
                         &ix, 1000, box, &items, &n, last, sizeof(last)) == 0 &&
              n == 2,
          "two of the tiles");
    check(strstr(items[0], "\"https://b.example/pc/A/3675031.copc.laz\"") && strstr(items[0], "e1"),
          "address and version of a tile");
    check(strcmp(last, "pc/B/3675031.copc.laz") == 0, "where to go on");
    for (size_t i = 0; i < n; i++)
        free(items[i]);
    free(items);
    // The same names, when they tell the north-west corner: one row of tiles farther south.
    provider_tile_index_t at_north = ix;
    at_north.name_at_north = true;
    const double south[4] = {box[0], box[1] - 1000, box[2], box[3] - 1000};
    check(s3_page_select("<ListBucketResult><IsTruncated>false</IsTruncated>" S3_FILE(
                             "pc/A/3675031.copc.laz") S3_FILE("pc/A/3675032.copc.laz")
                             S3_FILE("pc/A/3675033.copc.laz") "</ListBucketResult>",
                         &at_north, 1000, south, &items, &n, last, sizeof(last)) == 0 &&
              n == 2,
          "names of north-west corners");
    for (size_t i = 0; i < n; i++)
        free(items[i]);
    free(items);
    check(s3_page_select("<ListBucketResult><IsTruncated>false</IsTruncated></ListBucketResult>",
                         &ix, 1000, box, &items, &n, last, sizeof(last)) == 0 &&
              n == 0 && !last[0],
          "an empty folder");
    check(s3_page_select("<html>busy</html>", &ix, 1000, box, &items, &n, last, sizeof(last)) == -1,
          "not a listing");
    check(s3_page_select("<ListBucketResult><Contents><Key>pc/A/36", &ix, 1000, box, &items, &n,
                         last, sizeof(last)) == -1,
          "a listing cut short");
}

static void test_nothing_mask(void) {
    enum { W = 40, H = 30 };
    static uint8_t rgba[W * H * 4], mask[W * H];
    memset(rgba, 120, sizeof(rgba));
    check(mosaic_nothing_mask(rgba, W, H, mask) == 0, "a full picture");
    for (int k = 0; k < 2; k++) { // one pixel, blurred by JPEG, and one in a corner
        uint8_t* q = rgba + 4 * (k ? W * H - 1 : 15 * W + 20);
        q[0] = 240, q[1] = 30, q[2] = 235;
    }
    check(mosaic_nothing_mask(rgba, W, H, mask) == 17 * 17 + 9 * 9, "and around them");
    check(mask[7 * W + 12] && !mask[6 * W + 12] && !mask[7 * W + 11], "north-west end");
    check(mask[23 * W + 28] && !mask[24 * W + 28] && mask[21 * W + 31] && !mask[20 * W + 31],
          "south-east ends");
}

static void test_fill_empty(void) {
    uint8_t a[12] = {0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0};
    const uint8_t b[12] = {1, 2, 3, 4, 9, 9, 9, 9, 0, 0, 0, 0};
    check(fill_empty_pixels(a, a, 4, 3) == 2, "two pixels without a picture");
    check(fill_empty_pixels(a, b, 4, 3) == 1, "one is in neither picture");
    check(a[0] == 1 && a[3] == 4 && a[4] == 5 && a[5] == 0 && a[8] == 0, "the others are kept");
}

static void test_ept(void) {
    check(ept_survey_year("CO_DRCOG_2_2020") == 2020, "year at the end");
    check(ept_survey_year("CA_SanFrancisco_1_B23") == 2023, "block of a year");
    check(ept_survey_year("USGS_LPC_IL_4County_Cook_2017_LAS_2019") == 2017, "not the delivery");
    check(ept_survey_year("NY_NewYorkCity") == 0, "no year");

    json_t* g = json_loads("{\"type\":\"MultiPolygon\",\"coordinates\":["
                           "[[[0,0],[10,0],[10,10],[0,10],[0,0]],[[4,4],[6,4],[6,6],[4,6],[4,4]]],"
                           "[[[20,0],[30,0],[30,10],[20,10],[20,0]]]]}",
                           0, NULL);
    check(g != NULL, "test geometry");
    check(geojson_contains(g, 2, 2) && geojson_contains(g, 25, 5), "both parts");
    check(!geojson_contains(g, 5, 5) && !geojson_contains(g, 15, 5), "hole, and between parts");
    json_decref(g);
    check(!geojson_contains(NULL, 0, 0), "no geometry");
}

static void test_jpeg(void) {
    enum { W = 32, H = 16 };
    uint8_t rgb[W * H * 3];
    for (int i = 0; i < W * H; i++) {
        const bool left = i % W < W / 2;
        rgb[3 * i] = left ? 200 : 20;
        rgb[3 * i + 1] = 100;
        rgb[3 * i + 2] = left ? 20 : 200;
    }
    uint8_t* jpeg = NULL;
    size_t len = 0;
    decoded_image_t img;
    check(jpeg_encode_rgb(rgb, W, H, 90, &jpeg, &len) == 0 && len > 100, "encodes");
    check(jpeg_decode_rgba(jpeg, len, &img) == 0 && img.w == W && img.h == H, "decodes");
    const uint8_t* right = img.rgba + 4 * (W * 8 + 28);
    check(abs(img.rgba[0] - 200) < 8 && abs(img.rgba[2] - 20) < 8, "left colour");
    check(abs(right[0] - 20) < 8 && abs(right[2] - 200) < 8, "right colour");
    decoded_image_free(&img);
    free(jpeg);
}

// 24 x 20 pixels of four bands, in tiles of 16 x 16 (OpenJPEG, lossless): column * 10,
// row * 12, (column + row) * 5, 200 - 3 * column.
static const uint8_t k_jp2[] = {
    0x00, 0x00, 0x00, 0x0c, 0x6a, 0x50, 0x20, 0x20, 0x0d, 0x0a, 0x87, 0x0a, 0x00, 0x00, 0x00, 0x14,
    0x66, 0x74, 0x79, 0x70, 0x6a, 0x70, 0x32, 0x20, 0x00, 0x00, 0x00, 0x00, 0x6a, 0x70, 0x32, 0x20,
    0x00, 0x00, 0x00, 0x4f, 0x6a, 0x70, 0x32, 0x68, 0x00, 0x00, 0x00, 0x16, 0x69, 0x68, 0x64, 0x72,
    0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x18, 0x00, 0x04, 0x07, 0x07, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x0f, 0x63, 0x6f, 0x6c, 0x72, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x22, 0x63, 0x64, 0x65, 0x66, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x02, 0xd1, 0x6a, 0x70, 0x32, 0x63, 0xff, 0x4f, 0xff, 0x51, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x07, 0x01, 0x01, 0x07, 0x01, 0x01, 0x07, 0x01, 0x01, 0x07, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x04, 0x04, 0x00, 0x01, 0xff, 0x5c, 0x00, 0x07, 0x40,
    0x40, 0x48, 0x48, 0x50, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74, 0x65,
    0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65,
    0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xf1, 0x00, 0x01, 0xff, 0x93, 0xdf, 0x81, 0x58, 0x11, 0x6a, 0xa1, 0xe4,
    0x60, 0xf8, 0x28, 0xaa, 0x05, 0x2a, 0xe6, 0xff, 0x53, 0x03, 0x30, 0x7e, 0xf7, 0xff, 0x01, 0xaf,
    0x92, 0x54, 0x76, 0x22, 0x75, 0x68, 0xad, 0x33, 0xf7, 0x56, 0x06, 0xb5, 0xc4, 0x94, 0x38, 0xb1,
    0x75, 0x44, 0xdc, 0xff, 0x19, 0x9f, 0xdf, 0xdf, 0x81, 0x20, 0x12, 0x8e, 0x2a, 0xd0, 0xf8, 0x28,
    0xd0, 0x30, 0x0e, 0xdc, 0xbf, 0x03, 0xb5, 0x01, 0x01, 0x30, 0x06, 0x47, 0x9a, 0xca, 0x80, 0x01,
    0x75, 0x6e, 0xe0, 0x94, 0xeb, 0x16, 0x55, 0x70, 0x91, 0x05, 0xfa, 0x66, 0xf0, 0x3f, 0xdf, 0x81,
    0xa0, 0x12, 0x2b, 0x67, 0x0c, 0xc4, 0x24, 0x70, 0x4f, 0x19, 0x75, 0x22, 0xc8, 0xd0, 0x6f, 0x2f,
    0x71, 0x65, 0x57, 0x07, 0xc7, 0x46, 0x04, 0xe7, 0x25, 0x41, 0x40, 0xcf, 0x34, 0x4a, 0xd8, 0x1b,
    0xd5, 0xc6, 0x87, 0x65, 0x12, 0xce, 0x75, 0x98, 0x8e, 0x22, 0x6e, 0x7b, 0x0c, 0xd5, 0x41, 0xb1,
    0x23, 0x6f, 0xa4, 0xbf, 0xbf, 0xcf, 0xb4, 0xb4, 0x13, 0xff, 0x49, 0x14, 0xe7, 0xad, 0x2e, 0x6a,
    0x28, 0x80, 0x17, 0x0d, 0x38, 0x55, 0x02, 0xf4, 0x28, 0xc2, 0xa3, 0xcc, 0xbe, 0x72, 0xcb, 0xf7,
    0x11, 0x74, 0x1e, 0xe9, 0x3a, 0xdf, 0x5b, 0x4b, 0xc3, 0x86, 0xc3, 0x5f, 0x47, 0x58, 0xee, 0xc0,
    0x30, 0x69, 0x62, 0xcf, 0xef, 0xc0, 0xf9, 0x03, 0x00, 0x36, 0xa1, 0x9a, 0xba, 0x54, 0x77, 0xa0,
    0x7c, 0x81, 0x00, 0x3d, 0xa6, 0x2f, 0x19, 0xc0, 0x7c, 0x22, 0x40, 0x7c, 0x22, 0x00, 0x36, 0xa1,
    0x9a, 0xbf, 0x3d, 0xa6, 0x34, 0x2f, 0xc0, 0x3a, 0x18, 0x35, 0xf5, 0x7f, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x9a, 0x00, 0x01, 0xff, 0x93, 0xcf, 0xb4, 0x64, 0x1c, 0xf3, 0x0e,
    0x06, 0x93, 0xe1, 0xc9, 0xb9, 0xbc, 0x72, 0x05, 0x70, 0x9d, 0x70, 0x0e, 0x1b, 0x0d, 0x86, 0xbe,
    0x8e, 0xde, 0xd1, 0xd7, 0x29, 0x78, 0xdf, 0x80, 0xb0, 0x12, 0x87, 0xe8, 0x17, 0x7b, 0x96, 0x4e,
    0x93, 0xb5, 0xda, 0x62, 0xd1, 0x56, 0x07, 0xa3, 0xd7, 0xd1, 0x10, 0x0e, 0x2c, 0x79, 0x0f, 0xc7,
    0xd4, 0x34, 0x10, 0xe1, 0x09, 0x5a, 0x16, 0xe4, 0x2f, 0xf8, 0x64, 0x9d, 0xc1, 0x37, 0x91, 0xd9,
    0x09, 0xab, 0x1d, 0xe9, 0xcc, 0x32, 0xd1, 0xa7, 0x59, 0x24, 0x34, 0xd7, 0xc3, 0xe7, 0x22, 0x13,
    0xff, 0x49, 0x0e, 0x84, 0xc4, 0x59, 0xd4, 0x30, 0x53, 0x70, 0xdb, 0xb0, 0xfe, 0x94, 0x48, 0xbf,
    0xc0, 0xf9, 0x03, 0x00, 0x22, 0x1c, 0xef, 0x48, 0x53, 0x3f, 0xa0, 0x7c, 0x81, 0x00, 0x29, 0x20,
    0xb3, 0x7f, 0xc0, 0x7c, 0x22, 0x40, 0x7c, 0x21, 0x80, 0x22, 0x1c, 0xef, 0x7f, 0x29, 0x21, 0x0b,
    0xc0, 0x3a, 0x18, 0x21, 0x70, 0xbf, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x02, 0x00, 0x00, 0x00, 0x71,
    0x00, 0x01, 0xff, 0x93, 0xdf, 0x80, 0x70, 0x09, 0x3c, 0x95, 0xc0, 0x53, 0xfd, 0xfe, 0x44, 0x26,
    0xf7, 0x97, 0xda, 0xda, 0xb3, 0xcf, 0xb4, 0x34, 0x01, 0xd9, 0x01, 0x84, 0x59, 0x00, 0x01, 0x56,
    0xc4, 0x16, 0x32, 0x54, 0x3f, 0xc7, 0xd4, 0x1e, 0x08, 0xb6, 0x94, 0x86, 0x28, 0x5d, 0x33, 0x2c,
    0x1d, 0x1d, 0x8d, 0xfd, 0x77, 0x03, 0x27, 0xcf, 0xb4, 0x38, 0x01, 0xc6, 0x2a, 0xbc, 0xa9, 0x83,
    0x83, 0x4e, 0xfb, 0x9f, 0xfc, 0xd8, 0xa8, 0x67, 0xc0, 0xf9, 0x01, 0x80, 0x26, 0x8e, 0x27, 0xa0,
    0x7c, 0x80, 0xc0, 0x0b, 0x43, 0xe0, 0xc0, 0x7c, 0x21, 0x40, 0x7c, 0x21, 0x80, 0x26, 0x8d, 0x0b,
    0x44, 0x02, 0xc0, 0x3a, 0x10, 0x27, 0x91, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x57, 0x00, 0x01, 0xff, 0x93, 0xcf, 0xb4, 0x20, 0x11, 0x1a, 0x82, 0x7e, 0xa8, 0xb3, 0xae, 0x1a,
    0xcf, 0xb4, 0x1c, 0x01, 0xd8, 0x9f, 0x5e, 0x17, 0xc7, 0x70, 0xcf, 0xb4, 0x24, 0x17, 0x60, 0xca,
    0x35, 0xc6, 0xe0, 0xc6, 0x99, 0x0f, 0xc3, 0xe7, 0x0c, 0x01, 0xc6, 0x15, 0x9e, 0xe3, 0xfb, 0xc0,
    0xf9, 0x01, 0x80, 0x15, 0x84, 0x0f, 0xa0, 0x7c, 0x80, 0xc0, 0x0b, 0x40, 0xcf, 0xc0, 0x7c, 0x21,
    0x40, 0x7c, 0x21, 0x80, 0x15, 0x83, 0x0b, 0x41, 0x5f, 0xc0, 0x3a, 0x10, 0x16, 0x87, 0xff, 0xd9,
};

static void test_jp2(void) {
    jp2_head_t h;
    check(jp2_read_head(k_jp2, sizeof(k_jp2), &h) == 0, "header");
    check(h.width == 24 && h.height == 20 && h.tile_w == 16 && h.tile_h == 16 && h.bands == 4,
          "sizes");
    size_t at = h.start + h.len;
    for (uint32_t k = 0; k < 4; k++) {
        uint32_t tile, len;
        check(jp2_read_tile_mark(k_jp2 + at, &tile, &len) && tile == k, "tiles in order");
        int w, ht;
        uint8_t* px = jp2_decode_tile(&h, k_jp2 + h.start, k, k_jp2 + at, len, &w, &ht);
        check(px && w == (k % 2 ? 8 : 16) && ht == (k / 2 ? 4 : 16), "tiles are cut at the edge");
        for (int r = 0; r < ht; r++)
            for (int c = 0; c < w; c++) {
                const uint8_t* q = px + 4 * (r * w + c);
                const int col = c + (int)(k % 2) * 16, row = r + (int)(k / 2) * 16;
                check(q[0] == col * 10 && q[1] == row * 12 && q[2] == (col + row) * 5 &&
                          q[3] == 200 - 3 * col,
                      "pixels of a tile decoded alone");
            }
        free(px);
        at += len;
    }
    check(at + 2 == sizeof(k_jp2), "the end mark follows the last tile");
    uint32_t tile, len;
    check(!jp2_read_tile_mark(k_jp2, &tile, &len), "not a tile");
    for (size_t cut = 0; cut <= h.start + h.len; cut++)
        check(jp2_read_head(k_jp2, cut, &h) == -1, "truncated header");
    check(jp2_read_head((const uint8_t*)"<html><body>not found</body></html>", 35, &h) == -1,
          "HTML");
    int w, ht;
    jp2_read_head(k_jp2, sizeof(k_jp2), &h);
    static const uint8_t k_noise[40] = {0xff, 0x90, 0, 10, 0, 0, 0, 0, 0, 40, 0, 1, 0xff, 0x93, 7};
    free(jp2_decode_tile(&h, k_jp2 + h.start, 0, k_noise, sizeof(k_noise), &w, &ht));
    check(!jp2_decode_tile(&h, k_jp2 + h.start, 4, k_noise, sizeof(k_noise), &w, &ht), "no tile 4");
}

// An archive with three tiles of one colour: zoom 1, north-west (blue), and the two
// north of the equator beside Greenwich at zoom 2, behind a second directory.
static size_t add_tile(uint8_t* to, size_t at, const uint8_t rgb[3], size_t* len) {
    enum { SIDE = 256 };
    uint8_t* px = malloc((size_t)SIDE * SIDE * 3);
    check(px != NULL, "tile");
    for (size_t i = 0; i < (size_t)SIDE * SIDE; i++)
        memcpy(px + 3 * i, rgb, 3);
    uint8_t* webp = NULL;
    *len = WebPEncodeLosslessRGB(px, SIDE, SIDE, SIDE * 3, &webp);
    check(*len > 0, "tile packed");
    memcpy(to + at, webp, *len);
    WebPFree(webp);
    free(px);
    return at + *len;
}

static size_t put_varint(uint8_t* to, uint64_t v) {
    size_t n = 0;
    for (; v >= 0x80; v >>= 7)
        to[n++] = (uint8_t)(v | 0x80);
    to[n++] = (uint8_t)v;
    return n;
}

static size_t pack_directory(uint8_t* to, size_t cap, const uint64_t* numbers, size_t n) {
    uint8_t plain[128];
    size_t len = 0;
    for (size_t i = 0; i < n; i++)
        len += put_varint(plain + len, numbers[i]);
    z_stream z = {.next_in = plain, .avail_in = (uInt)len, .next_out = to, .avail_out = (uInt)cap};
    check(deflateInit2(&z, 9, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK &&
              deflate(&z, Z_FINISH) == Z_STREAM_END,
          "directory packed");
    deflateEnd(&z);
    return z.total_out;
}

static void put_le64(uint8_t* to, uint64_t v) {
    for (int i = 0; i < 8; i++)
        to[i] = (uint8_t)(v >> (8 * i));
}

typedef struct memory_file {
    const uint8_t* bytes;
    size_t len;
    bool cut_off;
} memory_file_t;

static int read_memory(void* user, uint64_t at, size_t len, uint8_t* to) {
    const memory_file_t* f = user;
    if (f->cut_off || at > f->len || len > f->len - at)
        return -1;
    memcpy(to, f->bytes + at, len);
    return 0;
}

static void test_pmtiles(void) {
    check(pmtiles_tile_id(0, 0, 0) == 0 && pmtiles_tile_id(1, 0, 0) == 1 &&
              pmtiles_tile_id(1, 0, 1) == 2 && pmtiles_tile_id(1, 1, 1) == 3 &&
              pmtiles_tile_id(1, 1, 0) == 4 && pmtiles_tile_id(12, 3423, 1763) == 19078479 &&
              pmtiles_tile_id(19, 93000, 170001) == 151070771392,
          "numbers of tiles");

    enum { ROOT = 127, LEAVES = 1000, TILES = 2000, SIZE = 16384 };
    static uint8_t file[SIZE];
    size_t len[3], end = TILES;
    end = add_tile(file, end, (const uint8_t[]){0, 0, 255}, &len[0]);
    end = add_tile(file, end, (const uint8_t[]){255, 0, 0}, &len[1]);
    end = add_tile(file, end, (const uint8_t[]){0, 255, 0}, &len[2]);
    check(end < SIZE, "tiles fit");
    // Numbers of the entries, runs, lengths, places (0: after the one before).
    const uint64_t west = pmtiles_tile_id(2, 1, 1), east = pmtiles_tile_id(2, 2, 1);
    check(west < east, "order of the tiles");
    const uint64_t leaf[] = {2, west, east - west, 1, 1, len[1], len[2], len[0] + 1, 0};
    const size_t leaf_len = pack_directory(file + LEAVES, 500, leaf, 9);
    const uint64_t root[] = {2, 1, 4, 1, 0, len[0], leaf_len, 1, 1};
    const size_t root_len = pack_directory(file + ROOT, 500, root, 9);
    memcpy(file, "PMTiles\3", 8);
    put_le64(file + 8, ROOT);
    put_le64(file + 16, root_len);
    put_le64(file + 40, LEAVES);
    put_le64(file + 48, leaf_len);
    put_le64(file + 56, TILES);
    put_le64(file + 64, end - TILES);
    memcpy(file + 97, (const uint8_t[]){2, 1, 4, 1, 2}, 5);

    memory_file_t f = {file, end, false};
    cog_window_t w;
    char err[160];
    const double half = 20037508.342789244, fine = half / 512, coarse = half / 256;
    const int pick[3] = {0, 1, 2};
    uint8_t rgb[3];
    const double box[4] = {-1e6, 1e6, 1e6, 3e6};
    check(pmtiles_read_window(read_memory, &f, end, 256, box, fine, &w, err, sizeof(err)) == COG_OK,
          err);
    check(cog_sample_u8(&w, -5e5, 2e6, pick, 3, rgb) && rgb[0] == 255 && rgb[1] == 0,
          "west of Greenwich, red");
    check(cog_sample_u8(&w, 5e5, 2e6, pick, 3, rgb) && rgb[0] == 0 && rgb[1] == 255,
          "east of it, green");
    cog_window_free(&w);
    check(pmtiles_read_window(read_memory, &f, end, 256, box, coarse, &w, err, sizeof(err)) ==
              COG_OK,
          "the coarser level is enough");
    check(cog_sample_u8(&w, -5e5, 2e6, pick, 3, rgb) && rgb[2] == 255, "blue");
    check(!cog_sample_u8(&w, 5e5, 2e6, pick, 3, rgb), "no tile there");
    cog_window_free(&w);

    const double south[4] = {-1e6, -3e6, 1e6, -1e6};
    check(pmtiles_read_window(read_memory, &f, end, 256, south, fine, &w, err, sizeof(err)) ==
              COG_OUTSIDE,
          "no tile at all");
    check(pmtiles_read_window(read_memory, &f, end, 512, box, fine, &w, err, sizeof(err)) ==
              COG_BAD_FILE,
          "tiles of another size");
    f.cut_off = true;
    check(pmtiles_read_window(read_memory, &f, end, 256, box, fine, &w, err, sizeof(err)) ==
              COG_HTTP,
          "download failed");
    f.cut_off = false;
    file[LEAVES + 12] ^= 0xFF;
    check(pmtiles_read_window(read_memory, &f, end, 256, box, fine, &w, err, sizeof(err)) ==
              COG_BAD_FILE,
          "a damaged directory");
    file[99] = 1;
    check(pmtiles_read_window(read_memory, &f, end, 256, box, fine, &w, err, sizeof(err)) ==
              COG_BAD_FILE,
          "not pictures");
}

int main(void) {
    test_pmtiles();
    test_ept();
    test_jpeg();
    test_jp2();
    test_cog();
    test_opentopo_table();
    test_nb_grid();
    test_nz_grid();
    test_tile_names();
    test_fill_empty();
    test_nothing_mask();
    test_shapefile_cut();
    test_stac_sheets();
    test_greenness();
    test_places();
    test_descriptors();
    test_enable();
    test_location();
    test_classes();
    test_tile_index();
    test_shapefile();
    test_shapefile_polygon();
    test_district_files();
    test_drop_rules();
    test_xyz();
    test_gml();
    test_fill_holes();
    test_geotiff();
    printf("OK\n");
    return 0;
}
