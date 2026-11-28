// The checked-in fuzz corpus matches the current encoding, and a short in-process fuzz run is deterministic.
// Set MERIDIAN_REGEN_CORPUS=1 to rewrite the corpus files after an intended layout change.
#include <qc/test.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../fuzz/fuzz_target.hpp"

namespace fs = std::filesystem;

TEST_CASE("seed corpus files match the current codec and snapshot layout") {
    const fs::path dir = EXCHANGE_CORPUS_DIR;
    const bool regen = std::getenv("MERIDIAN_REGEN_CORPUS") != nullptr;
    if (regen) fs::create_directories(dir);
    const auto want = exfuzz::corpus();
    CHECK(want.size() <= 64);
    for (const auto& [name, bytes] : want) {
        CHECK(bytes.size() <= 4096);
        if (regen) {
            std::ofstream out(dir / name, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        std::ifstream in(dir / name, std::ios::binary);
        REQUIRE_MESSAGE(in.good(), "missing corpus file " << name);
        const std::string got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_MESSAGE(got == std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), name);
        exfuzz::target(bytes);  // every seed must pass the target
    }
}

TEST_CASE("fuzz run from the seed corpus: no assertion, deterministic report") {
    meridian::core::FuzzOptions opt;
    opt.iters = 5000;
    opt.corpus_dir = EXCHANGE_CORPUS_DIR;
    opt.crash_dir = "fuzz_crashes_exchange_test";
    const auto a = meridian::core::fuzz_run(opt, exfuzz::target);
    const auto b = meridian::core::fuzz_run(opt, exfuzz::target);
    CHECK(a == b);
    CHECK(a.execs == 5000);
    CHECK(a.accepted > 100);  // the mutator really reaches the engine
}
