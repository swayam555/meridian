// Seed corpus files are present and current, and short in-process fuzz runs are deterministic. The full-length smoke
// runs are the ctest entries mer.feed.fuzz_itch / fuzz_mold. MERIDIAN_REGEN_CORPUS=1 rewrites the corpus.
#include <qc/test.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../fuzz/fuzz_target.hpp"

namespace fs = std::filesystem;
using namespace feedfuzz;

namespace {
void check_corpus(const char* sub, const Corpus& want, void (*target)(std::span<const std::byte>)) {
    const fs::path dir = fs::path(FEED_CORPUS_DIR) / sub;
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
        // The engine-generated streams depend on engine behaviour, so only the hand-made seeds are pinned bytewise.
        if (name.rfind("stream_", 0) != 0)
            CHECK_MESSAGE(got == std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), name);
        target(std::as_bytes(std::span(got.data(), got.size())));
    }
}

void check_run(const char* sub, void (*target)(std::span<const std::byte>)) {
    meridian::core::FuzzOptions opt;
    opt.iters = 3000;
    opt.corpus_dir = (fs::path(FEED_CORPUS_DIR) / sub).string();
    opt.crash_dir = std::string("fuzz_crashes_feed_") + sub;
    const auto a = meridian::core::fuzz_run(opt, target);
    const auto b = meridian::core::fuzz_run(opt, target);
    CHECK(a == b);
    CHECK(a.execs == 3000);
    CHECK(a.accepted > 100);  // the mutator really gets past the length checks
}
}  // namespace

TEST_CASE("itch seed corpus and short run") {
    check_corpus("itch", itch_corpus(), itch_target);
    check_run("itch", itch_target);
}

TEST_CASE("mold seed corpus and short run") {
    check_corpus("mold", mold_corpus(), mold_target);
    check_run("mold", mold_target);
}

TEST_CASE("the engine-generated seed streams decode completely and rebuild a consistent book") {
    for (const auto& [name, bytes] : itch_corpus()) {
        if (name.rfind("stream_", 0) != 0) continue;
        meridian::feed::L3BookBuilder book;
        std::size_t off = 0, n = 0;
        while (off < bytes.size()) {
            const auto r = meridian::feed::decode_one(std::span(bytes).subspan(off), book);
            REQUIRE(r.err == meridian::feed::DecodeError::None);
            off += r.consumed, ++n;
        }
        CHECK(n == 100);
        CHECK(book.check().empty());
    }
}
