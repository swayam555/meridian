#include "meridian/core/fuzz.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <vector>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"

namespace meridian::core {
namespace {

using Bytes = std::vector<std::byte>;
constexpr std::size_t kCorpusCap = 4096;
thread_local bool g_accepted = false;

std::int64_t rnd(qc::RngStream& r, std::int64_t lo, std::int64_t hi) { return r.uniform_int(lo, hi); }
std::size_t rnd_sz(qc::RngStream& r, std::size_t n) {  // uniform in [0, n)
    return static_cast<std::size_t>(r.uniform_int(0, static_cast<std::int64_t>(n) - 1));
}

void put_int(Bytes& d, std::size_t at, std::uint64_t v, int width, bool big_endian) {
    for (int i = 0; i < width; ++i) {
        const int shift = big_endian ? 8 * (width - 1 - i) : 8 * i;
        d[at + static_cast<std::size_t>(i)] = static_cast<std::byte>((v >> shift) & 0xFFu);
    }
}

// One mutation, chosen uniformly among eight kinds (bit flip, interesting byte, random byte, insert, delete,
// duplicate, splice, interesting-integer overwrite).
void mutate_once(Bytes& d, const std::vector<Bytes>& corpus, qc::RngStream& r, std::size_t max_len) {
    switch (rnd(r, 0, 7)) {
        case 0:  // bit flip
            if (!d.empty()) d[rnd_sz(r, d.size())] ^= static_cast<std::byte>(1u << rnd(r, 0, 7));
            break;
        case 1: {  // byte set to an interesting value
            static constexpr std::uint8_t kV[4] = {0x00, 0xFF, 0x7F, 0x80};
            if (!d.empty()) d[rnd_sz(r, d.size())] = static_cast<std::byte>(kV[rnd(r, 0, 3)]);
            break;
        }
        case 2:  // random byte
            if (!d.empty()) d[rnd_sz(r, d.size())] = static_cast<std::byte>(r.next_u32() & 0xFFu);
            break;
        case 3: {  // insert 1-16 random bytes
            const auto n = static_cast<std::size_t>(rnd(r, 1, 16));
            Bytes ins(n);
            for (auto& b : ins) b = static_cast<std::byte>(r.next_u32() & 0xFFu);
            const std::size_t at = rnd_sz(r, d.size() + 1);
            d.insert(d.begin() + static_cast<std::ptrdiff_t>(at), ins.begin(), ins.end());
            break;
        }
        case 4: {  // delete a range of 1-16
            if (d.empty()) break;
            const std::size_t at = rnd_sz(r, d.size());
            const std::size_t n = std::min(static_cast<std::size_t>(rnd(r, 1, 16)), d.size() - at);
            d.erase(d.begin() + static_cast<std::ptrdiff_t>(at), d.begin() + static_cast<std::ptrdiff_t>(at + n));
            break;
        }
        case 5: {  // duplicate a range (insert a copy right after itself)
            if (d.empty()) break;
            const std::size_t at = rnd_sz(r, d.size());
            const std::size_t n = std::min(static_cast<std::size_t>(rnd(r, 1, 16)), d.size() - at);
            const Bytes copy(d.begin() + static_cast<std::ptrdiff_t>(at), d.begin() + static_cast<std::ptrdiff_t>(at + n));
            d.insert(d.begin() + static_cast<std::ptrdiff_t>(at + n), copy.begin(), copy.end());
            break;
        }
        case 6: {  // splice: head of d + tail of another corpus entry
            const Bytes& o = corpus[rnd_sz(r, corpus.size())];
            const std::size_t cut_d = rnd_sz(r, d.size() + 1), cut_o = rnd_sz(r, o.size() + 1);
            d.resize(cut_d);
            d.insert(d.end(), o.begin() + static_cast<std::ptrdiff_t>(cut_o), o.end());
            break;
        }
        default: {  // overwrite a 2/4/8-byte field with an interesting integer
            static constexpr int kW[3] = {2, 4, 8};
            const int w = kW[rnd(r, 0, 2)];
            if (d.size() < static_cast<std::size_t>(w)) break;
            const std::size_t at = rnd_sz(r, d.size() - static_cast<std::size_t>(w) + 1);
            const auto len = static_cast<std::uint64_t>(d.size());
            const std::uint64_t smax = (w == 8) ? 0x7FFFFFFFFFFFFFFFull : ((1ull << (8 * w - 1)) - 1);
            const std::uint64_t smin = ~smax;
            std::uint64_t v = 0;
            switch (rnd(r, 0, 6)) {
                case 0: v = 0; break;
                case 1: v = 1; break;
                case 2: v = ~0ull; break;  // -1
                case 3: v = smax; break;
                case 4: v = smin; break;
                case 5: v = len - 1; break;
                default: v = len + 1; break;
            }
            put_int(d, at, v, w, rnd(r, 0, 1) == 1);
            break;
        }
    }
    if (d.size() > max_len) d.resize(max_len);
}

void write_file(const std::filesystem::path& p, const Bytes& d) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}

Bytes read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::invalid_argument("fuzz: cannot read '" + p.string() + "'");
    std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Bytes b(raw.size());
    if (!raw.empty()) std::memcpy(b.data(), raw.data(), raw.size());
    return b;
}

}  // namespace

