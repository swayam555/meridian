// GLFT: closed form (Gueant 2017 approximation) and the exact matrix-exponential solution. Formulas and the verified
// terminal condition v_q(T) = 1 come from research/01 section 3.2. [H] checks are identities, symmetry, a second
// (RK4) solution of the same ODE, and limits; the closeness of the closed form to the exact solution is [S].
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/mm/glft.hpp"
#include "meridian/numerics/linalg.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian::mm;
using meridian::testing::soft_near;
using qc::test::close;

namespace {
GlftParams base() { return {0.5, 0.5, 1.0, 0.5, 10}; }
}  // namespace

TEST_CASE("GLFT closed form equals the paper's expressions [H]") {
    const GlftParams p{0.2, 0.7, 1.3, 0.9, 8};
    const double c1 = std::log(1.0 + p.gamma / p.k) / p.gamma;
    const double c2 = std::sqrt(p.gamma * p.sigma * p.sigma / (2.0 * p.k * p.A) * std::pow(1.0 + p.gamma / p.k, 1.0 + p.k / p.gamma));
    CHECK(close(glft_c1(p), c1, 1e-14, 1e-14));
    CHECK(close(glft_c2(p), c2, 1e-14, 1e-14));
    for (int q = -7; q <= 7; ++q) {
        const Quotes qt = glft_closed_form(q, p);
        CHECK(close(qt.bid_off, c1 + 0.5 * (2 * q + 1) * c2, 1e-13));
        CHECK(close(qt.ask_off, c1 - 0.5 * (2 * q - 1) * c2, 1e-13));
        // skew is linear in q with slope c2, the half-spread at q = 0 is c1 + c2/2
        if (q < p.Q - 1) CHECK(close(glft_closed_form(q + 1, p).bid_off - qt.bid_off, c2, 1e-12));
    }
    CHECK(close(glft_closed_form(0, p).bid_off, c1 + 0.5 * c2, 1e-13));
    CHECK(close(glft_closed_form(0, p).ask_off, c1 + 0.5 * c2, 1e-13));
    // alpha = k gamma sigma^2 / 2, eta = A (1 + gamma/k)^-(1 + k/gamma)
    CHECK(close(glft_alpha(p), 0.5 * p.k * p.gamma * p.sigma * p.sigma, 1e-15, 1e-14));
    CHECK(close(glft_eta(p), p.A * std::pow(1.0 + p.gamma / p.k, -(1.0 + p.k / p.gamma)), 1e-15, 1e-13));
    // the inventory bound removes the quote that would add to it
    CHECK(std::isinf(glft_closed_form(p.Q, p).bid_off));
    CHECK(std::isfinite(glft_closed_form(p.Q, p).ask_off));
    CHECK(std::isinf(glft_closed_form(-p.Q, p).ask_off));
}

TEST_CASE("GLFT symmetry: bid(q) = ask(-q), closed and exact [H]") {
    const GlftParams p = base();
    const GlftExact ex = glft_solve(p, 20.0, 0.0);
    for (int q = -p.Q + 1; q <= p.Q - 1; ++q) {
        CHECK(close(glft_closed_form(q, p).bid_off, glft_closed_form(-q, p).ask_off, 1e-12));
        CHECK(close(glft_exact_quotes(ex, q, p).bid_off, glft_exact_quotes(ex, -q, p).ask_off, 1e-12));
    }
}

TEST_CASE("GLFT exact: v(T) = 1 gives quotes c1 at every inventory [H]") {
    const GlftParams p = base();
    const GlftExact ex = glft_solve(p, 5.0, 5.0);
    for (int q = -p.Q; q <= p.Q; ++q) {
        const Quotes qt = glft_exact_quotes(ex, q, p);
        if (q < p.Q) CHECK(close(qt.bid_off, glft_c1(p), 1e-12));
        else CHECK(std::isinf(qt.bid_off));
        if (q > -p.Q) CHECK(close(qt.ask_off, glft_c1(p), 1e-12));
        else CHECK(std::isinf(qt.ask_off));
    }
}

TEST_CASE("GLFT exact agrees with an RK4 solution of the same ODE [H]") {
    // dv/dtau = -M v, v(0) = 1 with tau = T - t; ratios of v do not depend on the common factor expm_sym removes.
    const GlftParams p{0.8, 0.9, 1.2, 0.7, 6};
    const double alpha = glft_alpha(p), eta = glft_eta(p), tau_end = 3.0;
    const int n = 2 * p.Q + 1;
    auto rhs = [&](const std::vector<double>& v) {
        std::vector<double> d(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const double q = i - p.Q;
            double mv = alpha * q * q * v[static_cast<std::size_t>(i)];
            if (i > 0) mv -= eta * v[static_cast<std::size_t>(i - 1)];
            if (i + 1 < n) mv -= eta * v[static_cast<std::size_t>(i + 1)];
            d[static_cast<std::size_t>(i)] = -mv;
        }
        return d;
    };
    std::vector<double> v(static_cast<std::size_t>(n), 1.0);
    const int steps = 6000;
    const double h = tau_end / steps;
    for (int s = 0; s < steps; ++s) {
        auto k1 = rhs(v);
        std::vector<double> t(v);
        for (int i = 0; i < n; ++i) t[static_cast<std::size_t>(i)] = v[static_cast<std::size_t>(i)] + 0.5 * h * k1[static_cast<std::size_t>(i)];
        auto k2 = rhs(t);
        for (int i = 0; i < n; ++i) t[static_cast<std::size_t>(i)] = v[static_cast<std::size_t>(i)] + 0.5 * h * k2[static_cast<std::size_t>(i)];
        auto k3 = rhs(t);
        for (int i = 0; i < n; ++i) t[static_cast<std::size_t>(i)] = v[static_cast<std::size_t>(i)] + h * k3[static_cast<std::size_t>(i)];
        auto k4 = rhs(t);
        for (int i = 0; i < n; ++i)
            v[static_cast<std::size_t>(i)] += h / 6.0 * (k1[static_cast<std::size_t>(i)] + 2 * k2[static_cast<std::size_t>(i)] + 2 * k3[static_cast<std::size_t>(i)] + k4[static_cast<std::size_t>(i)]);
    }
    const GlftExact ex = glft_solve(p, tau_end, 0.0);
    // RK4 error ~ h^4 (0.0005^4 x O(1) derivatives) is far below 1e-9; expm_sym is accurate to ~1e-14
    for (int q = -p.Q; q < p.Q; ++q) {
        const double rk = std::log(v[static_cast<std::size_t>(q + p.Q)] / v[static_cast<std::size_t>(q + p.Q + 1)]) / p.k + glft_c1(p);
        CHECK(close(glft_exact_quotes(ex, q, p).bid_off, rk, 1e-9));
    }
}

