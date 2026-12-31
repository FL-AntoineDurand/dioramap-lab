// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// C-visible wrapper for extracting a disc-filtered point subset from a
// COPC-LAZ tile held in memory, whole or as a sparse container.

#include "v3/lazperf.h"
#include "v3/thread_pool.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

#include <copc-lib/geometry/box.hpp>
#include <copc-lib/hierarchy/node.hpp>
#include <copc-lib/io/copc_reader.hpp>
#include <copc-lib/las/point.hpp>
#include <copc-lib/las/points.hpp>
#include <copc-lib/laz/decompressor.hpp>

#include "points.hpp"
#include "sparse_copc.hpp"

// ---------------------------------------------------------------------------
// Helper: view over a contiguous byte buffer as a std::istream. copc-lib's
// Reader takes std::istream*; we need a zero-copy adapter so we don't
// duplicate 100-500 MB per tile.
// ---------------------------------------------------------------------------

namespace {

class MembufStreambuf : public std::streambuf {
public:
    MembufStreambuf(const char* data, size_t len) {
        setg(const_cast<char*>(data), const_cast<char*>(data), const_cast<char*>(data) + len);
    }

protected:
    // Needed so Reader can seek via seekg/tellg.
    pos_type seekoff(off_type off, std::ios_base::seekdir dir,
                     std::ios_base::openmode which = std::ios_base::in) override {
        (void)which;
        const char* base = eback();
        const char* end = egptr();
        const char* cur = gptr();
        off_type newpos = 0;
        if (dir == std::ios_base::beg)
            newpos = off;
        else if (dir == std::ios_base::cur)
            newpos = (cur - base) + off;
        else /* end */
            newpos = (end - base) + off;
        if (newpos < 0 || newpos > (end - base))
            return pos_type(off_type(-1));
        setg(const_cast<char*>(base), const_cast<char*>(base) + newpos, const_cast<char*>(end));
        return pos_type(newpos);
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode which = std::ios_base::in) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }
};

std::unique_ptr<std::streambuf> open_tile(const uint8_t* bytes, size_t len) {
    if (dioramap::SparseStreambuf::matches(bytes, len))
        return std::make_unique<dioramap::SparseStreambuf>(bytes, len);
    return std::make_unique<MembufStreambuf>(reinterpret_cast<const char*>(bytes), len);
}

struct NodePart {
    copc::Node node;
    std::vector<char> compressed;
    std::vector<std::shared_ptr<copc::las::Point>> points; // inside the box
    bool failed;
};

struct NodeBatch {
    const copc::las::LasHeader& header;
    const copc::Box& box;
    std::vector<NodePart> parts;
};

void unpack_node(void* arg, size_t i) {
    const NodeBatch& b = *static_cast<NodeBatch*>(arg);
    NodePart& part = static_cast<NodeBatch*>(arg)->parts[i];
    try {
        const std::vector<char> bytes = copc::laz::Decompressor::DecompressBytes(
            part.compressed, b.header, part.node.point_count);
        copc::las::Points points = copc::las::Points::Unpack(bytes, b.header);
        part.points = part.node.key.Within(b.header, b.box) ? points.Get() : points.GetWithin(b.box);
    } catch (const std::exception&) {
        part.failed = true;
    }
}

