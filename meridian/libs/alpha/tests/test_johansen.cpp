// Johansen: critical values, statsmodels agreement, rank detection and vector recovery.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/testing/soft.hpp"
#include "ref_johansen.hpp"

using namespace meridian;
using meridian::alpha::Trend;
namespace mt = meridian::testing;

namespace {
Trend trend_of(int det) { return det < 0 ? Trend::None : det == 0 ? Trend::Const : Trend::ConstTrend; }

// 3 variables, two independent random walks a, b and y1 = a - 0.5 b + AR(1) noise: one cointegrating vector (1, -1, 0.5)
// in the order (y1, a, b) (y1 - a + 0.5 b is the noise).
numerics::Mat system3(std::uint64_t seed, int n, double phi = 0.5) {
    auto rng = core::make_stream(seed, 0, core::RngPurpose::TestData);
    numerics::Mat Y(n, 3);
    double a = 0, b = 0, u = 0;
    for (int t = 0; t < n; ++t) {
        a += rng.normal(), b += rng.normal(), u = phi * u + rng.normal();
        Y(t, 0) = a - 0.5 * b + u, Y(t, 1) = a, Y(t, 2) = b;
    }
    return Y;
}
}  // namespace

TEST_CASE("Johansen critical values [H]: MacKinnon-Haug-Michelis (research/03 section 1.3, via statsmodels tables)") {
    // abs 1e-4: published to 4 decimals. n = 2 variables, constant case (det_order 0).
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 2, 0), 13.4294, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 2, 1), 15.4943, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 2, 2), 19.9349, 1e-4));  // the 1% value (research/03 corrected 19.94)
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 1, 0), 2.7055, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 1, 1), 3.8415, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 1, 2), 6.6349, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(false, Trend::Const, 2, 0), 12.2971, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(false, Trend::Const, 2, 1), 14.2639, 1e-4));
    CHECK(qc::test::close(alpha::johansen_critical(false, Trend::Const, 2, 2), 18.5200, 1e-4));
    // r <= 1 (one variable left) is chi2(1): 3.8415 = 1.959964^2 to 4 decimals
    CHECK(qc::test::close(alpha::johansen_critical(true, Trend::Const, 1, 1), 1.959964 * 1.959964, 1e-4));
    CHECK_THROWS_AS((void)alpha::johansen_critical(true, Trend::Const, 13, 1), std::invalid_argument);
    // WORKPLAN quotes the Osterwald-Lenum (1992) values 15.41 / 3.76. They are an older simulation of the same
    // distribution and sit 0.08 / 0.08 above-below the MHM numbers, so they are soft here (band 0.1 = 10x the 0.01 printed accuracy).
    mt::soft_near("soft_johansen_OL_trace_r0_5pct", alpha::johansen_critical(true, Trend::Const, 2, 1), 15.41, 0.1);
    mt::soft_near("soft_johansen_OL_trace_r1_5pct", alpha::johansen_critical(true, Trend::Const, 1, 1), 3.76, 0.1);
}

TEST_CASE("Johansen agrees with statsmodels coint_johansen (det_order -1, 0, 1; 0 and 2 lagged differences)") {
    numerics::Mat Y(120, 3);
    for (int t = 0; t < 120; ++t)
        for (int j = 0; j < 3; ++j) Y(t, j) = alpha_ref::johansen_y[static_cast<std::size_t>(3 * t + j)];
    int cases = 0;
    for (const auto& ref : alpha_ref::kJoh) {
        const Trend tr = trend_of(ref.det_order);
        const auto r = alpha::johansen(Y, ref.k_ar_diff, tr);
        for (int i = 0; i < 3; ++i) {
            // abs 1e-9 on the eigenvalues, rel 1e-9 on the statistics: Jacobi vs LAPACK-style eig on a 3 x 3 problem
            CHECK(qc::test::close(r.eig[static_cast<std::size_t>(i)], ref.eig[i], 1e-9));
            CHECK(qc::test::close(r.trace[static_cast<std::size_t>(i)], ref.lr1[i], 1e-8, 1e-9));
            CHECK(qc::test::close(r.max_eig[static_cast<std::size_t>(i)], ref.lr2[i], 1e-8, 1e-9));
            CHECK(qc::test::close(r.trace_cv95[static_cast<std::size_t>(i)], ref.cvt[3 * i + 1], 1e-9));
            CHECK(qc::test::close(r.max_cv95[static_cast<std::size_t>(i)], ref.cvm[3 * i + 1], 1e-9));
            // vectors: each column up to sign, abs 1e-6 (eigenvectors of a non-symmetric problem are less accurate)
            double dp = 0, dm = 0;
            for (int l = 0; l < 3; ++l) {
                dp += std::fabs(r.vectors(l, i) - ref.evec[3 * l + i]);
                dm += std::fabs(r.vectors(l, i) + ref.evec[3 * l + i]);
            }
            CHECK(std::min(dp, dm) < 3e-6);
        }
        ++cases;
    }
    CHECK(cases == 6);
}

