// D-1 over every order type (unit size): 50 seeds x 20 000 commands with random phase schedules, Engine vs
// ReferenceEngine, events, depth, invariants, order() and queue_ahead after every command.
#include <qc/test.hpp>

#include "../apps/full_flow.hpp"

using namespace meridian::exchange;

TEST_CASE("differential full: 50 seeds x 20000 commands of every type, identical") {
    flow::Coverage cov;
    for (std::uint64_t seed = 1; seed <= 50; ++seed) {
        const std::string why = flow::run_diff_full(seed, 20000, 1, &cov);
        REQUIRE_MESSAGE(why.empty(), why);
    }
    CHECK(cov.commands == 1'000'000);
    std::printf("diff full: commands=%llu events=%llu by kind:", (unsigned long long)cov.commands,
                (unsigned long long)cov.events);
    for (const auto k : cov.kind) std::printf(" %llu", (unsigned long long)k);
    std::printf(" | cancel reasons:");
    for (const auto k : cov.cancel) std::printf(" %llu", (unsigned long long)k);
    std::printf("\n");
    // Every event kind, cancel reason and reachable reject must actually occur, or agreement proves little.
    for (std::size_t k = 0; k < cov.kind.size(); ++k) CHECK_MESSAGE(cov.kind[k] > 500, "event kind " << k);
    for (std::size_t k = 0; k < cov.cancel.size(); ++k) CHECK_MESSAGE(cov.cancel[k] > 100, "cancel reason " << k);
    for (const Reject r : {Reject::UnknownSymbol, Reject::BadQty, Reject::BadPx, Reject::PxOutOfRange, Reject::UnknownOrder,
                           Reject::NotOwner, Reject::PostOnlyWouldCross, Reject::FokNotFillable, Reject::FokStpConflict,
                           Reject::WrongPhase, Reject::Unsupported, Reject::BadTifForType})
        CHECK_MESSAGE(cov.reject[static_cast<int>(r)] > 0, "reject never produced: " << static_cast<int>(r));
}

TEST_CASE("differential full with a tiny pool") {
    flow::Coverage cov;
    for (std::uint64_t seed = 201; seed <= 210; ++seed) {
        const std::string why = flow::run_diff_full(seed, 5000, 1, &cov, EngineConfig{12});
        REQUIRE_MESSAGE(why.empty(), why);
    }
    CHECK(cov.reject[static_cast<int>(Reject::PoolExhausted)] > 100);
}
