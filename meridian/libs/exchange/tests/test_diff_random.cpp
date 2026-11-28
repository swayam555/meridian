// D-1 (unit size): 50 seeds x 20 000 random commands, Engine vs ReferenceEngine, every command checked.
#include <qc/test.hpp>

#include "../apps/random_flow.hpp"

using namespace meridian::exchange;

TEST_CASE("differential: 50 seeds x 20000 commands, identical events, depth, hash and invariants") {
    flow::Coverage cov;
    for (std::uint64_t seed = 1; seed <= 50; ++seed) {
        const std::string why = flow::run_diff(seed, 20000, 1, &cov);
        REQUIRE_MESSAGE(why.empty(), why);
    }
    CHECK(cov.commands == 1'000'000);
    std::printf("diff coverage: commands=%llu events=%llu trades=%llu cancels(user=%llu ioc=%llu mkt=%llu stp=%llu sweep=%llu)\n",
                (unsigned long long)cov.commands, (unsigned long long)cov.events,
                (unsigned long long)cov.kind[static_cast<int>(Event::Kind::Trade)], (unsigned long long)cov.cancel[0],
                (unsigned long long)cov.cancel[1], (unsigned long long)cov.cancel[2], (unsigned long long)cov.cancel[3],
                (unsigned long long)cov.cancel[5]);
    // The generator must actually reach every reachable path, otherwise agreement proves little.
    for (const Reject r : {Reject::UnknownSymbol, Reject::BadQty, Reject::BadPx, Reject::PxOutOfRange, Reject::UnknownOrder,
                           Reject::NotOwner, Reject::PostOnlyWouldCross, Reject::FokNotFillable, Reject::FokStpConflict,
                           Reject::Unsupported, Reject::BadTifForType})
        CHECK_MESSAGE(cov.reject[static_cast<int>(r)] > 0, "reject never produced: " << static_cast<int>(r));
    for (const CancelReason c : {CancelReason::User, CancelReason::IocRemainder, CancelReason::MarketNoLiquidity,
                                 CancelReason::Stp, CancelReason::SweepLimit})
        CHECK_MESSAGE(cov.cancel[static_cast<int>(c)] > 0, "cancel reason never produced: " << static_cast<int>(c));
    CHECK(cov.kind[static_cast<int>(Event::Kind::Trade)] > 50000);
    CHECK(cov.kind[static_cast<int>(Event::Kind::Replaced)] > 1000);
    CHECK(cov.kind[static_cast<int>(Event::Kind::PhaseChanged)] > 100);
}

TEST_CASE("differential with a tiny pool: PoolExhausted agrees too") {
    flow::Coverage cov;
    for (std::uint64_t seed = 101; seed <= 110; ++seed) {
        const std::string why = flow::run_diff(seed, 5000, 1, &cov, EngineConfig{20});
        REQUIRE_MESSAGE(why.empty(), why);
    }
    CHECK(cov.reject[static_cast<int>(Reject::PoolExhausted)] > 100);
}
