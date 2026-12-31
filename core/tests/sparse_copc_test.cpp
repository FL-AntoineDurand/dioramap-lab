// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Reading a COPC tile by byte ranges must give exactly the points of the
// whole file. Runs on a synthetic tile, or on a real one passed as
//   sparse_copc_test FILE CENTER_X CENTER_Y RADIUS

#include "v3/lazperf.h"
#include "v3/thread_pool.h"

#include <atomic>
#include <cmath>
#include <copc-lib/io/copc_writer.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <vector>

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

// An octree of 1 + 4 + 16 + 64 nodes over a 1024 m tile, random points.
static std::string make_tile() {
    copc::CopcConfigWriter cfg(7, {0.001, 0.001, 0.001}, {0, 0, 0});
    cfg.LasHeader()->min = {85000, 447000, 0};
    cfg.LasHeader()->max = {86024, 448024, 1024};
    cfg.CopcInfo()->spacing = 10;
    std::stringstream out;
    copc::Writer writer(out, cfg);
    std::mt19937 rng(7);
    for (int d = 0; d <= 3; d++) {
        const double side = 1024.0 / (1 << d);
        for (int x = 0; x < (1 << d); x++) {
            for (int y = 0; y < (1 << d); y++) {
                copc::las::Points pts(*writer.CopcConfig()->LasHeader());
                std::uniform_real_distribution<double> u(0, side);
                for (int i = 0; i < 4000; i++) {
                    auto p = pts.CreatePoint();
                    p->X(85000 + x * side + u(rng));
                    p->Y(447000 + y * side + u(rng));
                    p->Z(u(rng) / 100);
                    p->Classification(static_cast<uint8_t>(i % 27));
                    p->Intensity(static_cast<uint16_t>(rng()));
                    p->ReturnNumber(static_cast<uint8_t>(1 + i % 3));
                    p->NumberOfReturns(3);
                    p->ScanAngleDegrees(static_cast<float>(i % 40) - 20.0f);
                    p->PointSourceId(static_cast<uint16_t>(100 + i % 5));
                    pts.AddPoint(p);
                }
                writer.AddNode(copc::VoxelKey(d, x, y, 0), pts);
            }
        }
    }
    writer.Close();
    return out.str();
}

