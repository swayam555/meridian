// D-1 (slow size): 20 seeds x 2e6 random commands. Events are compared on every command; depth, invariants,
// queue_ahead and hashes every 256 commands. Seeds are independent and run on 10 threads (qc::parallel_blocks, two
// full rounds) to stay inside the slow-test budget; results go to per-seed slots and are checked serially. Under tsan
// the size is reduced to 4 seeds x 20 000 commands.
#include <qc/test.hpp>

#include <string>
#include <vector>

#include <qc/parallel.hpp>

#include "../apps/random_flow.hpp"

using namespace meridian::exchange;

TEST_CASE("differential slow: 20 seeds x 2e6 commands") {
#ifdef MERIDIAN_TSAN
    constexpr std::int64_t kSeeds = 4, kCommands = 20'000;
#else
    constexpr std::int64_t kSeeds = 20, kCommands = 2'000'000;
#endif
    std::vector<std::string> why(kSeeds);
    std::vector<flow::Coverage> cov(kSeeds);
    qc::parallel_blocks(kSeeds, 10, [&](std::int64_t i) {
        const auto k = static_cast<std::size_t>(i);
        why[k] = flow::run_diff(1001 + static_cast<std::uint64_t>(i), kCommands, 256, &cov[k], EngineConfig{1u << 16});
    });
    std::uint64_t commands = 0, events = 0;
    for (std::size_t k = 0; k < why.size(); ++k) {
        CHECK_MESSAGE(why[k].empty(), why[k]);
        commands += cov[k].commands, events += cov[k].events;
    }
    CHECK(commands == static_cast<std::uint64_t>(kSeeds * kCommands));
    std::printf("diff slow: commands=%llu events=%llu\n", (unsigned long long)commands, (unsigned long long)events);
}
