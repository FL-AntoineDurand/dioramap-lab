// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Collects the points of plain LAS and LAZ files into a point container.

#include "points.hpp"

#include "v3/lazperf.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <lazperf/readers.hpp>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

using dioramap::PackedPoint;

struct laz_points {
    double origin[3] = {0, 0, 0};
    std::vector<PackedPoint> points;
};

extern "C" laz_points_t* laz_points_new(const double bbox[4]) {
    if (!bbox)
        return nullptr;
    try {
        laz_points_t* s = new laz_points;
        s->origin[0] = std::floor(bbox[0]);
        s->origin[1] = std::floor(bbox[1]);
        return s;
    } catch (const std::exception&) {
        return nullptr;
    }
}

extern "C" void laz_points_free(laz_points_t* s) {
    delete s;
}

extern "C" size_t laz_points_count(const laz_points_t* s) {
    return s ? s->points.size() : 0;
}

namespace {

uint16_t u16(const char* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}

// Fields of a LAS point record. Formats 0 to 5 and 6 to 10 differ after the
// intensity. Returns false for a point flagged as withheld by the agency.
bool unpack(const char* rec, bool extended, PackedPoint* out) {
    const uint8_t returns = static_cast<uint8_t>(rec[14]);
    const uint8_t b = static_cast<uint8_t>(rec[15]);
    out->intensity = u16(rec + 12);
    if (extended) {
        out->returns = returns; // same packing
        out->classification = static_cast<uint8_t>(rec[16]);
        out->scan_angle = static_cast<int16_t>(u16(rec + 18));
        out->source_id = u16(rec + 20);
        return (b & 0x04) == 0;
    }
    out->returns = static_cast<uint8_t>(((returns >> 3) & 7) << 4 | (returns & 7));
    out->classification = b & 0x1F;
    out->scan_angle = static_cast<int16_t>(std::lround(static_cast<signed char>(rec[16]) / 0.006));
    out->source_id = u16(rec + 18);
    return (b & 0x80) == 0;
}

template <typename T> T field(const uint8_t* file, size_t at) {
    T v;
    std::memcpy(&v, file + at, sizeof(v));
    return v;
}

// Hands out the point records of a LAS file, compressed or not.
class RecordReader {
  public:
    RecordReader(const uint8_t* file, size_t len) {
        constexpr size_t HEAD = 227; // of LAS 1.0 to 1.2, the shortest
        if (len < HEAD || std::memcmp(file, "LASF", 4) != 0)
            throw std::runtime_error("not a LAS file");
        const uint8_t type = file[104];
        format_ = type & 0x3F;
        record_len_ = field<uint16_t>(file, 105);
        for (size_t k = 0; k < 3; k++) {
            scale_[k] = field<double>(file, 131 + 8 * k);
            offset_[k] = field<double>(file, 155 + 8 * k);
        }
        if (type & 0x80) { // compressed
            // The reader only reads, but its interface takes a mutable pointer.
            laz_ = std::make_unique<lazperf::reader::mem_file>(
                reinterpret_cast<char*>(const_cast<uint8_t*>(file)), len);
            count_ = laz_->pointCount();
            return;
        }
        const uint32_t start = field<uint32_t>(file, 96);
        count_ = field<uint32_t>(file, 107);
        if (count_ == 0 && file[25] >= 4 && len >= 255) // LAS 1.4 counts in 64 bits
            count_ = field<uint64_t>(file, 247);
        if (record_len_ == 0 || start > len || count_ > (len - start) / record_len_)
            throw std::runtime_error("LAS file: truncated");
        next_ = file + start;
    }
    int format() const {
        return format_;
    }
    size_t record_len() const {
        return record_len_;
    }
    uint64_t count() const {
        return count_;
    }
    double coordinate(const char* rec, size_t k) const {
        int32_t v;
        std::memcpy(&v, rec + 4 * k, sizeof(v));
        return v * scale_[k] + offset_[k];
    }
    void read(char* rec) {
        if (laz_) {
            laz_->readPoint(rec);
        } else {
            std::memcpy(rec, next_, record_len_);
            next_ += record_len_;
        }
    }

  private:
    std::unique_ptr<lazperf::reader::mem_file> laz_;
    const uint8_t* next_ = nullptr;
    double scale_[3], offset_[3];
    uint64_t count_ = 0;
    size_t record_len_ = 0;
    int format_ = 0;
};

} // namespace

