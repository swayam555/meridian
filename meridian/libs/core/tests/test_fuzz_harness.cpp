#include <qc/test.hpp>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "meridian/core/fuzz.hpp"

using namespace meridian::core;

namespace {
// Needle "MER!". Feedback bit: accept an input starting with 'M' only when it extends the longest prefix of the
// needle seen so far (a purely "starts with M" bit floods the corpus and a blind 24-bit search cannot finish in
// 2e5 execs; see LIMITS.md). A hit is counted instead of aborting so the test can observe it.
struct Target {
    std::int64_t hits = 0;
    std::int64_t first_hit_exec = -1;
    std::int64_t execs = 0;
    std::size_t best = 0;
    void operator()(std::span<const std::byte> in) {
        ++execs;
        static constexpr char kNeedle[] = "MER!";
        std::size_t m = 0;
        while (m < 4 && m < in.size() && in[m] == static_cast<std::byte>(kNeedle[m])) ++m;
        if (m >= 1 && m > best) {
            best = m;
            fuzz_accept();
        }
        if (m == 4 && hits++ == 0) first_hit_exec = execs;
    }
};
}  // namespace

TEST_CASE("fuzz: finds the MER! crash within 2e5 iterations for seed 1") {
    Target t;
    FuzzOptions o;
    o.seed = 1;
    o.iters = 200000;
    o.crash_dir = "test_core_fuzz_crash_a";
    const FuzzReport rep = fuzz_run(o, [&](std::span<const std::byte> in) { t(in); });
    std::printf("fuzz harness: first MER! hit at exec %lld of %lld, accepted=%lld\n",
                static_cast<long long>(t.first_hit_exec), static_cast<long long>(rep.execs),
                static_cast<long long>(rep.accepted));
    CHECK(rep.execs == 200000);
    CHECK(rep.accepted + rep.rejected == rep.execs);
    CHECK(rep.accepted > 0);
    CHECK(t.hits >= 1);  // exact (seeded): the crash input is reached
    std::filesystem::remove_all(o.crash_dir);
}

TEST_CASE("fuzz: same seed gives an equal FuzzReport; different seed differs") {
    auto run = [](std::uint64_t seed) {
        Target t;
        FuzzOptions o;
        o.seed = seed;
        o.iters = 20000;
        o.crash_dir = "test_core_fuzz_crash_b";
        return fuzz_run(o, [&](std::span<const std::byte> in) { t(in); });
    };
    const FuzzReport a = run(5), b = run(5), c = run(6);
    CHECK(a == b);
    CHECK(a.corpus_hash != c.corpus_hash);
    std::filesystem::remove_all("test_core_fuzz_crash_b");
}

TEST_CASE("fuzz: max_len, last_input.bin cadence and --trace, corpus dir") {
    namespace fs = std::filesystem;
    const fs::path corpus = "test_core_fuzz_corpus", crash = "test_core_fuzz_crash_c";
    fs::remove_all(corpus);
    fs::remove_all(crash);
    fs::create_directories(corpus);
    {
        std::ofstream(corpus / "b.bin", std::ios::binary) << "BBBB";
        std::ofstream(corpus / "a.bin", std::ios::binary) << "AAAAAAAA";
    }
    FuzzOptions o;
    o.seed = 3;
    o.iters = 2500;
    o.max_len = 12;
    o.corpus_dir = corpus.string();
    o.crash_dir = crash.string();
    std::size_t longest = 0;
    std::int64_t seen_a = 0, seen_b = 0;
    const FuzzReport rep = fuzz_run(o, [&](std::span<const std::byte> in) {
        longest = std::max(longest, in.size());
        if (!in.empty()) {
            seen_a += in[0] == std::byte{'A'};
            seen_b += in[0] == std::byte{'B'};
        }
    });
    CHECK(rep.execs == 2500);
    CHECK(longest <= 12);  // exact: truncated to max_len
    CHECK(seen_a > 0);
    CHECK(seen_b > 0);
    CHECK(fs::exists(crash / "last_input.bin"));  // written at i = 0, 1000, 2000

    // --trace: the file always holds the input being executed.
    fs::remove_all(crash);
    o.trace = true;
    o.iters = 50;
    bool all_match = true;
    (void)fuzz_run(o, [&](std::span<const std::byte> in) {
        std::ifstream f(crash / "last_input.bin", std::ios::binary);
        std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        all_match = all_match && s.size() == in.size() && std::equal(s.begin(), s.end(), reinterpret_cast<const char*>(in.data()));
    });
    CHECK(all_match);
    fs::remove_all(corpus);
    fs::remove_all(crash);
}

TEST_CASE("fuzz_main: --replay runs one file, bad arguments return 2") {
    namespace fs = std::filesystem;
    const std::string path = "test_core_fuzz_replay.bin";
    { std::ofstream(path, std::ios::binary) << "hello"; }
    std::size_t n = 0;
    auto target = [&](std::span<const std::byte> in) { n = in.size(); };
    std::string a0 = "p", a1 = "--replay", a2 = path;
    char* argv[] = {a0.data(), a1.data(), a2.data()};
    CHECK(fuzz_main(3, argv, target) == 0);
    CHECK(n == 5);
    std::string b1 = "--bogus";
    char* bad[] = {a0.data(), b1.data()};
    CHECK(fuzz_main(2, bad, target) == 2);
    fs::remove(path);
}
