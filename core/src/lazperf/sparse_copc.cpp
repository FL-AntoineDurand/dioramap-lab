// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Build and read sparse COPC containers (sparse_copc.hpp).

#include "sparse_copc.hpp"

#include "v3/lazperf.h"

#include <algorithm>
#include <atomic>
#include <copc-lib/geometry/box.hpp>
#include <copc-lib/hierarchy/node.hpp>
#include <copc-lib/io/copc_reader.hpp>
#include <cstdlib>
#include <cstring>
#include <istream>
#include <map>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace dioramap {

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

static uint64_t load_u64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

bool SparseStreambuf::matches(const uint8_t* bytes, size_t len) {
    return len >= 24 && std::memcmp(bytes, SPARSE_COPC_MAGIC, sizeof(SPARSE_COPC_MAGIC)) == 0;
}

int depth_for_spacing(double root_spacing, double max_spacing_m) {
    int d = 0;
    if (!(max_spacing_m > 0) || !(root_spacing > 0))
        return 64; // deeper than any octree
    for (; d < 64 && root_spacing > max_spacing_m; d++)
        root_spacing /= 2;
    return d;
}

SparseStreambuf::SparseStreambuf(const uint8_t* bytes, size_t len) {
    if (!matches(bytes, len))
        throw std::runtime_error("not a sparse COPC container");
    file_size_ = load_u64(bytes + 8);
    const uint64_t n = load_u64(bytes + 16);
    if (n > (len - 24) / 16)
        throw std::runtime_error("sparse COPC: segment table is truncated");
    uint64_t at = 24 + n * 16;
    uint64_t end_of_previous = 0;
    segments_.reserve(n);
    for (uint64_t i = 0; i < n; i++) {
        const uint64_t offset = load_u64(bytes + 24 + i * 16);
        const uint64_t length = load_u64(bytes + 32 + i * 16);
        if (length > len - at || offset < end_of_previous || length > file_size_ ||
            offset > file_size_ - length)
            throw std::runtime_error("sparse COPC: bad segment");
        segments_.push_back({offset, length, reinterpret_cast<const char*>(bytes) + at});
        at += length;
        end_of_previous = offset + length;
    }
}

std::streambuf::int_type SparseStreambuf::underflow() {
    if (gptr() < egptr())
        return traits_type::to_int_type(*gptr());
    const uint64_t pos = position();
    auto it = std::upper_bound(segments_.begin(), segments_.end(), pos,
                               [](uint64_t p, const SparseSegment& s) { return p < s.offset; });
    if (it == segments_.begin())
        return traits_type::eof();
    --it;
    if (pos >= it->offset + it->length)
        return traits_type::eof();
    char* data = const_cast<char*>(it->data);
    setg(data, data + (pos - it->offset), data + it->length);
    base_ = it->offset;
    return traits_type::to_int_type(*gptr());
}

std::streambuf::pos_type SparseStreambuf::seekoff(off_type off, std::ios_base::seekdir dir,
                                                  std::ios_base::openmode) {
    off_type from = 0;
    if (dir == std::ios_base::cur)
        from = static_cast<off_type>(position());
    else if (dir == std::ios_base::end)
        from = static_cast<off_type>(file_size_);
    const off_type to = from + off;
    if (to < 0 || static_cast<uint64_t>(to) > file_size_)
        return pos_type(off_type(-1));
    setg(nullptr, nullptr, nullptr); // the next read finds the segment
    base_ = static_cast<uint64_t>(to);
    return pos_type(to);
}