TEST_CASE("Johansen rank: one cointegrating vector among three variables, 200 seeds, T = 500") {
    // The DGP has no deterministic terms (driftless walks), so Trend::None is the correctly specified case and carries the
    // hard check. Trend::Const (statsmodels det_order = 0, demeaned levels) is the WORKPLAN's "constant" case: it is run as
    // well, printed, and checked softly (it over-rejects the second step: size about 10.5% instead of 5%, see LIMITS).
    int rank1 = 0, rank0 = 0, rank2p = 0, rank1_const = 0;
    double sb2 = 0.0, sb3 = 0.0;
    int nb = 0;
    for (int s = 0; s < 200; ++s) {
        const auto Y = system3(2000 + static_cast<std::uint64_t>(s), 500);
        const auto r = alpha::johansen(Y, 1, Trend::None);
        rank1 += r.rank5 == 1, rank0 += r.rank5 == 0, rank2p += r.rank5 >= 2;
        rank1_const += alpha::johansen(Y, 1, Trend::Const).rank5 == 1;
        if (r.rank5 == 1) {  // beta normalised on the first element, expected (1, -1, 0.5)
            sb2 += r.vectors(1, 0) / r.vectors(0, 0), sb3 += r.vectors(2, 0) / r.vectors(0, 0), ++nb;
        }
    }
    std::printf("Johansen rank5 over 200 seeds (T = 500, no deterministic term): rank 0 %d, rank 1 %d, rank >= 2 %d; "
                "mean beta (1, %.4f, %.4f); with constant: rank 1 in %d\n", rank0, rank1, rank2p, sb2 / nb, sb3 / nb, rank1_const);
    CHECK(rank1 >= 180);  // >= 90% (WORKPLAN)
    mt::soft_in("soft_johansen_rank1_const_case", rank1_const / 200.0, 0.85, 1.0);
    // research/03 oracle "beta recovered to 0.02" is [K]: soft, with a hard backstop 5x wider (0.1)
    mt::soft_near("soft_johansen_beta2", sb2 / nb, -1.0, 0.02);
    mt::soft_near("soft_johansen_beta3", sb3 / nb, 0.5, 0.02);
    CHECK(std::fabs(sb2 / nb + 1.0) < 0.1);
    CHECK(std::fabs(sb3 / nb - 0.5) < 0.1);
}

TEST_CASE("Johansen: independent random walks give rank 0 about 95% of the time (no deterministic term); errors") {
    int r0 = 0;
    for (int s = 0; s < 200; ++s) {
        auto rng = core::make_stream(77, static_cast<std::uint64_t>(s), core::RngPurpose::TestData);
        numerics::Mat Y(400, 3);
        double w[3] = {0, 0, 0};
        for (int t = 0; t < 400; ++t)
            for (int j = 0; j < 3; ++j) Y(t, j) = (w[j] += rng.normal());
        r0 += alpha::johansen(Y, 1, Trend::None).rank5 == 0;
    }
    std::printf("Johansen rank 0 on independent walks: %.3f of 200\n", r0 / 200.0);
    CHECK(r0 >= 170);  // nominal 95% (190); the trace test over-rejects mildly at T = 400, so a wide backstop
    mt::soft_in("soft_johansen_size", r0 / 200.0, 0.90, 0.99);
    CHECK_THROWS_AS((void)alpha::johansen(numerics::Mat(10, 3), 1, Trend::Const), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::johansen(system3(1, 200), -1, Trend::Const), std::invalid_argument);
}
