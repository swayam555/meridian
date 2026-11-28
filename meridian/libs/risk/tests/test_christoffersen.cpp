// Christoffersen independence and conditional coverage.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/numerics/special.hpp"
#include "meridian/risk/backtest.hpp"

using namespace meridian::risk;

namespace {
// Second implementation: explicit probabilities with std::pow, no 0 ln 0 helper (zero counts skipped by hand).
double ind_direct(const std::vector<int>& h) {
    int n00 = 0, n01 = 0, n10 = 0, n11 = 0;
    for (std::size_t t = 1; t < h.size(); ++t) {
        if (h[t - 1] == 0 && h[t] == 0) ++n00;
        if (h[t - 1] == 0 && h[t] == 1) ++n01;
        if (h[t - 1] == 1 && h[t] == 0) ++n10;
        if (h[t - 1] == 1 && h[t] == 1) ++n11;
    }
    const double pi = double(n01 + n11) / double(n00 + n01 + n10 + n11);
    const double pi01 = double(n01) / double(n00 + n01), pi11 = (n10 + n11) > 0 ? double(n11) / double(n10 + n11) : 0.0;
    const double l0 = std::pow(1 - pi, n00 + n10) * std::pow(pi, n01 + n11);
    const double l1 = std::pow(1 - pi01, n00) * std::pow(pi01, n01) * std::pow(1 - pi11, n10) * std::pow(pi11, n11);
    return -2.0 * std::log(l0) + 2.0 * std::log(l1);
}
}  // namespace

TEST_CASE("no hits gives LR_ind = 0, alternating hits give a large LR_ind") {
    CHECK(christoffersen_ind_lr(std::vector<int>(250, 0)) == 0.0);
    std::vector<int> alt(200);
    for (std::size_t i = 0; i < alt.size(); ++i) alt[i] = static_cast<int>(i % 2);
    const double lr = christoffersen_ind_lr(alt);
    CHECK(lr > 100.0);
    CHECK(qc::test::close(lr, ind_direct(alt), 1e-9));
    CHECK(christoffersen_ind_lr({}) == 0.0);
    CHECK(christoffersen_ind_lr({1}) == 0.0);
}

TEST_CASE("clustered hits are rejected, spread hits are not, and the formula matches a direct evaluation") {
    std::vector<int> spread(250, 0), clustered(250, 0);
    for (int i = 0; i < 250; i += 50) spread[static_cast<std::size_t>(i + 7)] = 1;     // 5 hits, isolated
    for (int i = 100; i < 105; ++i) clustered[static_cast<std::size_t>(i)] = 1;        // 5 hits in a row
    const double crit = meridian::numerics::chi2_inv(0.95, 1.0);
    CHECK(christoffersen_ind_lr(spread) < crit);
    CHECK(christoffersen_ind_lr(clustered) > crit);
    CHECK(qc::test::close(christoffersen_ind_lr(spread), ind_direct(spread), 1e-10));
    CHECK(qc::test::close(christoffersen_ind_lr(clustered), ind_direct(clustered), 1e-10));
}

TEST_CASE("LR_cc = LR_uc + LR_ind exactly [H identity]") {
    std::vector<int> h(250, 0);
    for (int i : {10, 11, 40, 90, 91, 92, 200}) h[static_cast<std::size_t>(i)] = 1;
    CHECK(qc::test::close(christoffersen_cc_lr(h, 0.01), kupiec_lr(250, 7, 0.01) + christoffersen_ind_lr(h), 1e-12));
    CHECK(qc::test::close(christoffersen_cc_lr(std::vector<int>(250, 0), 0.01), kupiec_lr(250, 0, 0.01), 1e-12));
}

TEST_CASE("chi2(2) 5% critical value is 5.991") {
    CHECK(qc::test::close(meridian::numerics::chi2_inv(0.95, 2.0), 5.991, 1e-3));
}

TEST_CASE("non-binary hits are rejected") {
    CHECK_THROWS_AS((void)christoffersen_ind_lr({0, 2, 1}), std::invalid_argument);
}