// Call fn(point) for every point of the tile inside the disc whose class is not in
// drop_classes, in a fixed order: callers that extract different columns in separate passes rely on it.
template <typename Fn>
void for_each_point_in_disc(const uint8_t* bytes, size_t len, const double bbox[4], double cx,
                            double cy, double radius, uint64_t drop_classes, thread_pool_t* pool,
                            Fn fn) {
    const double r2 = radius * radius;
    auto keep = [&](const auto& pt) {
        const double dx = pt.X() - cx;
        const double dy = pt.Y() - cy;
        if (dx * dx + dy * dy > r2)
            return;
        const int cls = pt.Classification();
        if (cls < 64 && (drop_classes >> cls & 1))
            return;
        fn(pt);
    };
    if (dioramap::is_point_container(bytes, len)) {
        dioramap::for_each_packed_point(bytes, len, keep); // holds the bbox only
        return;
    }
    std::unique_ptr<std::streambuf> buf = open_tile(bytes, len);
    std::istream stream(buf.get());
    copc::Reader reader(&stream);
    copc::Box query(bbox[0], bbox[1], bbox[2], bbox[3]);

    // What Reader::GetPointsWithinBox does, with the nodes decompressed in parallel. A
    // few at a time, because an unpacked point takes far more room than the caller needs.
    const copc::las::LasHeader header = reader.CopcConfig().LasHeader();
    const int depth = reader.GetDepthAtResolution(0);
    std::vector<copc::Node> nodes;
    for (const copc::Node& node : reader.GetAllNodes())
        if (node.point_count > 0 && node.key.d <= depth && node.key.Intersects(header, query))
            nodes.push_back(node);
    constexpr size_t BATCH = 32;
    for (size_t from = 0; from < nodes.size(); from += BATCH) {
        NodeBatch b{header, query, {}};
        for (size_t i = from; i < nodes.size() && i < from + BATCH; i++)
            b.parts.push_back({nodes[i], reader.GetPointDataCompressed(nodes[i]), {}, false});
        pool_parallel_for(pool, b.parts.size(), unpack_node, &b);
        for (const NodePart& part : b.parts) {
            if (part.failed)
                throw std::runtime_error("cannot decompress a node");
            for (const auto& pt : part.points)
                keep(*pt);
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Output buffer helpers (C-visible struct).
// ---------------------------------------------------------------------------

extern "C" void laz_pointbuf_init(laz_pointbuf_t* pb) {
    if (!pb)
        return;
    pb->xyz = nullptr;
    pb->n_points = 0;
    pb->cap_points = 0;
    pb->classifications = nullptr;
    pb->intensities = nullptr;
    pb->num_returns = nullptr;
}

extern "C" void laz_pointbuf_free(laz_pointbuf_t* pb) {
    if (!pb)
        return;
    std::free(pb->xyz);
    std::free(pb->classifications);
    std::free(pb->intensities);
    std::free(pb->num_returns);
    laz_pointbuf_init(pb);
}

static int ensure_capacity(laz_pointbuf_t* pb, size_t needed) {
    if (needed <= pb->cap_points)
        return 0;
    size_t nc = pb->cap_points ? pb->cap_points * 2 : 8192;
    while (nc < needed)
        nc *= 2;
    double* xyz = (double*)std::realloc(pb->xyz, nc * 3 * sizeof(double));
    uint8_t* cls = (uint8_t*)std::realloc(pb->classifications, nc * sizeof(uint8_t));
    uint16_t* in = (uint16_t*)std::realloc(pb->intensities, nc * sizeof(uint16_t));
    uint8_t* nr = (uint8_t*)std::realloc(pb->num_returns, nc * sizeof(uint8_t));
    if (!xyz || !cls || !in || !nr)
        return -1;
    pb->xyz = xyz;
    pb->classifications = cls;
    pb->intensities = in;
    pb->num_returns = nr;
    pb->cap_points = nc;
    return 0;
}

// ---------------------------------------------------------------------------
// Main entry.
// ---------------------------------------------------------------------------

extern "C" int laz_extract_disc_from_tile(const uint8_t* bytes, size_t len,
                                          const double bbox_l93[4], double disc_cx,
                                          double disc_cy, double disc_r, int max_depth,
                                          uint64_t drop_classes, laz_pointbuf_t* out,
                                          thread_pool_t* pool) {
    if (!bytes || !bbox_l93 || !out)
        return -1;
    (void)max_depth; // copc-lib's GetPointsWithinBox walks the octree
                     // at full depth by default; we can add a
                     // resolution cutoff later if needed.
    try {
        for_each_point_in_disc(bytes, len, bbox_l93, disc_cx, disc_cy, disc_r, drop_classes,
                               pool, [out](const auto& pt) {
                                   size_t i = out->n_points;
                                   if (ensure_capacity(out, i + 1) != 0)
                                       throw std::bad_alloc();
                                   out->xyz[i * 3 + 0] = pt.X();
                                   out->xyz[i * 3 + 1] = pt.Y();
                                   out->xyz[i * 3 + 2] = pt.Z();
                                   out->classifications[i] = pt.Classification();
                                   out->intensities[i] = pt.Intensity();
                                   out->num_returns[i] = pt.NumberOfReturns();
                                   out->n_points = i + 1;
                               });
        return 0;
    } catch (const std::exception&) {
        return -1;
    }
}

// ---------------------------------------------------------------------------
// Ground heights
// ---------------------------------------------------------------------------

extern "C" int laz_ground_sums(const uint8_t* bytes, size_t len, const double bbox[4],
                               double max_spacing_m, const uint8_t* classes, size_t n_classes,
                               int size_px, double* sum, uint32_t* count) {
    if (!bytes || !bbox || !classes || size_px < 1 || !sum || !count)
        return -1;
    try {
        const double cell_x = (bbox[2] - bbox[0]) / size_px;
        const double cell_y = (bbox[3] - bbox[1]) / size_px;
        auto add = [&](const auto& pt) {
            if (!std::memchr(classes, pt.Classification(), n_classes))
                return;
            const double c = std::floor((pt.X() - bbox[0]) / cell_x);
            const double r = std::floor((bbox[3] - pt.Y()) / cell_y);
            if (c < 0 || r < 0 || c >= size_px || r >= size_px)
                return;
            const size_t k = static_cast<size_t>(r) * static_cast<size_t>(size_px) +
                             static_cast<size_t>(c);
            sum[k] += pt.Z();
            count[k]++;
        };
        if (dioramap::is_point_container(bytes, len)) {
            dioramap::for_each_packed_point(bytes, len, add);
            return 0;
        }
        std::unique_ptr<std::streambuf> buf = open_tile(bytes, len);
        std::istream stream(buf.get());
        copc::Reader reader(&stream);
        const int depth =
            dioramap::depth_for_spacing(reader.CopcConfig().CopcInfo().spacing, max_spacing_m);
        for (const copc::Node& node :
             reader.GetNodesIntersectBox(copc::Box(bbox[0], bbox[1], bbox[2], bbox[3]))) {
            if (node.point_count <= 0 || node.key.d > depth)
                continue;
            auto points = reader.GetPoints(node);
            for (const auto& pt : points.Get())
                add(*pt);
        }
        return 0;
    } catch (const std::exception&) {
        return -1;
    }
}

// ---------------------------------------------------------------------------
// Acquisition attributes
// ---------------------------------------------------------------------------

extern "C" void laz_attrbuf_free(laz_attrbuf_t* ab) {
    if (!ab)
        return;
    std::free(ab->scan_angles_deg);
    std::free(ab->point_source_ids);
    std::free(ab->return_numbers);
    std::free(ab->number_of_returns);
    std::memset(ab, 0, sizeof(*ab));
}

static bool grow(laz_attrbuf_t* ab) {
    const size_t nc = ab->cap_points ? ab->cap_points * 2 : 8192;
    float* a = (float*)std::realloc(ab->scan_angles_deg, nc * sizeof(float));
    if (a)
        ab->scan_angles_deg = a;
    uint16_t* s = (uint16_t*)std::realloc(ab->point_source_ids, nc * sizeof(uint16_t));
    if (s)
        ab->point_source_ids = s;
    uint8_t* r = (uint8_t*)std::realloc(ab->return_numbers, nc);
    if (r)
        ab->return_numbers = r;
    uint8_t* n = (uint8_t*)std::realloc(ab->number_of_returns, nc);
    if (n)
        ab->number_of_returns = n;
    if (!a || !s || !r || !n)
        return false;
    ab->cap_points = nc;
    return true;
}

extern "C" int laz_extract_attributes_from_tile(const uint8_t* bytes, size_t len,
                                                const double bbox[4], double disc_cx,
                                                double disc_cy, double disc_r, uint64_t drop_classes,
                                                laz_attrbuf_t* out, thread_pool_t* pool) {
    if (!bytes || !bbox || !out)
        return -1;
    try {
        for_each_point_in_disc(bytes, len, bbox, disc_cx, disc_cy, disc_r, drop_classes, pool,
                               [out](const auto& pt) {
            if (out->n_points == out->cap_points && !grow(out))
                throw std::bad_alloc();
            const size_t i = out->n_points++;
            out->scan_angles_deg[i] = pt.ScanAngleDegrees();
            out->point_source_ids[i] = pt.PointSourceId();
            out->return_numbers[i] = pt.ReturnNumber();
            out->number_of_returns[i] = pt.NumberOfReturns();
        });
        return 0;
    } catch (const std::exception&) {
        return -1;
    }
}