TEST_CASE("GLFT exact: bid is increasing in q, and stationary for large T - t [H]") {
    const GlftParams p = base();
    const double T = 100.0 / glft_eta(p);
    const GlftExact a = glft_solve(p, T, 0.0), b = glft_solve(p, T, -1.0);  // time to go T and T + 1
    double prev = -1e300;
    for (int q = -p.Q; q < p.Q; ++q) {
        const double bid = glft_exact_quotes(a, q, p).bid_off;
        CHECK(bid > prev);
        prev = bid;
        CHECK(std::fabs(bid - glft_exact_quotes(b, q, p).bid_off) < 1e-10);
    }
    // the ask is decreasing in q
    prev = 1e300;
    for (int q = -p.Q + 1; q <= p.Q; ++q) {
        const double ask = glft_exact_quotes(a, q, p).ask_off;
        CHECK(ask < prev);
        prev = ask;
    }
}

TEST_CASE("GLFT exact vs closed form for large T - t [S]") {
    // The closed form is Gueant's approximation of the ground state; the 2% band is soft (WP-16).
    for (const GlftParams& p : {base(), GlftParams{0.1, 0.3, 1.5, 1.0, 20}, GlftParams{0.05, 0.2, 0.8, 0.5, 25}}) {
        const GlftExact ex = glft_solve(p, 100.0 / glft_eta(p), 0.0);
        for (int q : {-1, 0, 1}) {
            const Quotes e = glft_exact_quotes(ex, q, p), c = glft_closed_form(q, p);
            MESSAGE("gamma " << p.gamma << " q " << q << " bid exact " << e.bid_off << " closed " << c.bid_off << " ask exact "
                             << e.ask_off << " closed " << c.ask_off);
            soft_near("soft_glft_exact_vs_closed_bid", e.bid_off, c.bid_off, 0.0, 0.02);
            soft_near("soft_glft_exact_vs_closed_ask", e.ask_off, c.ask_off, 0.0, 0.02);
        }
    }
}

TEST_CASE("GLFT limit gamma -> 0: c1 -> 1/k and the skew c2 -> 0 [H]") {
    const GlftParams p{1e-8, 0.01, 1.3, 0.8, 5};
    // c1 = 1/k - gamma/(2 k^2) + ...: abs 1e-6 per the WP
    CHECK(close(glft_c1(p), 1.0 / p.k, 1e-6));
    // (1 + gamma/k)^(1 + k/gamma) -> e, so c2 -> sigma sqrt(e gamma / (2 k A)) (verified in research/01), which is 0 (not
    // sigma^2/(2 A e k)): rel 1e-6 since (1+g/k)^(k/g) = e (1 - g/(2k)) is within 1e-8 relative
    const double c2_limit = p.sigma * std::sqrt(std::exp(1.0) * p.gamma / (2.0 * p.k * p.A));
    CHECK(close(glft_c2(p), c2_limit, 0.0, 1e-6));
    CHECK(glft_c2(p) < 1e-5);
    // half-spread c1 + c2/2 -> 1/k
    CHECK(close(glft_closed_form(0, p).bid_off, 1.0 / p.k, 1e-6));
    // gamma = 1e-8, sigma = 1: c2 is still small (1e-4) and decreasing with gamma
    GlftParams a = p, b = p;
    a.sigma = b.sigma = 1.0, a.gamma = 1e-6, b.gamma = 1e-8;
    CHECK(glft_c2(b) < glft_c2(a));
}

TEST_CASE("GLFT rejects bad parameters and out-of-range inventory") {
    GlftParams p = base();
    for (auto mod : {0, 1, 2, 3, 4}) {
        GlftParams q = p;
        if (mod == 0) q.gamma = 0.0;
        if (mod == 1) q.k = -1.0;
        if (mod == 2) q.A = 0.0;
        if (mod == 3) q.sigma = -0.1;
        if (mod == 4) q.Q = 0;
        CHECK_THROWS_AS((void)glft_c1(q), std::invalid_argument);
        CHECK_THROWS_AS((void)glft_c2(q), std::invalid_argument);
        CHECK_THROWS_AS((void)glft_solve(q, 1.0, 0.0), std::invalid_argument);
    }
    CHECK_THROWS_AS((void)glft_solve(p, 1.0, 2.0), std::invalid_argument);
    const GlftExact ex = glft_solve(p, 1.0, 0.0);
    CHECK_THROWS_AS((void)glft_exact_quotes(ex, p.Q + 1, p), std::invalid_argument);
    GlftParams other = p;
    other.Q = 3;
    CHECK_THROWS_AS((void)glft_exact_quotes(ex, 0, other), std::invalid_argument);
}
