// ADF size: 2000 random walks of length 500, rejection rate at 5%.
#include <qc/parallel.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <vector>

#include "meridian/alpha/adf.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian;
using meridian::alpha::Trend;

TEST_CASE("ADF size [H-stat]: 2000 random walks, n = 500, nominal 5%, band [0.035, 0.065]") {
    // band = 5% +- 3 binomial sd (sd = sqrt(0.05 * 0.95 / 2000) = 0.0049), as WORKPLAN states
    const int reps = 2000;
    const Trend trends[3] = {Trend::None, Trend::Const, Trend::ConstTrend};
    std::vector<int> rej(3 * static_cast<std::size_t>(reps), 0);
    qc::parallel_blocks(reps, 4, [&](std::int64_t s) {
        auto rng = core::make_stream(2024, static_cast<std::uint64_t>(s), core::RngPurpose::TestData);
        std::vector<double> y(500);
        double v = 0.0;
        for (double& e : y) e = (v += rng.normal());
        for (int k = 0; k < 3; ++k) {
            const auto a = alpha::adf(y, trends[k]);
            rej[static_cast<std::size_t>(3 * s + k)] = a.stat < a.crit5;
        }
    });
    double rate[3] = {0, 0, 0};
    for (int s = 0; s < reps; ++s)
        for (int k = 0; k < 3; ++k) rate[k] += rej[static_cast<std::size_t>(3 * s + k)];
    for (double& r : rate) r /= reps;
    std::printf("ADF size at 5%% (n = 500, AIC, Schwert): none %.4f  const %.4f  const+trend %.4f\n", rate[0], rate[1], rate[2]);
    CHECK(rate[1] >= 0.035);  // the WORKPLAN row is the constant case; the other two are printed
    CHECK(rate[1] <= 0.065);
}
