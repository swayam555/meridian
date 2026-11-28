// Deterministic mutation sweep of a valid 3-record segment (the same target the mer_fuzz_segment binary runs),
// plus a short run of the in-repo fuzzer.
#include <qc/test.hpp>

#define MER_FUZZ_SEGMENT_NO_MAIN
#include "../fuzz/fuzz_segment.cpp"

#include "meridian/core/fuzz.hpp"

namespace fs = std::filesystem;

namespace {
using Bytes = std::vector<std::byte>;
Bytes patch(std::initializer_list<unsigned> v) {
    Bytes b;
    for (const unsigned x : v) b.push_back(static_cast<std::byte>(x));
    return b;
}
void run(const Bytes& b) { fuzz_segment::target(std::span<const std::byte>(b.data(), b.size())); }
}  // namespace

TEST_CASE("the unmodified segment is accepted whole (empty patch list)") {
    run({});  // MERIDIAN_FUZZ_ASSERT aborts on any violated invariant
    CHECK(true);
}

TEST_CASE("every single byte of the segment XORed with several masks: invariants hold") {
    for (unsigned pos = 0; pos < 4096; ++pos)
        for (const unsigned mask : {0x01u, 0x80u, 0xFFu}) run(patch({pos & 0xFF, pos >> 8, mask}));
    CHECK(true);
}

TEST_CASE("tears at every offset: the segment is cut and zeroed from there") {
    for (unsigned pos = 0; pos < 4096; pos += 1) run(patch({pos & 0xFF, pos >> 8, 0}));
    CHECK(true);
}

TEST_CASE("two-byte mutations across the record headers") {
    for (unsigned a = 0; a < 200; a += 3)
        for (unsigned b = 0; b < 200; b += 5) run(patch({a & 0xFF, a >> 8, 0x55, b & 0xFF, b >> 8, 0xAA}));
    CHECK(true);
}

TEST_CASE("the in-repo fuzzer: 3000 iterations, no crash, deterministic report") {
    meridian::core::FuzzOptions o;
    o.seed = 1;
    o.iters = 3000;
    o.crash_dir = "fuzz_segment_tmp/crash";
    const auto t = [](std::span<const std::byte> in) { fuzz_segment::target(in); };
    const auto a = meridian::core::fuzz_run(o, t);
    const auto b = meridian::core::fuzz_run(o, t);
    CHECK(a.execs == 3000);
    CHECK(a == b);
    MESSAGE("accepted=" << a.accepted << " rejected=" << a.rejected);
}
