// PBO on pure noise: about one half. The research band [0.45, 0.55] is soft; [0.35, 0.65] is the hard backstop.
#include <qc/test.hpp>

#include <meridian/testing/soft.hpp>

#include "meridian/eval/pbo.hpp"
#include "pbo_util.hpp"

TEST_CASE("PBO on noise: mean over 20 seeds") {
    double sum = 0.0;
    for (std::uint64_t s = 0; s < 20; ++s) {
        const auto r = meridian::eval::pbo_cscv(evaltest::noise_matrix(1000 + s, 1000, 50), 16);
        REQUIRE(r.logits.size() == 12870);
        sum += r.pbo;
    }
    const double mean = sum / 20;
    MESSAGE("mean PBO on noise = ", mean);
    meridian::testing::soft_in("eval.pbo_noise_mean", mean, 0.45, 0.55);
    CHECK(mean >= 0.35);
    CHECK(mean <= 0.65);
}
