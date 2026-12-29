// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_SPARSE_COPC_HPP
#define V3_SPARSE_COPC_HPP

// Sparse COPC container: the byte ranges of a COPC file that one scene needs
// (header, octree index, some point nodes), at their original offsets. Lets
// the engine keep 30 MB of a 400 MB tile and still read it as a COPC file.
//
// Layout, little-endian:
//   char     magic[8]  "DCOPCSP1"
//   uint64_t file_size    of the original file
//   uint64_t n_segments
//   { uint64_t offset, uint64_t length } × n_segments   ascending, disjoint
//   the segments' bytes, back to back

#include <cstddef>
#include <cstdint>
#include <streambuf>
#include <vector>

namespace dioramap {

constexpr char SPARSE_COPC_MAGIC[8] = {'D', 'C', 'O', 'P', 'C', 'S', 'P', '1'};

struct SparseSegment {
    uint64_t offset; // in the original file
    uint64_t length;
    const char* data;
};

// First octree level whose points are at most max_spacing_m apart, given their
// spacing at the root. Every level when max_spacing_m is 0.
int depth_for_spacing(double root_spacing, double max_spacing_m);

// Seekable, read-only view of a sparse container as the original file.
// Reading a byte that was not kept gives end-of-file.
class SparseStreambuf : public std::streambuf {
  public:
    SparseStreambuf(const uint8_t* bytes, size_t len); // throws std::runtime_error
    static bool matches(const uint8_t* bytes, size_t len);

  protected:
    int_type underflow() override;
    pos_type seekoff(off_type off, std::ios_base::seekdir dir,
                     std::ios_base::openmode which = std::ios_base::in) override;
    pos_type seekpos(pos_type pos, std::ios_base::openmode which = std::ios_base::in) override;

  private:
    uint64_t position() const {
        return base_ + static_cast<uint64_t>(gptr() - eback());
    }

    std::vector<SparseSegment> segments_;
    uint64_t file_size_ = 0;
    uint64_t base_ = 0; // file offset of eback()
};

} // namespace dioramap

#endif