void fuzz_accept() noexcept { g_accepted = true; }

FuzzReport fuzz_run(const FuzzOptions& opt, const std::function<void(std::span<const std::byte>)>& target) {
    namespace fs = std::filesystem;
    std::vector<Bytes> corpus;
    if (!opt.corpus_dir.empty() && fs::is_directory(opt.corpus_dir)) {
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(opt.corpus_dir))
            if (e.is_regular_file()) files.push_back(e.path());
        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return a.filename() < b.filename(); });
        for (const auto& f : files) corpus.push_back(read_file(f));
    }
    if (corpus.empty()) corpus.emplace_back();

    FuzzReport rep;
    StateHasher hash;
    std::set<std::uint64_t> seen;
    const fs::path last = fs::path(opt.crash_dir) / "last_input.bin";
    bool dir_ready = false;
    Bytes cur;
    for (std::int64_t i = 0; i < opt.iters; ++i) {
        qc::RngStream r = make_stream(opt.seed, static_cast<std::uint64_t>(i), RngPurpose::Fuzz);
        // Entry choice: uniform_int twice, keep the shorter (short seeds mutate into new prefixes far more often
        // than long ones, and accepted inputs otherwise flood the corpus with long near-duplicates).
        {
            const Bytes& c1 = corpus[rnd_sz(r, corpus.size())];
            const Bytes& c2 = corpus[rnd_sz(r, corpus.size())];
            cur = c2.size() < c1.size() ? c2 : c1;
        }
        const std::int64_t nmut = rnd(r, 1, 8);
        for (std::int64_t m = 0; m < nmut; ++m) mutate_once(cur, corpus, r, opt.max_len);
        if (cur.size() > opt.max_len) cur.resize(opt.max_len);

        if (opt.trace || i % 1000 == 0) {
            if (!dir_ready) {
                std::error_code ec;
                fs::create_directories(opt.crash_dir, ec);
                dir_ready = true;
            }
            write_file(last, cur);
        }
        g_accepted = false;
        target(std::span<const std::byte>(cur.data(), cur.size()));
        ++rep.execs;
        if (g_accepted) {
            ++rep.accepted;
            hash.u64(cur.size());
            hash.bytes(std::span<const std::byte>(cur.data(), cur.size()));
            // Exact duplicates are counted as accepted but not stored twice.
            if (seen.insert(fnv1a64(std::span<const std::byte>(cur.data(), cur.size()))).second) {
                if (corpus.size() < kCorpusCap) {
                    corpus.push_back(cur);
                } else {
                    // Full: replace a pseudo-randomly chosen entry unless it is shorter than the newcomer.
                    Bytes& victim = corpus[rnd_sz(r, corpus.size())];
                    if (cur.size() <= victim.size()) victim = cur;
                }
            }
        } else {
            ++rep.rejected;
        }
    }
    rep.corpus_hash = hash.digest();
    return rep;
}

int fuzz_main(int argc, char** argv, const std::function<void(std::span<const std::byte>)>& target) {
    FuzzOptions opt;
    std::string replay;
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            auto next = [&]() -> std::string {
                if (i + 1 >= argc) throw std::invalid_argument("missing value for " + a);
                return argv[++i];
            };
            if (a == "--iters") opt.iters = std::stoll(next());
            else if (a == "--seed") opt.seed = std::stoull(next());
            else if (a == "--corpus") opt.corpus_dir = next();
            else if (a == "--crash-dir") opt.crash_dir = next();
            else if (a == "--max-len") opt.max_len = static_cast<std::size_t>(std::stoull(next()));
            else if (a == "--trace") opt.trace = true;
            else if (a == "--replay") replay = next();
            else throw std::invalid_argument("unknown argument " + a);
        }
        if (!replay.empty()) {
            const Bytes b = read_file(replay);
            target(std::span<const std::byte>(b.data(), b.size()));
            std::printf("replayed %zu bytes from %s\n", b.size(), replay.c_str());
            return 0;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fuzz: %s\nusage: --iters N --seed S [--corpus DIR] [--crash-dir DIR] [--max-len N] [--trace] [--replay FILE]\n", e.what());
        return 2;
    }
    const FuzzReport rep = fuzz_run(opt, target);
    std::printf("fuzz: execs=%lld accepted=%lld rejected=%lld corpus_hash=%016llx\n", static_cast<long long>(rep.execs),
                static_cast<long long>(rep.accepted), static_cast<long long>(rep.rejected),
                static_cast<unsigned long long>(rep.corpus_hash));
    return 0;
}

}  // namespace meridian::core
