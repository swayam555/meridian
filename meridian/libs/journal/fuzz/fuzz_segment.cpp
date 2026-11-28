// fuzz_segment: mutated 3-record journal segment -> recover + read. No crash, no UB, and the invariant
// "recovered records are a prefix of the original records" must hold.
//
// Input encoding (the in-repo fuzzer has no seed-corpus file in ctest, so the valid segment is built in-process):
// the input is a patch list applied to the valid 4096-byte segment image, in groups of 3 bytes
//   pos = (b0 | b1 << 8) % 4096, x = b2:  x != 0  ->  image[pos] ^= x      x == 0  ->  zero image[pos..end) (a tear).
// An all-empty input is therefore the valid segment. At most 24 groups are used.
#include <unistd.h>

#include <algorithm>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "meridian/core/fuzz.hpp"
#include "meridian/journal/format.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/recovery.hpp"
#include "meridian/journal/writer.hpp"

#define MERIDIAN_FUZZ_ASSERT(cond)                                                              \
    do {                                                                                        \
        if (!(cond)) {                                                                          \
            std::fprintf(stderr, "MERIDIAN_FUZZ_ASSERT failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (0)

namespace fuzz_segment {
namespace fs = std::filesystem;
using namespace meridian;
using namespace meridian::journal;

constexpr std::size_t kSegBytes = 4096;

struct Orig {
    std::uint16_t type, ver;
    Ts ts;
    std::vector<std::byte> payload;
};

struct Original {
    std::vector<std::byte> image;
    std::vector<Orig> recs;
    std::string work;
};

inline std::vector<std::byte> slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<std::byte> b(raw.size());
    if (!raw.empty()) std::memcpy(b.data(), raw.data(), raw.size());
    return b;
}

inline const Original& original() {
    static const Original o = [] {
        Original r;
        const std::string base = (fs::current_path() / "fuzz_segment_tmp").string();
        r.work = base + "/work-" + std::to_string(::getpid());
        const std::string gen = base + "/gen-" + std::to_string(::getpid());
        std::error_code ec;
        fs::remove_all(gen, ec);
        fs::create_directories(r.work);
        const std::size_t sizes[3] = {17, 0, 100};
        {
            Options op;
            op.dir = gen;
            op.segment_bytes = kSegBytes;
            auto w = Writer::open(op);
            MERIDIAN_FUZZ_ASSERT(w.has_value());
            for (int i = 0; i < 3; ++i) {
                Orig x{static_cast<std::uint16_t>(i + 1), 1, 100 * (i + 1), std::vector<std::byte>(sizes[i])};
                for (std::size_t k = 0; k < sizes[i]; ++k) x.payload[k] = static_cast<std::byte>(7 * i + k + 1);
                MERIDIAN_FUZZ_ASSERT(w->append(x.type, x.ver, x.ts, x.payload) == static_cast<Seq>(i + 1));
                r.recs.push_back(std::move(x));
            }
        }
        r.image = slurp(gen + "/" + segment_file_name(1));
        MERIDIAN_FUZZ_ASSERT(r.image.size() == kSegBytes);
        fs::remove_all(gen, ec);
        return r;
    }();
    return o;
}

inline std::vector<Orig> read_dir(const std::string& dir) {
    std::vector<Orig> out;
    auto r = Reader::open(dir);
    MERIDIAN_FUZZ_ASSERT(r.has_value());
    RecordView v;
    while (r->next(v)) {
        MERIDIAN_FUZZ_ASSERT(v.seq == out.size() + 1);
        out.push_back({v.type, v.ver, v.ts, std::vector<std::byte>(v.payload.begin(), v.payload.end())});
        MERIDIAN_FUZZ_ASSERT(out.size() <= 3);  // never more records than the original had
    }
    return out;
}

inline bool is_prefix(const std::vector<Orig>& got, const std::vector<Orig>& all) {
    if (got.size() > all.size()) return false;
    for (std::size_t i = 0; i < got.size(); ++i)
        if (got[i].type != all[i].type || got[i].ver != all[i].ver || got[i].ts != all[i].ts || got[i].payload != all[i].payload)
            return false;
    return true;
}

inline void target(std::span<const std::byte> in) {
    const Original& o = original();
    std::vector<std::byte> img = o.image;
    const std::size_t groups = std::min<std::size_t>(in.size() / 3, 24);
    for (std::size_t g = 0; g < groups; ++g) {
        const std::size_t pos = (static_cast<std::size_t>(in[3 * g]) | (static_cast<std::size_t>(in[3 * g + 1]) << 8)) % kSegBytes;
        if (in[3 * g + 2] == std::byte{0}) std::memset(img.data() + pos, 0, kSegBytes - pos);
        else img[pos] ^= in[3 * g + 2];
    }
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(o.work)) fs::remove_all(e.path(), ec);
    {
        std::ofstream f(o.work + "/" + segment_file_name(1), std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(img.data()), static_cast<std::streamsize>(img.size()));
    }

    const std::vector<Orig> pre = read_dir(o.work);  // the Reader on the unrecovered file
    MERIDIAN_FUZZ_ASSERT(is_prefix(pre, o.recs));

    const RecoveryReport dry = verify(o.work);
    const RecoveryReport rep = recover(o.work);
    MERIDIAN_FUZZ_ASSERT(dry.records == rep.records && dry.truncated_bytes == rep.truncated_bytes);
    MERIDIAN_FUZZ_ASSERT(rep.records == pre.size());  // recovery and Reader agree on where the journal ends
    MERIDIAN_FUZZ_ASSERT(rep.records == rep.last_seq);
    const std::vector<Orig> post = read_dir(o.work);
    MERIDIAN_FUZZ_ASSERT(is_prefix(post, o.recs) && post.size() == pre.size());

    const RecoveryReport again = recover(o.work);  // idempotent
    MERIDIAN_FUZZ_ASSERT(again.records == rep.records && again.truncated_bytes == 0 && !again.had_torn_tail &&
                         !again.had_crc_error && again.orphaned == 0);

    {  // the repaired journal accepts an append that gets seq = last + 1 and reads back
        Options op;
        op.dir = o.work;
        op.segment_bytes = kSegBytes;
        auto w = Writer::open(op);
        MERIDIAN_FUZZ_ASSERT(w.has_value());
        const std::byte pl[5] = {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}};
        MERIDIAN_FUZZ_ASSERT(w->append(9, 1, 999, pl) == rep.records + 1);
    }
    auto rd = Reader::open(o.work);
    MERIDIAN_FUZZ_ASSERT(rd.has_value() && rd->last_seq() == rep.records + 1);
    {
        RecordView v;
        std::uint64_t n = 0;
        while (rd->next(v)) ++n;
        MERIDIAN_FUZZ_ASSERT(n == rep.records + 1 && v.seq == rep.records + 1 && v.type == 9);
    }

    if (!pre.empty() && pre.size() < 3) meridian::core::fuzz_accept();  // graded feedback: partially damaged segments
}
}  // namespace fuzz_segment

#ifndef MER_FUZZ_SEGMENT_NO_MAIN
int main(int argc, char** argv) { return meridian::core::fuzz_main(argc, argv, fuzz_segment::target); }
#endif
