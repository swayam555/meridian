#include "meridian/journal/replay.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "meridian/core/crc32c.hpp"

namespace meridian::journal {
namespace {
constexpr char kSnapMagic[8] = {'M', 'E', 'R', 'S', 'N', 'P', '0', '1'};
constexpr std::size_t kSnapFixed = 8 + 8 + 8 + 8;  // magic, at, hash, len
}  // namespace

ReplayResult replay(Reader& r, StateMachine& sm, Seq from, Seq to) {
    ReplayResult res;
    bool positioned = true;
    if (from <= r.first_seq()) r.rewind();
    else positioned = r.seek(from);
    if (positioned) {
        RecordView v;
        while (r.next(v)) {
            if (v.seq > to) break;
            if (v.seq < from) continue;
            sm.apply(v);
            if (res.records == 0) res.first = v.seq;
            res.last = v.seq;
            ++res.records;
        }
    }
    res.state_hash = sm.state_hash();
    return res;
}

Snapshot take_snapshot(const StateMachine& sm, Seq at) {
    Snapshot s;
    s.at = at;
    sm.save(s.state);
    s.state_hash = sm.state_hash();
    return s;
}

void write_snapshot(const std::string& path, const Snapshot& s) {
    std::vector<std::byte> b(kSnapFixed + s.state.size() + 4);
    std::memcpy(b.data(), kSnapMagic, 8);
    const std::uint64_t len = s.state.size();
    std::memcpy(b.data() + 8, &s.at, 8);
    std::memcpy(b.data() + 16, &s.state_hash, 8);
    std::memcpy(b.data() + 24, &len, 8);
    if (!s.state.empty()) std::memcpy(b.data() + kSnapFixed, s.state.data(), s.state.size());
    const std::uint32_t crc = core::crc32c(std::span<const std::byte>(b.data(), kSnapFixed + s.state.size()));
    std::memcpy(b.data() + kSnapFixed + s.state.size(), &crc, 4);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        f.flush();
        if (!f) throw std::runtime_error("journal: cannot write snapshot " + tmp);
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) throw std::runtime_error("journal: cannot rename snapshot to " + path);
}

std::optional<Snapshot> read_snapshot(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    const std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (raw.size() < kSnapFixed + 4 || std::memcmp(raw.data(), kSnapMagic, 8) != 0) return std::nullopt;
    std::uint64_t at, hash, len;
    std::memcpy(&at, raw.data() + 8, 8);
    std::memcpy(&hash, raw.data() + 16, 8);
    std::memcpy(&len, raw.data() + 24, 8);
    if (len != raw.size() - kSnapFixed - 4) return std::nullopt;
    const auto* bytes = reinterpret_cast<const std::byte*>(raw.data());
    std::uint32_t stored;
    std::memcpy(&stored, raw.data() + kSnapFixed + len, 4);
    if (core::crc32c(std::span<const std::byte>(bytes, kSnapFixed + len)) != stored) return std::nullopt;
    Snapshot s;
    s.at = at;
    s.state_hash = hash;
    s.state.assign(bytes + kSnapFixed, bytes + kSnapFixed + len);
    return s;
}

}  // namespace meridian::journal
