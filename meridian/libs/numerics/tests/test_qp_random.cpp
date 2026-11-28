// D-4: ADMM + polish vs the Goldfarb-Idnani active set on 200 seeded strictly convex QPs (two independent methods).
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

#include "meridian/numerics/qp.hpp"
#include "test_util.hpp"

using namespace meridian::numerics;
namespace mt = meridian::testing;

TEST_CASE("D-4: 200 random QPs, ADMM+polish vs active set") {
    constexpr double kInf = std::numeric_limits<double>::infinity();
    int polished = 0, solved = 0, worst_case = -1;
    double worst_dx = 0, worst_obj = 0, worst_kkt = 0;
    for (int t = 0; t < 200; ++t) {
        qc::RngStream rng = numtest::stream(7301, static_cast<std::uint64_t>(t));
        const int n = static_cast<int>(rng.uniform_int(2, 30));
        const int m = static_cast<int>(rng.uniform_int(1, 40));
        const Mat mm = numtest::randn(rng, n, n);
        Mat P = matmul(transpose(mm), mm);
        for (int i = 0; i < n; ++i) P(i, i) += 0.1;
        const Vec q = numtest::randn_vec(rng, n), x0 = numtest::randn_vec(rng, n);
        // constraints a_i'x >= b_i (some equalities, some active at x0, some with slack): x0 is feasible
        const int n_eq = static_cast<int>(rng.uniform_int(0, std::min(m, n) / 3));
        Mat A = numtest::randn(rng, m, n);
        Vec l(static_cast<std::size_t>(m)), u(static_cast<std::size_t>(m), kInf);
        for (int i = 0; i < m; ++i) {
            double ax = 0;
            for (int j = 0; j < n; ++j) ax += A(i, j) * x0[static_cast<std::size_t>(j)];
            const double slack = (i < n_eq || rng.uniform() < 0.3) ? 0.0 : rng.exponential();
            l[static_cast<std::size_t>(i)] = ax - slack;
            if (i < n_eq) u[static_cast<std::size_t>(i)] = ax;
        }
        const QpProblem prob{P, q, A, l, u};
        Mat CE(n_eq, n), CI(m - n_eq, n);
        Vec ce, ci;
        for (int i = 0; i < m; ++i) {
            Mat& dst = i < n_eq ? CE : CI;
            const int row = i < n_eq ? i : i - n_eq;
            for (int j = 0; j < n; ++j) dst(row, j) = A(i, j);
            (i < n_eq ? ce : ci).push_back(l[static_cast<std::size_t>(i)]);
        }
        const auto as = qp_active_set(P, q, CE, ce, CI, ci);
        const auto ad = qp_admm(prob);
        REQUIRE_MESSAGE(as.status == QpStatus::Solved, "problem " << t << " active set status");
        REQUIRE_MESSAGE(ad.status == QpStatus::Solved, "problem " << t << " ADMM status " << static_cast<int>(ad.status));
        ++solved;
        polished += ad.polished ? 1 : 0;
        double dx = 0, xn = 0;
        for (int i = 0; i < n; ++i) {
            dx = std::max(dx, std::fabs(ad.x[static_cast<std::size_t>(i)] - as.x[static_cast<std::size_t>(i)]));
            xn = std::max(xn, std::fabs(as.x[static_cast<std::size_t>(i)]));
        }
        const double rel_dx = dx / (1.0 + xn), dobj = std::fabs(ad.obj - as.obj) / std::max(1.0, std::fabs(as.obj));
        const double kkt = kkt_residual(prob, ad);
        if (rel_dx > worst_dx) {
            worst_dx = rel_dx;
            worst_case = t;
        }
        worst_obj = std::max(worst_obj, dobj);
        worst_kkt = std::max(worst_kkt, kkt);
        CHECK_MESSAGE(rel_dx <= 1e-6, "problem " << t << " n=" << n << " m=" << m << " dx=" << rel_dx);  // set by the ADMM eps
        CHECK_MESSAGE(dobj <= 1e-8, "problem " << t << " objective");
        CHECK_MESSAGE(kkt < 1e-7, "problem " << t << " kkt=" << kkt);
        CHECK_MESSAGE(as.prim_res <= 1e-9, "problem " << t << " active-set feasibility");
    }
    MESSAGE("solved " << solved << "/200, polished " << polished << ", worst rel dx " << worst_dx << " (case "
                      << worst_case << "), worst obj " << worst_obj << ", worst kkt " << worst_kkt);
    mt::soft_in("admm_polish_rate_at_least_half", static_cast<double>(polished) / 200.0, 0.5, 1.0);  // [S]
}
