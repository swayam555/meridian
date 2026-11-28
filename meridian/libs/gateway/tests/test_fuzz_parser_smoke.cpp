// The checked-in fuzz corpora match the current encoding, every seed passes its target, and short in-process runs
// are deterministic. Set MERIDIAN_REGEN_CORPUS=1 to rewrite the corpus after an intended layout change.
#include <qc/test.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../fuzz/fuzz_target.hpp"

namespace fs = std::filesystem;
using namespace gwfuzz;

namespace {
void check_corpus(const std::string& sub, const Corpus& want, void (*target)(std::span<const std::byte>)) {
    const fs::path dir = fs::path(GATEWAY_CORPUS_DIR) / sub;
    const bool regen = std::getenv("MERIDIAN_REGEN_CORPUS") != nullptr;
    if (regen) fs::create_directories(dir);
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
        target(bytes);
    }
    meridian::core::FuzzOptions opt;
    opt.iters = 5000;
    opt.corpus_dir = dir.string();
    opt.crash_dir = "fuzz_crashes_gateway_test";
    const auto a = meridian::core::fuzz_run(opt, target);
    const auto b = meridian::core::fuzz_run(opt, target);
    CHECK(a == b);
    CHECK(a.accepted > 500);  // the CRC repair really lets mutants through
}
}  // namespace

TEST_CASE("parser corpus and short deterministic run") { check_corpus("parser", parser_corpus(), parser_target); }

TEST_CASE("session corpus and short deterministic run") { check_corpus("session", session_corpus(), session_target); }

TEST_CASE("the recorded sessions reach the engine as intended") {
    const std::size_t want[] = {47, 4, 9};  // commands delivered per corpus session
    std::size_t i = 0;
    for (const auto& [name, bytes] : session_corpus()) {
        CAPTURE(name);
        SessionRun run;
        FrameParser parser;
        parser.feed(bytes);
        FrameHeader h;
        std::span<const std::byte> pl;
        Bytes held;
        while (parser.next(h, pl) != ParseError::NeedMore) {
            run.handle(run.s.on_inbound(h, pl), h.type, pl);
            Session::Action a{};
            while (run.s.next_buffered(h, held, a)) run.handle(a, h.type, held);
            run.check_out();
        }
        CHECK_FALSE(run.s.dead());
        CHECK(run.commands == want[i++]);
    }
}
