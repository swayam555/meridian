// LSM is bit-identical for 1, 4 and 16 threads (put and Bermudan max-call, with and without pricing paths).
#include <qc/test.hpp>

#include "meridian/pricing/lsm.hpp"

using namespace meridian::pricing;

namespace {
#ifdef MERIDIAN_TSAN
constexpr int kPaths = 6000;
#else
constexpr int kPaths = 20000;
#endif
}  // namespace

TEST_CASE("LSM determinism across threads 1 / 4 / 16 [H: exact]") {
    const double S0[2] = {100, 95};
    for (bool independent : {true, false}) {
        LsmConfig cfg{kPaths, 20, 3, true, 7, 1, independent};
        const auto put1 = lsm_american_put(40, 40, 1.0, 0.06, 0.0, 0.2, cfg);
        const auto max1 = lsm_bermudan_max_call(S0, 100, 3.0, 0.05, 0.1, 0.2, 0.3, 9, cfg);
        for (unsigned threads : {4u, 16u}) {
            cfg.threads = threads;
            const auto put = lsm_american_put(40, 40, 1.0, 0.06, 0.0, 0.2, cfg);
            const auto max = lsm_bermudan_max_call(S0, 100, 3.0, 0.05, 0.1, 0.2, 0.3, 9, cfg);
            CHECK(put.price == put1.price);
            CHECK(put.se == put1.se);
            CHECK(max.price == max1.price);
            CHECK(max.se == max1.se);
        }
    }
}