struct Source {
    const std::string* file;
    std::atomic<int> reads{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<int> fail_after{1 << 30};
};

static int read_range(void* vctx, uint64_t offset, size_t len, uint8_t* dst) {
    Source* s = static_cast<Source*>(vctx);
    if (s->reads++ >= s->fail_after)
        return -1;
    check(offset + len <= s->file->size(), "read stays inside the file");
    s->bytes += len;
    std::memcpy(dst, s->file->data() + offset, len);
    return 0;
}

int main(int argc, char** argv) {
    std::string file;
    double cx = 85500, cy = 447260, r = 75;
    if (argc == 5) {
        std::ifstream in(argv[1], std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(in), {});
        cx = std::atof(argv[2]);
        cy = std::atof(argv[3]);
        r = std::atof(argv[4]);
    } else {
        file = make_tile();
    }
    const double bbox[4] = {cx - r, cy - r, cx + r, cy + r};
    const uint8_t* whole = reinterpret_cast<const uint8_t*>(file.data());

    Source src;
    src.file = &file;
    uint8_t* sparse = nullptr;
    size_t sparse_len = 0;
    check(laz_build_sparse(read_range, &src, file.size(), bbox, 0, 4, &sparse, &sparse_len) == 0,
          "build");
    std::printf("file %zu bytes, sparse %zu bytes, %d reads\n", file.size(), sparse_len,
                src.reads.load());
    check(sparse_len < file.size(), "sparse is smaller than the file");

    thread_pool_t* pool = pool_create(3, 4);
    laz_pointbuf_t a, b;
    laz_pointbuf_init(&a);
    laz_pointbuf_init(&b);
    check(laz_extract_disc_from_tile(whole, file.size(), bbox, cx, cy, r, 8, LAZ_DROP_NONE, &a, nullptr) ==
              0,
          "whole");
    check(laz_extract_disc_from_tile(sparse, sparse_len, bbox, cx, cy, r, 8, LAZ_DROP_NONE, &b, pool) ==
              0,
          "sparse");
    pool_destroy(pool);
    std::printf("%zu points\n", a.n_points);
    check(a.n_points > 100 && a.n_points == b.n_points, "same number of points");
    check(std::memcmp(a.xyz, b.xyz, a.n_points * 24) == 0, "same positions");
    check(std::memcmp(a.classifications, b.classifications, a.n_points) == 0, "same classes");
    check(std::memcmp(a.intensities, b.intensities, a.n_points * 2) == 0, "same intensities");
    check(std::memcmp(a.num_returns, b.num_returns, a.n_points) == 0, "same returns");

    // Noise is class 7, and class 18 when it hangs high above the ground.
    laz_pointbuf_t quiet;
    laz_pointbuf_init(&quiet);
    check(laz_extract_disc_from_tile(whole, file.size(), bbox, cx, cy, r, 8, LAZ_DROP_NOISE,
                                     &quiet, nullptr) == 0,
          "without noise");
    size_t kept = 0;
    for (size_t i = 0; i < a.n_points; i++)
        kept += a.classifications[i] != 7 && a.classifications[i] != 18;
    check(quiet.n_points == kept && (argc == 5 || kept < a.n_points),
          "both kinds of noise left out");
    laz_pointbuf_free(&quiet);

    laz_attrbuf_t ta = {}, tb = {};
    check(laz_extract_attributes_from_tile(whole, file.size(), bbox, cx, cy, r, LAZ_DROP_NONE,
                                           &ta, nullptr) == 0,
          "attributes, whole");
    check(laz_extract_attributes_from_tile(sparse, sparse_len, bbox, cx, cy, r, LAZ_DROP_NONE,
                                           &tb, nullptr) == 0,
          "attributes, sparse");
    check(ta.n_points == a.n_points && tb.n_points == a.n_points, "one attribute per point");
    check(std::memcmp(ta.number_of_returns, a.num_returns, a.n_points) == 0,
          "attributes follow the order of the points");
    check(std::memcmp(ta.scan_angles_deg, tb.scan_angles_deg, a.n_points * 4) == 0, "scan angles");
    check(std::memcmp(ta.point_source_ids, tb.point_source_ids, a.n_points * 2) == 0, "lines");
    check(std::memcmp(ta.return_numbers, tb.return_numbers, a.n_points) == 0, "return numbers");

    // Leaving a class out removes the same points from both extractions.
    {
        const int cls = a.classifications[0];
        laz_pointbuf_t d;
        laz_pointbuf_init(&d);
        laz_attrbuf_t td = {};
        check(laz_extract_disc_from_tile(whole, file.size(), bbox, cx, cy, r, 8, LAZ_DROP(cls), &d, nullptr) == 0 &&
                  laz_extract_attributes_from_tile(whole, file.size(), bbox, cx, cy, r, LAZ_DROP(cls), &td, nullptr) ==
                      0,
              "without one class");
        size_t kept = 0;
        for (size_t i = 0; i < a.n_points; i++) {
            if (a.classifications[i] == cls)
                continue;
            check(kept < d.n_points && std::memcmp(&a.xyz[i * 3], &d.xyz[kept * 3], 24) == 0 &&
                      ta.point_source_ids[i] == td.point_source_ids[kept],
                  "other points stay, in order");
            kept++;
        }
        check(kept < a.n_points && d.n_points == kept && td.n_points == kept, "class left out");
        laz_pointbuf_free(&d);
        laz_attrbuf_free(&td);
    }

    // Garbage after the NUL of a record id, as in AHN5 tiles.
    {
        std::string dirty = file;
        uint32_t n_evlr;
        uint64_t at;
        std::memcpy(&at, dirty.data() + 235, 8);
        std::memcpy(&n_evlr, dirty.data() + 243, 4);
        check(n_evlr > 0 && dirty.compare(at + 2, 5, std::string("copc\0", 5)) == 0,
              "first extended record is COPC's");
        dirty[at + 16] = '\xf7';
        dirty[375 + 2 + 15] = 1; // the COPC info record too
        Source s;
        s.file = &dirty;
        uint8_t* blob = nullptr;
        size_t blob_len = 0;
        check(laz_build_sparse(read_range, &s, dirty.size(), bbox, 0, 4, &blob, &blob_len) == 0,
              "garbage in record ids is tolerated");
        check(blob_len == sparse_len && std::memcmp(blob, sparse, blob_len) == 0,
              "and leaves no trace");
        std::free(blob);
    }

    // Mean ground: the levels a spacing asks for, the same from the file and
    // from a container cut at that level.
    {
        const uint8_t ground[] = {2, 9};
        constexpr int PX = 16;
        // The root's points are 10 m apart, so 5 m is the second level.
        for (const double spacing : {0.0, 5.0}) {
            uint8_t* cut = nullptr;
            size_t cut_len = 0;
            Source own;
            own.file = &file;
            check(laz_build_sparse(read_range, &own, file.size(), bbox, spacing, 4, &cut,
                                   &cut_len) == 0,
                  "container for a spacing");
            check(spacing == 0 || cut_len < sparse_len, "fewer levels, fewer bytes");
            std::vector<double> sum(PX * PX), sum2(PX * PX);
            std::vector<uint32_t> count(PX * PX), count2(PX * PX);
            check(laz_ground_sums(whole, file.size(), bbox, spacing, ground, 2, PX, sum.data(),
                                  count.data()) == 0 &&
                      laz_ground_sums(cut, cut_len, bbox, spacing, ground, 2, PX, sum2.data(),
                                      count2.data()) == 0,
                  "ground heights");
            check(sum == sum2 && count == count2, "same heights from the container");
            std::vector<double> want(PX * PX);
            std::vector<uint32_t> n(PX * PX);
            size_t total = 0, all = 0;
            laz_pointbuf_t box;
            laz_pointbuf_init(&box);
            check(laz_extract_disc_from_tile(whole, file.size(), bbox, cx, cy, 2 * r, 8,
                                             LAZ_DROP_NONE, &box, nullptr) == 0,
                  "points of the box");
            for (size_t i = 0; i < box.n_points; i++) {
                if (box.classifications[i] != 2 && box.classifications[i] != 9)
                    continue;
                const int col = static_cast<int>((box.xyz[i * 3] - bbox[0]) / (2 * r / PX));
                const int row = static_cast<int>((bbox[3] - box.xyz[i * 3 + 1]) / (2 * r / PX));
                if (col < PX && row < PX) {
                    want[static_cast<size_t>(row * PX + col)] += box.xyz[i * 3 + 2];
                    n[static_cast<size_t>(row * PX + col)]++;
                    all++;
                }
            }
            for (uint32_t k : count)
                total += k;
            if (spacing == 0) {
                check(n == count, "every ground point is counted in its cell");
                for (size_t i = 0; i < want.size(); i++)
                    check(std::abs(want[i] - sum[i]) < 1e-6, "heights add up");
            } else {
                check(total > 0 && total < all, "coarse levels only");
            }
            laz_pointbuf_free(&box);
            std::free(cut);
        }
    }

    // An unreadable source, a cut container and a file that is not COPC are
    // errors, never a partial cloud.
    uint8_t* none = nullptr;
    size_t none_len = 0;
    const int total = src.reads;
    for (int k = 0; k < total; k += total > 40 ? 7 : 1) {
        Source bad;
        bad.file = &file;
        bad.fail_after = k;
        check(laz_build_sparse(read_range, &bad, file.size(), bbox, 0, 4, &none, &none_len) ==
                      LAZ_SPARSE_READ_FAILED &&
                  !none,
              "failed read is reported");
    }
    const std::string junk(200000, 'x');
    Source not_copc;
    not_copc.file = &junk;
    check(laz_build_sparse(read_range, &not_copc, junk.size(), bbox, 0, 4, &none, &none_len) ==
              LAZ_SPARSE_BAD_FILE,
          "not a COPC file");
    laz_pointbuf_t c;
    laz_pointbuf_init(&c);
    check(laz_extract_disc_from_tile(sparse, sparse_len / 2, bbox, cx, cy, r, 8, LAZ_DROP_NONE,
                                     &c, nullptr) != 0,
          "truncated container");

    laz_pointbuf_free(&a);
    laz_pointbuf_free(&b);
    laz_pointbuf_free(&c);
    laz_attrbuf_free(&ta);
    laz_attrbuf_free(&tb);
    std::free(sparse);
    std::printf("OK\n");
    return 0;
}
