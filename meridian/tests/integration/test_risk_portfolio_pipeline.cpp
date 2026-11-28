// I-6: GARCH-t4 returns (20 assets x 3000 days) -> Ledoit-Wolf -> min-var, ERC, HRP, max-Sharpe -> rolling 250-day 99%
// VaR (historical, normal, EVT) of the min-var portfolio -> Kupiec, Christoffersen, Basel zone.
#include <unistd.h>

#include <cmath>

#include "../../apps/synth.hpp"
#include "itest.hpp"
#include "meridian/portfolio/hrp.hpp"
#include "meridian/portfolio/markowitz.hpp"
#include "meridian/portfolio/risk_parity.hpp"
#include "meridian/risk/backtest.hpp"
#include "meridian/risk/evt.hpp"
#include "meridian/risk/shrinkage.hpp"
#include "meridian/risk/var.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;

namespace {
std::uint64_t pipeline() {
    constexpr int T = 3000, p = 20;
    const auto X = demo::factor_panel(T, p, 12);
    const auto lw = risk::ledoit_wolf(X);
    CHECK(lw.delta >= 0.0);
    CHECK(lw.delta <= 1.0);
    numerics::Vec mu(p, 0.0);
    for (int j = 0; j < p; ++j)
        for (int t = 0; t < T; ++t) mu[j] += X(t, j) / T;
    portfolio::Constraints c;
    c.long_only = true;
    const auto mv = portfolio::min_variance(lw.cov, c);
    const auto erc = portfolio::erc(lw.cov);
    const auto hrp = portfolio::hrp(lw.cov);
    const auto ms = portfolio::max_sharpe(mu, lw.cov, 0.0, c);
    REQUIRE(mv.status == numerics::QpStatus::Solved);
    REQUIRE(ms.status == numerics::QpStatus::Solved);
    core::StateHasher h;
    std::vector<double> variance;
    for (const numerics::Vec* w : std::initializer_list<const numerics::Vec*>{&mv.w, &erc, &hrp, &ms.w}) {
        REQUIRE(w->size() == static_cast<std::size_t>(p));
        double sum = 0.0, v = 0.0;
        for (int i = 0; i < p; ++i) {
            CHECK((*w)[i] >= -1e-9);  // long only (P-17)
            sum += (*w)[i];
            for (int j = 0; j < p; ++j) v += (*w)[i] * lw.cov(i, j) * (*w)[j];
            h.f64((*w)[i]);
        }
        CHECK(std::fabs(sum - 1.0) <= 1e-8);  // budget (P-17)
        variance.push_back(v);
    }
    for (std::size_t k = 1; k < variance.size(); ++k) CHECK(variance[0] <= variance[k] * (1 + 1e-9));

    std::vector<double> r(T, 0.0);
    for (int t = 0; t < T; ++t)
        for (int j = 0; j < p; ++j) r[t] += mv.w[j] * X(t, j);
    std::vector<int> hits[3];
    for (int t = 250; t < T; ++t) {
        const std::span<const double> w(r.data() + t - 250, 250);
        double m = 0.0, s = 0.0;
        for (double x : w) m += x / 250;
        for (double x : w) s += (x - m) * (x - m) / 249;
        std::vector<double> loss;
        for (double x : w) loss.push_back(-x);
        const double v[3] = {risk::historical(w, 0.99).var, risk::normal_param(m, std::sqrt(s), 0.99).var,
                             risk::pot_var_es(risk::pot_fit(loss, 0.90), 0.99).var};
        for (int k = 0; k < 3; ++k) hits[k].push_back(-r[t] > v[k]);
    }
    const char* names[3] = {"hist", "normal", "evt"};
    for (int k = 0; k < 3; ++k) {
        std::int64_t x = 0;
        for (int v : hits[k]) x += v;
        const double uc = risk::kupiec_lr(static_cast<std::int64_t>(hits[k].size()), x, 0.01);
        const double ind = risk::christoffersen_ind_lr(hits[k]), cc = risk::christoffersen_cc_lr(hits[k], 0.01);
        CHECK(std::isfinite(uc));
        CHECK(std::fabs(cc - uc - ind) <= 1e-9);
        std::int64_t last = 0;
        for (std::size_t i = hits[k].size() - 250; i < hits[k].size(); ++i) last += hits[k][i];
        const auto zone = risk::basel_zone(last);
        MESSAGE(names[k] << ": exceptions " << x << "/" << hits[k].size() << " Kupiec " << uc << " ind " << ind << " last-window zone "
                         << static_cast<int>(zone));
        if (k == 2) meridian::testing::soft_true("soft_I6_evt_green", zone == risk::BaselZone::Green);
        h.i64(x), h.f64(uc), h.f64(cc);
    }
    CHECK(std::fabs(risk::kupiec_lr(250, 5, 0.01) - 1.9568) <= 5e-4);  // WP-06 table [H]
    return h.digest();
}
}  // namespace

TEST_CASE("I-6: risk and portfolio pipeline, twice, identical") {
    const std::uint64_t a = pipeline(), b = pipeline();
    CHECK(a == b);
    itest::write_digests("I-6", {{"pipeline", a}});
}