std::streambuf::pos_type SparseStreambuf::seekpos(pos_type pos, std::ios_base::openmode which) {
    return seekoff(off_type(pos), std::ios_base::beg, which);
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

namespace {

struct ReadError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The remote file as a stream, read in blocks that are kept. Serves the
// scattered small reads of the header and the octree index.
class RemoteStreambuf : public std::streambuf {
  public:
    static constexpr uint64_t BLOCK = 64 * 1024;
    RemoteStreambuf(laz_read_range_fn read, void* ctx, uint64_t file_size)
        : read_(read), ctx_(ctx), file_size_(file_size) {
    }
    const std::map<uint64_t, std::vector<char>>& blocks() const {
        return blocks_;
    }

  protected:
    int_type underflow() override {
        if (gptr() < egptr())
            return traits_type::to_int_type(*gptr());
        const uint64_t pos = position();
        if (pos >= file_size_)
            return traits_type::eof();
        const uint64_t start = pos / BLOCK * BLOCK;
        auto it = blocks_.find(start);
        if (it == blocks_.end()) {
            std::vector<char> data(static_cast<size_t>(std::min(BLOCK, file_size_ - start)));
            if (read_(ctx_, start, data.size(), reinterpret_cast<uint8_t*>(data.data())) != 0) {
                failed_ = true;
                return traits_type::eof();
            }
            it = blocks_.emplace(start, std::move(data)).first;
        }
        char* p = it->second.data();
        setg(p, p + (pos - start), p + it->second.size());
        base_ = start;
        return traits_type::to_int_type(*gptr());
    }
    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode) override {
        off_type from = 0;
        if (dir == std::ios_base::cur)
            from = static_cast<off_type>(position());
        else if (dir == std::ios_base::end)
            from = static_cast<off_type>(file_size_);
        const off_type to = from + off;
        if (to < 0 || static_cast<uint64_t>(to) > file_size_)
            return pos_type(off_type(-1));
        setg(nullptr, nullptr, nullptr);
        base_ = static_cast<uint64_t>(to);
        return pos_type(to);
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }

  public:
    bool failed() const {
        return failed_;
    }

    // Overwrite bytes of the kept copy with zeros. The caller has read them,
    // so their blocks are present.
    void zero(uint64_t offset, uint64_t len) {
        for (uint64_t at = offset; at < offset + len; at++) {
            auto it = blocks_.find(at / BLOCK * BLOCK);
            if (it != blocks_.end() && at - it->first < it->second.size())
                it->second[at - it->first] = 0;
        }
    }

  private:
    uint64_t position() const {
        return base_ + static_cast<uint64_t>(gptr() - eback());
    }
    laz_read_range_fn read_;
    void* ctx_;
    uint64_t file_size_;
    uint64_t base_ = 0;
    bool failed_ = false;
    std::map<uint64_t, std::vector<char>> blocks_;
};

// A record id is a 16-byte field, NUL-terminated when shorter. Some writers
// (AHN5 tiles among them) leave garbage after the NUL; copc-lib compares all
// 16 bytes and then rejects the file as "not COPC". Clear what follows the NUL
// in the ids of all variable-length records.
void clean_record_ids(RemoteStreambuf& remote, std::istream& in) {
    auto read_at = [&](uint64_t offset, char* dst, std::streamsize n) {
        in.clear();
        in.seekg(static_cast<std::streamoff>(offset));
        return static_cast<bool>(in.read(dst, n));
    };
    char h[375]; // LAS 1.4 header
    if (!read_at(0, h, sizeof(h)) || std::memcmp(h, "LASF", 4) != 0)
        return; // the reader will report it
    uint16_t header_size;
    uint32_t n_vlr, n_evlr;
    uint64_t evlr_offset;
    std::memcpy(&header_size, h + 94, 2);
    std::memcpy(&n_vlr, h + 100, 4);
    std::memcpy(&evlr_offset, h + 235, 8);
    std::memcpy(&n_evlr, h + 243, 4);
    auto walk = [&](uint64_t at, uint32_t n, bool extended) {
        for (uint32_t i = 0; i < std::min<uint32_t>(n, 100); i++) {
            char rec[60];
            const uint64_t head = extended ? 60 : 54;
            if (!read_at(at, rec, static_cast<std::streamsize>(head)))
                return;
            const void* nul = std::memchr(rec + 2, 0, 16);
            if (nul) {
                const uint64_t used = static_cast<uint64_t>(static_cast<const char*>(nul) - rec);
                remote.zero(at + used, 18 - used);
            }
            uint64_t len = 0;
            std::memcpy(&len, rec + 20, extended ? 8 : 2);
            if (len > (uint64_t{1} << 40))
                return;
            at += head + len;
        }
    };
    walk(header_size, n_vlr, false);
    if (n_evlr > 0)
        walk(evlr_offset, n_evlr, true);
    in.clear();
    in.seekg(0);
}

struct Range {
    uint64_t begin, end;
};

// Sort, then join ranges closer than `gap` bytes.
std::vector<Range> merge(std::vector<Range> in, uint64_t gap) {
    std::sort(in.begin(), in.end(),
              [](const Range& a, const Range& b) { return a.begin < b.begin; });
    std::vector<Range> out;
    for (const Range& r : in) {
        if (!out.empty() && r.begin <= out.back().end + gap)
            out.back().end = std::max(out.back().end, r.end);
        else
            out.push_back(r);
    }
    return out;
}

bool copy_from_blocks(const std::map<uint64_t, std::vector<char>>& blocks, const Range& r,
                      uint8_t* dst) {
    for (uint64_t at = r.begin; at < r.end;) {
        const auto it = blocks.find(at);
        if (it == blocks.end() || at + it->second.size() > r.end)
            return false;
        std::memcpy(dst + (at - r.begin), it->second.data(), it->second.size());
        at += it->second.size();
    }
    return true;
}

// Split into requests of at most MAX_READ bytes, run them on a few threads.
bool read_all(laz_read_range_fn read, void* ctx, int n_threads, const std::vector<Range>& ranges,
              const std::vector<uint8_t*>& dst) {
    constexpr uint64_t MAX_READ = 4 * 1024 * 1024;
    struct Job {
        uint64_t offset;
        size_t len;
        uint8_t* dst;
    };
    std::vector<Job> jobs;
    for (size_t i = 0; i < ranges.size(); i++)
        for (uint64_t o = ranges[i].begin; o < ranges[i].end; o += MAX_READ)
            jobs.push_back({o, static_cast<size_t>(std::min(MAX_READ, ranges[i].end - o)),
                            dst[i] + (o - ranges[i].begin)});

    std::vector<char> done(jobs.size(), 0);
    std::atomic<size_t> next{0};
    std::atomic<bool> stop{false};
    auto work = [&] {
        for (size_t j; !stop && (j = next++) < jobs.size();) {
            if (read(ctx, jobs[j].offset, jobs[j].len, jobs[j].dst) == 0)
                done[j] = 1;
            else
                stop = true;
        }
    };
    std::vector<std::thread> pool;
    const size_t want = std::min<size_t>(static_cast<size_t>(std::max(1, n_threads)), jobs.size());
    for (size_t t = 1; t < want; t++) {
        try {
            pool.emplace_back(work);
        } catch (const std::system_error&) {
            break; // fewer threads, same result
        }
    }
    if (pool.empty())
        work();
    for (std::thread& t : pool)
        t.join();
    // Whatever is missing is read again on the calling thread, where the
    // reader's error report reaches the step.
    for (size_t j = 0; j < jobs.size(); j++)
        if (!done[j] && read(ctx, jobs[j].offset, jobs[j].len, jobs[j].dst) != 0)
            return false;
    return true;
}

} // namespace
} // namespace dioramap

