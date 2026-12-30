// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// LAS and LAZ files collected into a point container: fields of the old and new
// record layouts, crop, projection, withheld points, damaged files, and the
// class codes of overlapping flight lines.

#include <unistd.h>

#include "v3/lazperf.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <lazperf/readers.hpp>
#include <lazperf/writers.hpp>
#include <string>
#include <vector>

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

struct Pt {
    double x, y, z;
    uint8_t cls;
    bool withheld;
};

// Format 3 or 7, scale 0.01.
static std::string make_laz(int format, const std::vector<Pt>& pts) {
    char path[] = "/tmp/points_test_XXXXXX";
    const int fd = mkstemp(path);
    check(fd >= 0, "temporary file");
    close(fd);
    {
        lazperf::writer::named_file::config cfg({0.01, 0.01, 0.01}, {1000, 2000, 0});
        cfg.pdrf = format;
        cfg.minor_version = format >= 6 ? 4 : 3;
        lazperf::writer::named_file w(path, cfg);
        for (const Pt& p : pts) {
            char rec[36] = {0};
            const int32_t v[3] = {static_cast<int32_t>(std::lround((p.x - 1000) * 100)),
                                  static_cast<int32_t>(std::lround((p.y - 2000) * 100)),
                                  static_cast<int32_t>(std::lround(p.z * 100))};
            const uint16_t intensity = 1234, line = 42;
            std::memcpy(rec, v, 12);
            std::memcpy(rec + 12, &intensity, 2);
            if (format >= 6) {
                const int16_t angle = -2000; // 12 degrees
                rec[14] = 2 | 3 << 4;        // return 2 of 3
                rec[15] = p.withheld ? 0x04 : 0;
                rec[16] = static_cast<char>(p.cls);
                std::memcpy(rec + 18, &angle, 2);
                std::memcpy(rec + 20, &line, 2);
            } else {
                rec[14] = 2 | 3 << 3;
                rec[15] = static_cast<char>(p.cls | (p.withheld ? 0x80 : 0));
                rec[16] = -12;
                std::memcpy(rec + 18, &line, 2);
            }
            w.writePoint(rec);
        }
        w.close();
    }
    std::ifstream in(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    unlink(path);
    return bytes;
}

static const uint8_t* u8(const std::string& s) {
    return reinterpret_cast<const uint8_t*>(s.data());
}

static int shift(void*, size_t n, double* x, double* y) {
    for (size_t i = 0; i < n; i++) {
        x[i] += 500000;
        y[i] += 4000000;
    }
    return 0;
}

static int refuse(void*, size_t, double*, double*) {
    return -1;
}

// The same records without compression, behind a header of LAS 1.2 or 1.4.
static std::string make_las(int format, const std::vector<Pt>& pts) {
    const std::string laz = make_laz(format, pts);
    lazperf::reader::mem_file in(const_cast<char*>(laz.data()), laz.size());
    const uint16_t record = format >= 6 ? 30 : 34;
    const uint32_t start = format >= 6 ? 375 : 227;
    const uint32_t old_count = format >= 6 ? 0 : static_cast<uint32_t>(pts.size());
    const uint64_t count = pts.size();
    std::string las = laz.substr(0, 227);
    las.resize(start);
    las[25] = format >= 6 ? 4 : 2;
    las[104] = static_cast<char>(format >= 6 ? 6 : 3);
    std::memcpy(&las[96], &start, 4);
    std::memcpy(&las[105], &record, 2);
    std::memcpy(&las[107], &old_count, 4);
    if (format >= 6)
        std::memcpy(&las[247], &count, 8);
    for (size_t i = 0; i < pts.size(); i++) {
        char rec[64];
        in.readPoint(rec);
        las.append(rec, record);
    }
    return las;
}

static void test_fields(int format, bool compressed) {
    const std::vector<Pt> pts = {{1010.25, 2010.5, 12.34, 2, false},
                                 {1011, 2011, 20, 6, false},
                                 {1012, 2012, 20, 6, true},
                                 {1300, 2010, 20, 1, false},
                                 {1013, 2013, -3.5, 7, false}};
    const std::string laz = compressed ? make_laz(format, pts) : make_las(format, pts);
    const double bbox[4] = {501000, 4002000, 501100, 4002100};
    laz_points_t* s = laz_points_new(bbox);
    check(laz_points_add(s, u8(laz), laz.size(), bbox, shift, nullptr) == 0, "reads the file");
    check(laz_points_count(s) == 3, "drops withheld points and those outside the box");

    // Nothing is kept of a file that fails.
    check(laz_points_add(s, u8(laz), laz.size() / 2, bbox, shift, nullptr) == -1, "cut file");
    check(laz_points_add(s, u8(laz), 10, bbox, shift, nullptr) == -1, "stub");
    check(laz_points_add(s, u8(laz), laz.size(), bbox, refuse, nullptr) == -1, "projection fails");
    check(laz_points_count(s) == 3, "a failed file adds nothing");

    uint8_t* tile = nullptr;
    size_t len = 0;
    check(laz_points_pack(s, &tile, &len) == 0, "packs");
    laz_pointbuf_t b;
    laz_pointbuf_init(&b);
    check(laz_extract_disc_from_tile(tile, len, bbox, 501011, 4002011, 20, 8, LAZ_DROP_NOISE, &b, nullptr) ==
              0,
          "extracts");
    check(b.n_points == 2, "noise is dropped on request");
    check(std::fabs(b.xyz[0] - 501010.25) < 0.0011 && std::fabs(b.xyz[1] - 4002010.5) < 0.0011 &&
              std::fabs(b.xyz[2] - 12.34) < 0.0011,
          "position to the millimetre");
    check(b.classifications[0] == 2 && b.classifications[1] == 6, "classes");
    check(b.intensities[0] == 1234 && b.num_returns[0] == 3, "intensity and returns");
    laz_attrbuf_t a = {};
    check(laz_extract_attributes_from_tile(tile, len, bbox, 501011, 4002011, 20, LAZ_DROP_NOISE,
                                           &a, nullptr) == 0,
          "attributes");
    check(a.n_points == 2 && std::fabs(a.scan_angles_deg[0] + 12) < 0.01f &&
              a.point_source_ids[0] == 42 && a.return_numbers[0] == 2 &&
              a.number_of_returns[0] == 3,
          "attribute values");

    double sum[4] = {0};
    uint32_t count[4] = {0};
    const uint8_t ground = 2;
    check(laz_ground_sums(tile, len, bbox, 0, &ground, 1, 2, sum, count) == 0, "ground");
    check(count[2] == 1 && std::fabs(sum[2] - 12.34) < 0.0011 &&
              count[0] + count[1] + count[3] == 0,
          "one ground point, in the south-west cell");

    check(laz_extract_disc_from_tile(tile, len - 1, bbox, 0, 0, 1, 8, LAZ_DROP_NONE, &b, nullptr) == -1,
          "cut container");
    laz_pointbuf_free(&b);
    laz_attrbuf_free(&a);
    std::free(tile);
    laz_points_free(s);
}

// 100 ground points, 100 of class 18 at `height` above them, 10 of class 17.
static bool overlap_recoded(double height, size_t* n_ground) {
    std::vector<Pt> pts;
    for (int i = 0; i < 100; i++) {
        const double x = 1000 + i % 10, y = 2000 + i / 10;
        pts.push_back({x, y, 50, 2, false});
        pts.push_back({x + 0.5, y, 50 + height, 18, false});
        if (i < 10)
            pts.push_back({x, y, 58, 17, false});
    }
    const std::string laz = make_laz(3, pts);
    const double bbox[4] = {990, 1990, 1020, 2020};
    laz_points_t* s = laz_points_new(bbox);
    check(laz_points_add(s, u8(laz), laz.size(), bbox, nullptr, nullptr) == 0, "no projection");
    const bool fixed = laz_points_fix_overlap_classes(s);
    uint8_t* tile = nullptr;
    size_t len = 0;
    check(laz_points_pack(s, &tile, &len) == 0, "packs");
    laz_pointbuf_t b;
    laz_pointbuf_init(&b);
    check(laz_extract_disc_from_tile(tile, len, bbox, 1005, 2005, 50, 8, LAZ_DROP_NONE, &b, nullptr) == 0,
          "extracts");
    *n_ground = 0;
    for (size_t i = 0; i < b.n_points; i++) {
        *n_ground += b.classifications[i] == 2;
        check(!fixed || b.classifications[i] < 3, "no overlap class is left");
    }
    laz_pointbuf_free(&b);
    std::free(tile);
    laz_points_free(s);
    return fixed;
}

int main() {
    for (const bool compressed : {true, false}) {
        test_fields(3, compressed);
        test_fields(7, compressed);
    }
    size_t ground = 0;
    check(overlap_recoded(0.05, &ground) && ground == 200, "class 18 on the ground is ground");
    check(!overlap_recoded(80, &ground) && ground == 100, "class 18 in the air stays noise");
    std::printf("OK\n");
    return 0;
}