extern "C" int laz_points_add(laz_points_t* s, const uint8_t* file, size_t len,
                              const double bbox[4], laz_transform_fn transform, void* ctx) {
    if (!s || !file || !bbox)
        return -1;
    const size_t before = s->points.size();
    try {
        RecordReader in(file, len);
        const bool extended = in.format() >= 6;
        if (in.format() > 10 || in.record_len() < (extended ? 30 : 20))
            return -1;
        std::vector<char> rec(in.record_len());
        constexpr size_t BATCH = 4096;
        std::vector<double> x(BATCH), y(BATCH), z(BATCH);
        std::vector<PackedPoint> batch(BATCH);
        size_t n = 0;
        auto flush = [&]() -> bool {
            if (transform && n > 0 && transform(ctx, n, x.data(), y.data()) != 0)
                return false;
            for (size_t i = 0; i < n; i++) {
                if (!(x[i] >= bbox[0] && x[i] <= bbox[2] && y[i] >= bbox[1] && y[i] <= bbox[3]) ||
                    !(std::fabs(z[i]) < 20000.0))
                    continue;
                const double v[3] = {x[i], y[i], z[i]};
                for (int k = 0; k < 3; k++)
                    batch[i].xyz[k] = static_cast<int32_t>(
                        std::lround((v[k] - s->origin[k]) / dioramap::POINTS_UNIT_M));
                s->points.push_back(batch[i]);
            }
            n = 0;
            return true;
        };
        for (uint64_t i = 0; i < in.count(); i++) {
            in.read(rec.data());
            if (!unpack(rec.data(), extended, &batch[n]))
                continue;
            x[n] = in.coordinate(rec.data(), 0);
            y[n] = in.coordinate(rec.data(), 1);
            z[n] = in.coordinate(rec.data(), 2);
            if (++n == BATCH && !flush()) {
                s->points.resize(before);
                return -1;
            }
        }
        if (!flush()) {
            s->points.resize(before);
            return -1;
        }
        return 0;
    } catch (const std::exception&) {
        s->points.resize(before);
        return -1;
    }
}

extern "C" bool laz_points_fix_overlap_classes(laz_points_t* s) {
    if (!s)
        return false;
    // Mean ground height in cells of 3 m, from class 2.
    constexpr int CELL = 3000; // POINTS_UNIT_M
    auto cell = [](const PackedPoint& p) {
        return std::make_pair(p.xyz[0] / CELL, p.xyz[1] / CELL);
    };
    try {
        std::map<std::pair<int, int>, std::pair<double, size_t>> ground;
        for (const PackedPoint& p : s->points) {
            if (p.classification == 2) {
                auto& g = ground[cell(p)];
                g.first += p.xyz[2];
                g.second++;
            }
        }
        size_t near = 0, known = 0;
        for (const PackedPoint& p : s->points) {
            if (p.classification != 18)
                continue;
            const auto g = ground.find(cell(p));
            if (g == ground.end())
                continue;
            known++;
            const double mean = g->second.first / static_cast<double>(g->second.second);
            if (std::fabs(p.xyz[2] - mean) < 500) // half a metre
                near++;
        }
        if (known < 50 || near * 2 < known)
            return false;
    } catch (const std::exception&) {
        return false;
    }
    for (PackedPoint& p : s->points) {
        if (p.classification == 17)
            p.classification = 1;
        else if (p.classification == 18)
            p.classification = 2;
    }
    return true;
}

extern "C" int laz_points_pack(const laz_points_t* s, uint8_t** out, size_t* out_len) {
    if (!s || !out || !out_len)
        return -1;
    const uint64_t n = s->points.size();
    const size_t body = s->points.size() * sizeof(PackedPoint);
    uint8_t* b = static_cast<uint8_t*>(std::malloc(40 + body));
    if (!b)
        return -1;
    std::memcpy(b, dioramap::POINTS_MAGIC, 8);
    std::memcpy(b + 8, &n, 8);
    std::memcpy(b + 16, s->origin, 24);
    if (body > 0)
        std::memcpy(b + 40, s->points.data(), body);
    *out = b;
    *out_len = 40 + body;
    return 0;
}