extern "C" int laz_build_sparse(laz_read_range_fn read, void* ctx, uint64_t file_size,
                                const double bbox[4], double max_spacing_m, int n_threads,
                                uint8_t** out, size_t* out_len) {
    using namespace dioramap;
    if (!read || !bbox || !out || !out_len || file_size == 0)
        return LAZ_SPARSE_BAD_FILE;
    *out = nullptr;
    *out_len = 0;
    RemoteStreambuf remote(read, ctx, file_size);
    uint8_t* blob = nullptr;
    try {
        std::istream stream(&remote);
        clean_record_ids(remote, stream);
        copc::Reader reader(&stream);
        const copc::Box query(bbox[0], bbox[1], bbox[2], bbox[3]);
        const int depth = depth_for_spacing(reader.CopcConfig().CopcInfo().spacing, max_spacing_m);
        std::vector<Range> wanted;
        // Same nodes as Reader::GetPointsWithinBox (a node within the box
        // also intersects it).
        for (const copc::Node& node : reader.GetNodesIntersectBox(query))
            if (node.point_count > 0 && node.key.d <= depth)
                wanted.push_back(
                    {node.offset, node.offset + static_cast<uint64_t>(node.byte_size)});
        if (remote.failed())
            return LAZ_SPARSE_READ_FAILED;
        for (const Range& r : wanted)
            if (r.end > file_size || r.begin > r.end)
                return LAZ_SPARSE_BAD_FILE;
        // The blocks already read hold the header and the octree index.
        for (const auto& b : remote.blocks())
            wanted.push_back({b.first, b.first + b.second.size()});
        // One request costs about as much time as 128 KB of transfer.
        const std::vector<Range> ranges = merge(std::move(wanted), 128 * 1024);

        uint64_t data_len = 0;
        for (const Range& r : ranges)
            data_len += r.end - r.begin;
        const size_t head = 24 + ranges.size() * 16;
        blob = static_cast<uint8_t*>(std::malloc(head + data_len));
        if (!blob)
            return LAZ_SPARSE_READ_FAILED;
        std::memcpy(blob, SPARSE_COPC_MAGIC, 8);
        const uint64_t n = ranges.size();
        std::memcpy(blob + 8, &file_size, 8);
        std::memcpy(blob + 16, &n, 8);
        std::vector<uint8_t*> dst;
        uint64_t at = head;
        for (size_t i = 0; i < ranges.size(); i++) {
            const uint64_t entry[2] = {ranges[i].begin, ranges[i].end - ranges[i].begin};
            std::memcpy(blob + 24 + i * 16, entry, 16);
            dst.push_back(blob + at);
            at += entry[1];
        }
        // Ranges made of blocks we already hold need no request.
        std::vector<Range> missing;
        std::vector<uint8_t*> missing_dst;
        for (size_t i = 0; i < ranges.size(); i++) {
            if (!copy_from_blocks(remote.blocks(), ranges[i], dst[i])) {
                missing.push_back(ranges[i]);
                missing_dst.push_back(dst[i]);
            }
        }
        if (!read_all(read, ctx, n_threads, missing, missing_dst)) {
            std::free(blob);
            return LAZ_SPARSE_READ_FAILED;
        }
        // The kept blocks hold the cleaned record ids: they have the last word.
        for (size_t i = 0; i < ranges.size(); i++)
            for (const auto& b : remote.blocks())
                if (b.first >= ranges[i].begin && b.first < ranges[i].end)
                    std::memcpy(dst[i] + (b.first - ranges[i].begin), b.second.data(),
                                b.second.size());
        *out = blob;
        *out_len = head + data_len;
        return 0;
    } catch (const std::exception&) {
        std::free(blob);
        return remote.failed() ? LAZ_SPARSE_READ_FAILED : LAZ_SPARSE_BAD_FILE;
    }
}
