// D-1 over every order type (slow size): 10 seeds x 1e6 commands on 8 threads. Events are compared on every command;
// depth, invariants, queue_ahead and hashes every 256 commands. Reduced to 4 x 20 000 under tsan.
#include <qc/test.hpp>

#include <string>
#include <vector>

#include <qc/parallel.hpp>

#include "../apps/full_flow.hpp"

using namespace meridian::exchange;

TEST_CASE("differential full slow: 10 seeds x 1e6 commands of every type") {
#ifdef MERIDIAN_TSAN
    constexpr std::int64_t kSeeds = 4, kCommands = 20'000;
#else
    constexpr std::int64_t kSeeds = 10, kCommands = 1'000'000;
#endif
    std::vector<std::string> why(kSeeds);
    std::vector<flow::Coverage> cov(kSeeds);
    qc::parallel_blocks(kSeeds, 8, [&](std::int64_t i) {
        const auto k = static_cast<std::size_t>(i);
        why[k] = flow::run_diff_full(3001 + static_cast<std::uint64_t>(i), kCommands, 256, &cov[k], EngineConfig{1u << 16});
    });
    std::uint64_t commands = 0, events = 0, trades = 0;
    for (std::size_t k = 0; k < why.size(); ++k) {
        CHECK_MESSAGE(why[k].empty(), why[k]);
        commands += cov[k].commands, events += cov[k].events;
        trades += cov[k].kind[static_cast<std::size_t>(Event::Kind::Trade)];
    }
    CHECK(commands == static_cast<std::uint64_t>(kSeeds * kCommands));
    std::printf("diff full slow: commands=%llu events=%llu trades=%llu\n", (unsigned long long)commands,
                (unsigned long long)events, (unsigned long long)trades);
}
