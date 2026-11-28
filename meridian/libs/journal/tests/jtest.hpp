// Test-private helpers for the journal tests (not part of the library).
#pragma once
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/journal/format.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/recovery.hpp"
#include "meridian/journal/writer.hpp"
#include <functional>

namespace jt {
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;
using namespace meridian;
using namespace meridian::journal;

// A fresh directory under <cwd>/journal_tmp (the build directory, not a tmpfs), removed on destruction.
struct TmpDir {
    std::string path;
    explicit TmpDir(const std::string& tag) {
        static std::atomic<int> n{0};
        path = (fs::current_path() / "journal_tmp" / (tag + "-" + std::to_string(::getpid()) + "-" + std::to_string(n++))).string();
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TmpDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TmpDir(const TmpDir&) = delete;
    TmpDir& operator=(const TmpDir&) = delete;
};

// Independent bitwise CRC-32C (reflected poly 0x82F63B78), written from the definition.
inline std::uint32_t crc_ref(const std::byte* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<std::uint32_t>(p[i]);
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (c >> 1) ^ 0x82F63B78u : (c >> 1);
    }
    return ~c;
}

inline std::span<const std::byte> sp(const Bytes& b) { return {b.data(), b.size()}; }

// Payload bytes are never zero, so zeroing any tail of a record always changes it.
inline Bytes payload_of(qc::RngStream& r, std::size_t n) {
    Bytes b(n);
    for (auto& x : b) x = static_cast<std::byte>(r.uniform_int(1, 255));
    return b;
}
inline Bytes payload_for_seq(Seq s, std::size_t n) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::byte>((s * 131 + i * 7) % 251 + 1);
    return b;
}

inline Bytes read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    Bytes b(raw.size());
    if (!raw.empty()) std::memcpy(b.data(), raw.data(), raw.size());
    return b;
}
inline void write_file(const std::string& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
inline std::vector<std::string> files_with(const std::string& dir, const std::string& suffix) {
    std::vector<std::string> v;
    for (const auto& e : fs::directory_iterator(dir)) {
        const std::string n = e.path().filename().string();
        if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) v.push_back(e.path().string());
    }
    std::sort(v.begin(), v.end());
    return v;
}
inline void copy_dir(const std::string& from, const std::string& to) {
    std::error_code ec;
    fs::remove_all(to, ec);
    fs::create_directories(to);
    for (const auto& e : fs::directory_iterator(from)) fs::copy_file(e.path(), fs::path(to) / e.path().filename());
}

struct Rec {
    std::uint16_t type = 0, ver = 1;
    Ts ts = 0;
    Bytes payload;
    std::uint64_t offset = 0;  // byte offset inside its segment (filled by write_many)
    std::size_t segment = 0;   // 0-based segment index (filled by write_many)
};

// Writes n records (payload = payload_for_seq(seq, size_of(seq)), type 1, ver 1, ts = seq) and returns them with the
// offsets/segments an independent simulation of the roll rule predicts (checked against the files by the callers).
inline std::vector<Rec> write_many(const Options& o, int n, const std::function<std::size_t(int)>& size_of) {
    std::vector<Rec> recs;
    auto w = Writer::open(o);
    if (!w) return recs;
    const std::uint64_t cap = o.segment_bytes & ~std::uint64_t{7};
    std::uint64_t pos = kSegmentHeaderBytes;
    std::size_t seg = 0;
    for (int i = 1; i <= n; ++i) {
        Rec r;
        r.type = 1;
        r.ts = i;
        r.payload = payload_for_seq(static_cast<Seq>(i), size_of(i));
        const std::uint64_t need = record_bytes(r.payload.size());
        if (pos + need > cap) {
            ++seg;
            pos = kSegmentHeaderBytes;
        }
        r.offset = pos;
        r.segment = seg;
        pos += need;
        if (w->append(r.type, r.ver, r.ts, sp(r.payload)) != static_cast<Seq>(i)) return {};
        recs.push_back(std::move(r));
    }
    return recs;
}

// Reads every record the Reader yields (after whatever state the directory is in).
inline std::vector<Rec> read_all(const std::string& dir, std::vector<Seq>* seqs = nullptr) {
    std::vector<Rec> out;
    auto r = Reader::open(dir);
    if (!r) return out;
    RecordView v;
    while (r->next(v)) {
        Rec x;
        x.type = v.type;
        x.ver = v.ver;
        x.ts = v.ts;
        x.payload.assign(v.payload.begin(), v.payload.end());
        out.push_back(std::move(x));
        if (seqs != nullptr) seqs->push_back(v.seq);
    }
    return out;
}
}  // namespace jt
