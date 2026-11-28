#include <qc/test.hpp>

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <vector>

#include "meridian/portfolio/hrp.hpp"
#include "test_util.hpp"

using meridian::portfolio::hrp;
using meridian::portfolio::hrp_order;
using pt::Mat;
using pt::Vec;

TEST_CASE("diagonal covariance gives inverse-variance weights") {
    for (const int n : {1, 2, 3, 7, 16}) {
        Mat S(n, n);
        Vec ref(static_cast<std::size_t>(n));
        qc::RngStream rng(1207, static_cast<std::uint64_t>(n), 10);
        for (int i = 0; i < n; ++i) {
            S(i, i) = 0.01 + rng.uniform();
            ref[static_cast<std::size_t>(i)] = 1.0 / S(i, i);
        }
        const double s = pt::sum(ref);
        for (double& v : ref) v /= s;
        INFO("n ", n);
        pt::check_vec(hrp(S), ref, 1e-12);  // [H]
    }
}

TEST_CASE("five-asset market against a scipy tree") {
    // [H] scipy linkage(method='single') on sqrt((1-rho)/2), then the documented child order and midpoint bisection
    // re-implemented in numpy.
    const std::vector<int> order = hrp_order(pt::market_cov());
    CHECK(order == std::vector<int>{0, 1, 2, 3, 4});
    pt::check_vec(hrp(pt::market_cov()),
                  {0.5291980732589655, 0.23519914367065137, 0.13040353235880983, 0.062084803698633395,
                   0.04311444701293986},
                  1e-12);
}

TEST_CASE("weights are positive, sum to one and permute with the inputs") {
    for (int k = 0; k < 40; ++k) {
        qc::RngStream rng(1208, static_cast<std::uint64_t>(k), 10);
        const int n = 2 + static_cast<int>(rng.uniform() * 30.0);
        const Mat S = pt::random_cov(rng, n);
        const Vec w = hrp(S);
        CHECK(std::fabs(pt::sum(w) - 1.0) <= 1e-12);  // [H]
        CHECK(*std::min_element(w.begin(), w.end()) > 0.0);
        std::vector<int> perm(static_cast<std::size_t>(n));
        std::iota(perm.begin(), perm.end(), 0);
        for (int i = n - 1; i > 0; --i)
            std::swap(perm[static_cast<std::size_t>(i)],
                      perm[static_cast<std::size_t>(rng.uniform() * (i + 1))]);
        Mat Sp(n, n);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) Sp(i, j) = S(perm[static_cast<std::size_t>(i)], perm[static_cast<std::size_t>(j)]);
        Vec ref(static_cast<std::size_t>(n));
        for (std::size_t i = 0; i < ref.size(); ++i) ref[i] = w[static_cast<std::size_t>(perm[i])];
        INFO("case ", k, " n ", n);
        pt::check_vec(hrp(Sp), ref, 1e-12);  // [H] permutation equivariance
    }
}

TEST_CASE("a singular covariance is allowed; zero variance is not") {
    Mat S(3, 3);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) S(i, j) = 0.04;  // three copies of one asset
    const Vec w = hrp(S);
    CHECK(std::fabs(pt::sum(w) - 1.0) <= 1e-12);
    for (const double v : w) CHECK(v > 0.0);
    S(1, 1) = 0.0;
    CHECK_THROWS_AS((void)hrp(S), std::invalid_argument);
}
