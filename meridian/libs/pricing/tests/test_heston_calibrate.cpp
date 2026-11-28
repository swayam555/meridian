// Heston calibration on noise-free synthetic COS prices (FO parameters, 5 maturities x 8 strikes).
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/calibrate.hpp"

using namespace meridian::pricing;

namespace {
const HestonParams kTruth{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};  // Fang-Oosterlee
const HestonParams kStart{2.0, 0.05, 0.3, -0.3, 0.03};
constexpr double kS = 100.0;

std::vector<HestonQuote> synthetic(const HestonCalibConfig& cfg, double r, double q) {
    std::vector<HestonQuote> out;
    for (double T : {0.25, 0.5, 1.0, 1.5, 2.0}) {
        const auto cf = heston_cf(r, q, kTruth, T);
        for (double m : {0.8, 0.88, 0.94, 0.98, 1.02, 1.06, 1.12, 1.2}) {
            const double K = kS * m * std::exp((r - q) * T);  // forward moneyness
            out.push_back({T, K, cos_price(*cf, kS, K, r, q, K >= kS, cfg.cos), K >= kS});  // OTM option
        }
    }
    return out;
}
}  // namespace

TEST_CASE("Heston calibration recovers the FO parameters from a 5 x 8 grid [H: noise-free]") {
    const HestonCalibConfig cfg;
    const auto quotes = synthetic(cfg, 0.0, 0.0);
    REQUIRE(quotes.size() == 40);
    const auto res = heston_calibrate(kS, 0.0, 0.0, quotes, kStart, cfg);
    MESSAGE("LM: " << res.iterations << " it, " << res.evaluations << " evals, converged " << res.converged << ", price rmse "
                   << res.rmse << " | kappa " << res.params.kappa << " theta " << res.params.theta << " sigma "
                   << res.params.sigma << " rho " << res.params.rho << " v0 " << res.params.v0);
    CHECK(std::fabs(res.params.kappa - kTruth.kappa) <= 1e-4);
    CHECK(std::fabs(res.params.theta - kTruth.theta) <= 1e-4);
    CHECK(std::fabs(res.params.sigma - kTruth.sigma) <= 1e-4);
    CHECK(std::fabs(res.params.rho - kTruth.rho) <= 1e-4);
    CHECK(std::fabs(res.params.v0 - kTruth.v0) <= 1e-4);
    // prices to 1e-8 at every quote
    double worst = 0.0;
    for (const auto& q : quotes) {
        const auto cf = heston_cf(0.0, 0.0, res.params, q.T);
        worst = std::max(worst, std::fabs(cos_price(*cf, kS, q.K, 0.0, 0.0, q.call, cfg.cos) - q.price));
    }
    MESSAGE("worst price error " << worst);
    CHECK(worst <= 1e-8);
}

TEST_CASE("Heston calibration with rates and dividends, and quotes in shuffled order") {
    const HestonCalibConfig cfg;
    auto quotes = synthetic(cfg, 0.03, 0.01);
    std::vector<HestonQuote> shuffled;
    for (std::size_t i = 0; i < quotes.size(); ++i) shuffled.push_back(quotes[(i * 7) % quotes.size()]);
    const auto res = heston_calibrate(kS, 0.03, 0.01, shuffled, kStart, cfg);
    MESSAGE("with r, q: kappa " << res.params.kappa << " theta " << res.params.theta << " sigma " << res.params.sigma << " rho "
                                << res.params.rho << " v0 " << res.params.v0 << " rmse " << res.rmse);
    CHECK(res.rmse <= 1e-8);
    CHECK(std::fabs(res.params.sigma - kTruth.sigma) <= 1e-3);
    CHECK(std::fabs(res.params.rho - kTruth.rho) <= 1e-3);
}

TEST_CASE("Heston calibration rejects bad inputs") {
    const HestonCalibConfig cfg;
    const auto quotes = synthetic(cfg, 0.0, 0.0);
    CHECK_THROWS((void)heston_calibrate(kS, 0, 0, std::span<const HestonQuote>(quotes.data(), 3), kStart, cfg));
    CHECK_THROWS((void)heston_calibrate(kS, 0, 0, quotes, HestonParams{-1.0, 0.04, 0.5, -0.5, 0.02}, cfg));
    CHECK_THROWS((void)heston_calibrate(0.0, 0, 0, quotes, kStart, cfg));
}
