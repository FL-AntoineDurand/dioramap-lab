// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_POINTS_HPP
#define V3_POINTS_HPP

// Point container: the points of one scene, already in the scene CRS, for
// surveys that are not published as COPC files in that CRS. laz_extract_* and
// laz_ground_sums accept it in place of a tile.
//
// Layout, little-endian:
//   char     magic[8]  "DPOINTS1"
//   uint64_t n
//   double   origin[3]            metres, scene CRS
//   PackedPoint × n

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace dioramap {

constexpr char POINTS_MAGIC[8] = {'D', 'P', 'O', 'I', 'N', 'T', 'S', '1'};
constexpr double POINTS_UNIT_M = 0.001;

struct PackedPoint {
    int32_t xyz[3]; // POINTS_UNIT_M from the origin
    uint16_t intensity;
    uint16_t source_id;
    int16_t scan_angle; // 0.006 degrees, as in LAS 1.4
    uint8_t classification;
    uint8_t returns; // number of returns << 4 | return number
};
static_assert(sizeof(PackedPoint) == 20, "no padding");

// A point with the accessors of copc::las::Point that the extractors use.
class PointView {
  public:
    PointView(const PackedPoint& p, const double* origin) : p_(p), origin_(origin) {
    }
    double X() const {
        return origin_[0] + p_.xyz[0] * POINTS_UNIT_M;
    }
    double Y() const {
        return origin_[1] + p_.xyz[1] * POINTS_UNIT_M;
    }
    double Z() const {
        return origin_[2] + p_.xyz[2] * POINTS_UNIT_M;
    }
    uint8_t Classification() const {
        return p_.classification;
    }
    uint16_t Intensity() const {
        return p_.intensity;
    }
    uint16_t PointSourceId() const {
        return p_.source_id;
    }
    float ScanAngleDegrees() const {
        return static_cast<float>(p_.scan_angle) * 0.006f;
    }
    uint8_t ReturnNumber() const {
        return p_.returns & 0x0F;
    }
    uint8_t NumberOfReturns() const {
        return p_.returns >> 4;
    }

  private:
    const PackedPoint& p_;
    const double* origin_;
};

inline bool is_point_container(const uint8_t* bytes, size_t len) {
    return len >= sizeof(POINTS_MAGIC) &&
           std::memcmp(bytes, POINTS_MAGIC, sizeof(POINTS_MAGIC)) == 0;
}

// Call fn(PointView) for every point, in file order.
template <typename Fn> void for_each_packed_point(const uint8_t* bytes, size_t len, Fn fn) {
    constexpr size_t HEAD = 40;
    uint64_t n;
    double origin[3];
    if (len < HEAD)
        throw std::runtime_error("point container: truncated");
    std::memcpy(&n, bytes + 8, 8);
    std::memcpy(origin, bytes + 16, sizeof(origin));
    if (n != (len - HEAD) / sizeof(PackedPoint) || (len - HEAD) % sizeof(PackedPoint) != 0)
        throw std::runtime_error("point container: bad size");
    for (uint64_t i = 0; i < n; i++) {
        PackedPoint p;
        std::memcpy(&p, bytes + HEAD + i * sizeof(p), sizeof(p));
        fn(PointView(p, origin));
    }
}

} // namespace dioramap

#endif
